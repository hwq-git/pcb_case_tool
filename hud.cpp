#include "hud.h"
#include "font_io.h"

#include <GL/glew.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

// 0x00RRGGBB 常量（跨平台，文字光栅化直接用）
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

// 跨平台文字面板：用 stb_truetype 逐行光栅化到 RGBA 缓冲，再整块上传纹理。
// 替换原来的 Windows GDI 方案，Linux / macOS 也能显示中文 HUD。
// 字体一次加载（惰性），找不到系统 CJK 字体时退回英文（ASCII 仍可渲染）。
static FontHandle* gFont() {
    static FontHandle* f = []() -> FontHandle* {
        FontHandle* h = fontLoad("");
        if (!h) std::fprintf(stderr, "[警告] 未找到中文字体，HUD 中文可能显示为空白\n");
        return h;
    }();
    return f;
}

static GLuint makePanelTexture(int w,int h,unsigned int bg,const std::vector<HudLine>& lines) {
    if(w<=0||h<=0) return 0;
    // CPU 缓冲：先填背景色，叠分隔线，再逐行光栅化文字
    std::vector<unsigned char> buf((size_t)w*h*4,0);
    unsigned char bgr=(bg>>16)&0xFF, bgg=(bg>>8)&0xFF, bgb=bg&0xFF;
    for(int i=0;i<w*h;++i){ buf[i*4+0]=bgr; buf[i*4+1]=bgg; buf[i*4+2]=bgb; buf[i*4+3]=255; }
    // 顶部 1px 分隔线
    unsigned char sr=62,sg=68,sb=82;
    for(int x=0;x<w;++x){ size_t o=x*4; buf[o]=sr; buf[o+1]=sg; buf[o+2]=sb; buf[o+3]=255; }

    FontHandle* f=gFont();
    for(const HudLine& ln : lines) {
        std::vector<unsigned char> rgba;
        int tw=0, th=0;
        int targetW = ln.right ? (w - ln.x) : ln.w;
        if (!fontRasterizeLine(f, ln.text, ln.size, ln.color, ln.bold,
                               ln.right, targetW, rgba, tw, th))
            continue;  // 字体未就绪，跳过该行
        // 定位：x 直接取 ln.x（右对齐由 rasterize 内部处理 targetW）；y 垂直居中于 ln.y..ln.y+ln.h
        int drawX = ln.x;
        int drawY = ln.y + (ln.h - th)/2;
        if (drawY < 0) drawY = 0;
        for (int yy=0; yy<th; ++yy) {
            int dy = drawY + yy;
            if (dy < 0 || dy >= h) continue;
            for (int xx=0; xx<tw; ++xx) {
                int dx = drawX + xx;
                if (dx < 0 || dx >= w) continue;
                unsigned char a = rgba[(size_t)yy*tw*4 + xx*4 + 3];
                if (a == 0) continue;
                size_t o = ((size_t)dy*w + dx)*4;
                // alpha 混合到背景
                unsigned char ar = rgba[(size_t)yy*tw*4 + xx*4 + 0];
                unsigned char ag = rgba[(size_t)yy*tw*4 + xx*4 + 1];
                unsigned char ab = rgba[(size_t)yy*tw*4 + xx*4 + 2];
                float af = a / 255.0f;
                buf[o+0] = (unsigned char)(buf[o+0]*(1-af) + ar*af);
                buf[o+1] = (unsigned char)(buf[o+1]*(1-af) + ag*af);
                buf[o+2] = (unsigned char)(buf[o+2]*(1-af) + ab*af);
                buf[o+3] = 255;  // 面板整体不透明
            }
        }
    }

    GLuint tex=0;
    glGenTextures(1,&tex);
    glBindTexture(GL_TEXTURE_2D,tex);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,buf.data());
    glBindTexture(GL_TEXTURE_2D,0);
    return tex;
}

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
