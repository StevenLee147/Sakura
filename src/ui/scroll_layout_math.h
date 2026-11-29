#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

namespace sakura::ui
{

struct LayoutRect
{
    float x      = 0.0f;
    float y      = 0.0f;
    float width  = 0.0f;
    float height = 0.0f;

    constexpr bool IsEmpty() const noexcept { return width <= 0.0f || height <= 0.0f; }
    constexpr bool Contains(float px, float py) const noexcept
    {
        return !IsEmpty() && px >= x && px <= (x + width) && py >= y && py <= (y + height);
    }
};

LayoutRect IntersectLayoutRect(LayoutRect a, LayoutRect b) noexcept;
bool HasSignificantOverlap(LayoutRect a, LayoutRect b, float tolerance = 1e-4f) noexcept;
bool IsWithinUnitScreen(LayoutRect r, float tolerance = 1e-4f) noexcept;

class ClipRectStack
{
public:
    LayoutRect Push(LayoutRect rect);
    void Pop() noexcept;
    void Reset() noexcept;
    bool Empty() const noexcept { return m_stack.empty(); }
    std::size_t Depth() const noexcept { return m_stack.size(); }
    LayoutRect Current() const noexcept;

private:
    std::vector<LayoutRect> m_stack;
};

float ClampScrollOffset(float offset, float viewportHeight, float contentHeight) noexcept;
float StepSmoothScroll(float currentOffset, float targetOffset, float viewportHeight, float contentHeight, float dt, bool reducedMotion = false) noexcept;
LayoutRect ComputeScrollbarThumb(LayoutRect viewport, float contentHeight, float scrollOffset, float trackWidth = 0.008f, float minThumbHeight = 0.048f) noexcept;
float ScrollOffsetFromThumbDrag(LayoutRect viewport, float contentHeight, float thumbHeight, float pointerNormY, float grabOffsetNormY) noexcept;
float EnsureItemVisibleOffset(float currentTarget, float viewportHeight, float contentHeight, float itemLocalY, float itemHeight, float normPadding = 0.016f) noexcept;

bool MatchesSettingsQuery(std::string_view query,
                          std::string_view category,
                          std::string_view title,
                          std::string_view hint,
                          std::string_view keywords = {}) noexcept;

struct MenuHubLayout
{
    LayoutRect topBar;
    LayoutRect brandHeader;
    LayoutRect navColumn;
    LayoutRect liveHubOuter;
    LayoutRect seasonCard;
    LayoutRect dailyCard;
    LayoutRect marketCard;
    LayoutRect b30Card;
    LayoutRect footerBar;
};

MenuHubLayout ComputeMenuHubLayout(int screenW, int screenH) noexcept;

struct SelectScreenLayout
{
    LayoutRect topBar;
    LayoutRect filterBar;
    LayoutRect songListPanel;
    LayoutRect rightPanel;
    LayoutRect songBanner;
    LayoutRect diffStrip;
    LayoutRect rightTabStrip;
    LayoutRect rightTabContent;
    LayoutRect startButtonArea;
};

SelectScreenLayout ComputeSelectScreenLayout(int screenW, int screenH) noexcept;

} // namespace sakura::ui
