#include "file_dialog.h"
#include "mesh_io.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commdlg.h>
#include <cwchar>
#include <cstring>

static HWND gOwner=nullptr;

static std::wstring u8toW(const std::string& s) {
    int n=MultiByteToWideChar(CP_UTF8,0,s.c_str(),(int)s.size(),nullptr,0);
    std::wstring w(n>0?(size_t)n:0,L'\0');
    if(n>0) MultiByteToWideChar(CP_UTF8,0,s.c_str(),(int)s.size(),&w[0],n);
    return w;
}
static std::string wToU8(const std::wstring& w) {
    int n=WideCharToMultiByte(CP_UTF8,0,w.c_str(),(int)w.size(),nullptr,0,nullptr,nullptr);
    std::string s(n>0?(size_t)n:0,'\0');
    if(n>0) WideCharToMultiByte(CP_UTF8,0,w.c_str(),(int)w.size(),&s[0],n,nullptr,nullptr);
    return s;
}
// 与 mesh_io.cpp 的过滤器文本共用一份定义（含内嵌 NUL，按字节长度转换）
static std::wstring u8toWRaw(const std::string& s) {
    int n=MultiByteToWideChar(CP_UTF8,0,s.c_str(),(int)s.size(),nullptr,0);
    std::wstring w(n>0?(size_t)n:0,L'\0');
    if(n>0) MultiByteToWideChar(CP_UTF8,0,s.c_str(),(int)s.size(),&w[0],n);
    return w;
}
static bool hasExt(const std::string& p) {
    size_t slash=p.find_last_of("\\/");
    size_t dot=p.find_last_of('.');
    return dot!=std::string::npos && (slash==std::string::npos || dot>slash+1);
}

void setDialogOwner(void* hwnd) { gOwner=(HWND)hwnd; }

std::vector<std::string> pickOpenModels() {
    std::vector<std::string> out;
    wchar_t buf[32768]; std::memset(buf,0,sizeof(buf));
    OPENFILENAMEW ofn; std::memset(&ofn,0,sizeof(ofn));
    ofn.lStructSize=sizeof(ofn);
    ofn.hwndOwner=gOwner;
    std::wstring filter=u8toWRaw(loadFilterText());
    ofn.lpstrFilter=filter.c_str();
    ofn.nFilterIndex=1;
    ofn.lpstrFile=buf;
    ofn.nMaxFile=(DWORD)(sizeof(buf)/sizeof(buf[0]));
    ofn.lpstrTitle=L"打开 3D 模型（可多选）";
    ofn.Flags=OFN_ALLOWMULTISELECT|OFN_EXPLORER|OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
    if(!GetOpenFileNameW(&ofn)) return out;

    // 多选时 lpstrFile 布局：目录\0文件1\0文件2\0...\0\0；单选时是完整路径
    std::vector<std::wstring> parts;
    const wchar_t* p=buf;
    while(*p) { parts.push_back(p); p+=std::wcslen(p)+1; }
    if(parts.empty()) return out;
    if(parts.size()==1) { out.push_back(wToU8(parts[0])); return out; }
    std::wstring dir=parts[0];
    for(size_t i=1;i<parts.size();++i) {
        std::wstring full=dir;
        if(!full.empty() && full[full.size()-1]!=L'\\' && full[full.size()-1]!=L'/') full+=L'\\';
        full+=parts[i];
        out.push_back(wToU8(full));
    }
    return out;
}

std::string pickSavePath(const std::string& defaultName) {
    wchar_t buf[4096]; std::memset(buf,0,sizeof(buf));
    std::wstring def=u8toW(defaultName);
    std::wcsncpy(buf,def.c_str(),sizeof(buf)/sizeof(buf[0])-1);
    OPENFILENAMEW ofn; std::memset(&ofn,0,sizeof(ofn));
    ofn.lStructSize=sizeof(ofn);
    ofn.hwndOwner=gOwner;
    std::wstring filter=u8toWRaw(saveFilterText());
    ofn.lpstrFilter=filter.c_str();
    ofn.nFilterIndex=1;
    ofn.lpstrFile=buf;
    ofn.nMaxFile=(DWORD)(sizeof(buf)/sizeof(buf[0]));
    ofn.lpstrTitle=L"导出模型（可改文件名与格式）";
    ofn.Flags=OFN_OVERWRITEPROMPT|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_EXPLORER;
    // 不设 lpstrDefExt：由用户输入的扩展名 / 所选过滤器决定，避免覆盖用户的 .obj
    if(!GetSaveFileNameW(&ofn)) return "";
    std::string path=wToU8(buf);
    if(!hasExt(path)) {
        // 后缀表来自 mesh_io 的同一张表，新增导出格式后此处自动跟随
        std::vector<std::string> exts=saveFilterDefaultExtensions();
        int i=(int)ofn.nFilterIndex-1;
        if (exts.empty()) exts.push_back("stl");
        if (i<0 || i>=(int)exts.size()) i=0;
        path += "."+exts[i];
    }
    return path;
}

#else
void setDialogOwner(void*) {}
std::vector<std::string> pickOpenModels() { return {}; }
std::string pickSavePath(const std::string&) { return ""; }
#endif
