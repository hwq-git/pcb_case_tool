#include "case_builder.h"
#include "connectors.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cctype>

static std::string trim(const std::string& s) {
    size_t a=0,b=s.size();
    while (a<b && std::isspace((unsigned char)s[a])) ++a;
    while (b>a && std::isspace((unsigned char)s[b-1])) --b;
    return s.substr(a,b-a);
}

// 解析 "x, y, z" 形式的浮点列表；expect=0 表示数量不限
static bool parseFloatList(const std::string& s, std::vector<float>& out, int expect) {
    out.clear();
    std::stringstream ss(s);
    std::string tok;
    while (std::getline(ss,tok,',')) {
        tok=trim(tok);
        if (tok.empty()) continue;
        char* end=nullptr;
        float v=std::strtof(tok.c_str(),&end);
        if (end==tok.c_str()) return false;
        out.push_back(v);
    }
    return expect==0 || (int)out.size()==expect;
}

// ---------------- 开孔轮廓 ----------------
static Profile makeRectProfile(float u0, float v0, float u1, float v1) {
    Profile p;
    p.pts.push_back(std::make_pair(std::min(u0,u1), std::min(v0,v1)));
    p.pts.push_back(std::make_pair(std::max(u0,u1), std::min(v0,v1)));
    p.pts.push_back(std::make_pair(std::max(u0,u1), std::max(v0,v1)));
    p.pts.push_back(std::make_pair(std::min(u0,u1), std::max(v0,v1)));
    return p;
}

static int clampSeg(int s) { return std::max(6, std::min(96, s)); }

// 圆 / 椭圆轮廓：用 seg 段正多边形近似，seg 越大孔越圆滑
static Profile makeRoundProfile(float cu, float cv, float ru, float rv, int seg) {
    Profile p;
    seg = clampSeg(seg);
    const float PI=3.14159265f;
    for (int i=0;i<seg;++i) {
        float a=2.0f*PI*(float)i/(float)seg;
        p.pts.push_back(std::make_pair(cu+ru*std::cos(a), cv+rv*std::sin(a)));
    }
    return p;
}

// 从 nums[from] 开始按 (u,v) 成对读取多边形顶点
static Profile makePolyProfile(const std::vector<float>& nums, size_t from) {
    Profile p;
    for (size_t i=from; i+1<nums.size(); i+=2)
        p.pts.push_back(std::make_pair(nums[i],nums[i+1]));
    return p;
}

// 颜色支持两种写法：#RRGGBB 或 r,g,b（0..1 或 0..255）
static bool parseColor(const std::string& s, Vec3& out) {
    std::string v=trim(s);
    if (!v.empty() && v[0]=='#') {
        if (v.size()!=7) return false;
        float c[3];
        for (int i=0;i<3;++i) {
            char h[3]={v[1+i*2],v[2+i*2],0};
            if (!std::isxdigit((unsigned char)h[0]) || !std::isxdigit((unsigned char)h[1])) return false;
            c[i]=(float)std::strtol(h,nullptr,16)/255.0f;
        }
        out=Vec3(c[0],c[1],c[2]);
        return true;
    }
    std::vector<float> nums;
    if (!parseFloatList(v,nums,3)) return false;
    float k=(std::max(nums[0],std::max(nums[1],nums[2]))>1.0f)?255.0f:1.0f;
    auto cl=[](float x){ return x<0.0f?0.0f:(x>1.0f?1.0f:x); };
    out=Vec3(cl(nums[0]/k),cl(nums[1]/k),cl(nums[2]/k));
    return true;
}

static void pushWallOpening(CaseConfig& cfg, int face, const Profile& p) {
    if (face<0 || face>3 || p.pts.size()<3) return;
    WallOpening o; o.face=face; o.profile=p;
    cfg.wallOpenings.push_back(o);
}

bool loadConfig(const std::string& path, CaseConfig& cfg, std::string* err) {
    std::ifstream f = openMeshFile(path, std::ios::in);
    if (!f) { if(err) *err="无法打开配置: "+path; return false; }
    cfg = CaseConfig();  // 重置为默认
    std::string line;
    int lineNo=0;
    while (std::getline(f,line)) {
        ++lineNo;
        // '#' 一般是注释，但 #RRGGBB 是合法颜色值：后随 6 位十六进制时不要当成注释
        size_t c=line.find_first_of("#;");
        while (c!=std::string::npos) {
            bool hexColor=false;
            if (line[c]=='#' && c+6<line.size()) {
                hexColor=true;
                for (int i=1;i<=6;++i)
                    if (!std::isxdigit((unsigned char)line[c+i])) { hexColor=false; break; }
            }
            if (hexColor) { c=line.find_first_of("#;",c+1); continue; }
            line=line.substr(0,c);
            break;
        }
        line=trim(line);
        if (line.empty()) continue;
        size_t eq=line.find('=');
        if (eq==std::string::npos) continue;
        std::string key=trim(line.substr(0,eq));
        for (char& ch:key) ch=(char)std::tolower((unsigned char)ch);
        std::string val=trim(line.substr(eq+1));
        std::vector<float> nums;

        if (key=="board_width")       { parseFloatList(val,nums,1); cfg.boardW=nums[0]; }
        else if (key=="board_depth")  { parseFloatList(val,nums,1); cfg.boardD=nums[0]; }
        else if (key=="board_thickness") { parseFloatList(val,nums,1); cfg.boardT=nums[0]; }
        else if (key=="component_height"){ parseFloatList(val,nums,1); cfg.componentH=nums[0]; }
        else if (key=="clearance")    { parseFloatList(val,nums,1); cfg.clearance=nums[0]; }
        else if (key=="wall")         { parseFloatList(val,nums,1); cfg.wall=nums[0]; }
        else if (key=="floor")        { parseFloatList(val,nums,1); cfg.floor=nums[0]; }
        else if (key=="lid")          { parseFloatList(val,nums,1); cfg.lid=nums[0]; }
        else if (key=="lid_enabled")  { parseFloatList(val,nums,1); cfg.lidEnabled=nums[0]>0.5f; }
        else if (key=="posts_enabled"){ parseFloatList(val,nums,1); cfg.postsEnabled=nums[0]>0.5f; }
        else if (key=="post_outer_r") { parseFloatList(val,nums,1); cfg.postR=nums[0]; }
        else if (key=="post_hole_r")  { parseFloatList(val,nums,1); cfg.postHoleR=nums[0]; }
        // ---- 渲染颜色 ----
        else if (key=="case_color")    { Vec3 c; if(parseColor(val,c)) cfg.caseColor=c; }
        else if (key=="board_color")   { Vec3 c; if(parseColor(val,c)) cfg.boardColor=c; }
        else if (key=="keepout_color") { Vec3 c; if(parseColor(val,c)) cfg.keepoutColor=c; }
        else if (key=="model_color")   { Vec3 c; if(parseColor(val,c)) cfg.modelColor=c; }
        else if (key=="grid_color")    { Vec3 c; if(parseColor(val,c)) cfg.gridColor=c; }
        // ---- 形状预设参数 ----
        else if (key=="shape")         { cfg.shape=val; for(char& ch:cfg.shape) ch=(char)std::tolower((unsigned char)ch); }
        else if (key=="radius")        { if(parseFloatList(val,nums,1)&&!nums.empty()) cfg.radius=nums[0]; }
        else if (key=="radius_x")      { if(parseFloatList(val,nums,1)&&!nums.empty()) cfg.radiusX=nums[0]; }
        else if (key=="radius_y")      { if(parseFloatList(val,nums,1)&&!nums.empty()) cfg.radiusY=nums[0]; }
        else if (key=="radius_z")      { if(parseFloatList(val,nums,1)&&!nums.empty()) cfg.radiusZ=nums[0]; }
        else if (key=="segments")      { if(parseFloatList(val,nums,1)&&!nums.empty()) cfg.segments=(int)nums[0]; }
        else if (key=="base_width")    { if(parseFloatList(val,nums,1)&&!nums.empty()) cfg.baseW=nums[0]; }
        else if (key=="base_depth")    { if(parseFloatList(val,nums,1)&&!nums.empty()) cfg.baseD=nums[0]; }
        else if (key=="top_scale")     { if(parseFloatList(val,nums,1)&&!nums.empty()) cfg.topScale=nums[0]; }
        else if (key=="keycap_height") { if(parseFloatList(val,nums,1)&&!nums.empty()) cfg.keyH=nums[0]; }
        else if (key=="plate_width")   { if(parseFloatList(val,nums,1)&&!nums.empty()) cfg.plateW=nums[0]; }
        else if (key=="plate_depth")   { if(parseFloatList(val,nums,1)&&!nums.empty()) cfg.plateD=nums[0]; }
        else if (key=="plate_thick")   { if(parseFloatList(val,nums,1)&&!nums.empty()) cfg.plateT=nums[0]; }
        // ---- 平板开孔：矩形 / 圆 / 椭圆 / 多边形 ----
        else if (key=="slot") {
            if (!parseFloatList(val,nums,4) || nums[2]<=0 || nums[3]<=0) {
                if(err) *err="配置第"+std::to_string(lineNo)+"行 slot 格式错误";
                return false;
            }
            Slot s; s.x=nums[0]; s.z=nums[1]; s.w=nums[2]; s.d=nums[3];
            cfg.slots.push_back(s);
            cfg.plateOpenings.push_back(makeRectProfile(s.x-s.w*0.5f, s.z-s.d*0.5f,
                                                        s.x+s.w*0.5f, s.z+s.d*0.5f));
        }
        else if (key=="round_slot" || key=="ellipse_slot") {
            bool round=(key=="round_slot");
            if (!parseFloatList(val,nums,0) || nums.size()<(round?3u:4u)) {
                if(err) *err="配置第"+std::to_string(lineNo)+"行 "+key+" 格式错误";
                return false;
            }
            float rx=nums[2], rz=round?rx:nums[3];
            int seg=clampSeg(nums.size()>(round?3u:4u) ? (int)nums[round?3:4] : cfg.segments);
            if (rx<=0 || rz<=0) { if(err) *err="配置第"+std::to_string(lineNo)+"行 "+key+" 半径必须为正"; return false; }
            cfg.plateOpenings.push_back(makeRoundProfile(nums[0],nums[1],rx,rz,seg));
        }
        else if (key=="poly_slot") {
            if (!parseFloatList(val,nums,0) || nums.size()<6 || nums.size()%2!=0) {
                if(err) *err="配置第"+std::to_string(lineNo)+"行 poly_slot 需要偶数个坐标（至少 3 个点）";
                return false;
            }
            cfg.plateOpenings.push_back(makePolyProfile(nums,0));
        }
        // ---- 安装孔 ----
        else if (key=="hole") {
            if (!parseFloatList(val,nums,3) || nums[2]<=0) {
                if(err) *err="配置第"+std::to_string(lineNo)+"行 hole 格式错误";
                return false;
            }
            MountHole h; h.x=nums[0]; h.z=nums[1]; h.d=nums[2];
            cfg.holes.push_back(h);
        }
        // ---- 侧壁开孔：矩形 / 圆 / 椭圆 / 多边形 ----
        else if (key=="cutout") {
            if (!parseFloatList(val,nums,5) || nums[2]<=0 || nums[4]<=0) {
                if(err) *err="配置第"+std::to_string(lineNo)+"行 cutout 格式错误";
                return false;
            }
            Cutout c; c.face=(int)nums[0]; c.u=nums[1]; c.w=nums[2]; c.y0=nums[3]; c.h=nums[4];
            cfg.cutouts.push_back(c);
            pushWallOpening(cfg, c.face,
                makeRectProfile(c.u-c.w*0.5f, c.y0, c.u+c.w*0.5f, c.y0+c.h));
        }
        else if (key=="round_cutout" || key=="ellipse_cutout") {
            bool round=(key=="round_cutout");
            if (!parseFloatList(val,nums,0) || nums.size()<(round?4u:5u)) {
                if(err) *err="配置第"+std::to_string(lineNo)+"行 "+key+" 格式错误";
                return false;
            }
            float ru=nums[3], rv=round?ru:nums[4];
            int seg=clampSeg(nums.size()>(round?4u:5u) ? (int)nums[round?4:5] : cfg.segments);
            if (ru<=0 || rv<=0) { if(err) *err="配置第"+std::to_string(lineNo)+"行 "+key+" 半径必须为正"; return false; }
            pushWallOpening(cfg, (int)nums[0], makeRoundProfile(nums[1],nums[2],ru,rv,seg));
        }
        else if (key=="poly_cutout") {
            if (!parseFloatList(val,nums,0) || nums.size()<7 || nums.size()%2!=1) {
                if(err) *err="配置第"+std::to_string(lineNo)+"行 poly_cutout 需要 面 + 偶数个坐标（至少 3 个点）";
                return false;
            }
            pushWallOpening(cfg, (int)nums[0], makePolyProfile(nums,1));
        }
        // ---- 连接器库：connector = usb_c, front, 0, 4.0 ----
        else if (key=="connector") {
            std::vector<std::string> parts;
            size_t start=0;
            while (start<=val.size()) {
                size_t comma=val.find(',',start);
                std::string seg=trim(val.substr(start, comma==std::string::npos?std::string::npos:comma-start));
                parts.push_back(seg);
                if (comma==std::string::npos) break;
                start=comma+1;
            }
            if (parts.size()!=4) {
                if(err) *err="配置第"+std::to_string(lineNo)+"行 connector 需要 型号, 面, u, v（可用型号: "+connectorList()+"）";
                return false;
            }
            ConnectorSpec sp; sp.name=parts[0];
            float w=0,h=0;
            if (!connectorSize(sp.name,w,h)) {
                if(err) *err="配置第"+std::to_string(lineNo)+"行未知连接器 \""+sp.name+"\"（可用: "+connectorList()+"）";
                return false;
            }
            std::string f=parts[1];
            if      (f=="front"||f=="+z"||f=="0") sp.face=0;
            else if (f=="back" ||f=="-z"||f=="1") sp.face=1;
            else if (f=="left" ||f=="-x"||f=="2") sp.face=2;
            else if (f=="right"||f=="+x"||f=="3") sp.face=3;
            else {
                if(err) *err="配置第"+std::to_string(lineNo)+"行 connector 面必须是 front/back/left/right";
                return false;
            }
            float uv[2]={0,0};
            for (int k=0;k<2;++k) {
                char* endp=0;
                uv[k]=std::strtof(parts[2+k].c_str(),&endp);
                if (endp==parts[2+k].c_str() || *endp!='\0') {
                    if(err) *err="配置第"+std::to_string(lineNo)+"行 connector 的 u/v 必须是数字";
                    return false;
                }
            }
            sp.u=uv[0]; sp.v=uv[1];
            cfg.connectors.push_back(sp);
        }
        else if (key=="connector_tol") { parseFloatList(val,nums,1); cfg.connectorTol=nums[0]; }
        else if (key=="export_original_coords") { parseFloatList(val,nums,1); cfg.exportOriginalCoords=nums[0]>0.5f; }
    }
    // 参数合理性钳制
    cfg.boardW=std::max(1.0f,cfg.boardW); cfg.boardD=std::max(1.0f,cfg.boardD);
    cfg.boardT=std::max(0.2f,cfg.boardT); cfg.clearance=std::max(0.0f,cfg.clearance);
    cfg.wall=std::max(0.5f,cfg.wall); cfg.floor=std::max(0.0f,cfg.floor);
    cfg.lid=std::max(0.5f,cfg.lid); cfg.componentH=std::max(0.0f,cfg.componentH);
    cfg.segments=std::max(6,std::min(96,cfg.segments));
    cfg.plateW=std::max(1.0f,cfg.plateW); cfg.plateD=std::max(1.0f,cfg.plateD);
    cfg.plateT=std::max(0.2f,cfg.plateT);

    // 连接器在尺寸钳制之后展开，这样 tol 与板/墙尺寸都已确定
    for (size_t i=0;i<cfg.connectors.size();++i) {
        const ConnectorSpec& sp=cfg.connectors[i];
        float w=0,h=0;
        if (!connectorSize(sp.name,w,h)) continue;   // 解析阶段已拦过
        const float halfW=(sp.face<=1 ? cfg.boardW*0.5f : cfg.boardD*0.5f)+cfg.clearance+cfg.wall;
        const float yTop=cfg.floor+cfg.boardT+cfg.componentH+cfg.clearance;
        const float ehw=w*0.5f+cfg.connectorTol, ehh=h*0.5f+cfg.connectorTol;
        if (std::fabs(sp.u)+ehw > halfW+1e-3f ||
            sp.v-ehh < cfg.floor-1e-3f || sp.v+ehh > yTop+1e-3f) {
            if (err) *err="连接器 \""+sp.name+"\" 的开口超出墙面范围（可用半宽 "
                          +std::to_string(halfW)+" mm，可用高度 "
                          +std::to_string(cfg.floor)+".."+std::to_string(yTop)+" mm）";
            return false;
        }
        pushWallOpening(cfg, sp.face, connectorProfile(sp.name, sp.u, sp.v, cfg.connectorTol));
    }
    return true;
}

// ---------------- 轮廓条带化 ----------------
// 思路：把每个开孔轮廓按所有顶点的 u 坐标切成竖条，条内轮廓上下边界各是一条直线段。
// 每条 [ua,ub] 上，实体部分 = 孔区间的补集；两端边界高度不同时生成带斜面的六面体，
// 于是圆孔得到的是真正的多边形棱柱孔壁（而不是阶梯），且不引入任何 CSG / 布尔库。

static const float EPS=1e-4f;

// 竖直线 u=const 与轮廓的交点外包区间；返回 false 表示该 u 处轮廓不存在
static bool profileSpan(const Profile& p, float u, float& lo, float& hi) {
    std::vector<float> vs;
    const size_t n=p.pts.size();
    for (size_t i=0;i<n;++i) {
        const std::pair<float,float>& a=p.pts[i];
        const std::pair<float,float>& b=p.pts[(i+1)%n];
        if (std::fabs(b.first-a.first)<1e-9f) {
            if (std::fabs(u-a.first)<1e-4f) { vs.push_back(a.second); vs.push_back(b.second); }
            continue;
        }
        float u0=std::min(a.first,b.first), u1=std::max(a.first,b.first);
        if (u<u0-1e-6f || u>u1+1e-6f) continue;
        float t=(u-a.first)/(b.first-a.first);
        t=std::max(0.0f,std::min(1.0f,t));
        vs.push_back(a.second+t*(b.second-a.second));
    }
    if (vs.size()<2) return false;
    std::sort(vs.begin(),vs.end());
    lo=vs.front(); hi=vs.back();
    return hi-lo>1e-5f;
}

// 孔区间 -> 实心区间。零宽孔仍保留一个占位，保证两端区间数量一致，便于配对生成楔形。
static std::vector<std::pair<float,float>> complementSpans(
        std::vector<std::pair<float,float>> spans, float vMin, float vMax) {
    std::sort(spans.begin(),spans.end());
    std::vector<std::pair<float,float>> out;
    float cur=vMin;
    for (size_t i=0;i<spans.size();++i) {
        float a=std::max(vMin,std::min(vMax,spans[i].first));
        float b=std::max(vMin,std::min(vMax,spans[i].second));
        if (a>cur+EPS) out.push_back(std::make_pair(cur,a));
        else out.push_back(std::make_pair(cur,cur));
        cur=std::max(cur,b);
    }
    if (cur<vMax-EPS) out.push_back(std::make_pair(cur,vMax));
    else out.push_back(std::make_pair(vMax,vMax));
    return out;
}

// 生成一个 u 条带中的实体楔形。mode: 0=竖直墙(u=x), 1=竖直墙(u=z), 2=水平板(v=z,w=y)
static void emitWedge(Mesh& out, float ua, float ub,
                      float va0, float va1, float vb0, float vb1,
                      float w0, float w1, int mode) {
    if (va1-va0<EPS && vb1-vb0<EPS) return;
    Vec3 q[8] = {
        Vec3(ua,va0,w0), Vec3(ub,vb0,w0), Vec3(ub,vb1,w0), Vec3(ua,va1,w0),
        Vec3(ua,va0,w1), Vec3(ub,vb0,w1), Vec3(ub,vb1,w1), Vec3(ua,va1,w1)
    };
    Vec3 p[8];
    bool flip=true;
    for (int i=0;i<8;++i) {
        switch (mode) {
            case 0:  p[i]=Vec3(q[i].x,q[i].y,q[i].z); flip=false; break;
            case 1:  p[i]=Vec3(q[i].z,q[i].y,q[i].x); flip=true;  break;
            default: p[i]=Vec3(q[i].x,q[i].z,q[i].y); flip=true;  break;
        }
    }
    out.addHexahedron(p,flip);
}

// 在 [uMin,uMax]×[vMin,vMax] 的板/墙里按轮廓挖孔，厚度方向 [wMin,wMax]
static void addProfileSolid(Mesh& out,
                            float uMin, float uMax, float vMin, float vMax,
                            float wMin, float wMax, int mode,
                            const std::vector<Profile>& profiles) {
    // u 方向切分点：板边界 + 所有轮廓顶点的 u
    std::vector<float> us;
    us.push_back(uMin); us.push_back(uMax);
    for (const Profile& p : profiles)
        for (const auto& pt : p.pts)
            if (pt.first>uMin+EPS && pt.first<uMax-EPS) us.push_back(pt.first);
    std::sort(us.begin(),us.end());
    us.erase(std::unique(us.begin(),us.end(),
             [](float a,float b){ return std::fabs(a-b)<1e-3f; }),us.end());

    for (size_t i=0;i+1<us.size();++i) {
        float ua=us[i], ub=us[i+1];
        if (ub-ua<EPS) continue;
        // 稍微往段内缩，避开恰好落在轮廓顶点上导致的零宽交点
        float pad=(ub-ua)*1e-3f;
        float ea=ua+pad, eb=ub-pad;
        std::vector<std::pair<float,float>> sa, sb;
        for (const Profile& p : profiles) {
            float la=0,ha=0,lb=0,hb=0;
            bool oka=profileSpan(p,ea,la,ha);
            bool okb=profileSpan(p,eb,lb,hb);
            if (!oka && !okb) continue;        // 该轮廓不影响这一段
            if (!oka) { float m=(lb+hb)*0.5f; la=ha=m; }
            if (!okb) { float m=(la+ha)*0.5f; lb=hb=m; }
            sa.push_back(std::make_pair(la,ha));
            sb.push_back(std::make_pair(lb,hb));
        }
        std::vector<std::pair<float,float>> solidA=complementSpans(sa,vMin,vMax);
        std::vector<std::pair<float,float>> solidB=complementSpans(sb,vMin,vMax);
        // 理论上两端数量必然相同；万一不同，退化成按中点切的矩形段，几何依然正确
        if (solidA.size()!=solidB.size()) {
            std::vector<std::pair<float,float>> sm;
            for (const Profile& p : profiles) {
                float l=0,h=0;
                if (profileSpan(p,(ea+eb)*0.5f,l,h)) sm.push_back(std::make_pair(l,h));
            }
            solidA=solidB=complementSpans(sm,vMin,vMax);
        }
        for (size_t k=0;k<solidA.size();++k)
            emitWedge(out,ua,ub, solidA[k].first,solidA[k].second,
                      solidB[k].first,solidB[k].second, wMin,wMax,mode);
    }
}

// ---------------- 外壳生成 ----------------
void buildCaseParts(const CaseConfig& cfg, Mesh& base, Mesh& lid) {
    base.clear(); lid.clear();

    // ---- 形状分派：非盒模型忽略 PCB 相关参数，整体都算作 base ----
    if (cfg.shape == "sphere") {
        base.name = "Sphere";
        float r = std::max(0.5f, cfg.radius);
        base.addEllipsoid(0, r, 0, r, r, r, cfg.segments, std::max(4, cfg.segments/2));
        return;
    }
    if (cfg.shape == "ellipsoid") {
        base.name = "Ellipsoid";
        float rx = std::max(0.5f, cfg.radiusX);
        float ry = std::max(0.5f, cfg.radiusY);
        float rz = std::max(0.5f, cfg.radiusZ);
        base.addEllipsoid(0, ry, 0, rx, ry, rz, cfg.segments, std::max(4, cfg.segments/2));
        return;
    }
    if (cfg.shape == "keycap") {
        base.name = "Keycap";
        float bw = std::max(1.0f, cfg.baseW), bd = std::max(1.0f, cfg.baseD);
        float h  = std::max(0.5f, cfg.keyH);
        base.addFrustum(Vec3(-bw*0.5f, 0, -bd*0.5f), Vec3(bw*0.5f, h, bd*0.5f), cfg.topScale);
        return;
    }
    if (cfg.shape == "plate") {
        base.name = "Plate";
        const float hw=cfg.plateW*0.5f, hd=cfg.plateD*0.5f;
        addProfileSolid(base,-hw,hw,-hd,hd, 0,cfg.plateT, 2, cfg.plateOpenings);
        return;
    }

    // ---- box: 矩形 PCB 外壳（默认）----
    base.name="CaseBottom";
    lid.name="CaseLid";

    const float hw = cfg.boardW*0.5f + cfg.clearance;   // 内腔半宽
    const float hd = cfg.boardD*0.5f + cfg.clearance;   // 内腔半深
    const float ow = hw + cfg.wall;                      // 外半宽
    const float od = hd + cfg.wall;                      // 外半深
    const float yFloorTop = cfg.floor;
    const float yWallTop = yFloorTop + cfg.boardT + cfg.componentH + cfg.clearance;

    // 底板
    if (cfg.floor>0) base.addBox(Vec3(-ow,0,-od), Vec3(ow,yFloorTop,od));

    // 四面墙（按面分组开孔）
    std::vector<Profile> byFace[4];
    for (const WallOpening& o : cfg.wallOpenings)
        if (o.face>=0 && o.face<=3) byFace[o.face].push_back(o.profile);

    // front(+z): u=X, 墙在 z∈[hd,od]
    addProfileSolid(base,-ow,ow, yFloorTop,yWallTop, hd,od, 0, byFace[0]);
    // back(-z): u=X, 墙在 z∈[-od,-hd]
    addProfileSolid(base,-ow,ow, yFloorTop,yWallTop, -od,-hd, 0, byFace[1]);
    // left(-x): u=Z, 墙在 x∈[-ow,-hw]
    addProfileSolid(base,-hd,hd, yFloorTop,yWallTop, -ow,-hw, 1, byFace[2]);
    // right(+x): u=Z, 墙在 x∈[hw,ow]
    addProfileSolid(base,-hd,hd, yFloorTop,yWallTop, hw,ow, 1, byFace[3]);

    // 安装柱（属于底盒）
    if (cfg.postsEnabled) {
        float rOut=std::max(cfg.postR, 0.5f);
        for (const MountHole& h : cfg.holes) {
            // 每孔自己的孔径优先（hole = x, z, 孔径）；未填则回退全局 post_hole_r
            float wantD = (h.d > 0.01f) ? h.d : (cfg.postHoleR * 2.0f);
            float rIn   = std::max(0.0f, std::min(wantD * 0.5f, rOut*0.8f));
            if (rIn>0.05f) base.addTube(h.x,h.z,rOut,rIn,yFloorTop,yFloorTop+cfg.boardT+2.0f,16);
            else          base.addCylinder(h.x,h.z,rOut,yFloorTop,yFloorTop+cfg.boardT+2.0f,16);
        }
    }

    // 顶盖单独成件（方便打印后组装）
    if (cfg.lidEnabled) {
        lid.addBox(Vec3(-ow,yWallTop,-od), Vec3(ow,yWallTop+cfg.lid,od));

        // 定位唇边：顶盖下方伸入内腔的一圈薄壁，防止盖子在水平方向自由滑动。
        // 高度受柱顶余量限制，避免压到安装柱或元件。
        const float lipT = 0.8f;      // 唇边厚度
        const float lipClear = 0.15f; // 与内腔壁的装配间隙
        const float postTop = yFloorTop + cfg.boardT + 2.0f;
        const float headroom = yWallTop - postTop;
        const float lipH = std::min(1.2f, std::max(0.0f, headroom - 0.2f));
        if (lipH > 0.3f) {
            const float x0 = -hw + lipClear, x1 = hw - lipClear;
            const float z0 = -hd + lipClear, z1 = hd - lipClear;
            const float yb = yWallTop - lipH;
            // 前后两条占满宽度，左右两条夹在中间，四段互不重叠
            lid.addBox(Vec3(x0,yb,z1-lipT), Vec3(x1,yWallTop,z1));
            lid.addBox(Vec3(x0,yb,z0),      Vec3(x1,yWallTop,z0+lipT));
            lid.addBox(Vec3(x0,yb,z0+lipT), Vec3(x0+lipT,yWallTop,z1-lipT));
            lid.addBox(Vec3(x1-lipT,yb,z0+lipT), Vec3(x1,yWallTop,z1-lipT));
        }
    }
}

void buildCase(const CaseConfig& cfg, Mesh& out) {
    Mesh base, lid;
    buildCaseParts(cfg,base,lid);
    out = base;
    mergeMesh(out, lid);
    out.name = cfg.shape=="box" ? "Case" : base.name;
}

void buildBoard(const CaseConfig& cfg, Mesh& out) {
    out.clear();
    if (cfg.shape != "box") return;
    out.name="Board";
    float y0=cfg.floor+0.15f;  // 略高于底板上表面，避免 z-fighting
    float hw=cfg.boardW*0.5f, hd=cfg.boardD*0.5f;
    out.addBox(Vec3(-hw,y0,-hd), Vec3(hw,y0+cfg.boardT,hd));
}

void buildComponentBox(const CaseConfig& cfg, Mesh& out) {
    out.clear();
    if (cfg.shape != "box") return;
    out.name="Keepout";
    float y0=cfg.floor+cfg.boardT+0.15f;
    float hw=cfg.boardW*0.5f, hd=cfg.boardD*0.5f;
    out.addBox(Vec3(-hw,y0,-hd), Vec3(hw,y0+cfg.componentH,hd));
}
