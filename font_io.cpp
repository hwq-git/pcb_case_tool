// 跨平台字体光栅化（stb_truetype）。独立编译单元，第三方源码不跟随项目告警。
#include "font_io.h"

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <vector>
#include <algorithm>

#define STB_TRUETYPE_IMPLEMENTATION
#include "third_party/stb/stb_truetype.h"

struct FontHandle {
    unsigned char* data = nullptr;
    size_t size = 0;
    int offset = 0;      // TTC 集合里的字体索引偏移
    stbtt_fontinfo info;
    float scale = 0.0f;  // 最近一次光栅化用到的 scale（缓存友好，可忽略）
};

// 探测系统 CJK 字体候选路径（按平台）。
std::string findSystemCJKFont() {
    const char* candidates[] = {
        // Windows
        "C:/Windows/Fonts/simhei.ttf",
        "C:/Windows/Fonts/msyh.ttc",
        "C:/Windows/Fonts/simsun.ttc",
        // Linux（文泉驿 / Noto / Droid / 思源）
        "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
        "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
        "/usr/share/fonts/truetype/arphic/uming.ttc",
        "/usr/share/fonts/opentype/source-han-sans/SourceHanSansSC-Regular.otf",
        // macOS
        "/System/Library/Fonts/PingFang.ttc",
        "/System/Library/Fonts/STHeiti Light.ttc",
    };
    for (const char* p : candidates) {
        std::FILE* f = std::fopen(p, "rb");
        if (f) { std::fclose(f); return p; }
    }
    return "";
}

FontHandle* fontLoad(const std::string& path) {
    std::string real = path;
    if (real.empty()) real = findSystemCJKFont();
    if (real.empty()) return nullptr;

    std::FILE* f = std::fopen(real.c_str(), "rb");
    if (!f) return nullptr;
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (n <= 0) { std::fclose(f); return nullptr; }

    FontHandle* h = new FontHandle();
    h->size = (size_t)n;
    h->data = (unsigned char*)std::malloc(h->size);
    if (!h->data || std::fread(h->data, 1, h->size, f) != h->size) {
        if (h->data) std::free(h->data);
        delete h;
        std::fclose(f);
        return nullptr;
    }
    std::fclose(f);

    h->offset = stbtt_GetFontOffsetForIndex(h->data, 0);
    if (!stbtt_InitFont(&h->info, h->data, h->offset)) {
        std::free(h->data);
        delete h;
        return nullptr;
    }
    return h;
}

void fontFree(FontHandle* f) {
    if (!f) return;
    if (f->data) std::free(f->data);
    delete f;
}

// 把 UTF-8 解码成 Unicode 码点序列。
static std::vector<unsigned int> utf8Decode(const std::string& s) {
    std::vector<unsigned int> cp;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        unsigned int u = 0;
        int extra = 0;
        if (c < 0x80) { u = c; extra = 0; }
        else if ((c & 0xE0) == 0xC0) { u = c & 0x1F; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { u = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { u = c & 0x07; extra = 3; }
        else { i++; continue; }  // 非法字节跳过
        if (i + extra >= s.size()) break;
        for (int k = 1; k <= extra; ++k)
            u = (u << 6) | ((unsigned char)s[i + k] & 0x3F);
        i += extra + 1;
        cp.push_back(u);
    }
    return cp;
}

// 光栅化一行文字到 RGBA 位图。用 stbtt 的像素级渲染（含抗锯齿）。
bool fontRasterizeLine(FontHandle* f, const std::string& utf8, int sizePx,
                       unsigned int color, bool bold, bool right,
                       int targetW, std::vector<unsigned char>& outRGBA,
                       int& outW, int& outH) {
    outW = outH = 0;
    if (!f) return false;

    std::vector<unsigned int> cp = utf8Decode(utf8);
    if (cp.empty()) return false;

    float scale = stbtt_ScaleForPixelHeight(&f->info, (float)sizePx);
    f->scale = scale;

    int ascent, descent, lineGap;
    stbtt_GetFontVMetrics(&f->info, &ascent, &descent, &lineGap);
    int baseline = (int)(ascent * scale);
    int lineH = (int)((ascent - descent + lineGap) * scale) + 2;
    if (lineH < 1) lineH = 1;

    // 先测每个字形宽度，算总宽
    std::vector<float> adv(cp.size());
    std::vector<int> xoff(cp.size());
    float totalW = 0.0f;
    for (size_t i = 0; i < cp.size(); ++i) {
        int ax = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&f->info, cp[i], &ax, &lsb);
        adv[i] = ax * scale;
        float kern = (i > 0) ? stbtt_GetCodepointKernAdvance(&f->info, cp[i - 1], cp[i]) * scale : 0.0f;
        xoff[i] = (int)totalW;
        totalW += adv[i] + kern;
    }

    int W = (int)(totalW + 0.5f) + 2;
    if (W < 1) W = 1;
    int H = lineH;

    // 分配 RGBA（初始透明）
    outRGBA.assign((size_t)W * H * 4, 0);

    float baseX = 0.0f;
    if (right && targetW > W) baseX = (float)(targetW - W);

    unsigned char r = (color >> 16) & 0xFF;
    unsigned char g = (color >> 8) & 0xFF;
    unsigned char b = color & 0xFF;

    // 逐字形光栅化（用单通道 alpha 缓冲再上色，得到抗锯齿 RGBA）
    std::vector<unsigned char> gbuf((size_t)W * H, 0);
    for (size_t i = 0; i < cp.size(); ++i) {
        int gid = stbtt_FindGlyphIndex(&f->info, cp[i]);
        if (gid == 0) continue;  // 缺字形跳过（会显示为空白）
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        stbtt_GetGlyphBitmapBox(&f->info, gid, scale, scale, &x0, &y0, &x1, &y1);
        int gw = x1 - x0, gh = y1 - y0;
        if (gw <= 0 || gh <= 0) continue;
        int px = (int)(baseX + xoff[i]) + x0;
        int py = baseline + y0;
        // 超出位图范围裁剪（换行前的长文本允许截断）
        if (px + gw > W) gw = W - px;
        if (gw <= 0) continue;
        std::vector<unsigned char> gpx((size_t)gw * gh, 0);
        stbtt_MakeGlyphBitmap(&f->info, gpx.data(), gw, gh, gw,
                              scale, scale, gid);
        for (int yy = 0; yy < gh; ++yy) {
            int dy = py + yy;
            if (dy < 0 || dy >= H) continue;
            for (int xx = 0; xx < gw; ++xx) {
                int dx = px + xx;
                if (dx < 0 || dx >= W) continue;
                unsigned char a = gpx[(size_t)yy * gw + xx];
                if (a == 0) continue;
                // 简化粗体：向 x+1 再描一次（可选）
                size_t o = ((size_t)dy * W + dx) * 4;
                unsigned char old = gbuf[(size_t)dy * W + dx];
                unsigned char na = (unsigned char)((a + old > 255) ? 255 : a + old);
                gbuf[(size_t)dy * W + dx] = na;
                // 粗体：右侧 +1 像素半强度
                if (bold && dx + 1 < W) {
                    size_t o2 = ((size_t)dy * W + dx + 1) * 4;
                    unsigned char oa = gbuf[(size_t)dy * W + dx + 1];
                    unsigned char half = (unsigned char)(a / 2);
                    gbuf[(size_t)dy * W + dx + 1] = (unsigned char)((oa + half > 255) ? 255 : oa + half);
                    (void)o2;
                }
                (void)o;
            }
        }
    }

    // alpha -> RGBA 上色
    for (size_t i = 0; i < (size_t)W * H; ++i) {
        unsigned char a = gbuf[i];
        unsigned char* p = &outRGBA[i * 4];
        p[0] = r; p[1] = g; p[2] = b; p[3] = a;
    }

    outW = W;
    outH = H;
    return true;
}
