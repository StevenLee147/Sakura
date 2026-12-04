#pragma once

#include "ui_base.h"
#include "scroll_layout_math.h"
#include "core/renderer.h"

#include <functional>

namespace sakura::ui
{

class ScrollPanel final : public UIBase
{
public:
    explicit ScrollPanel(sakura::core::NormRect viewportBounds = {});

    void SetViewportBounds(sakura::core::NormRect bounds);
    sakura::core::NormRect GetViewportBounds() const noexcept { return m_bounds; }

    void SetContentHeight(float normContentHeight);
    float GetContentHeight() const noexcept { return m_contentHeight; }

    float GetMaxScroll() const noexcept;
    float GetScrollOffset() const noexcept { return m_scrollOffset; }
    float GetScrollTarget() const noexcept { return m_scrollTarget; }

    void SetScrollTarget(float normOffset, bool snapImmediately = false);
    void ScrollBy(float normDelta);
    void EnsureVisible(sakura::core::NormRect localItemRect, float normPadding = 0.016f);

    void SetWheelStep(float normWheelStep) noexcept { m_wheelStep = normWheelStep; }
    void SetBottomSafePadding(float normPadding) noexcept;
    float GetBottomSafePadding() const noexcept { return m_bottomSafePadding; }
    void SetEdgeFadeHeight(float normFadeHeight) noexcept { m_edgeFadeHeight = normFadeHeight; }
    float GetEdgeFadeHeight() const noexcept { return m_edgeFadeHeight; }
    void SetReducedMotion(bool reducedMotion) noexcept
    {
        m_reducedMotion = reducedMotion;
        if (m_reducedMotion)
        {
            m_scrollOffset = m_scrollTarget;
        }
    }

    bool IsPointInsideViewport(float normX, float normY) const noexcept;
    bool IsScrollbarDragging() const noexcept { return m_draggingThumb; }
    bool HasScrollbar() const noexcept;

    void BeginClippedContent(sakura::core::Renderer& renderer) const;
    void EndClippedContent(sakura::core::Renderer& renderer) const;
    void RenderScrollbar(sakura::core::Renderer& renderer);
    void RenderOverlays(sakura::core::Renderer& renderer,
                        const std::function<void(sakura::core::Renderer&)>& drawOverlayFn = {}) const;

    void Update(float dt) override;
    void Render(sakura::core::Renderer& renderer) override;
    bool HandleEvent(const SDL_Event& event) override;

private:
    static sakura::core::NormPoint ResolvePointerNormPos(const SDL_Event& event) noexcept;
    LayoutRect ToViewportLayoutRect() const noexcept;
    LayoutRect GetTrackLayoutRect() const noexcept;
    LayoutRect GetThumbLayoutRect() const noexcept;

    float m_contentHeight     = 0.0f;
    float m_bottomSafePadding = 0.0f;
    float m_edgeFadeHeight    = 0.018f;
    float m_scrollOffset      = 0.0f;
    float m_scrollTarget      = 0.0f;
    float m_wheelStep         = 0.082f;
    float m_scrollbarWidth    = 0.008f;
    float m_minThumbHeight    = 0.048f;
    float m_dragGrabOffsetY   = 0.0f;
    float m_scrollbarGlowAnim = 0.0f;
    bool  m_reducedMotion     = false;
    bool  m_draggingThumb     = false;
    bool  m_thumbHovered      = false;
    bool  m_trackHovered      = false;
};

} // namespace sakura::ui
