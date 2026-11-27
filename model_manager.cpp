#include "model_manager.h"
#include "mesh_io.h"

#include <algorithm>
#include <cctype>
#include <utility>

std::string ModelManager::baseName(const std::string& p) {
    size_t s=p.find_last_of("\\/");
    return s==std::string::npos?p:p.substr(s+1);
}

void ModelManager::clear() {
    mModels.clear();
    mDisplay.clear();
    mActive=-1;
}

void ModelManager::refreshDisplay() {
    mDisplay.clear();
    if (mActive<0) {
        for (size_t i=0;i<mModels.size();++i) mergeMesh(mDisplay,mModels[i].display);
    } else if (mActive<(int)mModels.size()) {
        mergeMesh(mDisplay,mModels[mActive].display);
    }
    mDisplay.name="UserModel";
}

OpenReport ModelManager::openFiles(const std::vector<std::string>& paths) {
    OpenReport report;
    std::vector<LoadedModel> loaded;
    for (size_t i=0;i<paths.size();++i) {
        const std::string& path=paths[i];
        Mesh m; std::string err;
        if (!loadMeshAuto(path,m,&err)) {
            ++report.failed;
            report.errors.push_back("加载失败: "+baseName(path)+" - "+err);
            continue;
        }
        if (m.hasColors()) ++report.colored;
        size_t orig=m.triCount();
        Vec3 lo,hi; meshBounds(m,lo,hi);
        Vec3 c((lo.x+hi.x)*0.5f,(lo.y+hi.y)*0.5f,(lo.z+hi.z)*0.5f);
        m.translate(Vec3(-c.x,-lo.y,-c.z));   // XZ 居中，底面贴 y=0
        float w=hi.x-lo.x;

        LoadedModel lm;
        lm.path=path; lm.baseName=baseName(path); lm.origTris=orig; lm.halfW=w*0.5f;
        if (orig>mMaxTris) {
            lm.simplified=true;
            lm.full=m;
            lm.display=simplifyMesh(m,mMaxTris);
            ++report.simplified;
        } else lm.display=m;
        report.origTris+=orig;
        report.shownTris+=lm.display.triCount();
        loaded.push_back(std::move(lm));
    }
    if (loaded.empty()) return report;

    // 多文件沿 X 并排：display 与 full 施加相同位移，导出位置与显示一致
    if (loaded.size()>1) {
        float maxW=0,totalW=0;
        for (size_t i=0;i<loaded.size();++i) {
            maxW=std::max(maxW,loaded[i].halfW*2.0f);
            totalW+=loaded[i].halfW*2.0f;
        }
        float gap=maxW*0.15f+1.0f;
        float cursor=-(totalW+gap*(float)(loaded.size()-1))*0.5f;
        for (size_t i=0;i<loaded.size();++i) {
            Vec3 lo,hi; meshBounds(loaded[i].display,lo,hi);
            float dx=cursor-lo.x;
            loaded[i].display.translate(Vec3(dx,0,0));
            if (loaded[i].simplified) loaded[i].full.translate(Vec3(dx,0,0));
            cursor+=(hi.x-lo.x)+gap;
        }
    }
    mModels=std::move(loaded);
    mActive=-1;
    refreshDisplay();
    report.loaded=mModels.size();
    return report;
}

void ModelManager::selectNext(int delta) {
    if (mModels.empty()) return;
    int n=(int)mModels.size();
    if (mActive<0) mActive=delta>0?0:n-1;
    else mActive=(mActive+delta+n)%n;
    refreshDisplay();
}
void ModelManager::selectIndex(int index) {
    if (index<0 || index>=(int)mModels.size()) return;
    mActive=index;
    refreshDisplay();
}
void ModelManager::selectAll() {
    if (mModels.empty()) return;
    mActive=-1;
    refreshDisplay();
}

Mesh ModelManager::exportMesh() const {
    Mesh out;
    if (mActive<0) {
        for (size_t i=0;i<mModels.size();++i)
            mergeMesh(out,mModels[i].simplified?mModels[i].full:mModels[i].display);
    } else if (mActive<(int)mModels.size()) {
        const LoadedModel& m=mModels[mActive];
        mergeMesh(out,m.simplified?m.full:m.display);
    }
    out.name="Imported";
    return out;
}

std::string ModelManager::activeName() const {
    if (mModels.empty()) return "";
    return mActive<0?"全部":mModels[mActive].baseName;
}
std::vector<std::string> ModelManager::names() const {
    std::vector<std::string> out;
    for (size_t i=0;i<mModels.size();++i) out.push_back(mModels[i].baseName);
    return out;
}
size_t ModelManager::triCount(int index) const {
    if (index<0 || index>=(int)mModels.size()) return 0;
    return mModels[index].origTris;
}
