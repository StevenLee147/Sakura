#include "window.h"
#include "input.h"
#include "config.h"
#include "utils/logger.h"
#include <SDL3_image/SDL_image.h>
#include <algorithm>

namespace sakura::core
{

Window::Window() = default;

Window::~Window()
{
    Destroy();
}

bool Window::Create(const std::string& title, int width, int height)
{
    if (m_window)
    {
        LOG_WARN("Window::Create 调用时窗口已存在，先销毁旧窗口");
        Destroy();
    }

    m_window = SDL_CreateWindow(
        title.c_str(),
        width, height,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY
    );

    if (!m_window)
    {
        LOG_ERROR("SDL_CreateWindow 失败: {}", SDL_GetError());
        return false;
    }

    m_fullscreen  = false;
    m_displayMode = WindowDisplayMode::Windowed;
    UpdateSize();
    if (auto* icon = IMG_Load("resources/images/app_icon.png"))
    {
        SDL_SetWindowIcon(m_window, icon);
        SDL_DestroySurface(icon);
    }
    SDL_SetWindowMinimumSize(m_window, 960, 540);
    LOG_INFO("窗口 \"{}\" 创建成功 (物理 {}x{}, 逻辑 {}x{}, DPI缩放 {:.2f})",
        title, m_width, m_height, GetLogicalWidth(), GetLogicalHeight(), m_displayScale);
    return true;
}

void Window::Destroy()
{
    if (m_window)
    {
        SDL_DestroyWindow(m_window);
        m_window      = nullptr;
        m_fullscreen  = false;
        m_displayMode = WindowDisplayMode::Windowed;
        LOG_DEBUG("窗口已销毁");
    }
}

void Window::ToggleFullscreen()
{
    SetFullscreen(!m_fullscreen);
}

void Window::SetFullscreen(bool fullscreen)
{
    if (!m_window)
    {
        LOG_WARN("Window::SetFullscreen: 窗口无效");
        return;
    }

    SetWindowDisplayMode(fullscreen
        ? WindowDisplayMode::BorderlessDesktop
        : WindowDisplayMode::Windowed);

    auto& cfg = Config::GetInstance();
    cfg.Set(ConfigKeys::kFullscreen, m_fullscreen);
    cfg.Set(ConfigKeys::kWindowMode, std::string(m_fullscreen ? "borderless" : "windowed"));
}

void Window::SetWindowDisplayMode(WindowDisplayMode mode)
{
    if (!m_window)
    {
        LOG_WARN("Window::SetWindowDisplayMode: 窗口无效");
        return;
    }

    switch (mode)
    {
        case WindowDisplayMode::Windowed:
        {
            if (!SDL_SetWindowFullscreen(m_window, false))
            {
                LOG_ERROR("SDL_SetWindowFullscreen(false) 失败: {}", SDL_GetError());
                return;
            }
            if (!SDL_SetWindowBordered(m_window, true))
            {
                LOG_WARN("SDL_SetWindowBordered(true) 失败: {}", SDL_GetError());
            }
            m_fullscreen  = false;
            m_displayMode = WindowDisplayMode::Windowed;
            break;
        }
        case WindowDisplayMode::BorderlessDesktop:
        {
            if (!SDL_SetWindowFullscreenMode(m_window, nullptr))
            {
                LOG_WARN("SDL_SetWindowFullscreenMode(nullptr) 失败: {}", SDL_GetError());
            }
            if (!SDL_SetWindowFullscreen(m_window, true))
            {
                LOG_ERROR("SDL_SetWindowFullscreen(true) 失败: {}", SDL_GetError());
                return;
            }
            m_fullscreen  = true;
            m_displayMode = WindowDisplayMode::BorderlessDesktop;
            break;
        }
        case WindowDisplayMode::ExclusiveFullscreen:
        {
            const SDL_DisplayID displayId = SDL_GetDisplayForWindow(m_window);
            const SDL_DisplayMode* desktopMode = (displayId != 0)
                ? SDL_GetDesktopDisplayMode(displayId)
                : nullptr;
            if (!SDL_SetWindowFullscreenMode(m_window, desktopMode) && desktopMode != nullptr)
            {
                LOG_WARN("SDL_SetWindowFullscreenMode(desktopMode) 失败，回退无边框模式: {}", SDL_GetError());
                SDL_SetWindowFullscreenMode(m_window, nullptr);
            }
            if (!SDL_SetWindowFullscreen(m_window, true))
            {
                LOG_ERROR("SDL_SetWindowFullscreen(true) 失败: {}", SDL_GetError());
                return;
            }
            m_fullscreen  = true;
            m_displayMode = WindowDisplayMode::ExclusiveFullscreen;
            break;
        }
    }

    UpdateSize();
    LOG_INFO("窗口显示模式切换: mode={} fullscreen={} (物理 {}x{}, 逻辑 {}x{}, DPI缩放 {:.2f})",
        static_cast<int>(m_displayMode), m_fullscreen ? "开启" : "关闭",
        m_width, m_height, GetLogicalWidth(), GetLogicalHeight(), m_displayScale);
}

DpiMetrics Window::GetDpiMetrics(float userUiScale) const noexcept
{
    return BuildDpiMetrics(
        GetLogicalWidth(),
        GetLogicalHeight(),
        std::max(1, m_width),
        std::max(1, m_height),
        m_displayScale,
        userUiScale);
}

bool Window::HandleEvent(const SDL_Event& event)
{
    switch (event.type)
    {
        case SDL_EVENT_WINDOW_RESIZED:
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
        {
            UpdateSize();
            LOG_DEBUG("窗口尺寸/DPI变化: 物理 {}x{}, 逻辑 {}x{}, scale={:.2f}",
                m_width, m_height, GetLogicalWidth(), GetLogicalHeight(), m_displayScale);
            return false; // 不消费，允许其他系统也收到
        }
        case SDL_EVENT_KEY_DOWN:
        {
            // F11 切换全屏（无边框桌面原生分辨率 <-> 窗口化）
            if (event.key.scancode == SDL_SCANCODE_F11 && !event.key.repeat)
            {
                ToggleFullscreen();
                return true;
            }
            break;
        }
        default:
            break;
    }
    return false;
}

void Window::UpdateSize()
{
    if (m_window)
    {
        SDL_GetWindowSizeInPixels(m_window, &m_width, &m_height);
        SDL_GetWindowSize(m_window, &m_logicalWidth, &m_logicalHeight);
        const float ds = SDL_GetWindowDisplayScale(m_window);
        m_displayScale = ds > 0.0f ? ds : 1.0f;
        Input::SetDpiMetrics(GetDpiMetrics(
            Config::GetInstance().Get<float>(ConfigKeys::kUiScale, 1.0f)));
    }
}

} // namespace sakura::core
