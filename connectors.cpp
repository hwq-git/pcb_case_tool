#include "connectors.h"
#include <cmath>
#include <cstdio>

namespace {

struct Def {
    const char* name;
    float w, h;
    bool round;   // 圆形面板（DC 座）
};

// 尺寸取常见面板开口标称值，实际装配再叠加 connector_tol
const Def kDefs[] = {
    {"usb_c",     9.0f,  3.3f, false},
    {"usb_a",    13.0f,  6.0f, false},
    {"micro_usb", 7.5f,  2.5f, false},
    {"mini_usb",  7.0f,  3.0f, false},
    {"hdmi",     15.0f,  6.5f, false},
    {"rj45",     16.0f, 14.0f, false},
    {"dc5521",    8.0f,  8.0f, true },
    {"db9",      20.0f,  8.0f, false},
};
const int kDefCount = (int)(sizeof(kDefs) / sizeof(kDefs[0]));

const Def* find(const std::string& name) {
    for (int i = 0; i < kDefCount; ++i)
        if (name == kDefs[i].name) return &kDefs[i];
    return 0;
}

}  // namespace

bool connectorSize(const std::string& name, float& w, float& h) {
    const Def* d = find(name);
    if (!d) return false;
    w = d->w; h = d->h;
    return true;
}

Profile connectorProfile(const std::string& name, float centerU, float centerV, float tol) {
    Profile p;
    const Def* d = find(name);
    if (!d) return p;
    if (tol < 0.0f) tol = 0.0f;
    const float hw = d->w * 0.5f + tol;
    const float hh = d->h * 0.5f + tol;

    if (d->round) {
        const int seg = 24;
        for (int i = 0; i < seg; ++i) {
            float a = 6.28318530718f * (float)i / (float)seg;
            p.pts.push_back(std::make_pair(centerU + hw * std::cos(a),
                                           centerV + hh * std::sin(a)));
        }
        return p;
    }

    // 圆角矩形：圆角半径随尺寸收缩，避免小开口被圆角吃光
    const float r = std::min(0.8f, std::min(hw, hh) * 0.35f);
    const int arcSeg = 4;
    const float corners[4][2] = {{1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}, {-1.0f, -1.0f}};
    for (int c = 0; c < 4; ++c) {
        const float cx = centerU + corners[c][0] * (hw - r);
        const float cz = centerV + corners[c][1] * (hh - r);
        // 逆时针：右下(-90°) -> 右上(0°) -> 左上(90°) -> 左下(180°)
        const float a0 = -1.5707963f + 1.5707963f * (float)c;
        for (int s = 0; s <= arcSeg; ++s) {
            float a = a0 + (3.14159265f * 0.5f) * (float)s / (float)arcSeg;
            p.pts.push_back(std::make_pair(cx + r * std::cos(a), cz + r * std::sin(a)));
        }
    }
    return p;
}

std::string connectorList() {
    std::string s;
    for (int i = 0; i < kDefCount; ++i) {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "%s%s(%.1f×%.1f)", i ? " / " : "",
                      kDefs[i].name, kDefs[i].w, kDefs[i].h);
        s += buf;
    }
    return s;
}
