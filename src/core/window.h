#pragma once

#include <SDL3/SDL.h>
#include "core/dpi_scale.h"
#include <string>

namespace sakura::core
{

// 封装 SDL_Window，提供窗口生命周期管理与全屏切换
class Window
{
public:
    Window();
    ~Window();

    // 不允许拷贝
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    // 创建窗口，返回是否成功
    bool Create(const std::string& title, int width, int height);

    // 销毁窗口
    void Destroy();

    // 切换全屏/窗口模式
    void ToggleFullscreen();

    // 设置全屏状态 / 三态窗口模式
    void SetFullscreen(bool fullscreen);
    void SetWindowDisplayMode(WindowDisplayMode mode);
    WindowDisplayMode GetWindowDisplayMode() const noexcept { return m_displayMode; }

    // 处理窗口相关事件（尺寸变化、DPI 变化、全屏热键等）
    // 返回 true 表示事件被消费
    bool HandleEvent(const SDL_Event& event);

    // 当前窗口物理渲染像素宽高
    int GetWidth()  const { return m_width; }
    int GetHeight() const { return m_height; }

    // 当前窗口逻辑坐标宽高（供 SDL 鼠标事件归一化）
    int GetLogicalWidth()  const noexcept { return m_logicalWidth > 0 ? m_logicalWidth : m_width; }
    int GetLogicalHeight() const noexcept { return m_logicalHeight > 0 ? m_logicalHeight : m_height; }
    float GetDisplayScale() const noexcept { return m_displayScale; }
    DpiMetrics GetDpiMetrics(float userUiScale = 1.0f) const noexcept;

    // 是否处于全屏模式
    bool IsFullscreen() const { return m_fullscreen; }

    // 原生 SDL_Window 指针
    SDL_Window* GetSDLWindow() const { return m_window; }

    // 是否有效（已创建）
    bool IsValid() const { return m_window != nullptr; }

private:
    void UpdateSize();

    SDL_Window*       m_window        = nullptr;
    int               m_width         = 0;
    int               m_height        = 0;
    int               m_logicalWidth  = 0;
    int               m_logicalHeight = 0;
    float             m_displayScale  = 1.0f;
    bool              m_fullscreen    = false;
    WindowDisplayMode m_displayMode   = WindowDisplayMode::Windowed;
};

} // namespace sakura::core
