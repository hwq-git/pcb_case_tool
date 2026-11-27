#pragma once
#include <string>
#include <vector>
#include <cstdint>

// 窗口内文字 HUD：Windows GDI 生成文字位图 -> OpenGL 纹理 -> 屏幕空间 quad。
// 不需要字体文件、不需要 ImGui，中文/任意路径都能显示。
// 只对 Windows 生效（本项目工具链就是 MinGW UCRT64）；其他平台退化为空实现。

enum class MsgKind { Info, Ok, Warn, Err };

class Hud {
public:
    bool init();
    void shutdown();

    void setInfo(const std::string& s);   // 顶部左侧：模式 / 文件 / 面数
    void setHint(const std::string& s);   // 顶部右侧：快捷键摘要
    void addMessage(const std::string& s, MsgKind kind);  // 底部消息历史
    void setHelp(bool on);
    bool helpVisible() const { return m_help; }
    void toggleHelp() { setHelp(!m_help); }

    // 每帧在 3D 绘制完成后调用；fbW/fbH 为 framebuffer 像素尺寸
    void render(int fbW, int fbH);

private:
    struct Panel {
        uint32_t tex=0;
        int x=0,y=0,w=0,h=0;
        bool visible=true;
    };
    void rebuild(int fbW,int fbH);

    std::string m_info, m_hint;
    struct Msg { std::string text; MsgKind kind; };
    std::vector<Msg> m_msgs;
    bool m_help=false;
    bool m_dirty=true;
    int  m_lastW=0, m_lastH=0;
    uint32_t m_prog=0, m_vao=0, m_vbo=0;
    Panel m_top, m_bottom, m_helpPanel;
};
