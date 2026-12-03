// ============================================================================
// PCB Case Tool - 无头回归自检（不依赖 OpenGL / 窗口）
// 覆盖：配置解析、几何绕序、轮廓开孔有效性、分件一致性、STL/OBJ 导出回读、
//       大模型简化、中文路径、未知格式报错。
// 由 build_mingw.sh 在每次编译后自动运行；也可用 ./build/selftest.exe 单独跑。
// ============================================================================
#include "mesh.h"
#include "mesh_io.h"
#include "mesh_formats.h"
#include "texture_io.h"
#include "model_manager.h"
#include "case_builder.h"
#include "slicer.h"
#include "ext_common.h"

#include <cstdio>
#include <cmath>
#include <string>
#include <vector>
#include <algorithm>
#include <iterator>
#include <sstream>
#include <unordered_map>
#include <map>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

static int gPass=0, gFail=0;
static void ok(bool cond, const std::string& msg) {
    if (cond) { ++gPass; std::printf("  [PASS] %s\n", msg.c_str()); }
    else      { ++gFail; std::printf("  [FAIL] %s\n", msg.c_str()); }
}

// 构造带基础色贴图的合成 glTF：一个三角形 + data URI 顶点缓冲 + 外部测试 PNG
static std::string texB64(const unsigned char* p, size_t n) {
    static const char* tab="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i=0;i<n;i+=3) {
        unsigned a=p[i], b=(i+1<n)?p[i+1]:0, c=(i+2<n)?p[i+2]:0;
        out.push_back(tab[a>>2]);
        out.push_back(tab[((a&3)<<4)|(b>>4)]);
        out.push_back(i+1<n?tab[((b&15)<<2)|(c>>6)]:'=');
        out.push_back(i+2<n?tab[c&63]:'=');
    }
    return out;
}
static void appendFloats(std::string& s, const float* p, size_t n) {
    s.append((const char*)p,n*sizeof(float));
}
static std::string makeTexturedGLTF() {
    const float pos[9]={0,0,0, 1,0,0, 0,0,1};
    const float uv[6]={0,0, 1,0, 0,1};
    const unsigned short idx[3]={0,1,2};
    std::string buf;
    appendFloats(buf,pos,9); appendFloats(buf,uv,6);
    buf.append((const char*)idx,sizeof(idx));
    std::ostringstream o;
    o << "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
      << "\"nodes\":[{\"mesh\":0}],\"meshes\":[{\"primitives\":[{\"attributes\":"
      << "{\"POSITION\":0,\"TEXCOORD_0\":1},\"indices\":2,\"material\":0}]}],"
      << "\"materials\":[{\"doubleSided\":true,\"pbrMetallicRoughness\":{"
      << "\"baseColorFactor\":[0.5,1,1,1],\"baseColorTexture\":{\"index\":0}}}],"
      << "\"textures\":[{\"source\":0}],\"images\":[{\"uri\":\"test_texture.png\"}],"
      << "\"buffers\":[{\"byteLength\":" << buf.size() << ",\"uri\":\"data:application/octet-stream;base64,"
      << texB64((const unsigned char*)buf.data(),buf.size()) << "\"}],"
      << "\"bufferViews\":["
      << "{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},"
      << "{\"buffer\":0,\"byteOffset\":36,\"byteLength\":24},"
      << "{\"buffer\":0,\"byteOffset\":60,\"byteLength\":6}],"
      << "\"accessors\":["
      << "{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\",\"min\":[0,0,0],\"max\":[1,0,1]},"
      << "{\"bufferView\":1,\"componentType\":5126,\"count\":3,\"type\":\"VEC2\"},"
      << "{\"bufferView\":2,\"componentType\":5123,\"count\":3,\"type\":\"SCALAR\"}]}";
    return o.str();
}

// 带 sparse accessor 的 glTF：position[2] 由 sparse 覆盖为 (0,0,1)，
// primitive 用 TRIANGLE_STRIP（mode=5），验证 tinygltf 兼容的两个特性。
static std::string makeSparseStripGLTF() {
    const float pos[9]={0,0,0, 1,0,0, 0,0,0};
    const unsigned short idx[3]={0,1,2};
    const unsigned int sparseIdx[1]={2};
    const float sparseVal[3]={0,0,1};
    std::string buf;
    appendFloats(buf,pos,9);                 // 0..35
    buf.append((const char*)idx,sizeof(idx));// 36..41
    buf.append((const char*)sparseIdx,4);    // 42..45
    appendFloats(buf,sparseVal,3);           // 46..57
    std::ostringstream o;
    o << "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
      << "\"nodes\":[{\"mesh\":0}],\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0},"
      << "\"indices\":1,\"mode\":5}]}],"
      << "\"buffers\":[{\"byteLength\":" << buf.size()
      << ",\"uri\":\"data:application/octet-stream;base64,"
      << texB64((const unsigned char*)buf.data(),buf.size()) << "\"}],"
      << "\"bufferViews\":["
      << "{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},"
      << "{\"buffer\":0,\"byteOffset\":36,\"byteLength\":6},"
      << "{\"buffer\":0,\"byteOffset\":42,\"byteLength\":4},"
      << "{\"buffer\":0,\"byteOffset\":46,\"byteLength\":12}],"
      << "\"accessors\":["
      << "{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\","
      << "\"min\":[0,0,0],\"max\":[1,0,0],"
      << "\"sparse\":{\"count\":1,\"indices\":{\"bufferView\":2,\"componentType\":5125},"
      << "\"values\":{\"bufferView\":3,\"byteOffset\":0}}},"
      << "{\"bufferView\":1,\"componentType\":5123,\"count\":3,\"type\":\"SCALAR\"}]}";
    return o.str();
}

// 删临时文件也要走宽字符：CRT 的 std::remove 按 GBK 解释 UTF-8 路径，
// 删不掉 saveMeshFile 用宽字符创建的中文文件（会留下 selftest_中文.obj）
static void removeFile(const std::string& p) {
#ifdef _WIN32
    int n=MultiByteToWideChar(CP_UTF8,0,p.c_str(),(int)p.size(),nullptr,0);
    if (n>0) {
        std::wstring w((size_t)n,L'\0');
        MultiByteToWideChar(CP_UTF8,0,p.c_str(),(int)p.size(),&w[0],n);
        if (DeleteFileW(w.c_str())) return;
    }
#endif
    std::remove(p.c_str());
}

// 按焊接位置统计开放边（只被一个三角形使用的边）。
static size_t countBoundaryEdges(const Mesh& m) {
    Vec3 lo,hi; meshBounds(m,lo,hi);
    Vec3 e=hi-lo;
    float eps=std::max(1e-6f,std::max(e.x,std::max(e.y,e.z))*1e-6f);
    std::unordered_map<uint64_t,uint32_t> weld;
    std::vector<uint32_t> wid(m.pos.size());
    size_t n=0;
    for (size_t i=0;i<m.pos.size();++i) {
        const Vec3& p=m.pos[i];
        uint64_t k=(((uint64_t)(uint32_t)std::floor(p.x/eps))<<40)
                 ^ (((uint64_t)(uint32_t)std::floor(p.y/eps))<<20)
                 ^ ((uint64_t)(uint32_t)std::floor(p.z/eps));
        std::unordered_map<uint64_t,uint32_t>::iterator it=weld.find(k);
        if (it==weld.end()) { wid[i]=(uint32_t)n; weld[k]=(uint32_t)n++; }
        else wid[i]=it->second;
    }
    std::map<std::pair<uint32_t,uint32_t>,int> cnt;
    for (size_t i=0;i+2<m.idx.size();i+=3) {
        uint32_t v[3]={wid[m.idx[i]],wid[m.idx[i+1]],wid[m.idx[i+2]]};
        for (int k=0;k<3;++k) {
            uint32_t a=v[k], b=v[(k+1)%3];
            if (a==b) continue;
            if (a>b) std::swap(a,b);
            ++cnt[std::make_pair(a,b)];
        }
    }
    size_t open=0;
    for (std::map<std::pair<uint32_t,uint32_t>,int>::const_iterator it=cnt.begin();
         it!=cnt.end();++it) if (it->second==1) ++open;
    return open;
}

struct WindResult { size_t bad=0, degenerate=0, slanted=0; };
static WindResult inspect(const Mesh& m) {
    WindResult r;
    for (size_t i=0;i+2<m.idx.size();i+=3) {
        const Vec3& a=m.pos[m.idx[i]];
        const Vec3& b=m.pos[m.idx[i+1]];
        const Vec3& c=m.pos[m.idx[i+2]];
        Vec3 gn=cross(b-a,c-a);
        if (length(gn)<1e-7f) { ++r.degenerate; continue; }
        Vec3 n=normalize(gn), dn=normalize(m.nor[m.idx[i]]);
        if (dot(n,dn)<-0.1f) ++r.bad;
        // 同时有两个及以上非零分量 => 斜面（轮廓开孔的孔壁），矩形分段墙不会有
        int axes=(std::fabs(n.x)>0.02f?1:0)+(std::fabs(n.y)>0.02f?1:0)+(std::fabs(n.z)>0.02f?1:0);
        if (axes>=2) ++r.slanted;
    }
    return r;
}

// Moller-Trumbore 射线与三角形求交，返回所有正向交点距离
static std::vector<float> rayHits(const Mesh& m, const Vec3& o, const Vec3& d) {
    std::vector<float> ts;
    for (size_t i=0;i+2<m.idx.size();i+=3) {
        const Vec3& a=m.pos[m.idx[i]];
        Vec3 e1=m.pos[m.idx[i+1]]-a, e2=m.pos[m.idx[i+2]]-a;
        Vec3 p=cross(d,e2);
        float det=dot(e1,p);
        if (std::fabs(det)<1e-9f) continue;
        float inv=1.0f/det;
        Vec3 tv=o-a;
        float u=dot(tv,p)*inv;
        if (u<-1e-5f || u>1.0f+1e-5f) continue;
        Vec3 q=cross(tv,e1);
        float v=dot(d,q)*inv;
        if (v<-1e-5f || u+v>1.0f+1e-5f) continue;
        float t=dot(e2,q)*inv;
        if (t>1e-5f) ts.push_back(t);
    }
    return ts;
}
static bool hitInWorldRange(const std::vector<float>& ts, float originCoord,
                            float lo, float hi) {
    for (float t:ts) {
        float c=originCoord+t;
        // 交点常恰好落在 lo/hi 厚度边界上，边界要算命中
        if (c>=lo-0.02f && c<=hi+0.02f) return true;
    }
    return false;
}

int main() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    std::printf("===== PCB Case Tool 回归自检 =====\n\n");
    const char* configs[] = {
        "config.ini", "config_sphere.ini", "config_ellipsoid.ini", "config_keycap.ini",
        "config_laptop_a.ini", "config_laptop_b.ini", "config_laptop_c.ini", "config_laptop_d.ini",
        "config_round_cutout.ini", "config_round_slot.ini", "config_colors.ini"
    };
    const int nCfg=(int)(sizeof(configs)/sizeof(configs[0]));
    const char* tmpSTL="selftest_tmp.stl";
    const char* tmpOBJ="selftest_tmp.obj";

    std::printf("[1] 配置解析 / 绕序 / 分件一致性 / STL+OBJ 回读\n");
    for (int i=0;i<nCfg;++i) {
        std::string name=configs[i], err;
        CaseConfig cfg;
        bool loaded=loadConfig(name,cfg,&err);
        if (!loaded) { ok(false, name+" 解析失败: "+err); continue; }
        Mesh m; buildCase(cfg,m);
        std::printf("  %-28s %6zu 三角形\n", name.c_str(), m.triCount());
        ok(m.triCount()>0, name+" 生成了几何");
        WindResult w=inspect(m);
        ok(w.bad==0, name+" 绕序全部正确");
        ok(w.degenerate==0, name+" 无零面积三角形");

        Mesh base,lid; buildCaseParts(cfg,base,lid);
        ok(base.triCount()+lid.triCount()==m.triCount(), name+" 整体 = 底盒 + 顶盖");

        bool w1=saveSTL(tmpSTL,m,&err);
        Mesh stl; bool r1=w1 && loadSTL(tmpSTL,stl,&err);
        ok(r1 && stl.triCount()==m.triCount(), name+" STL 导出回读面数一致");

        bool w2=saveOBJ(tmpOBJ,m,&err);
        Mesh obj; bool r2=w2 && loadOBJ(tmpOBJ,obj,&err);
        ok(r2 && obj.triCount()==m.triCount(), name+" OBJ 导出回读面数一致");
    }

    // hole = x, z, 孔径 的第三个参数必须真正决定柱内孔，而不是永远用全局 post_hole_r
    {
        CaseConfig cfg;
        cfg.shape="box"; cfg.boardW=40; cfg.boardD=30; cfg.boardT=1.6f;
        cfg.componentH=10; cfg.clearance=1; cfg.wall=2; cfg.floor=2; cfg.lidEnabled=false;
        cfg.postsEnabled=true; cfg.postR=3; cfg.postHoleR=1; cfg.segments=32;
        MountHole h; h.x=10; h.z=5; h.d=3.2f; cfg.holes.push_back(h);

        Mesh base,lid; buildCaseParts(cfg,base,lid);
        const float top=cfg.floor+cfg.boardT+2.0f;
        float rMin=1e9f, rMax=-1e9f;
        for (size_t i=0;i<base.pos.size();++i) {
            const Vec3& p=base.pos[i];
            if (std::fabs(p.y-top)>0.02f) continue;
            float dx=p.x-h.x, dz=p.z-h.z;
            float r=std::sqrt(dx*dx+dz*dz);
            if (r>cfg.postR*1.2f) continue;   // 排除同高度的墙体顶点
            if (r<rMin) rMin=r;
            if (r>rMax) rMax=r;
        }
        ok(std::fabs(rMin-1.6f)<0.06f && std::fabs(rMax-3.0f)<0.06f,
           "hole 的孔径参数生效（柱内半径 1.6，不是全局 post_hole_r 的 1.0）");

        // 同一位置换成 d=0.5，内孔必须跟着变小 —— 证明参数被逐孔读取
        cfg.holes[0].d=0.5f;
        Mesh base2,lid2; buildCaseParts(cfg,base2,lid2);
        float rMin2=1e9f;
        for (size_t i=0;i<base2.pos.size();++i) {
            const Vec3& p=base2.pos[i];
            if (std::fabs(p.y-top)>0.02f) continue;
            float dx=p.x-h.x, dz=p.z-h.z;
            float r=std::sqrt(dx*dx+dz*dz);
            if (r>cfg.postR*1.2f) continue;
            if (r<rMin2) rMin2=r;
        }
        ok(std::fabs(rMin2-0.25f)<0.06f, "不同 hole 孔径生成不同内孔（逐孔生效）");

        // d<=0 的程序化路径回退到全局 post_hole_r
        cfg.holes[0].d=0.0f;
        Mesh base3,lid3; buildCaseParts(cfg,base3,lid3);
        float rMin3=1e9f;
        for (size_t i=0;i<base3.pos.size();++i) {
            const Vec3& p=base3.pos[i];
            if (std::fabs(p.y-top)>0.02f) continue;
            float dx=p.x-h.x, dz=p.z-h.z;
            float r=std::sqrt(dx*dx+dz*dz);
            if (r>cfg.postR*1.2f) continue;
            if (r<rMin3) rMin3=r;
        }
        ok(std::fabs(rMin3-cfg.postHoleR)<0.06f, "孔径缺省时回退全局 post_hole_r");
    }

    // 连接器开口库：型号 -> 标准尺寸 + 装配余量
    {
        const char* cp="selftest_connector.ini";
        std::ofstream cf=saveMeshFile(cp,std::ios::out);
        cf << "board_w = 50\nboard_d = 30\nboard_t = 1.6\ncomponent_height = 10\n"
           << "clearance = 0.8\nwall = 2\nfloor = 2\nconnector_tol = 0.2\n"
           << "connector = usb_c, front, 0, 6.0\n";
        cf.close();
        CaseConfig cfg; std::string ce;
        bool okConn=loadConfig(cp,cfg,&ce);
        ok(okConn && cfg.wallOpenings.size()==1, "connector 语法解析为 1 个墙面开口");
        if (okConn && cfg.wallOpenings.size()==1) {
            float umin=1e9f,umax=-1e9f,vmin=1e9f,vmax=-1e9f;
            const Profile& p=cfg.wallOpenings[0].profile;
            for (size_t i=0;i<p.pts.size();++i) {
                umin=std::min(umin,p.pts[i].first);  umax=std::max(umax,p.pts[i].first);
                vmin=std::min(vmin,p.pts[i].second); vmax=std::max(vmax,p.pts[i].second);
            }
            ok(std::fabs((umax-umin)-9.4f)<0.06f && std::fabs((vmax-vmin)-3.7f)<0.06f,
               "usb_c 开口为 9.0×3.3 + 2×0.2 余量");
        } else if (!ce.empty()) std::printf("    connector 错误: %s\n",ce.c_str());
        removeFile(cp);

        // 未知型号与越界都必须报错，不能悄悄生成一个洞
        std::ofstream bf=saveMeshFile(cp,std::ios::out);
        bf << "board_w = 50\nboard_d = 30\nconnector = usb_z, front, 0, 6\n";
        bf.close();
        CaseConfig bad; std::string be;
        ok(!loadConfig(cp,bad,&be) && be.find("未知连接器")!=std::string::npos,
           "未知连接器型号被拒绝并列出可用型号");
        removeFile(cp);

        std::ofstream of=saveMeshFile(cp,std::ios::out);
        of << "board_w = 50\nboard_d = 30\nconnector = usb_c, front, 40, 6\n";
        of.close();
        CaseConfig over; std::string oe;
        ok(!loadConfig(cp,over,&oe) && oe.find("超出墙面")!=std::string::npos,
           "连接器开口越界被拒绝");
        removeFile(cp);
    }

    // 顶盖：盖板 + 伸入内腔的定位唇边，避免组装后水平滑动
    {
        CaseConfig cfg;
        cfg.shape="box"; cfg.boardW=40; cfg.boardD=30; cfg.boardT=1.6f;
        cfg.componentH=10; cfg.clearance=1; cfg.wall=2; cfg.floor=2;
        cfg.lidEnabled=true; cfg.lid=2; cfg.postsEnabled=true; cfg.postR=3; cfg.postHoleR=1;
        Mesh base,lid; buildCaseParts(cfg,base,lid);
        const float yWallTop=cfg.floor+cfg.boardT+cfg.componentH+cfg.clearance;
        Vec3 lo,hi; meshBounds(lid,lo,hi);
        ok(std::fabs(hi.y-(yWallTop+cfg.lid))<0.02f && std::fabs(lo.y-(yWallTop-1.2f))<0.02f,
           "顶盖带 1.2mm 定位唇边（底面低于盖板）");
        ok(lid.triCount()>=60, "顶盖 = 盖板 + 4 段唇边（不是一整块平板）");
    }

    std::printf("\n[2] 轮廓开孔（圆/椭圆/异形）几何有效性\n");
    {
        std::string err;
        CaseConfig cfg; loadConfig("config_round_cutout.ini",cfg,&err);
        Mesh m; buildCase(cfg,m);
        WindResult w=inspect(m);
        ok(w.slanted>0, "侧壁圆孔/椭圆/三角孔生成了倾斜孔壁（不是阶梯矩形）");
        // 前墙 z∈[21,23]：圆孔中心 x=-14,y=10 应为空，x=0,y=10 应为实心
        std::vector<float> tsHole=rayHits(m,Vec3(-14,10,-100),Vec3(0,0,1));
        std::vector<float> tsWall=rayHits(m,Vec3(0,10,-100),Vec3(0,0,1));
        ok(!hitInWorldRange(tsHole,-100,21,23), "前面圆孔中心处墙体贯通（无面）");
        ok(hitInWorldRange(tsWall,-100,21,23), "同一面墙的非开孔区仍为实心");
    }
    {
        std::string err;
        CaseConfig cfg; loadConfig("config_round_slot.ini",cfg,&err);
        Mesh m; buildCase(cfg,m);
        WindResult w=inspect(m);
        ok(w.slanted>0, "平板圆孔/六边形孔生成了倾斜孔壁");
        // 平板 y∈[0,3]：圆孔中心 x=-55,z=0 应为空，x=0,z=0 应为实心
        std::vector<float> tsHole=rayHits(m,Vec3(-55,-10,0),Vec3(0,1,0));
        std::vector<float> tsWall=rayHits(m,Vec3(0,-10,0),Vec3(0,1,0));
        ok(!hitInWorldRange(tsHole,-10,0,3), "平板圆孔中心处板体贯通（无面）");
        ok(hitInWorldRange(tsWall,-10,0,3), "平板非开孔区仍为实心");
    }

    std::printf("\n[3] 超界 / 重叠轮廓的裁剪稳定性\n");
    {
        const char* tmpIni="selftest_tmp.ini";
        std::ofstream f=saveMeshFile(tmpIni,std::ios::out);
        f << "shape = box\nboard_width = 40\nboard_depth = 30\ncomponent_height = 10\n"
          << "round_cutout = 0, 100, 10, 8, 16\n"      // 完全在墙外
          << "round_cutout = 0, -15, 10, 8, 16\n"     // 部分超界
          << "round_cutout = 0, -12, 10, 6, 16\n"     // 与上一个重叠
          << "round_slot  = 0, 0, 5, 16\n"            // box 下应被忽略
          << "poly_cutout = 3, -5,4, 5,4, 0,10\n";
        f.close();
        std::string err;
        CaseConfig cfg; bool loaded=loadConfig(tmpIni,cfg,&err);
        ok(loaded, "混合轮廓配置解析成功");
        if (loaded) {
            Mesh m; buildCase(cfg,m);
            ok(m.triCount()>0, "混合轮廓生成了几何");
            ok(inspect(m).bad==0, "混合轮廓绕序全部正确");
        }
        removeFile(tmpIni);
    }

    std::printf("\n[4] 网格加载 / 简化 / 路径 / 格式分派\n");
    {
        std::string err;
        Mesh model;
        bool okLoad=loadOBJ("test_model.obj",model,&err);
        ok(okLoad && model.triCount()==8, "test_model.obj 加载为 8 个三角形");
        if (!okLoad) { std::printf("        %s\n", err.c_str()); }
        Mesh stl; ok(okLoad && saveSTL(tmpSTL,model,&err) && loadSTL(tmpSTL,stl,&err)
                     && stl.triCount()==model.triCount(), "导入模型可导出为 STL 并回读");
        Mesh obj; ok(okLoad && saveOBJ(tmpOBJ,model,&err) && loadOBJ(tmpOBJ,obj,&err)
                     && obj.triCount()==model.triCount(), "导入模型可导出为 OBJ 并回读");
    }
    {
        Mesh big; big.addEllipsoid(0,20,0,20,20,20,96,48);
        size_t before=big.triCount();
        Mesh small=simplifyMesh(big,2000);
        ok(before>2000 && small.triCount()<before, "大模型简化确实减少面数");
        ok(inspect(small).bad==0, "简化后逐面法线绕序正确");
    }
    {
        // UTF-8 中文路径：写和读都必须走 saveMeshFile / openMeshFile 的宽字符通道
        std::string zh = "selftest_\xe4\xb8\xad\xe6\x96\x87.obj";
        std::string err;
        Mesh src; loadOBJ("test_model.obj",src,&err);
        bool wrote=saveOBJ(zh,src,&err);
        Mesh back; bool read=wrote && loadOBJ(zh,back,&err);
        ok(read && back.triCount()==src.triCount(), "中文路径 OBJ 读写成功");
        removeFile(zh);
    }
    {
        std::string err;
        Mesh m; buildCase(CaseConfig(),m);
        bool rejected=!saveMeshAuto("selftest_tmp.xyz",m,&err);
        ok(rejected && err.find("未知导出格式")!=std::string::npos, "未知扩展名导出被正确拒绝");
    }

    std::printf("\n[5] 颜色渲染数据链路（配置 / MTL / 顶点色 / 导出回读）\n");
    {
        const char* tmpIni="selftest_color.ini";
        std::ofstream f=saveMeshFile(tmpIni,std::ios::out);
        f << "case_color = #ff8000\nboard_color = 25, 150, 75\nmodel_color = 0.1, 0.2, 0.3\n";
        f.close();
        std::string err;
        CaseConfig cfg; bool loaded=loadConfig(tmpIni,cfg,&err);
        ok(loaded, "颜色配置解析成功");
        if (loaded) {
            ok(std::fabs(cfg.caseColor.x-1.0f)<1e-5f && cfg.caseColor.z<1e-5f
               && std::fabs(cfg.caseColor.y-128.0f/255.0f)<1e-4f, "#RRGGBB 解析为 0..1");
            ok(cfg.boardColor.x>0.09f && cfg.boardColor.x<0.11f
               && cfg.boardColor.y>0.58f && cfg.boardColor.y<0.60f, "0..255 三元组按比例归一化");
            ok(std::fabs(cfg.modelColor.x-0.1f)<1e-5f, "0..1 三元组原样保留");
        }
        removeFile(tmpIni);
    }
    {
        std::string err;
        Mesh m;
        bool loaded=loadOBJ("test_color_model.obj",m,&err);
        ok(loaded, "MTL 演示模型加载成功");
        if (loaded) {
            ok(m.hasColors() && m.col.size()==m.pos.size(), "MTL Kd 生成逐顶点颜色");
            int red=0, teal=0;
            for (size_t i=0;i<m.col.size();++i) {
                if (m.col[i].x>0.8f && m.col[i].y<0.3f) ++red;
                if (m.col[i].x<0.3f && m.col[i].y>0.7f) ++teal;
            }
            ok(red>0 && teal>0, "Ruby / Teal 两种材质颜色都进入网格");

            Mesh plain;
            bool plainOk=loadOBJ("test_model.obj",plain,&err);
            ok(plainOk && !plain.hasColors(), "无颜色 OBJ 保持空 col（回退统一颜色）");
            Mesh merged; mergeMesh(merged,m); mergeMesh(merged,plain);
            ok(merged.hasColors() && merged.col.size()==merged.pos.size(), "彩色+无色合并后数组长度一致");
            size_t saved=m.col.size();
            bool allWhite=merged.col.size()>saved;
            for (size_t i=saved;i<merged.col.size();++i) {
                const Vec3& c=merged.col[i];
                if (std::fabs(c.x-1.0f)>1e-6f || std::fabs(c.y-1.0f)>1e-6f || std::fabs(c.z-1.0f)>1e-6f)
                    allWhite=false;
            }
            ok(allWhite,"合并时无色部分补白");

            Mesh simp=simplifyMesh(m,2);
            ok(simp.hasColors() && simp.col.size()==simp.pos.size(), "简化后仍保留逐面颜色");

            bool wrote=saveOBJ(tmpOBJ,m,&err);
            Mesh back; bool read=wrote && loadOBJ(tmpOBJ,back,&err);
            bool same=read && back.col.size()==m.col.size();
            if (same) for (size_t i=0;i<m.col.size();++i) {
                if (std::fabs(back.col[i].x-m.col[i].x)>1e-5f
                 || std::fabs(back.col[i].y-m.col[i].y)>1e-5f
                 || std::fabs(back.col[i].z-m.col[i].z)>1e-5f) { same=false; break; }
            }
            ok(same, "OBJ 颜色导出 / 回读一致");
        }
    }
    {
        std::string err; Mesh m;
        bool loaded=loadOBJ("test_vertex_color.obj",m,&err);
        ok(loaded && m.hasColors(), "OBJ 顶点色扩展 v x y z r g b 解析成功");
        if (loaded && m.hasColors())
            ok(std::fabs(m.col[0].x-1.0f)<1e-5f && std::fabs(m.col[0].y-0.9f)<1e-5f, "顶点色数值正确");
    }
    {
        const char* tmpVC="selftest_vc255.obj";
        std::ofstream f=saveMeshFile(tmpVC,std::ios::out);
        f << "v 0 0 0 255 128 0\nv 1 0 0 255 128 0\nv 0 1 0 255 128 0\nf 1 2 3\n";
        f.close();
        std::string err; Mesh m;
        bool loaded=loadOBJ(tmpVC,m,&err);
        ok(loaded && m.hasColors() && std::fabs(m.col[0].y-128.0f/255.0f)<1e-4f,
           "0..255 顶点色自动归一化");
        removeFile(tmpVC);
    }

    std::printf("\n[6] PLY / OFF / glTF / GLB 新格式与模型管理模块\n");
    {
        std::string err;
        Mesh src; bool srcOk=loadOBJ("test_model.obj",src,&err);
        ok(srcOk, "基准模型 test_model.obj 加载成功（用于新格式回读）");
        if (srcOk) {
            const char* files[]={"selftest_fmt.ply","selftest_fmt.off","selftest_fmt.glb","selftest_fmt.gltf"};
            for (int i=0;i<4;++i) {
                bool wrote=saveMeshAuto(files[i],src,&err);
                Mesh back; bool read=wrote && loadMeshAuto(files[i],back,&err);
                ok(read && back.triCount()==src.triCount(),
                   std::string("saveMeshAuto/loadMeshAuto ")+files[i]+" 回读面数一致");
            }
            Mesh ply; ok(loadPLY("selftest_fmt.ply",ply,&err) && ply.triCount()==src.triCount(),
                          "PLY ASCII 专用入口回读成功");
            Mesh gltf; ok(loadGLTF("selftest_fmt.gltf",gltf,&err) && gltf.triCount()==src.triCount(),
                          "glTF 内嵌 base64 buffer 回读成功");
            Mesh glb; ok(loadGLTF("selftest_fmt.glb",glb,&err) && glb.triCount()==src.triCount(),
                          "GLB 二进制容器回读成功");
        }
        // 颜色链路：PLY 用 uchar 量化，OFF / GLB 保留 0..1
        Mesh colored; bool cOk=loadOBJ("test_color_model.obj",colored,&err);
        ok(cOk && colored.hasColors(), "彩色基准模型加载成功");
        if (cOk && colored.hasColors()) {
            bool w1=savePLY("selftest_colors.ply",colored,&err);
            Mesh p; bool r1=w1 && loadPLY("selftest_colors.ply",p,&err);
            ok(r1 && p.hasColors() && p.col.size()==p.pos.size() && p.col.size()==colored.col.size(),
               "PLY 颜色导出/回读数组一致");
            bool samePly=r1 && p.hasColors();
            if (samePly) for (size_t i=0;i<p.col.size();++i)
                if (std::fabs(p.col[i].x-colored.col[i].x)>0.01f
                 || std::fabs(p.col[i].y-colored.col[i].y)>0.01f) { samePly=false; break; }
            ok(samePly, "PLY 量化颜色误差在 1/255 级别");

            bool w2=saveOFF("selftest_colors.off",colored,&err);
            Mesh o; bool r2=w2 && loadOFF("selftest_colors.off",o,&err);
            bool sameOff=r2 && o.hasColors() && o.col.size()==colored.col.size();
            if (sameOff) for (size_t i=0;i<o.col.size();++i)
                if (std::fabs(o.col[i].x-colored.col[i].x)>1e-5f
                 || std::fabs(o.col[i].y-colored.col[i].y)>1e-5f) { sameOff=false; break; }
            ok(sameOff, "COFF 颜色导出/回读一致");

            bool w3=saveGLB("selftest_colors.glb",colored,&err);
            Mesh g; bool r3=w3 && loadGLTF("selftest_colors.glb",g,&err);
            bool sameGlb=r3 && g.hasColors() && g.col.size()==colored.col.size();
            if (sameGlb) for (size_t i=0;i<g.col.size();++i)
                if (std::fabs(g.col[i].x-colored.col[i].x)>1e-5f
                 || std::fabs(g.col[i].y-colored.col[i].y)>1e-5f) { sameGlb=false; break; }
            ok(sameGlb, "GLB COLOR_0 导出/回读一致");
        }
        // CPU 蒙皮：关节平移 10，网格节点自身平移 100；正确结果必须只应用关节矩阵
        {
            const char* skinGltf="selftest_skin.gltf";
            const char* skinBin="selftest_skin.bin";
            {
                std::ofstream b=saveMeshFile(skinBin,std::ios::binary);
                const float pos[9]={0,0,0, 1,0,0, 0,1,0};
                const float nor[9]={0,0,1, 0,0,1, 0,0,1};
                const unsigned char joints[12]={0,0,0,0, 0,0,0,0, 0,0,0,0};
                const float weights[12]={1,0,0,0, 1,0,0,0, 1,0,0,0};
                const unsigned short idx[3]={0,1,2};
                const float ibm[16]={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
                b.write((const char*)pos,sizeof(pos));
                b.write((const char*)nor,sizeof(nor));
                b.write((const char*)joints,sizeof(joints));
                b.write((const char*)weights,sizeof(weights));
                b.write((const char*)idx,sizeof(idx));
                const unsigned char pad[6]={0,0,0,0,0,0};  // IBM 需要 4 字节对齐
                b.write((const char*)pad,sizeof(pad));
                b.write((const char*)ibm,sizeof(ibm));
                b.close();
                std::ofstream j=saveMeshFile(skinGltf,std::ios::out);
                j << "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0,1]}],"
                     "\"nodes\":[{\"name\":\"joint\",\"translation\":[10,0,0]},"
                     "{\"name\":\"mesh\",\"mesh\":0,\"skin\":0,\"translation\":[100,0,0]}],"
                     "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,"
                     "\"JOINTS_0\":2,\"WEIGHTS_0\":3},\"indices\":4}]}],"
                     "\"skins\":[{\"joints\":[0],\"inverseBindMatrices\":5}],"
                     "\"buffers\":[{\"uri\":\"selftest_skin.bin\",\"byteLength\":208}],"
                     "\"bufferViews\":["
                     "{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},"
                     "{\"buffer\":0,\"byteOffset\":36,\"byteLength\":36},"
                     "{\"buffer\":0,\"byteOffset\":72,\"byteLength\":12},"
                     "{\"buffer\":0,\"byteOffset\":84,\"byteLength\":48},"
                     "{\"buffer\":0,\"byteOffset\":132,\"byteLength\":6},"
                     "{\"buffer\":0,\"byteOffset\":144,\"byteLength\":64}],"
                     "\"accessors\":["
                     "{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\",\"min\":[0,0,0],\"max\":[1,1,0]},"
                     "{\"bufferView\":1,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
                     "{\"bufferView\":2,\"componentType\":5121,\"count\":3,\"type\":\"VEC4\"},"
                     "{\"bufferView\":3,\"componentType\":5126,\"count\":3,\"type\":\"VEC4\"},"
                     "{\"bufferView\":4,\"componentType\":5123,\"count\":3,\"type\":\"SCALAR\"},"
                     "{\"bufferView\":5,\"componentType\":5126,\"count\":1,\"type\":\"MAT4\"}]}";
                j.close();
            }
            std::string skinErr;
            Mesh skinned;
            bool skinOk=loadGLTF(skinGltf,skinned,&skinErr);
            Vec3 lo,hi; meshBounds(skinned,lo,hi);
            ok(skinOk && skinned.triCount()==1, "glTF 蒙皮网格加载成功");
            ok(skinOk && std::fabs(lo.x-10.0f)<1e-4f && std::fabs(hi.x-11.0f)<1e-4f,
               "JOINTS_0/WEIGHTS_0 + inverseBindMatrices 生效（顶点随关节平移）");
            ok(skinOk && std::fabs(lo.x-110.0f)>1e-4f && std::fabs(hi.y-1.0f)<1e-4f,
               "蒙皮网格节点自身平移不重复施加");
            removeFile(skinGltf); removeFile(skinBin);
        }
        std::string badErr;
        Mesh bad;
        ok(!loadMeshAuto("selftest_unknown.7z",bad,&badErr)
           && badErr.find("不支持的格式")!=std::string::npos, "未知扩展名导入被正确拒绝");
        ok(supportedLoadExtensions().size()==14 && supportedSaveExtensions().size()==9,
           "统一入口声明 14 个读取扩展名 / 9 个写出扩展名（USD 三种扩展名可读写，FBX/DAE/STEP/VDB 只读）");
        // 另存为对话框的后缀补全表必须与过滤器同序同数，否则选 USD 会回落成 .stl
        std::vector<std::string> defExts=saveFilterDefaultExtensions();
        std::string sf=saveFilterText();
        int nulCount=0;
        for (size_t i=0;i<sf.size();++i) if (sf[i]=='\0') ++nulCount;
        int filterCount=(nulCount-1)/2;
        ok(defExts.size()==8 && (int)defExts.size()==filterCount
           && defExts[6]=="usda" && defExts[7]=="usdz",
           "另存为过滤器与默认后缀表同源（8 项，末两项 USDA/USDZ）");
    }
    // ---- USD 导出：USDA 文本层 + USDZ（Store ZIP / 64 字节对齐）往返 ----
    {
        const char* up="selftest_export.usda";
        const char* uz="selftest_export.usdz";
        Mesh src; src.addBox(Vec3(-1,-1,-1),Vec3(1,1,1)); src.name="usd_box";
        Vec3 lo,hi; meshBounds(src,lo,hi);
        std::string err;
        bool okA=saveMeshAuto(up,src,&err);
        ok(okA, "USD 导出：USDA 文本层写出成功");
        if (okA) {
            Mesh back; std::string e2;
            bool rd=loadMeshAuto(up,back,&e2);
            Vec3 l2,h2;
            if (rd) meshBounds(back,l2,h2);
            // USD 读取器按面展开为非索引网格，因此 pos.size()==idx.size()，
            // 与源网格的共享顶点数不同；三角形数和包围盒必须一致。
            ok(rd && back.triCount()==src.triCount() && back.pos.size()==back.idx.size()
               && std::fabs(l2.x-lo.x)<0.01f && std::fabs(h2.z-hi.z)<0.01f,
               "USDA 回读三角形数 / 包围盒一致（按面展开）");
            std::ifstream f=openMeshFile(up,std::ios::binary);
            std::string text((std::istreambuf_iterator<char>(f)),std::istreambuf_iterator<char>());
            ok(text.find("#usda 1.0")!=std::string::npos
               && text.find("upAxis = \"Y\"")!=std::string::npos
               && text.find("metersPerUnit = 1")!=std::string::npos
               && text.find("faceVertexCounts")!=std::string::npos
               && text.find("faceVertexIndices")!=std::string::npos,
               "USDA 头部元数据与 Mesh 属性符合规范");
        }
        bool okZ=saveMeshAuto(uz,src,&err);
        ok(okZ, "USD 导出：USDZ 包写出成功");
        if (okZ) {
            std::vector<ext::ZipEntry> entries; std::string e3;
            bool zip=ext::readZipFile(uz,entries,&e3);
            ok(zip && entries.size()==1 && entries[0].name=="mesh.usda"
               && entries[0].data.size()>100,
               "USDZ 第一个条目为 USDA 文本层");
            if (zip && !entries.empty()) {
                std::ifstream f=openMeshFile(uz,std::ios::binary);
                std::vector<unsigned char> b((std::istreambuf_iterator<char>(f)),std::istreambuf_iterator<char>());
                uint32_t sig=b[0]|(uint32_t)b[1]<<8|(uint32_t)b[2]<<16|(uint32_t)b[3]<<24;
                size_t nameLen=b[26]|(uint32_t)b[27]<<8;
                size_t extraLen=b[28]|(uint32_t)b[29]<<8;
                ok(sig==0x04034b50u && (30+nameLen+extraLen)%64==0,
                   "USDZ 使用 Store 且数据起点 64 字节对齐");
            }
            Mesh back; std::string e4;
            bool rd=loadMeshAuto(uz,back,&e4);
            ok(rd && back.triCount()==src.triCount(), "USDZ 回读三角形数一致");
        }
        Mesh empty;
        ok(!saveMeshAuto("selftest_empty.usda",empty,&err), "空网格被 USD 导出拒绝");
        removeFile(up); removeFile(uz);
    }

    // ---- 网格处理：简化保边界 / 颜色索引 / 角度加权法线 / 补洞 ----
    {
        // 简化颜色必须取原三角形三个顶点，而不是体素簇 ID。
        Mesh cm;
        for (int t=0;t<100;++t) {
            uint32_t b=(uint32_t)cm.pos.size();
            for (int j=0;j<3;++j) {
                int id=t*3+j;
                // 20×10×2 的稀疏点阵：maxDim 远大于 8 格体素宽度，确保真触发面塌缩
                float gx=(float)(id%20), gy=(float)((id/20)%10), gz=(float)((id/200)%2);
                cm.pos.push_back(Vec3(gx,gy,gz));
                cm.col.push_back(Vec3(1000.0f+(float)id,0.0f,0.0f));
            }
            cm.idx.push_back(b); cm.idx.push_back(b+1); cm.idx.push_back(b+2);
        }
        Mesh cs=simplifyMesh(cm,40);
        float minR=1e9f, maxR=-1e9f;
        if (cs.hasColors()) for (size_t i=0;i<cs.col.size();++i) {
            minR=std::min(minR,cs.col[i].x); maxR=std::max(maxR,cs.col[i].x);
        }
        // 修复后颜色是 1000+原始顶点索引均值（可达 1298）；
        // 旧 bug 用体素簇 ID（仅几十）取色，最大值会远低于 1100。
        ok(cs.triCount()<100 && cs.hasColors() && minR>1000.0f && maxR>1100.0f,
           "简化后颜色取原三角形顶点均值（不再误用体素簇 ID）");

        // 开孔边缘保持：圆环柱删掉顶环后形成开放环，简化后内孔半径不能被拉平。
        Mesh tube; tube.addTube(0,0,3,1.5f,0,2,32);
        std::vector<uint32_t> kept;
        for (size_t i=0;i<tube.idx.size();i+=24) {   // 每段 24 个索引：外/内/顶/底各 6
            for (size_t j=0;j<12;++j) kept.push_back(tube.idx[i+j]);
            for (size_t j=18;j<24;++j) kept.push_back(tube.idx[i+j]);
        }
        tube.idx=kept;
        size_t openBefore=countBoundaryEdges(tube);
        Mesh ts=simplifyMesh(tube,60);
        float inner=1e9f;
        for (size_t i=0;i<ts.pos.size();++i)
            inner=std::min(inner,std::sqrt(ts.pos[i].x*ts.pos[i].x+ts.pos[i].z*ts.pos[i].z));
        ok(openBefore>0 && ts.triCount()>0 && inner>1.4f,
           "简化保留开孔边界（内孔没有被合并填平）");

        // 角度加权重算法线：单位长且与所在面同向。
        Mesh quad;
        quad.pos.push_back(Vec3(0,0,0)); quad.pos.push_back(Vec3(2,0,0));
        quad.pos.push_back(Vec3(2,0,1)); quad.pos.push_back(Vec3(0,0,1));
        quad.idx.push_back(0); quad.idx.push_back(2); quad.idx.push_back(1);
        quad.idx.push_back(0); quad.idx.push_back(3); quad.idx.push_back(2);
        computeNormalsAngleWeighted(quad);
        bool unit=true, aligned=true;
        for (size_t i=0;i<quad.nor.size();++i) {
            if (std::fabs(length(quad.nor[i])-1.0f)>0.01f) unit=false;
            if (dot(quad.nor[i],Vec3(0,1,0))<=0) aligned=false;
        }
        ok(unit && aligned, "角度加权重算法线单位化且与面朝向一致");

        // 补洞：主动删掉盒子的一个面，补回后开放边归零、面数恢复。
        Mesh holed; holed.addBox(Vec3(-1,-1,-1),Vec3(1,1,1));
        size_t full=holed.triCount();
        holed.idx.resize(holed.idx.size()-6);
        size_t open0=countBoundaryEdges(holed);
        Mesh tiny=holed;
        ok(!fillMeshHoles(tiny,2), "补洞：边数上限过滤掉合法孔洞环");
        bool done=fillMeshHoles(holed,32);
        size_t open1=countBoundaryEdges(holed);
        ok(done && open0==4 && open1==0 && holed.triCount()==full,
           "补洞：开放边归零且面数恢复");
    }

    {
        std::string err;
        ModelManager mgr(4);   // 故意设小阈值，验证简化 / 原始网格分离
        std::vector<std::string> paths;
        paths.push_back("test_model.obj");
        paths.push_back("test_color_model.obj");
        OpenReport rep=mgr.openFiles(paths);
        ok(rep.loaded==2 && rep.failed==0 && rep.origTris==16 && rep.shownTris==16,
           "ModelManager 加载两个 8 面模型并并排管理");
        ok(mgr.count()==2 && mgr.activeIndex()<0 && mgr.displayMesh().triCount()==16,
           "默认显示全部，合并显示网格 16 面");
        ok(mgr.exportMesh().triCount()==16, "导出网格收集全部模型");
        mgr.selectNext(1);
        ok(mgr.activeIndex()==0 && mgr.displayMesh().triCount()==8
           && mgr.exportMesh().triCount()==8, "切换到单件后显示/导出均只含该模型");
        mgr.selectAll();
        ok(mgr.activeIndex()<0 && mgr.displayMesh().triCount()==16, "显示全部恢复 16 面");

        ModelManager small(20);
        // 小模型体素聚类不会降面，这里用生成的椭球验证「显示简化 / 导出原始」分离
        Mesh big; big.addEllipsoid(0,10,0,15,15,15,48,24);
        size_t bigTris=big.triCount();
        ok(saveOBJ("selftest_big.obj",big,&err) && bigTris>20, "生成大模型用于简化测试");
        std::vector<std::string> bigPaths; bigPaths.push_back("selftest_big.obj");
        OpenReport r2=small.openFiles(bigPaths);
        ok(r2.simplified==1 && r2.origTris==bigTris && r2.shownTris>0 && r2.shownTris<bigTris,
           "超过阈值的模型仅简化显示（导出仍用原始网格）");
        ok(small.exportMesh().triCount()==bigTris, "简化模型的导出网格保持原始面数");
        small.clear();
        ok(small.empty() && small.displayMesh().triCount()==0, "ModelManager clear 恢复空状态");

        // 保留原始坐标：不居中、不贴地、不并排，导出才能和 CAD 原文件对上
        Mesh ref; std::string re;
        ok(loadOBJ("test_model.obj",ref,&re), "读取原始 OBJ 作为坐标基准");
        Vec3 rlo,rhi; meshBounds(ref,rlo,rhi);
        ModelManager keep;
        keep.setPreserveOriginalCoords(true);
        std::vector<std::string> kp; kp.push_back("test_model.obj");
        keep.openFiles(kp);
        Vec3 klo,khi; meshBounds(keep.exportMesh(),klo,khi);
        ok(std::fabs(klo.x-rlo.x)<1e-3f && std::fabs(klo.y-rlo.y)<1e-3f
           && std::fabs(khi.x-rhi.x)<1e-3f && std::fabs(khi.y-rhi.y)<1e-3f,
           "preserveOriginalCoords 保留原始包围盒（不居中/不贴地）");
    }

    const char* extra[]={"selftest_fmt.ply","selftest_fmt.off","selftest_fmt.glb",
                         "selftest_fmt.gltf","selftest_colors.ply","selftest_colors.off",
                         "selftest_colors.glb","selftest_big.obj"};
    for (size_t i=0;i<sizeof(extra)/sizeof(extra[0]);++i) removeFile(extra[i]);

    removeFile(tmpSTL);
    removeFile(tmpOBJ);
    std::printf("\n[7] 3D 打印切片（层截面 / 填充 / G-code / SVG / DXF）\n");
    {
        Mesh box; box.addBox(Vec3(-20,0,-15), Vec3(20,30,15));
        SliceConfig cfg; cfg.layerHeight=2.0f; cfg.infillDensity=0.2f;
        SliceResult s; std::string err;
        bool sliced=sliceMesh(box,cfg,s,&err);
        ok(sliced && s.layerCount()==15, "box 按 2mm 层高切出 15 层");
        if (sliced) {
            const SliceLayer& L=s.layers[0];
            ok(L.outlines.size()==1 && L.outlines[0].closed && L.outlines[0].pts.size()==4,
               "每层得到 1 个闭合矩形轮廓（对角线共线点已化简）");
            ok(L.shells.size()==2, "按 shellCount 生成 2 圈外壳");
            bool inset=true;
            for (size_t i=0;i<L.shells[0].pts.size();++i) {
                const Vec3& p=L.shells[0].pts[i];
                if (std::fabs(p.x)>19.81f || std::fabs(p.z)>14.81f) inset=false;
            }
            ok(inset, "外壳圈向内偏移 0.2mm（不是贴着原始边界）");
            ok(L.solid && L.infill.size()>50, "首层为实心层且填充密集");
            ok(!s.layers[5].solid && s.layers[5].infill.size()<L.infill.size(),
               "中间层非实心且填充更稀疏");
        }
        SliceConfig bad; bad.layerHeight=0.0f; SliceResult bs;
        ok(!sliceMesh(box,bad,bs,&err) && err.find("层高")!=std::string::npos,
           "非法层高被明确拒绝");
    }
    {
        Mesh tube; tube.addTube(0,0,10,5,0,12,32);   // 中心有孔的圆环柱
        SliceConfig cfg; cfg.layerHeight=4.0f;
        SliceResult s; std::string err;
        bool sliced=sliceMesh(tube,cfg,s,&err);
        ok(sliced && s.layerCount()==3, "圆管切出 3 层");
        if (sliced) {
            ok(s.layers[0].outlines.size()==2, "圆管每层有内/外 2 个轮廓环");
            int inHole=0;
            const SliceLayer& L=s.layers[0];
            for (size_t k=0;k<L.infill.size();++k) {
                const Vec3& a=L.infill[k].pts[0], &b=L.infill[k].pts[1];
                const float mx=(a.x+b.x)*0.5f, mz=(a.z+b.z)*0.5f;
                if (std::sqrt(mx*mx+mz*mz)<4.5f) ++inHole;
            }
            ok(inHole==0, "even-odd 填充不会进入中心孔");
            // 孔环的壳必须向实体侧（外）偏移：外 9.8 / 内 5.2，而不是双双内缩成 4.8
            if (L.shells.size()>=2) {
                const Vec3& a=L.shells[0].pts[0];
                const Vec3& b=L.shells[1].pts[0];
                float ra=std::sqrt(a.x*a.x+a.z*a.z), rb=std::sqrt(b.x*b.x+b.z*b.z);
                float rMax=std::max(ra,rb), rMin=std::min(ra,rb);
                ok(std::fabs(rMax-9.8f)<0.12f && std::fabs(rMin-5.2f)<0.12f,
                   "孔壁壳向实体侧偏移（内环 5.2，不是 4.8）");
            }
        }
    }
    {
        const char* tmpIni="selftest_slice.ini";
        std::ofstream f=saveMeshFile(tmpIni,std::ios::out);
        f << "slice_layer_height = 0.3\nslice_infill = 0.35\nslice_shells = 3\n"
          << "slice_center_xy = 0\n";
        f.close();
        SliceConfig cfg; std::string err;
        bool loaded=loadSliceConfig(tmpIni,cfg,&err);
        ok(loaded && std::fabs(cfg.layerHeight-0.3f)<1e-6f
           && std::fabs(cfg.infillDensity-0.35f)<1e-6f
           && cfg.shellCount==3 && !cfg.centerXY, "slice_* ini 参数解析正确");
        removeFile(tmpIni);
    }
    {
        Mesh box; box.addBox(Vec3(-10,0,-8), Vec3(10,16,8));
        SliceConfig cfg; cfg.layerHeight=4.0f;
        SliceResult s; std::string err;
        bool sliced=sliceMesh(box,cfg,s,&err);
        ok(sliced, "G-code 导出用切片生成成功");
        if (sliced) {
            const std::string g=buildGCode(s);
            ok(g.find("G21")!=std::string::npos && g.find("M82")!=std::string::npos
               && g.find("G28")!=std::string::npos && g.find(";LAYER:0")!=std::string::npos
               && g.find("G1 X")!=std::string::npos && g.find("M84")!=std::string::npos,
               "G-code 含毫米/绝对挤出/回零/层标记/挤出移动/结束指令");
            ok(g.find("model Y -> printer Z")!=std::string::npos, "G-code 注明坐标轴映射");
            float lastE=-1.0f; bool mono=true;
            size_t pos=0;
            while ((pos=g.find(" E",pos))!=std::string::npos) {
                float cur=-1.0f;
                if (std::sscanf(g.c_str()+pos+2,"%f",&cur)==1) {   // 跳过空格与 E
                    if (cur<lastE-1e-5f) mono=false;
                    lastE=cur;
                }
                ++pos;
            }
            ok(mono && lastE>0.0f, "挤出量 E 单调递增且大于 0");
            const char* gout="selftest_slice.gcode";
            const char* svgout="selftest_slice.svg";
            const char* dxfout="selftest_slice.dxf";
            std::string wrote;
            ok(saveGCode(gout,s,&err), "保存 G-code 文件成功");
            std::ifstream gi=openMeshFile(gout,std::ios::in);
            wrote.assign(std::istreambuf_iterator<char>(gi),std::istreambuf_iterator<char>());
            ok(wrote==g, "G-code 文件回读与生成内容一致");
            ok(saveSliceSVG(svgout,s,&err), "保存 SVG 叠层轮廓成功");
            std::ifstream si=openMeshFile(svgout,std::ios::in);
            wrote.assign(std::istreambuf_iterator<char>(si),std::istreambuf_iterator<char>());
            ok(wrote.find("<g id=\"layer-0\"")!=std::string::npos
               && wrote.find("<path d=\"M ")!=std::string::npos, "SVG 含分层 <g> 与 path");
            ok(saveSliceDXF(dxfout,s,&err), "保存 DXF 叠层轮廓成功");
            std::ifstream di=openMeshFile(dxfout,std::ios::in);
            wrote.assign(std::istreambuf_iterator<char>(di),std::istreambuf_iterator<char>());
            ok(wrote.find("AC1015")!=std::string::npos
               && wrote.find("LWPOLYLINE")!=std::string::npos, "DXF 含 AC1015 与 LWPOLYLINE");
            removeFile(gout); removeFile(svgout); removeFile(dxfout);
        }
    }

    std::printf("\n[8] 贴图文件与 UV 链路（PNG / OBJ MTL / glTF baseColorTexture）\n");
    {
        MeshTexture tex; std::string err;
        ok(loadTextureFile("test_texture.png",false,tex,&err)
           && tex.width==64 && tex.height==64 && tex.rgba.size()==64*64*4,
           "PNG 贴图解码为 64x64 RGBA8");
        auto px=[&](int x,int y)->const unsigned char* { return &tex.rgba[(size_t)(y*tex.width+x)*4]; };
        ok(tex.rgba.size()==64*64*4 && px(10,10)[0]>200 && px(10,10)[1]<100
           && px(40,10)[1]>150 && px(10,40)[2]>150 && px(40,40)[0]>200 && px(40,40)[1]>150,
           "贴图四色分区解码正确（红/绿/蓝/黄）");
        ok(isTexturePath("a.PNG") && isTexturePath("b.jpeg") && !isTexturePath("c.obj"),
           "图片扩展名与模型扩展名区分正确");

        Mesh obj;
        ok(loadOBJ("test_texture.obj",obj,&err) && obj.hasTextures() && obj.hasUV()
           && obj.texId.size()==obj.pos.size() && obj.textures.size()==1,
           "OBJ/MTL map_Kd 与 vt 同步解析");
        ok(obj.uv.size()==6 && std::fabs(obj.uv[1].y-1.0f)<1e-5f
           && std::fabs(obj.uv[2].x-1.0f)<1e-5f && obj.texId[0]==0
           && obj.textures[0].flipY==true, "OBJ UV 与贴图索引有效，V 翻转（Blender 原点左下）");

        // 无 MTL（或 MTL 无贴图）的 OBJ 自带 vt 也必须保留，
        // 否则单独拖入贴图时 applyTextureToMesh 会退化成 XZ 平面投影，贴图完全错位。
        const char* uvOBJ="selftest_no_mtl_uv.obj";
        {
            std::ofstream uf=saveMeshFile(uvOBJ,std::ios::out);
            uf<<"o no_mtl\n"
              <<"v 0 0 0\nv 1 0 0\nv 0 0 1\n"
              <<"vt 0.2 0.3\nvt 0.8 0.3\nvt 0.2 0.9\n"
              <<"vn 0 1 0\n"
              <<"f 1/1/1 2/2/1 3/3/1\n";
        }
        Mesh nm;
        ok(loadOBJ(uvOBJ,nm,&err) && nm.hasUV() && nm.uv.size()==nm.pos.size()
           && std::fabs(nm.uv[0].x-0.2f)<1e-5f && std::fabs(nm.uv[2].y-0.9f)<1e-5f,
           "OBJ 缺 MTL 时仍保留 vt 原始 UV（不依赖贴图）");
        ok(!nm.hasTextures(), "无 MTL OBJ 不会被误判为含贴图");
        // 单独贴图必须沿用原始 UV，不能覆盖为 XZ 投影（本例 XZ 投影会得到 0/1 极值）
        MeshTexture plainTex;
        ok(loadTextureFile("test_texture.png",false,plainTex,&err)
           && applyTextureToMesh(nm,plainTex)
           && std::fabs(nm.uv[0].x-0.2f)<1e-5f && std::fabs(nm.uv[1].x-0.8f)<1e-5f,
           "单独贴图沿用 OBJ 原始 UV 而非 XZ 平面投影");

        const char* gtf="selftest_tex.gltf";
        { std::ofstream gf=saveMeshFile(gtf,std::ios::out); gf<<makeTexturedGLTF(); }
        Mesh gm;
        ok(loadMeshAuto(gtf,gm,&err) && gm.triCount()==1 && gm.hasTextures()
           && gm.textures.size()==1, "glTF baseColorTexture / 外部图片 URI 加载成功");
        ok(gm.textures.size()==1 && !gm.textures[0].flipY,
           "glTF 贴图不翻转 V（UV 原点与 stb 解码首行一致）");
        ok(gm.uv.size()==3 && std::fabs(gm.uv[0].x)<1e-5f
           && std::fabs(gm.uv[1].x-1.0f)<1e-5f && gm.texId[0]==0,
           "glTF TEXCOORD_0 正确映射到顶点");
        ok(gm.col.size()==3 && std::fabs(gm.col[0].x-0.5f)<1e-4f
           && std::fabs(gm.col[0].y-1.0f)<1e-4f, "baseColorFactor 作为贴图调制色");
        removeFile(gtf);

        Mesh merged; mergeMesh(merged,obj); mergeMesh(merged,obj);
        ok(merged.textures.size()==1 && merged.texId.size()==merged.pos.size()
           && merged.texId.back()==0, "合并网格贴图去重并正确重映射");
        Mesh many;
        for (int i=0;i<20;++i) mergeMesh(many,obj);
        Mesh simp=simplifyMesh(many,12);
        ok(simp.hasTextures() && simp.uv.size()==simp.pos.size()
           && simp.texId.size()==simp.pos.size(), "简化后 UV / 贴图随网格保留");

        // 回归：旧 simplifyMesh 把每个三角形的 3 个 UV 都写成首顶点，贴图会塌成单色块。
        Mesh uvm; uvm.textures.push_back(tex);
        // 100 个三角形 / 300 个顶点分布在 7³ 体素中心，刚好越过 99 面阈值触发简化，
        // 又不会因聚类塌缩成退化面，能真实检查逐顶点 UV 是否被保留。
        for (int t=0;t<100;++t) {
            uint32_t b=(uint32_t)uvm.pos.size();
            for (int j=0;j<3;++j) {
                int id=t*3+j;
                float gx=(float)(id%7)+0.5f, gy=(float)((id/7)%7)+0.5f, gz=(float)(id/49)+0.5f;
                uvm.pos.push_back(Vec3(gx,gy,gz));
                uvm.uv.push_back(j==0?Vec2(0,0):(j==1?Vec2(1,0):Vec2(0,1)));
                uvm.texId.push_back(0);
            }
            uvm.idx.push_back(b); uvm.idx.push_back(b+1); uvm.idx.push_back(b+2);
        }
        Mesh us=simplifyMesh(uvm,99);
        bool varied=false;
        for (size_t i=0;i+2<us.uv.size();i+=3) {
            if (std::fabs(us.uv[i].x-us.uv[i+1].x)>1e-5f
                || std::fabs(us.uv[i].y-us.uv[i+2].y)>1e-5f) { varied=true; break; }
        }
        ok(us.hasTextures() && us.uv.size()==us.pos.size() && varied,
           "简化后逐顶点 UV 保持不同（不会塌成单色三角形）");

        ModelManager mm;
        OpenReport rep=mm.openFiles({"test_model.obj","test_texture.png"});
        ok(rep.loaded==1 && rep.textured==1 && mm.displayMesh().hasTextures(),
           "独立图片与模型一起打开时作为贴图应用");
        ok(mm.displayMesh().textures.size()==1 && mm.displayMesh().textures[0].flipY==true,
           "OBJ + 独立图片时 V 翻转（Blender UV 原点左下）");

        // glTF/GLB 的 UV 原点在左上，独立图片贴到它上面时不能翻转 V。
        const char* texGLB="selftest_standalone.glb";
        {
            Mesh glbMesh; std::string ge;
            ok(loadOBJ("test_model.obj",glbMesh,&ge), "准备独立贴图用的网格");
            ok(saveGLB(texGLB,glbMesh,&ge), "导出 GLB 供独立贴图测试");
        }
        ModelManager mmGLB;
        OpenReport repGLB=mmGLB.openFiles({texGLB,"test_texture.png"});
        ok(repGLB.loaded==1 && mmGLB.displayMesh().textures.size()==1
           && mmGLB.displayMesh().textures[0].flipY==false,
           "GLB + 独立图片时 V 不翻转（glTF UV 原点左上）");
    }

    // ---- 新增只读格式：FBX / DAE / STEP / USDZ / VDB ----
    {
        std::vector<std::string> loadExts=supportedLoadExtensions();
        const char* required[]={"fbx","dae","step","stp","usdz","usda","usd","vdb"};
        bool allListed=true;
        for (size_t i=0;i<sizeof(required)/sizeof(required[0]);++i)
            if (std::find(loadExts.begin(),loadExts.end(),required[i])==loadExts.end()) allListed=false;
        ok(allListed, "打开格式列表包含 FBX/DAE/STEP/STP/USDZ/VDB");

        const char* files[]={"ext_demo.fbx","ext_demo.dae","ext_demo.step","ext_demo.usdz","ext_demo.vdb"};
        for (size_t i=0;i<sizeof(files)/sizeof(files[0]);++i) {
            Mesh m; std::string err;
            bool good=loadMeshAuto(files[i],m,&err);
            ok(good && m.triCount()>0 && m.idx.size()==m.triCount()*3,
               std::string("加载 ")+files[i]+" 得到三角形网格（"
               +(good?std::to_string(m.triCount()):std::string("0"))+" 面）");
            if (good) {
                Vec3 lo,hi; meshBounds(m,lo,hi);
                ok(hi.x-lo.x>0.0f && hi.y-lo.y>=0.0f && hi.z-lo.z>0.0f
                   && m.nor.size()==m.pos.size(),
                   std::string(files[i])+" 包围盒与法线数组有效");
            } else if (!err.empty()) std::printf("    错误: %s\n",err.c_str());
        }
        Mesh dae; std::string de;
        ok(loadMeshAuto("ext_demo.dae",dae,&de) && dae.uv.size()==dae.pos.size(),
           "DAE 的 TEXCOORD 通道逐顶点保留");
        Mesh badVdb; std::string be;
        ok(!loadMeshAuto("test_model.obj.badvdb",badVdb,&be), "未知扩展名仍被拒绝");
    }

    // ---- STEP 丢面必须报出，而不是静默缺块 ----
    {
        const char* p="selftest_step_bspline.step";
        std::ofstream f(saveMeshFile(p,std::ios::binary));
        f << "ISO-10303-21;\nHEADER;\nENDSEC;\nDATA;\n"
          << "#1=B_SPLINE_SURFACE_WITH_KNOTS('',3,3,((0.,0.,0.),(1.,0.,0.),(0.,1.,0.),(1.,1.,0.)),"
             ".UNSPECIFIED.,.F.,.F.,.F.,(4,4),(4,4),(0.,0.,0.,0.),(0.,0.,0.,0.),.UNSPECIFIED.);\n"
          << "#2=ADVANCED_FACE('',(#3),#1,.T.);\n"
          << "#3=FACE_OUTER_BOUND('',#4,.T.);\n"
          << "ENDSEC;\nEND-ISO-10303-21;\n";
        f.close();
        Mesh sm; std::string se;
        bool sok=loadMeshAuto(p,sm,&se);
        ok(!sok && lastLoadWarning().find("未导入")!=std::string::npos
           && lastLoadWarning().find("曲面不支持 1")!=std::string::npos,
           "B 样条曲面 STEP 明确报告丢面而不是静默成功");
        removeFile(p);

        Mesh nut2; std::string ne2;
        loadMeshAuto("step_brep_m3.step",nut2,&ne2);
        ok(lastLoadWarning().empty(), "完整 STEP 不产生丢面警告（无误报）");

        // 英制 STEP：同样的几何按 25.4 换算，否则整体缩小 25.4 倍
        Mesh inch; std::string ie;
        bool okInch=loadMeshAuto("ext_inch.step",inch,&ie);
        if (okInch) {
            Vec3 ilo,ihi; meshBounds(inch,ilo,ihi);
            ok(std::fabs(ihi.x-80.645f)<0.4f, "英制 STEP（INCH）按 25.4 换算到 mm");
        } else ok(false, "英制 STEP 加载失败: "+ie);

        // 装配：ITEM_DEFINED_TRANSFORMATION 必须真的应用，不能只报警
        {
            Mesh asmMesh; std::string ae;
            bool okAsm=loadMeshAuto("ext_assembly.step",asmMesh,&ae);
            if (okAsm) {
                Vec3 alo,ahi; meshBounds(asmMesh,alo,ahi);
                std::printf("    装配 STEP 包围盒 x %.3f..%.3f（期望 10..11）\n", alo.x, ahi.x);
                ok(std::fabs(alo.x-10.0f)<0.05f && std::fabs(ahi.x-11.0f)<0.05f,
                   "装配 STEP 应用 ITEM_DEFINED_TRANSFORMATION（子件 +10mm）");
                ok(lastLoadWarning().find("未应用")==std::string::npos,
                   "装配变换应用成功时不再报「相对位置未应用」");
            } else ok(false, "装配 STEP 加载失败: "+ae);

            Mesh plain; std::string pe;
            bool okPlain=loadMeshAuto("ext_assembly_plain.step",plain,&pe);
            if (okPlain) {
                Vec3 plo,phi; meshBounds(plain,plo,phi);
                ok(std::fabs(plo.x-10.0f)<0.05f,
                   "无 NAUO 的装配按默认 rep 顺序（rep_1=零件）仍能定位");
                ok(lastLoadWarning().find("推断")!=std::string::npos,
                   "缺少 NAUO 产品结构时明确提示装配方向是推断的");
            } else ok(false, "无 NAUO 装配加载失败: "+pe);

            // rep 顺序反转（rep_1=装配体、rep_2=零件）：父子关系靠 NAUO 判定，
            // 变换方向只由 ITEM_DEFINED_TRANSFORMATION 的 item1/item2 决定，
            // 不能再整体取逆（取逆会把零件放到 -10）。
            Mesh rev; std::string re2;
            bool okRev=loadMeshAuto("ext_assembly_rev.step",rev,&re2);
            if (okRev) {
                Vec3 rlo,rhi; meshBounds(rev,rlo,rhi);
                std::printf("    反转 SRR 包围盒 x %.3f..%.3f（期望 10..11）\n", rlo.x, rhi.x);
                ok(std::fabs(rlo.x-10.0f)<0.05f && std::fabs(rhi.x-11.0f)<0.05f,
                   "SRR 父子顺序反转时不取逆，子件仍在 +10");
            } else ok(false, "反转 SRR 装配加载失败: "+re2);
        }

        // B 样条曲面：同一块 10x10 方片，分别用 SolidWorks 的简单实体（13 参数）
        // 和 AP214 的复杂实体（度数/节点/权重分三块）写，两条解析路径都要走通。
        {
            Mesh bsm; std::string bse;
            const bool okBs = loadMeshAuto("step_bspline.step", bsm, &bse);
            ok(okBs, "B 样条曲面夹具加载成功（简单实体 + 复杂实体）");
            if (okBs) {
                Vec3 blo, bhi; meshBounds(bsm, blo, bhi);
                std::printf("    B 样条夹具 面数=%zu 尺寸 %.2f x %.2f x %.2f 警告=[%s]\n",
                            bsm.triCount(), bhi.x-blo.x, bhi.y-bhi.y, bhi.z-blo.z,
                            lastLoadWarning().c_str());
                ok(lastLoadWarning().empty(), "两种 B 样条写法都解析成功（无丢面警告）");
                ok(std::fabs((bhi.x-blo.x)-30.0f)<0.1f && std::fabs((bhi.y-blo.y)-10.0f)<0.1f,
                   "B 样条曲面的控制点/节点映射正确（方片 30x10mm）");
                ok(bsm.triCount() == 4, "两个 B 样条面各三角化为 2 个三角形");
            } else std::printf("    B 样条夹具加载失败: %s\n", bse.c_str());
        }

        // 真实文件回归：SolidWorks 2019 导出的装配体（英寸单位 + 完全没有 PCURVE +
        // 6 个铆钉实例）。手写夹具证不了这些，只有真文件能。
        // 夹具约 1.2MB 且属第三方设计，不随仓库提交；用 tools/fetch_real_samples.py 下载。
        {
            std::ifstream probe("sw_wobble.step");
            if (probe.good()) {
                probe.close();
                Mesh swm; std::string swe;
                bool okSw = loadMeshAuto("sw_wobble.step", swm, &swe);
                ok(okSw, "真实 SolidWorks 装配体能打开（英寸 + 无 PCURVE）");
                if (okSw) {
                    Vec3 lo,hi; meshBounds(swm,lo,hi);
                    std::printf("    真实装配体 面数=%zu 尺寸 %.2f x %.2f x %.2f mm\n",
                                swm.triCount(), hi.x-lo.x, hi.y-lo.y, hi.z-lo.z);
                    // 8 英寸宽：单位没换算会得到 8.0 而不是 203.2
                    ok(std::fabs((hi.x-lo.x)-203.2f)<1.0f, "英制装配体按 25.4 换算（X 跨度 203.2mm）");
                    // 装配变换生效时总高约 306mm；不应用变换会得到 362mm
                    ok(hi.y-lo.y > 290.0f && hi.y-lo.y < 315.0f,
                       "装配体总高约 306mm（变换已应用，不是未装配的 362mm）");
                    // 同一零件 6 个实例必须各出一份几何
                    ok(swm.triCount() > 15000, "6 个实例都展开（>15000 三角形）");
                    // B 样条曲面（SW 写简单实体 13 参数形式）已支持：不应再有丢面
                    ok(lastLoadWarning().empty(),
                       "SW 的 B 样条曲面已导入，不再有丢面警告");
                } else std::printf("    真实装配体加载失败: %s\n", swe.c_str());
            } else {
                std::printf("    [跳过] 未找到 sw_wobble.step，可运行 tools/fetch_real_samples.py\n");
            }
        }

        // 真实文件回归 ②：Ultimaker 2+ 的 1159-D（SolidWorks 2015，毫米）。
        // 它的 12 张 B 样条面写成 AP214 复杂实体（度数在 B_SPLINE_SURFACE、
        // 节点在 _WITH_KNOTS、权重在 RATIONAL_B_SPLINE_SURFACE），且都是「秩 1」
        // 的窄条带 —— 参数域反投影有无穷多解，必须走三维兜底才正确。
        {
            std::ifstream probe("um_1159.step");
            if (probe.good()) {
                probe.close();
                Mesh um; std::string ume;
                const bool okUm = loadMeshAuto("um_1159.step", um, &ume);
                ok(okUm, "真实 SW 复杂实体 B 样条文件能打开");
                if (okUm) {
                    Vec3 lo,hi; meshBounds(um,lo,hi);
                    std::printf("    1159-D 面数=%zu 尺寸 %.2f x %.2f x %.2f mm\n",
                                um.triCount(), hi.x-lo.x, hi.y-lo.y, hi.z-lo.z);
                    ok(lastLoadWarning().empty(),
                       "AP214 复杂实体 B 样条全部导入（无丢面警告）");
                    ok(std::fabs((hi.z-lo.z)-320.0f) < 1.5f, "1159-D 总高 320mm（单位与几何正确）");
                    ok(um.triCount() > 250000, "1159-D 三角形 > 25 万（细长螺纹面已展开）");
                    // 体积：缺 12 张肋面时约 90484，补全后约 95865 mm³
                    double vol = 0.0;
                    for (size_t i = 0; i + 2 < um.idx.size(); i += 3) {
                        const Vec3& a = um.pos[um.idx[i]];
                        const Vec3& b = um.pos[um.idx[i+1]];
                        const Vec3& c = um.pos[um.idx[i+2]];
                        vol += dot(a, cross(b, c)) / 6.0;
                    }
                    std::printf("    1159-D 有符号体积 = %.1f mm³\n", vol);
                    ok(vol > 94000.0 && vol < 98000.0,
                       "1159-D 体积约 95865mm³（12 张肋面贡献约 5400mm³）");
                } else std::printf("    1159-D 加载失败: %s\n", ume.c_str());
            } else {
                std::printf("    [跳过] 未找到 um_1159.step，可运行 tools/fetch_real_samples.py\n");
            }
        }

        // FBX 父链：只取直接父级会得到 x=5，正确应为 10+5
        Mesh nest; std::string nfe;
        bool okNest=loadMeshAuto("ext_nested.fbx",nest,&nfe);
        if (okNest) {
            Vec3 nlo,nhi; meshBounds(nest,nlo,nhi);
            std::printf("    嵌套 FBX 包围盒 (%.3f,%.3f,%.3f)..(%.3f,%.3f,%.3f) 面数=%zu\n", nlo.x,nlo.y,nlo.z,nhi.x,nhi.y,nhi.z,nest.triCount());
            ok(std::fabs(nlo.x-15.0f)<0.05f && std::fabs(nhi.x-16.0f)<0.05f,
               "FBX 父链变换累加（父 +10、子 +5 得到 x=15）");
        } else ok(false, "嵌套 FBX 加载失败: "+nfe);
    }

    // ---- B-rep STEP：圆锥倒角 / 圆柱孔 / 带内环的平面，曲线不再退化成端点直线 ----
    {
        Mesh nut; std::string ne;
        bool good = loadMeshAuto("step_brep_m3.step", nut, &ne);
        ok(good && nut.triCount() > 200,
           std::string("B-rep STEP（M3 六角螺母）加载成功（")
           + (good ? std::to_string(nut.triCount()) : std::string("0")) + " 面）");
        if (!good) {
            if (!ne.empty()) std::printf("    错误: %s\n", ne.c_str());
        } else {
            Vec3 lo, hi;
            meshBounds(nut, lo, hi);
            std::printf("    包围盒 (%.3f %.3f %.3f)..(%.3f %.3f %.3f)\n",
                        lo.x, lo.y, lo.z, hi.x, hi.y, hi.z);
            ok(std::fabs((hi.x-lo.x) - 6.3509f) < 0.25f &&
               std::fabs((hi.y-lo.y) - 5.5f) < 0.25f &&
               std::fabs((hi.z-lo.z) - 2.4f) < 0.25f,
               "STEP 螺母尺寸符合图纸（对角 6.35 / 对边 5.5 / 厚 2.4）");

            double vol = 0.0;
            float minRadius = 1e9f;
            for (size_t i = 0; i < nut.idx.size(); i += 3) {
                const Vec3& a = nut.pos[nut.idx[i]];
                const Vec3& b = nut.pos[nut.idx[i+1]];
                const Vec3& c = nut.pos[nut.idx[i+2]];
                vol += dot(a, cross(b, c)) / 6.0;
                const Vec3* vs[3] = {&a, &b, &c};
                for (int k = 0; k < 3; ++k)
                    minRadius = std::min(minRadius, std::sqrt(vs[k]->x*vs[k]->x + vs[k]->y*vs[k]->y));
            }
            std::printf("    体积 %.3f mm^3，最小轴心距 %.3f mm\n", vol, minRadius);
            ok(vol > 20.0 && vol < 60.0, "STEP 螺母体积合理且三角面法线朝外");
            ok(minRadius > 1.40f && minRadius < 1.51f, "STEP 中心 M3 通孔保留（半径 1.5，没有被填实）");
            float minCentroidR = 1e9f;
            for (size_t i = 0; i < nut.idx.size(); i += 3) {
                Vec3 a=nut.pos[nut.idx[i]], b=nut.pos[nut.idx[i+1]], c=nut.pos[nut.idx[i+2]];
                Vec3 mid=(a+b+c)*(1.0f/3.0f);
                minCentroidR = std::min(minCentroidR, std::sqrt(mid.x*mid.x + mid.y*mid.y));
            }
            ok(minCentroidR > 1.45f, "STEP 孔壁没有退化成指向轴心的锥形扇面");
            int boreWall = 0;
            for (size_t i = 0; i < nut.idx.size(); i += 3) {
                Vec3 a=nut.pos[nut.idx[i]], b=nut.pos[nut.idx[i+1]], c=nut.pos[nut.idx[i+2]];
                Vec3 mid=(a+b+c)*(1.0f/3.0f);
                float rr=std::sqrt(mid.x*mid.x+mid.y*mid.y);
                Vec3 n=normalize(cross(b-a,c-a));
                if (rr>1.45f && rr<1.55f && std::fabs(n.z)<0.3f) ++boreWall;
            }
            std::printf("    孔壁三角形=%d\n", boreWall);
            ok(boreWall > 40, "STEP 圆柱孔壁实际生成了足够三角形");
            // 跨接缝的圆锥倒角若在参数域被折回 0/2π 两侧，耳切会生成自交的
            // 三角带，其中一部分法线朝里、渲染时被背面剔除（背面出现三角缺口）。
            int inwardOuter = 0;
            for (size_t i = 0; i < nut.idx.size(); i += 3) {
                Vec3 a=nut.pos[nut.idx[i]], b=nut.pos[nut.idx[i+1]], c=nut.pos[nut.idx[i+2]];
                Vec3 mid=(a+b+c)*(1.0f/3.0f);
                float rr=std::sqrt(mid.x*mid.x+mid.y*mid.y);
                if (rr <= 1.7f) continue;              // 孔壁三角面本来就该朝内
                Vec3 n=normalize(cross(b-a,c-a));
                if (dot(n, mid-Vec3(0,0,1.2f)) < 0) ++inwardOuter;
            }
            std::printf("    外表面朝内三角形=%d\n", inwardOuter);
            ok(inwardOuter == 0, "STEP 圆锥面跨接缝后所有外表面仍朝外（背面无缺面）");
        }
    }

    // ---- 参考 tinygltf / assimp 补齐的格式细节：sparse 访问器、三角形带、DAE 单位/上轴 ----
    {
        const char* path="selftest_sparse_strip.gltf";
        std::ofstream gf(saveMeshFile(path,std::ios::binary));
        std::string gj=makeSparseStripGLTF();
        gf.write(gj.data(),(std::streamsize)gj.size());
        gf.close();
        Mesh gm; std::string ge;
        bool okGLTF=loadMeshAuto(path,gm,&ge);
        ok(okGLTF && gm.triCount()==1, "glTF sparse accessor + TRIANGLE_STRIP 正常加载为 1 面");
        if (okGLTF) {
            Vec3 lo,hi; meshBounds(gm,lo,hi);
            ok(std::fabs(hi.z-1.0f)<0.02f, "glTF sparse 覆盖顶点生效（z 从 0 被改为 1）");
        }
        removeFile(path);

        const char* daePath="selftest_unit_axis.dae";
        std::ofstream df(saveMeshFile(daePath,std::ios::binary));
        df << "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
           << "<COLLADA xmlns=\"http://www.collada.org/2005/11/COLLADASchema\" version=\"1.4.1\">\n"
           << "<asset><unit meter=\"2\"/><up_axis>Z_UP</up_axis></asset>\n"
           << "<library_geometries><geometry id=\"quad\" name=\"quad\"><mesh>\n"
           << "<source id=\"quad-pos\"><float_array id=\"quad-pos-a\" count=\"12\">"
           << "0 0 0 1 0 0 1 0 1 0 0 1</float_array>"
           << "<technique_common><accessor source=\"#quad-pos-a\" count=\"4\" stride=\"3\">"
           << "<param name=\"X\" type=\"float\"/><param name=\"Y\" type=\"float\"/>"
           << "<param name=\"Z\" type=\"float\"/></accessor></technique_common></source>\n"
           << "<vertices id=\"quad-v\"><input semantic=\"POSITION\" source=\"#quad-pos\"/></vertices>\n"
           << "<triangles count=\"2\"><input semantic=\"VERTEX\" source=\"#quad-v\" offset=\"0\"/>"
           << "<p>0 1 2 0 2 3</p></triangles>\n"
           << "</mesh></geometry></library_geometries>\n"
           << "<library_visual_scenes><visual_scene id=\"scene\"><node id=\"node\">"
           << "<instance_geometry url=\"#quad\"/></node></visual_scene></library_visual_scenes>\n"
           << "<scene><instance_visual_scene url=\"#scene\"/></scene></COLLADA>\n";
        df.close();
        Mesh dm; std::string de;
        bool okDAE=loadMeshAuto(daePath,dm,&de);
        ok(okDAE && dm.triCount()==2, "DAE 带 <unit>/<up_axis> 仍正常加载");
        if (okDAE) {
            Vec3 lo,hi; meshBounds(dm,lo,hi);
            // 原顶点 y=0,z∈[0,1] -> Z_UP 转 Y-up (x,z,-y)，再乘 meter=2：x,y∈[0,2], z=0
            ok(std::fabs(hi.x-2.0f)<0.02f && std::fabs(hi.y-2.0f)<0.02f,
               "DAE <unit meter=2> 缩放与 Z_UP->Y_UP 转换生效");
        }
        removeFile(daePath);

        const char* fbxPath="selftest_unit_axis.fbx";
        std::ofstream ff(saveMeshFile(fbxPath,std::ios::binary));
        ff << "; FBX 7.4.0 project file\n"
           << "GlobalSettings: {\n  Properties70: {\n"
           << "    P: \"UnitScaleFactor\", \"double\", \"Number\", 2, 2\n"
           << "    P: \"UpAxis\", \"int\", \"Integer\", 2, 2\n"
           << "  }\n}\n"
           << "Objects: {\n"
           << "  Geometry: 1, \"Geometry::Quad\", \"Mesh\" {\n"
           << "    Vertices: *12 { a: 0,0,0,1,0,0,1,0,1,0,0,1 }\n"
           << "    PolygonVertexIndex: *4 { a: 0,1,2,-4 }\n"
           << "  }\n}\n";
        ff.close();
        Mesh fm; std::string fe;
        bool okFBX=loadMeshAuto(fbxPath,fm,&fe);
        ok(okFBX && fm.triCount()==2, "FBX GlobalSettings 夹具加载成功");
        if (okFBX) {
            Vec3 lo,hi; meshBounds(fm,lo,hi);
            ok(std::fabs(hi.x-2.0f)<0.02f && std::fabs(hi.y-2.0f)<0.02f,
               "FBX UnitScaleFactor 与 Z-up->Y-up 生效");
        } else if (!fe.empty()) std::printf("    FBX 错误: %s\n",fe.c_str());
        removeFile(fbxPath);

        const char* usdPath="selftest_unit_axis.usda";
        std::ofstream uf(saveMeshFile(usdPath,std::ios::binary));
        uf << "#usda 1.0\n(\n    metersPerUnit = 2\n    upAxis = \"Z\"\n)\n"
           << "def Mesh \"Quad\" {\n"
           << "    point3f[] points = [(0, 0, 0), (1, 0, 0), (1, 0, 1), (0, 0, 1)]\n"
           << "    int[] faceVertexIndices = [0, 1, 2, 0, 2, 3]\n}\n";
        uf.close();
        Mesh um; std::string ue;
        bool okUSD=loadMeshAuto(usdPath,um,&ue);
        ok(okUSD && um.triCount()==2, "USD 阶段元数据夹具加载成功");
        if (okUSD) {
            Vec3 lo,hi; meshBounds(um,lo,hi);
            ok(std::fabs(hi.x-2.0f)<0.02f && std::fabs(hi.y-2.0f)<0.02f,
               "USD metersPerUnit 与 Z-up->Y-up 生效");
        } else if (!ue.empty()) std::printf("    USD 错误: %s\n",ue.c_str());
        removeFile(usdPath);

        // .usd 扩展名同样要走文本层解析（此前 loadMeshAuto 没有 usd 分支）
        const char* usdExtPath="selftest_usd_text.usd";
        std::ofstream uf2(saveMeshFile(usdExtPath,std::ios::binary));
        uf2 << "#usda 1.0\n(\n    metersPerUnit = 1\n    upAxis = \"Y\"\n)\n"
            << "def Mesh \"Quad\" {\n"
            << "    point3f[] points = [(0, 0, 0), (1, 0, 0), (1, 0, 1), (0, 0, 1)]\n"
            << "    int[] faceVertexIndices = [0, 1, 2, 0, 2, 3]\n}\n";
        uf2.close();
        Mesh um2; std::string ue2;
        bool okUsdExt=loadMeshAuto(usdExtPath,um2,&ue2);
        ok(okUsdExt && um2.triCount()==2, "文本 .usd 通过 loadMeshAuto 正常加载");
        removeFile(usdExtPath);

        // 二进制 crate 不能假装解析成功，必须给出可理解的原因
        const char* cratePath="selftest_usd_crate.usd";
        std::ofstream cf(saveMeshFile(cratePath,std::ios::binary));
        cf.write("PXR-USDC", 8);
        for (int i=0;i<64;++i) cf.put((char)(i*7));
        cf.close();
        Mesh cm; std::string ce;
        bool okCrate=loadMeshAuto(cratePath,cm,&ce);
        ok(!okCrate && ce.find("crate")!=std::string::npos,
           "二进制 crate .usd 被拒绝且报错含 crate");
        removeFile(cratePath);
    }

    std::printf("\n===== 结果: %d 通过 / %d 失败 =====\n", gPass, gFail);
    return gFail==0 ? 0 : 1;
}
