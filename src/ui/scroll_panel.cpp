#include "scroll_panel.h"
#include "core/input.h"

#include <algorithm>
#include <cmath>

namespace sakura::ui
{

namespace
{

uint8_t ScaleAlpha(float alphaValue, float opacity) noexcept
{
    const long clamped = std::clamp(std::lround(alphaValue * std::clamp(opacity, 0.0f, 1.0f)), 0L, 255L);
    return static_cast<uint8_t>(clamped);
}

float EffectiveContentHeight(float contentHeight, float bottomSafePadding) noexcept
{
    const float contH = std::isfinite(contentHeight) ? std::max(0.0f, contentHeight) : 0.0f;
    const float safeP = std::isfinite(bottomSafePadding) ? std::max(0.0f, bottomSafePadding) : 0.0f;
    return contH > 0.0f ? (contH + safeP) : 0.0f;
}

} // namespace

ScrollPanel::ScrollPanel(sakura::core::NormRect viewportBounds)
    : UIBase(viewportBounds)
{
}

void ScrollPanel::SetViewportBounds(sakura::core::NormRect bounds)
{
    m_bounds                = bounds;
    const float effContentH = EffectiveContentHeight(m_contentHeight, m_bottomSafePadding);
    m_scrollTarget          = ClampScrollOffset(m_scrollTarget, m_bounds.height, effContentH);
    m_scrollOffset          = ClampScrollOffset(m_scrollOffset, m_bounds.height, effContentH);
    if (!HasScrollbar())
    {
        m_draggingThumb = false;
        m_thumbHovered  = false;
        m_trackHovered  = false;
    }
}

void ScrollPanel::SetContentHeight(float normContentHeight)
{
    m_contentHeight         = std::isfinite(normContentHeight) ? std::max(0.0f, normContentHeight) : 0.0f;
    const float effContentH = EffectiveContentHeight(m_contentHeight, m_bottomSafePadding);
    m_scrollTarget          = ClampScrollOffset(m_scrollTarget, m_bounds.height, effContentH);
    m_scrollOffset          = ClampScrollOffset(m_scrollOffset, m_bounds.height, effContentH);
    if (!HasScrollbar())
    {
        m_draggingThumb = false;
        m_thumbHovered  = false;
        m_trackHovered  = false;
    }
}

void ScrollPanel::SetBottomSafePadding(float normPadding) noexcept
{
    m_bottomSafePadding     = std::isfinite(normPadding) ? std::max(0.0f, normPadding) : 0.0f;
    const float effContentH = EffectiveContentHeight(m_contentHeight, m_bottomSafePadding);
    m_scrollTarget          = ClampScrollOffset(m_scrollTarget, m_bounds.height, effContentH);
    m_scrollOffset          = ClampScrollOffset(m_scrollOffset, m_bounds.height, effContentH);
    if (!HasScrollbar())
    {
        m_draggingThumb = false;
        m_thumbHovered  = false;
        m_trackHovered  = false;
    }
}

float ScrollPanel::GetMaxScroll() const noexcept
{
    const float viewH = std::isfinite(m_bounds.height) ? std::max(0.0f, m_bounds.height) : 0.0f;
    const float contH = EffectiveContentHeight(m_contentHeight, m_bottomSafePadding);
    return std::max(0.0f, contH - viewH);
}

void ScrollPanel::SetScrollTarget(float normOffset, bool snapImmediately)
{
    const float effContentH = EffectiveContentHeight(m_contentHeight, m_bottomSafePadding);
    m_scrollTarget          = ClampScrollOffset(normOffset, m_bounds.height, effContentH);
    if (snapImmediately || m_reducedMotion)
    {
        m_scrollOffset = m_scrollTarget;
    }
}

void ScrollPanel::ScrollBy(float normDelta)
{
    if (!std::isfinite(normDelta))
    {
        return;
    }
    SetScrollTarget(m_scrollTarget + normDelta, m_reducedMotion); 
}

void ScrollPanel::EnsureVisible(sakura::core::NormRect localItemRect, float normPadding)
{
    const float effContentH = EffectiveContentHeight(m_contentHeight, m_bottomSafePadding);
    m_scrollTarget = EnsureItemVisibleOffset(
        m_scrollTarget,
        m_bounds.height,
        effContentH,
        localItemRect.y,
        localItemRect.height,
        normPadding);
    if (m_reducedMotion)
    {
        m_scrollOffset = m_scrollTarget;
    }
}

bool ScrollPanel::IsPointInsideViewport(float normX, float normY) const noexcept
{
    return ToViewportLayoutRect().Contains(normX, normY);
}

bool ScrollPanel::HasScrollbar() const noexcept
{
    const float effContentH = EffectiveContentHeight(m_contentHeight, m_bottomSafePadding);
    return m_bounds.width > 0.0f &&
           m_bounds.height > 0.0f &&
           (effContentH > m_bounds.height + 1e-5f);
}

void ScrollPanel::BeginClippedContent(sakura::core::Renderer& renderer) const
{
    renderer.PushClipRect(m_bounds);
}

void ScrollPanel::EndClippedContent(sakura::core::Renderer& renderer) const
{
    if (m_isVisible && m_bounds.width > 0.0f && m_bounds.height > 0.0f &&
        std::isfinite(m_edgeFadeHeight) && m_edgeFadeHeight > 0.0f)
    {
        const float fadeH = std::min(m_edgeFadeHeight, m_bounds.height * 0.5f);
        if (fadeH > 0.0f)
        {
            if (m_scrollOffset > 0.002f)
            {
                renderer.DrawGradientRect(
                    { m_bounds.x, m_bounds.y, m_bounds.width, fadeH },
                    { 10, 14, 26, ScaleAlpha(175.0f, m_opacity) },
                    { 10, 14, 26, ScaleAlpha(175.0f, m_opacity) },
                    { 10, 14, 26, 0 },
                    { 10, 14, 26, 0 });
            }
            if (m_scrollOffset + 0.002f < GetMaxScroll())
            {
                renderer.DrawGradientRect(
                    { m_bounds.x, m_bounds.y + m_bounds.height - fadeH, m_bounds.width, fadeH },
                    { 10, 14, 26, 0 },
                    { 10, 14, 26, 0 },
                    { 10, 14, 26, ScaleAlpha(185.0f, m_opacity) },
                    { 10, 14, 26, ScaleAlpha(185.0f, m_opacity) });
            }
        }
    }
    renderer.PopClipRect();
}

void ScrollPanel::RenderScrollbar(sakura::core::Renderer& renderer)
{
    if (!m_isVisible || !HasScrollbar())
    {
        return;
    }

    const LayoutRect thumb = GetThumbLayoutRect();
    if (thumb.IsEmpty())
    {
        return;
    }

    const float glow = std::clamp(m_scrollbarGlowAnim, 0.0f, 1.0f);
    const sakura::core::NormRect trackRect{ thumb.x, m_bounds.y, thumb.width, m_bounds.height };
    const sakura::core::NormRect thumbRect{ thumb.x, thumb.y, thumb.width, thumb.height };
    const float cornerRadius = thumb.width * 0.5f;

    // Moonlit glass scrollbar track
    const sakura::core::Color trackTop{ 14, 18, 34, ScaleAlpha(142.0f + 24.0f * glow, m_opacity) };
    const sakura::core::Color trackBot{ 22, 28, 50, ScaleAlpha(162.0f + 24.0f * glow, m_opacity) };
    renderer.DrawRoundedGradientRect(trackRect, cornerRadius, trackTop, trackTop, trackBot, trackBot, 8, true);
    renderer.DrawRoundedRectOutlineGradient(
        trackRect,
        cornerRadius,
        sakura::core::Color{ 196, 178, 224, ScaleAlpha(58.0f + 28.0f * glow, m_opacity) },
        sakura::core::Color{ 138, 148, 192, ScaleAlpha(36.0f + 20.0f * glow, m_opacity) },
        0.0008f,
        8);

    // Luminous sakura-to-gold thumb with hover/drag aura
    if (glow > 0.01f)
    {
        renderer.DrawSoftShadow(
            thumbRect,
            cornerRadius,
            0.0045f + 0.0035f * glow,
            sakura::core::Color{ 246, 178, 206, ScaleAlpha(72.0f * glow, m_opacity) },
            0.0f,
            8);
    }

    const sakura::core::Color thumbTop{ 246, 178, 206, ScaleAlpha(206.0f + 46.0f * glow, m_opacity) };
    const sakura::core::Color thumbBot{ 250, 216, 157, ScaleAlpha(196.0f + 52.0f * glow, m_opacity) };
    renderer.DrawRoundedGradientRect(thumbRect, cornerRadius, thumbTop, thumbTop, thumbBot, thumbBot, 8, true);
    renderer.DrawRoundedRectOutlineGradient(
        thumbRect,
        cornerRadius,
        sakura::core::Color{ 255, 242, 248, ScaleAlpha(165.0f + 80.0f * glow, m_opacity) },
        sakura::core::Color{ 250, 216, 157, ScaleAlpha(125.0f + 70.0f * glow, m_opacity) },
        0.0010f,
        8);
}

void ScrollPanel::RenderOverlays(sakura::core::Renderer& renderer,
                                 const std::function<void(sakura::core::Renderer&)>& drawOverlayFn) const
{
    if (!m_isVisible || !drawOverlayFn)
    {
        return;
    }
    drawOverlayFn(renderer);
}

void ScrollPanel::Update(float dt)
{
    if (!m_isVisible)
    {
        return;
    }

    const float effContentH = EffectiveContentHeight(m_contentHeight, m_bottomSafePadding);
    m_scrollOffset = StepSmoothScroll(
        m_scrollOffset,
        m_scrollTarget,
        m_bounds.height,
        effContentH,
        dt,
        m_reducedMotion);

    const float glowTarget = (m_draggingThumb || m_thumbHovered || m_trackHovered) ? 1.0f : 0.0f;
    if (m_reducedMotion || !std::isfinite(dt) || dt <= 0.0f)
    {
        m_scrollbarGlowAnim = glowTarget;
    }
    else
    {
        const float alpha = std::clamp(dt * 12.0f, 0.0f, 1.0f);
        m_scrollbarGlowAnim = std::clamp(m_scrollbarGlowAnim + (glowTarget - m_scrollbarGlowAnim) * alpha, 0.0f, 1.0f);
    }
}

void ScrollPanel::Render(sakura::core::Renderer& renderer)
{
    if (!m_isVisible)
    {
        return;
    }
    BeginClippedContent(renderer);
    EndClippedContent(renderer);
    RenderScrollbar(renderer);
}

bool ScrollPanel::HandleEvent(const SDL_Event& event)
{
    if (!m_isVisible || !m_isEnabled)
    {
        return false;
    }

    switch (event.type)
    {
        case SDL_EVENT_MOUSE_BUTTON_UP:
        {
            if (event.button.button == SDL_BUTTON_LEFT && m_draggingThumb)
            {
                m_draggingThumb = false;
                const sakura::core::NormPoint pt = ResolvePointerNormPos(event);
                m_trackHovered = HasScrollbar() && GetTrackLayoutRect().Contains(pt.x, pt.y);
                m_thumbHovered = HasScrollbar() && GetThumbLayoutRect().Contains(pt.x, pt.y);
                return true;
            }
            break;
        }

        case SDL_EVENT_MOUSE_MOTION:
        {
            const sakura::core::NormPoint pt = ResolvePointerNormPos(event);
            if (HasScrollbar())
            {
                m_trackHovered = GetTrackLayoutRect().Contains(pt.x, pt.y);
                m_thumbHovered = GetThumbLayoutRect().Contains(pt.x, pt.y);
            }
            else
            {
                m_trackHovered = false;
                m_thumbHovered = false;
            }

            if (m_draggingThumb)
            {
                if (HasScrollbar())
                {
                    const LayoutRect vp     = ToViewportLayoutRect();
                    const LayoutRect thumb  = GetThumbLayoutRect();
                    const float effContentH = EffectiveContentHeight(m_contentHeight, m_bottomSafePadding);
                    const float newOffset   = ScrollOffsetFromThumbDrag(
                        vp,
                        effContentH,
                        thumb.height,
                        pt.y,
                        m_dragGrabOffsetY);
                    SetScrollTarget(newOffset, true);
                }
                return true;
            }
            break;
        }

        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        {
            if (event.button.button != SDL_BUTTON_LEFT)
            {
                break;
            }

            const sakura::core::NormPoint pt = ResolvePointerNormPos(event);
            if (HasScrollbar() && GetTrackLayoutRect().Contains(pt.x, pt.y))
            {
                const LayoutRect thumb = GetThumbLayoutRect();
                if (thumb.Contains(pt.x, pt.y))
                {
                    m_draggingThumb   = true;
                    m_thumbHovered    = true;
                    m_trackHovered    = true;
                    m_dragGrabOffsetY = pt.y - thumb.y;
                    return true;
                }

                // Track click above/below thumb performs a page jump
                const float pageStep = std::max(m_wheelStep, m_bounds.height * 0.85f);
                if (pt.y < thumb.y)
                {
                    ScrollBy(-pageStep);
                }
                else
                {
                    ScrollBy(pageStep);
                }
                return true;
            }
            break;
        }

        case SDL_EVENT_MOUSE_WHEEL:
        {
            const sakura::core::NormPoint pt = ResolvePointerNormPos(event);
            if (!IsPointInsideViewport(pt.x, pt.y) || !HasScrollbar())
            {
                return false;
            }
            if (std::abs(event.wheel.y) <= 1e-6f)
            {
                return false;
            }

            const float step = std::max(0.004f, m_wheelStep);
            ScrollBy(-event.wheel.y * step);
            return true;
        }

        default:
            break;
    }

    return false;
}

sakura::core::NormPoint ScrollPanel::ResolvePointerNormPos(const SDL_Event& event) noexcept
{
    float rawX   = 0.0f;
    float rawY   = 0.0f;
    bool  hasRaw = false;

    switch (event.type)
    {
        case SDL_EVENT_MOUSE_WHEEL:
            rawX   = event.wheel.mouse_x;
            rawY   = event.wheel.mouse_y;
            hasRaw = true;
            break;
        case SDL_EVENT_MOUSE_MOTION:
            rawX   = event.motion.x;
            rawY   = event.motion.y;
            hasRaw = true;
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            rawX   = event.button.x;
            rawY   = event.button.y;
            hasRaw = true;
            break;
        default:
            break;
    }

    if (hasRaw)
    {
        if (SDL_Window* win = SDL_GetWindowFromEvent(&event))
        {
            if (SDL_Renderer* sdlRenderer = SDL_GetRenderer(win))
            {
                float rx = rawX;
                float ry = rawY;
                SDL_RenderCoordinatesFromWindow(sdlRenderer, rawX, rawY, &rx, &ry);
                int outW = 0;
                int outH = 0;
                if (SDL_GetCurrentRenderOutputSize(sdlRenderer, &outW, &outH) && outW > 0 && outH > 0)
                {
                    return { rx / static_cast<float>(outW), ry / static_cast<float>(outH) };
                }
            }

            int winW = 0;
            int winH = 0;
            if (SDL_GetWindowSize(win, &winW, &winH) && winW > 0 && winH > 0)
            {
                return { rawX / static_cast<float>(winW), rawY / static_cast<float>(winH) };
            }
        }
    }

    const auto [ix, iy] = sakura::core::Input::GetMousePosition();
    if (ix != 0.0f || iy != 0.0f)
    {
        return { ix, iy };
    }

    if (hasRaw && rawX >= 0.0f && rawX <= 1.0f && rawY >= 0.0f && rawY <= 1.0f)
    {
        return { rawX, rawY };
    }

    return { ix, iy };
}

LayoutRect ScrollPanel::ToViewportLayoutRect() const noexcept
{
    return LayoutRect{ m_bounds.x, m_bounds.y, m_bounds.width, m_bounds.height };
}

LayoutRect ScrollPanel::GetTrackLayoutRect() const noexcept
{
    if (!HasScrollbar())
    {
        return LayoutRect{};
    }
    const float w = std::clamp(m_scrollbarWidth, 0.001f, m_bounds.width);
    return LayoutRect{ m_bounds.x + m_bounds.width - w, m_bounds.y, w, m_bounds.height };
}

LayoutRect ScrollPanel::GetThumbLayoutRect() const noexcept
{
    return ComputeScrollbarThumb(
        ToViewportLayoutRect(),
        EffectiveContentHeight(m_contentHeight, m_bottomSafePadding),
        m_scrollOffset,
        m_scrollbarWidth,
        m_minThumbHeight);
}

} // namespace sakura::ui
