#include "case_builder.h"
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

// 解析 "x, y, z" 形式的浮点列表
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

bool loadConfig(const std::string& path, CaseConfig& cfg, std::string* err) {
    std::ifstream f = openMeshFile(path, std::ios::in);
    if (!f) { if(err) *err="无法打开配置: "+path; return false; }
    cfg = CaseConfig();  // 重置为默认
    std::string line;
    int lineNo=0;
    while (std::getline(f,line)) {
        ++lineNo;
        size_t c=line.find_first_of("#;");
        if (c!=std::string::npos) line=line.substr(0,c);
        line=trim(line);
        if (line.empty()) continue;
        size_t eq=line.find('=');
        if (eq==std::string::npos) continue;
        std::string key=trim(line.substr(0,eq));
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
        // ---- 形状预设参数 ----
        else if (key=="shape")         { cfg.shape=val; for(char& c:cfg.shape) c=(char)std::tolower((unsigned char)c); }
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
        else if (key=="slot") {
            if (!parseFloatList(val,nums,4)) {
                if(err) *err="配置第"+std::to_string(lineNo)+"行 slot 格式错误";
                return false;
            }
            Slot s; s.x=nums[0]; s.z=nums[1]; s.w=nums[2]; s.d=nums[3];
            if (s.w>0 && s.d>0) cfg.slots.push_back(s);
        }
        else if (key=="hole") {
            if (!parseFloatList(val,nums,3) || nums[2]<=0) {
                if(err) *err="配置第"+std::to_string(lineNo)+"行 hole 格式错误";
                return false;
            }
            MountHole h; h.x=nums[0]; h.z=nums[1]; h.d=nums[2];
            cfg.holes.push_back(h);
        }
        else if (key=="cutout") {
            if (!parseFloatList(val,nums,5)) {
                if(err) *err="配置第"+std::to_string(lineNo)+"行 cutout 格式错误";
                return false;
            }
            Cutout c; c.face=(int)nums[0]; c.u=nums[1]; c.w=nums[2]; c.y0=nums[3]; c.h=nums[4];
            if (c.face>=0 && c.face<=3 && c.w>0 && c.h>0) cfg.cutouts.push_back(c);
        }
    }
    // 参数合理性钳制
    cfg.boardW=std::max(1.0f,cfg.boardW); cfg.boardD=std::max(1.0f,cfg.boardD);
    cfg.boardT=std::max(0.2f,cfg.boardT); cfg.clearance=std::max(0.0f,cfg.clearance);
    cfg.wall=std::max(0.5f,cfg.wall); cfg.floor=std::max(0.0f,cfg.floor);
    cfg.lid=std::max(0.5f,cfg.lid); cfg.componentH=std::max(0.0f,cfg.componentH);
    cfg.segments=std::max(6,std::min(96,cfg.segments));
    cfg.plateW=std::max(1.0f,cfg.plateW); cfg.plateD=std::max(1.0f,cfg.plateD);
    cfg.plateT=std::max(0.2f,cfg.plateT);
    return true;
}

// 分段墙：在 [uMin,uMax] x [vMin,vMax] 的墙面矩形中，按 holes 切掉开孔，剩余部分生成盒子
// wallMin/wallMax 是墙厚度方向的范围；uIsX 表示 u 轴对应世界 X（否则对应 Z）
static void addWallSegmented(Mesh& out,
                             float uMin, float uMax, float vMin, float vMax,
                             float wallMin, float wallMax, bool uIsX,
                             const std::vector<Cutout>& holes) {
    const float EPS=1e-4f;
    // 收集 u 方向所有切分点
    std::vector<float> us;
    us.push_back(uMin); us.push_back(uMax);
    for (const Cutout& h : holes) {
        float a=std::max(uMin, h.u - h.w*0.5f);
        float b=std::min(uMax, h.u + h.w*0.5f);
        if (b>a+EPS) { us.push_back(a); us.push_back(b); }
    }
    std::sort(us.begin(),us.end());
    us.erase(std::unique(us.begin(),us.end(),[](float a,float b){return std::fabs(a-b)<1e-3f;}),us.end());

    for (size_t i=0;i+1<us.size();++i) {
        float ua=us[i], ub=us[i+1];
        if (ub-ua<EPS) continue;
        float um=(ua+ub)*0.5f;
        // 找出覆盖此 u 段的开孔，收集其 v 区间
        std::vector<std::pair<float,float>> spans;
        for (const Cutout& h : holes) {
            if (um > h.u-h.w*0.5f+EPS && um < h.u+h.w*0.5f-EPS) {
                float a=std::max(vMin, h.y0);
                float b=std::min(vMax, h.y0+h.h);
                if (b>a+EPS) spans.push_back(std::make_pair(a,b));
            }
        }
        std::sort(spans.begin(),spans.end());
        // 在 v 方向切出实体段
        float cursor=vMin;
        auto emit=[&](float va,float vb){
            if (vb-va<EPS) return;
            Vec3 lo, hi;
            if (uIsX) { lo=Vec3(ua,va,wallMin); hi=Vec3(ub,vb,wallMax); }
            else      { lo=Vec3(wallMin,va,ua); hi=Vec3(wallMax,vb,ub); }
            out.addBox(lo,hi);
        };
        for (size_t k=0;k<spans.size();++k) {
            if (spans[k].first > cursor+EPS) emit(cursor, spans[k].first);
            cursor=std::max(cursor, spans[k].second);
        }
        if (cursor < vMax-EPS) emit(cursor, vMax);
    }
}

// 水平板开孔：在 XZ 平面按 slot 切成矩形段（笔记本 A/B/C/D 面用）
static void addPlateSegmented(Mesh& out, const CaseConfig& cfg) {
    const float hw = cfg.plateW*0.5f, hd = cfg.plateD*0.5f;
    const float t  = cfg.plateT;
    const float EPS = 1e-4f;
    std::vector<float> xs;
    xs.push_back(-hw); xs.push_back(hw);
    for (const Slot& s : cfg.slots) {
        float a = std::max(-hw, s.x - s.w*0.5f);
        float b = std::min( hw, s.x + s.w*0.5f);
        if (b > a + EPS) { xs.push_back(a); xs.push_back(b); }
    }
    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end(), [](float a,float b){return std::fabs(a-b)<1e-3f;}), xs.end());

    for (size_t i = 0; i+1 < xs.size(); ++i) {
        float xa = xs[i], xb = xs[i+1];
        if (xb - xa < EPS) continue;
        float xm = (xa + xb) * 0.5f;
        // 找出覆盖此 x 段的孔，收集其 z 区间
        std::vector<std::pair<float,float>> spans;
        for (const Slot& s : cfg.slots) {
            if (xm > s.x - s.w*0.5f + EPS && xm < s.x + s.w*0.5f - EPS) {
                float a = std::max(-hd, s.z - s.d*0.5f);
                float b = std::min( hd, s.z + s.d*0.5f);
                if (b > a + EPS) spans.push_back(std::make_pair(a,b));
            }
        }
        std::sort(spans.begin(), spans.end());
        float cursor = -hd;
        auto emit = [&](float za, float zb) {
            if (zb - za < EPS) return;
            out.addBox(Vec3(xa, 0, za), Vec3(xb, t, zb));
        };
        for (size_t k = 0; k < spans.size(); ++k) {
            if (spans[k].first > cursor + EPS) emit(cursor, spans[k].first);
            cursor = std::max(cursor, spans[k].second);
        }
        if (cursor < hd - EPS) emit(cursor, hd);
    }
}

void buildCase(const CaseConfig& cfg, Mesh& out) {
    out.clear();

    // ---- 形状分派：非盒模型忽略 PCB 相关参数 ----
    if (cfg.shape == "sphere") {
        out.name = "Sphere";
        float r = std::max(0.5f, cfg.radius);
        out.addEllipsoid(0, r, 0, r, r, r, cfg.segments, std::max(4, cfg.segments/2));
        return;
    }
    if (cfg.shape == "ellipsoid") {
        out.name = "Ellipsoid";
        float rx = std::max(0.5f, cfg.radiusX);
        float ry = std::max(0.5f, cfg.radiusY);
        float rz = std::max(0.5f, cfg.radiusZ);
        out.addEllipsoid(0, ry, 0, rx, ry, rz, cfg.segments, std::max(4, cfg.segments/2));
        return;
    }
    if (cfg.shape == "keycap") {
        out.name = "Keycap";
        float bw = std::max(1.0f, cfg.baseW), bd = std::max(1.0f, cfg.baseD);
        float h  = std::max(0.5f, cfg.keyH);
        out.addFrustum(Vec3(-bw*0.5f, 0, -bd*0.5f), Vec3(bw*0.5f, h, bd*0.5f), cfg.topScale);
        return;
    }
    if (cfg.shape == "plate") {
        out.name = "Plate";
        addPlateSegmented(out, cfg);
        return;
    }

    // ---- box: 矩形 PCB 外壳（默认）----
    out.name="Case";

    const float hw = cfg.boardW*0.5f + cfg.clearance;   // 内腔半宽
    const float hd = cfg.boardD*0.5f + cfg.clearance;   // 内腔半深
    const float ow = hw + cfg.wall;                      // 外半宽
    const float od = hd + cfg.wall;                      // 外半深
    const float y0 = 0.0f;
    const float yFloorTop = cfg.floor;
    const float yWallTop = yFloorTop + cfg.boardT + cfg.componentH + cfg.clearance;

    // ---- 底板 ----
    if (cfg.floor>0) out.addBox(Vec3(-ow,y0,-od), Vec3(ow,yFloorTop,od));

    // ---- 四面墙（按面分组开孔）----
    std::vector<Cutout> byFace[4];
    for (const Cutout& c : cfg.cutouts)
        if (c.face>=0 && c.face<=3) byFace[c.face].push_back(c);

    // front(+z): u=X, 墙在 z∈[hd,od]
    addWallSegmented(out, -ow, ow, yFloorTop, yWallTop, hd, od, true, byFace[0]);
    // back(-z): u=X, 墙在 z∈[-od,-hd]
    addWallSegmented(out, -ow, ow, yFloorTop, yWallTop, -od, -hd, true, byFace[1]);
    // left(-x): u=Z, 墙在 x∈[-ow,-hw]
    addWallSegmented(out, -hd, hd, yFloorTop, yWallTop, -ow, -hw, false, byFace[2]);
    // right(+x): u=Z, 墙在 x∈[hw,ow]
    addWallSegmented(out, -hd, hd, yFloorTop, yWallTop, hw, ow, false, byFace[3]);

    // ---- 安装柱 ----
    if (cfg.postsEnabled) {
        float rOut=std::max(cfg.postR, 0.5f);
        float rIn=std::max(0.0f, std::min(cfg.postHoleR, rOut*0.8f));
        for (const MountHole& h : cfg.holes) {
            if (rIn>0.05f) out.addTube(h.x,h.z,rOut,rIn,yFloorTop,yFloorTop+cfg.boardT+2.0f,16);
            else          out.addCylinder(h.x,h.z,rOut,yFloorTop,yFloorTop+cfg.boardT+2.0f,16);
        }
    }

    // ---- 顶盖 ----
    if (cfg.lidEnabled) out.addBox(Vec3(-ow,yWallTop,-od), Vec3(ow,yWallTop+cfg.lid,od));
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
