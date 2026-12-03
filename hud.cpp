#include "hud.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif
#include <GL/glew.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

// COLORREF 风格的 0x00BBGGRR 常量（在非 Windows 下也能编译，只是不绘制）
#define RGBC(r,g,b) ((unsigned int)((r) | ((g)<<8) | ((b)<<16)))

static const char* HUD_VS = R"glsl(
#version 330 core
layout(location=0) in vec2 aPos;
layout(location=1) in vec2 aUV;
out vec2 vUV;
void main(){ vUV=aUV; gl_Position=vec4(aPos,0.0,1.0); }
)glsl";
static const char* HUD_FS = R"glsl(
#version 330 core
in vec2 vUV;
uniform sampler2D uTex;
out vec4 FragColor;
void main(){ FragColor=texture(uTex,vUV); }
)glsl";

static GLuint hudCompile(GLenum type,const char* src) {
    GLuint id=glCreateShader(type);
    glShaderSource(id,1,&src,nullptr); glCompileShader(id);
    GLint ok=0; glGetShaderiv(id,GL_COMPILE_STATUS,&ok);
    if(!ok){ char log[1024]; glGetShaderInfoLog(id,1024,nullptr,log); std::fprintf(stderr,"[HUD shader] %s\n",log); }
    return id;
}

struct HudLine {
    std::string text;      // UTF-8，绘制前转 UTF-16
    unsigned int color;
    int x,y,w,h,size;
    bool bold,right;
};

#ifdef _WIN32
static std::wstring utf8ToWide(const std::string& s) {
    int n=MultiByteToWideChar(CP_UTF8,0,s.c_str(),(int)s.size(),nullptr,0);
    std::wstring w(n>0?(size_t)n:0,L'\0');
    if(n>0) MultiByteToWideChar(CP_UTF8,0,s.c_str(),(int)s.size(),&w[0],n);
    return w;
}

// 用 GDI 把文字画进 32bpp DIB，再整块上传为不透明的 HUD 纹理。
// GDI 不写 alpha 通道，所以绘制完成后统一把 alpha 置 255（面板整块不透明，
// 面板之外不绘制任何 quad，3D 视图不会被遮挡）。
static GLuint makePanelTexture(int w,int h,unsigned int bg,const std::vector<HudLine>& lines) {
    if(w<=0||h<=0) return 0;
    BITMAPINFO bi; std::memset(&bi,0,sizeof(bi));
    bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth=w;
    bi.bmiHeader.biHeight=-h;           // 负数 = 自顶向下，首行即屏幕顶行
    bi.bmiHeader.biPlanes=1;
    bi.bmiHeader.biBitCount=32;
    bi.bmiHeader.biCompression=BI_RGB;
    HDC dc=CreateCompatibleDC(nullptr);
    if(!dc) return 0;
    void* bits=nullptr;
    HBITMAP bmp=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&bits,nullptr,0);
    if(!bmp||!bits){ if(bmp) DeleteObject(bmp); DeleteDC(dc); return 0; }
    HGDIOBJ oldBmp=SelectObject(dc,bmp);

    HBRUSH brush=CreateSolidBrush((COLORREF)bg);
    RECT rc={0,0,w,h}; FillRect(dc,&rc,brush); DeleteObject(brush);
    HBRUSH sepBrush=CreateSolidBrush((COLORREF)RGBC(62,68,82));
    RECT sep={0,0,w,1}; FillRect(dc,&sep,sepBrush); DeleteObject(sepBrush);

    SetBkMode(dc,TRANSPARENT);
    for(const HudLine& ln : lines) {
        HFONT font=CreateFontW(-ln.size,0,0,0,ln.bold?FW_BOLD:FW_NORMAL,
                               FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                               CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,
                               DEFAULT_PITCH|FF_DONTCARE,L"Microsoft YaHei");
        HGDIOBJ oldFont=SelectObject(dc,font);
        SetTextColor(dc,(COLORREF)ln.color);
        RECT r={ln.x,ln.y,ln.x+ln.w,ln.y+ln.h};
        std::wstring ws=utf8ToWide(ln.text);
        UINT fmt=DT_NOPREFIX|DT_SINGLELINE|DT_END_ELLIPSIS|DT_VCENTER|(ln.right?DT_RIGHT:DT_LEFT);
        DrawTextW(dc,ws.c_str(),-1,&r,fmt);
        SelectObject(dc,oldFont); DeleteObject(font);
    }

    unsigned char* px=(unsigned char*)bits;
    for(int i=0;i<w*h;++i) px[i*4+3]=255;

    GLuint tex=0;
    glGenTextures(1,&tex);
    glBindTexture(GL_TEXTURE_2D,tex);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    // DIB 内存排列是 BGRA，GL_BGRA 会自动摆正为 RGBA
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_BGRA,GL_UNSIGNED_BYTE,bits);
    glBindTexture(GL_TEXTURE_2D,0);

    SelectObject(dc,oldBmp); DeleteObject(bmp); DeleteDC(dc);
    return tex;
}
#else
static GLuint makePanelTexture(int,int,unsigned int,const std::vector<HudLine>&) { return 0; }
#endif

bool Hud::init() {
    GLuint vs=hudCompile(GL_VERTEX_SHADER,HUD_VS), fs=hudCompile(GL_FRAGMENT_SHADER,HUD_FS);
    m_prog=glCreateProgram();
    glAttachShader(m_prog,vs); glAttachShader(m_prog,fs); glLinkProgram(m_prog);
    GLint ok=0; glGetProgramiv(m_prog,GL_LINK_STATUS,&ok);
    if(!ok){ char log[1024]; glGetProgramInfoLog(m_prog,1024,nullptr,log); std::fprintf(stderr,"[HUD link] %s\n",log); }
    glDeleteShader(vs); glDeleteShader(fs);
    if(!ok) return false;
    glGenVertexArrays(1,&m_vao); glGenBuffers(1,&m_vbo);
    glBindVertexArray(m_vao);
    glBindBuffer(GL_ARRAY_BUFFER,m_vbo);
    glBufferData(GL_ARRAY_BUFFER,sizeof(float)*16,nullptr,GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,16,(void*)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1,2,GL_FLOAT,GL_FALSE,16,(void*)8);
    glBindVertexArray(0);
    return true;
}

void Hud::shutdown() {
    GLuint ts[3]={m_top.tex,m_bottom.tex,m_helpPanel.tex};
    for(int i=0;i<3;++i) if(ts[i]) glDeleteTextures(1,&ts[i]);
    m_top.tex=m_bottom.tex=m_helpPanel.tex=0;
    if(m_vbo) glDeleteBuffers(1,&m_vbo);
    if(m_vao) glDeleteVertexArrays(1,&m_vao);
    if(m_prog) glDeleteProgram(m_prog);
    m_vbo=m_vao=m_prog=0;
}

void Hud::setInfo(const std::string& s)  { if(s!=m_info){ m_info=s;  m_dirty=true; } }
void Hud::setHint(const std::string& s)  { if(s!=m_hint){ m_hint=s;  m_dirty=true; } }
void Hud::setHelp(bool on)               { if(on!=m_help){ m_help=on; m_dirty=true; } }
void Hud::addMessage(const std::string& s, MsgKind kind) {
    m_msgs.push_back(Msg{s,kind});
    if(m_msgs.size()>16) m_msgs.erase(m_msgs.begin());
    m_dirty=true;
}

void Hud::rebuild(int fbW,int fbH) {
    GLuint old[3]={m_top.tex,m_bottom.tex,m_helpPanel.tex};
    for(int i=0;i<3;++i) if(old[i]) glDeleteTextures(1,&old[i]);
    // C++11 下带默认成员初始化器的类型不是聚合体，用工厂 lambda 逐字段赋值
    auto panel=[](GLuint tex,int x,int y,int w,int h,bool vis){
        Panel p; p.tex=tex; p.x=x; p.y=y; p.w=w; p.h=h; p.visible=vis; return p;
    };

    const unsigned int BG=RGBC(22,24,30), HI=RGBC(228,233,242), DIM=RGBC(146,156,174);
    const int topH=34, botH=132;

    // ---- 顶部信息条 ----
    std::vector<HudLine> tl;
    tl.push_back(HudLine{m_info,HI,12,0,std::max(120,fbW-460),topH,15,true,false});
    tl.push_back(HudLine{m_hint,DIM,12,0,fbW-24,topH,13,false,true});
    m_top=panel(makePanelTexture(fbW,topH,BG,tl),0,0,fbW,topH,true);

    // ---- 底部消息条 ----
    std::vector<HudLine> bl;
    bl.push_back(HudLine{"最近消息",RGBC(120,130,148),12,2,240,18,12,true,false});
    size_t shown=std::min((size_t)4,m_msgs.size());
    for(size_t i=0;i<shown;++i) {
        const Msg& m=m_msgs[m_msgs.size()-shown+i];
        unsigned int c=RGBC(198,206,220); std::string pre="[..] ";
        if(m.kind==MsgKind::Ok)       { c=RGBC(126,216,152); pre="[OK] "; }
        else if(m.kind==MsgKind::Warn){ c=RGBC(240,202,112); pre="[!!] "; }
        else if(m.kind==MsgKind::Err) { c=RGBC(246,126,126); pre="[XX] "; }
        bl.push_back(HudLine{pre+m.text,c,12,(int)(22+i*21),fbW-24,21,14,false,false});
    }
    if(shown==0)
        bl.push_back(HudLine{"[..] 就绪。拖放 3D 文件到窗口即可查看，或按 F5 重建外壳。",
                             DIM,12,22,fbW-24,20,14,false,false});
    bl.push_back(HudLine{"拖放/按 O 打开  |  [ ] 切换模型  A 全部  |  S 导出 STL  E 导出 OBJ  Shift+S 分件  Ctrl+S 另存为  |  H 帮助",
                         RGBC(112,122,140),12,112,fbW-24,18,12,false,false});
    m_bottom=panel(makePanelTexture(fbW,botH,BG,bl),0,fbH-botH,fbW,botH,true);

    // ---- 帮助面板 ----
    const int hw=520, hh=366;
    int hx=std::max(0,(fbW-hw)/2), hy=std::max(topH,(fbH-hh)/2);
    std::vector<HudLine> hl;
    hl.push_back(HudLine{"PCB Case Tool — 快捷键",HI,16,8,hw-32,30,17,true,false});
    const char* help[] = {
        "左键拖拽 旋转视角    右键拖拽 平移    滚轮 缩放",
        "F5   重载配置并重建外壳（同时回到建模模式）",
        "O    打开文件对话框（可多选 STL/OBJ/PLY/OFF/glTF/GLB/FBX/DAE/STEP/USD/VDB）",
        "拖放 直接把一个或多个 3D 文件拖进窗口（可搭配图片贴图）",
        "[ ]  在多文件查看时切换上一个 / 下一个模型",
        "A    显示全部已加载模型",
        "S    快速导出 STL     E  快速导出 OBJ",
        "Shift+S / Shift+E   分件导出底盒 + 顶盖",
        "Ctrl+S  另存为：9 种导出格式（stl/obj/ply/off/glb/gltf/usda/usd/usdz）",
        "C    顶点颜色开关（OBJ 顶点色 / MTL Kd，关闭则用统一颜色）",
        "W 线框   B PCB 板   K 占位盒   G 网格   R 重置相机",
        "H    显示 / 隐藏本帮助",
        "",
        "查看模式下导出的是未简化的原始模型；建模模式下导出外壳。"
    };
    for(int i=0;i<(int)(sizeof(help)/sizeof(help[0]));++i)
        hl.push_back(HudLine{help[i], i==(int)(sizeof(help)/sizeof(help[0]))-1?DIM:RGBC(202,210,224),
                             16,42+i*22,hw-32,22,14,false,false});
    m_helpPanel=panel(makePanelTexture(hw,hh,RGBC(18,20,26),hl),hx,hy,hw,hh,m_help);
    static bool warned=false;
    if(!warned && (!m_top.tex || !m_bottom.tex || !m_helpPanel.tex)) {
        std::fprintf(stderr,"[警告] HUD 文字纹理生成失败，窗口内提示不可用\n");
        warned=true;
    }
}

void Hud::render(int fbW,int fbH) {
    if(fbW<=0||fbH<=0||m_prog==0) return;
    if(m_dirty||fbW!=m_lastW||fbH!=m_lastH) {
        rebuild(fbW,fbH);
        m_dirty=false; m_lastW=fbW; m_lastH=fbH;
    }
    m_helpPanel.visible=m_help;

    // 2D overlay：屏幕空间 quad 的绕序与 3D 几何不同，必须同时关掉深度测试与背面剔除
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(m_prog);
    glBindVertexArray(m_vao);
    glBindBuffer(GL_ARRAY_BUFFER,m_vbo);

    auto draw=[&](const Panel& p){
        if(!p.visible||!p.tex) return;
        float x0=2.0f*p.x/(float)fbW-1.0f, x1=2.0f*(p.x+p.w)/(float)fbW-1.0f;
        float y0=1.0f-2.0f*p.y/(float)fbH, y1=1.0f-2.0f*(p.y+p.h)/(float)fbH;
        float v[16]={ x0,y0,0,0,  x1,y0,1,0,  x0,y1,0,1,  x1,y1,1,1 };
        glBindTexture(GL_TEXTURE_2D,p.tex);
        glBufferSubData(GL_ARRAY_BUFFER,0,sizeof(v),v);
        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    };
    draw(m_top);
    draw(m_bottom);
    if(m_help) draw(m_helpPanel);

    glBindTexture(GL_TEXTURE_2D,0);
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
}
