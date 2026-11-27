// ============================================================================
// PCB Case Tool - 无头回归自检（不依赖 OpenGL / 窗口）
// 覆盖：配置解析、几何绕序、轮廓开孔有效性、分件一致性、STL/OBJ 导出回读、
//       大模型简化、中文路径、未知格式报错。
// 由 build_mingw.sh 在每次编译后自动运行；也可用 ./build/selftest.exe 单独跑。
// ============================================================================
#include "mesh.h"
#include "case_builder.h"

#include <cstdio>
#include <cmath>
#include <string>
#include <vector>
#include <algorithm>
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
        "config_round_cutout.ini", "config_round_slot.ini"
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

    removeFile(tmpSTL);
    removeFile(tmpOBJ);
    std::printf("\n===== 结果: %d 通过 / %d 失败 =====\n", gPass, gFail);
    return gFail==0 ? 0 : 1;
}
