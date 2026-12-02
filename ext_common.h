#pragma once
#include "mesh.h"
#include <map>
#include <string>
#include <vector>

// 新格式（FBX / DAE / STEP / USDZ / VDB）共用的轻量工具。
// 只依赖 zlib（FBX 压缩数组 / ZIP / OpenVDB 压缩体素）与项目自身的 Vec3。
namespace ext {

std::string trim(const std::string& s);
std::vector<std::string> split(const std::string& s, char sep);
std::string lower(std::string s);

// zlib 解压。raw=true 对应 ZIP deflate(-15)，raw=false 对应 zlib 包裹格式。
bool inflateData(const unsigned char* src, size_t n, std::vector<unsigned char>& out,
                 bool raw, std::string* err);

// 极简 XML 树：属性 + 文本 + 子节点，够 COLLADA / USD 使用。
struct XmlNode {
    std::string name;
    std::map<std::string, std::string> attr;
    std::string text;
    std::vector<XmlNode> children;

    const XmlNode* find(const std::string& childName) const {
        for (size_t i=0;i<children.size();++i)
            if (children[i].name==childName) return &children[i];
        return 0;
    }
    void collect(const std::string& childName, std::vector<const XmlNode*>& out) const {
        for (size_t i=0;i<children.size();++i) {
            if (children[i].name==childName) out.push_back(&children[i]);
            children[i].collect(childName, out);
        }
    }
    std::string attrOr(const std::string& key, const std::string& def=std::string()) const {
        std::map<std::string,std::string>::const_iterator it=attr.find(key);
        return it==attr.end()?def:it->second;
    }
};
// root.name 为空，顶层节点放在 root.children；忽略注释 / CDATA 作为文本处理。
bool parseXML(const std::string& s, XmlNode& root, std::string* err);
std::string nodeText(const XmlNode* n);

// ZIP 容器（USDZ）：只解 store(0) 与 deflate(8)，从中央目录枚举。
struct ZipEntry {
    std::string name;
    std::vector<unsigned char> data;
    bool isDir;
    ZipEntry(): isDir(false) {}
};
bool readZipBytes(const std::vector<unsigned char>& bytes,
                  std::vector<ZipEntry>& out, std::string* err);
bool readZipFile(const std::string& path, std::vector<ZipEntry>& out, std::string* err);
// CRC32（IEEE 802.3）与 ZIP Store 写出：USDZ 规范要求不压缩、每个文件数据 64 字节对齐。
uint32_t crc32Bytes(const unsigned char* data, size_t n);
bool writeZipStore(const std::string& path, const std::vector<ZipEntry>& entries,
                   std::string* err);

// 把空间多边形（可非凸）投影到最佳拟合平面后耳切三角化；
// 失败时退化为 fan。out 内是 pts 的零基索引三元组。
void triangulatePolygon(const std::vector<Vec3>& pts, std::vector<int>& out);

} // namespace ext
