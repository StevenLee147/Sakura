#include "scroll_layout_math.h"

#include <algorithm>
#include <cmath>

namespace sakura::ui
{

namespace
{

constexpr bool IsAsciiWhitespace(unsigned char c) noexcept
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

constexpr unsigned char FoldAsciiLower(unsigned char c) noexcept
{
    return (c >= 'A' && c <= 'Z') ? static_cast<unsigned char>(c + ('a' - 'A')) : c;
}

bool ContainsCaseInsensitiveAscii(std::string_view haystack, std::string_view needle) noexcept
{
    if (needle.empty())
    {
        return true;
    }
    if (needle.size() > haystack.size())
    {
        return false;
    }

    const std::size_t limit = haystack.size() - needle.size();
    for (std::size_t i = 0; i <= limit; ++i)
    {
        bool match = true;
        for (std::size_t j = 0; j < needle.size(); ++j)
        {
            const unsigned char hc = FoldAsciiLower(static_cast<unsigned char>(haystack[i + j]));
            const unsigned char nc = FoldAsciiLower(static_cast<unsigned char>(needle[j]));
            if (hc != nc)
            {
                match = false;
                break;
            }
        }
        if (match)
        {
            return true;
        }
    }
    return false;
}

struct HorizontalBand
{
    float offsetX = 0.0f;
    float scaleX  = 1.0f;

    constexpr LayoutRect Map(LayoutRect r) const noexcept
    {
        return LayoutRect{
            offsetX + r.x * scaleX,
            r.y,
            r.width * scaleX,
            r.height
        };
    }
};

HorizontalBand ComputeUltrawideBand(int screenW, int screenH) noexcept
{
    const LayoutRect safeVp = ComputeSafeAspectViewport(screenW, screenH);
    return HorizontalBand{ safeVp.x, safeVp.width };
}

} // namespace

LayoutRect IntersectLayoutRect(LayoutRect a, LayoutRect b) noexcept
{
    if (!std::isfinite(a.x) || !std::isfinite(a.y) || !std::isfinite(a.width) || !std::isfinite(a.height) ||
        !std::isfinite(b.x) || !std::isfinite(b.y) || !std::isfinite(b.width) || !std::isfinite(b.height))
    {
        return LayoutRect{ 0.0f, 0.0f, 0.0f, 0.0f };
    }
    if (a.IsEmpty() || b.IsEmpty())
    {
        return LayoutRect{ std::max(a.x, b.x), std::max(a.y, b.y), 0.0f, 0.0f };
    }

    const float x0 = std::max(a.x, b.x);
    const float y0 = std::max(a.y, b.y);
    const float x1 = std::min(a.x + a.width, b.x + b.width);
    const float y1 = std::min(a.y + a.height, b.y + b.height);
    if (x1 <= x0 || y1 <= y0)
    {
        return LayoutRect{ x0, y0, 0.0f, 0.0f };
    }
    return LayoutRect{ x0, y0, x1 - x0, y1 - y0 };
}

bool HasSignificantOverlap(LayoutRect a, LayoutRect b, float tolerance) noexcept
{
    const LayoutRect inter = IntersectLayoutRect(a, b);
    const float tol = std::isfinite(tolerance) ? std::max(0.0f, tolerance) : 0.0f;
    return inter.width > tol && inter.height > tol;
}

bool IsWithinUnitScreen(LayoutRect r, float tolerance) noexcept
{
    if (!std::isfinite(r.x) || !std::isfinite(r.y) ||
        !std::isfinite(r.width) || !std::isfinite(r.height) ||
        r.IsEmpty())
    {
        return false;
    }
    const float tol = std::isfinite(tolerance) ? std::max(0.0f, tolerance) : 0.0f;
    return r.x >= -tol &&
           r.y >= -tol &&
           (r.x + r.width) <= (1.0f + tol) &&
           (r.y + r.height) <= (1.0f + tol);
}

LayoutRect ClipRectStack::Push(LayoutRect rect)
{
    const LayoutRect unitScreen{ 0.0f, 0.0f, 1.0f, 1.0f };
    LayoutRect clipped = IntersectLayoutRect(rect, unitScreen);
    if (!m_stack.empty())
    {
        clipped = IntersectLayoutRect(m_stack.back(), clipped);
    }
    m_stack.push_back(clipped);
    return clipped;
}

void ClipRectStack::Pop() noexcept
{
    if (!m_stack.empty())
    {
        m_stack.pop_back();
    }
}

void ClipRectStack::Reset() noexcept
{
    m_stack.clear();
}

LayoutRect ClipRectStack::Current() const noexcept
{
    if (m_stack.empty())
    {
        return LayoutRect{ 0.0f, 0.0f, 1.0f, 1.0f };
    }
    return m_stack.back();
}

float ClampScrollOffset(float offset, float viewportHeight, float contentHeight) noexcept
{
    if (!std::isfinite(offset))
    {
        return 0.0f;
    }
    const float viewH = std::isfinite(viewportHeight) ? std::max(0.0f, viewportHeight) : 0.0f;
    const float contH = std::isfinite(contentHeight) ? std::max(0.0f, contentHeight) : 0.0f;
    const float maxOffset = std::max(0.0f, contH - viewH);
    return std::clamp(offset, 0.0f, maxOffset);
}

float StepSmoothScroll(float currentOffset,
                       float targetOffset,
                       float viewportHeight,
                       float contentHeight,
                       float dt,
                       bool reducedMotion) noexcept
{
    const float clampedTarget  = ClampScrollOffset(targetOffset, viewportHeight, contentHeight);
    const float clampedCurrent = ClampScrollOffset(currentOffset, viewportHeight, contentHeight);

    if (reducedMotion)
    {
        return clampedTarget;
    }
    if (!std::isfinite(dt) || dt <= 0.0f)
    {
        return clampedCurrent;
    }

    const float diff = clampedTarget - clampedCurrent;
    if (std::abs(diff) <= 1e-4f)
    {
        return clampedTarget;
    }

    constexpr float kSmoothRate = 18.0f;
    const float alpha = std::clamp(1.0f - std::exp(-kSmoothRate * dt), 0.0f, 1.0f);
    const float next  = clampedCurrent + diff * alpha;
    if (std::abs(clampedTarget - next) <= 1e-4f)
    {
        return clampedTarget;
    }
    return ClampScrollOffset(next, viewportHeight, contentHeight);
}

LayoutRect ComputeScrollbarThumb(LayoutRect viewport,
                                 float contentHeight,
                                 float scrollOffset,
                                 float trackWidth,
                                 float minThumbHeight) noexcept
{
    if (viewport.IsEmpty() || !std::isfinite(contentHeight) || contentHeight <= viewport.height + 1e-6f)
    {
        return LayoutRect{ viewport.x + std::max(0.0f, viewport.width), viewport.y, 0.0f, 0.0f };
    }

    const float safeTrackW = std::isfinite(trackWidth)
        ? std::clamp(trackWidth, 0.001f, viewport.width)
        : std::min(0.008f, viewport.width);
    const float safeMinThumbH = std::isfinite(minThumbHeight)
        ? std::clamp(minThumbHeight, 0.004f, viewport.height)
        : std::min(0.048f, viewport.height);

    const float ratio      = viewport.height / contentHeight;
    const float thumbH     = std::clamp(viewport.height * ratio, safeMinThumbH, viewport.height);
    const float maxScroll  = std::max(0.0f, contentHeight - viewport.height);
    const float clampedOff = ClampScrollOffset(scrollOffset, viewport.height, contentHeight);
    const float progress   = (maxScroll > 1e-6f) ? (clampedOff / maxScroll) : 0.0f;
    const float travel     = std::max(0.0f, viewport.height - thumbH);
    const float thumbX     = viewport.x + viewport.width - safeTrackW;
    const float thumbY     = viewport.y + progress * travel;

    return LayoutRect{ thumbX, thumbY, safeTrackW, thumbH };
}

float ScrollOffsetFromThumbDrag(LayoutRect viewport,
                                float contentHeight,
                                float thumbHeight,
                                float pointerNormY,
                                float grabOffsetNormY) noexcept
{
    if (viewport.IsEmpty() || !std::isfinite(contentHeight) || contentHeight <= viewport.height + 1e-6f)
    {
        return 0.0f;
    }
    if (!std::isfinite(pointerNormY))
    {
        return 0.0f;
    }

    const float safeGrab   = std::isfinite(grabOffsetNormY) ? grabOffsetNormY : 0.0f;
    const float safeThumbH = std::isfinite(thumbHeight)
        ? std::clamp(thumbHeight, 0.0f, viewport.height)
        : 0.0f;
    const float travel     = viewport.height - safeThumbH;
    const float maxScroll  = std::max(0.0f, contentHeight - viewport.height);
    if (travel <= 1e-6f)
    {
        return 0.0f;
    }

    const float desiredThumbTop = pointerNormY - safeGrab;
    const float progress = std::clamp((desiredThumbTop - viewport.y) / travel, 0.0f, 1.0f);
    return ClampScrollOffset(progress * maxScroll, viewport.height, contentHeight);
}

float EnsureItemVisibleOffset(float currentTarget,
                              float viewportHeight,
                              float contentHeight,
                              float itemLocalY,
                              float itemHeight,
                              float normPadding) noexcept
{
    float target = ClampScrollOffset(currentTarget, viewportHeight, contentHeight);
    if (!std::isfinite(viewportHeight) || !std::isfinite(contentHeight) ||
        viewportHeight <= 0.0f || contentHeight <= viewportHeight ||
        !std::isfinite(itemLocalY) || !std::isfinite(itemHeight))
    {
        return target;
    }

    const float safeItemH = std::max(0.0f, itemHeight);
    const float maxPad    = std::max(0.0f, (viewportHeight - safeItemH) * 0.5f);
    const float pad       = std::isfinite(normPadding) ? std::clamp(normPadding, 0.0f, maxPad) : 0.0f;

    const float desiredTop    = itemLocalY - pad;
    const float desiredBottom = itemLocalY + safeItemH + pad;

    if (desiredTop < target)
    {
        target = desiredTop;
    }
    else if (desiredBottom > target + viewportHeight)
    {
        target = desiredBottom - viewportHeight;
    }

    return ClampScrollOffset(target, viewportHeight, contentHeight);
}

bool MatchesSettingsQuery(std::string_view query,
                          std::string_view category,
                          std::string_view title,
                          std::string_view hint,
                          std::string_view keywords) noexcept
{
    std::size_t pos = 0;
    while (pos < query.size())
    {
        while (pos < query.size() && IsAsciiWhitespace(static_cast<unsigned char>(query[pos])))
        {
            ++pos;
        }
        if (pos >= query.size())
        {
            break;
        }

        const std::size_t start = pos;
        while (pos < query.size() && !IsAsciiWhitespace(static_cast<unsigned char>(query[pos])))
        {
            ++pos;
        }

        const std::string_view token = query.substr(start, pos - start);
        const bool matched =
            ContainsCaseInsensitiveAscii(category, token) ||
            ContainsCaseInsensitiveAscii(title, token) ||
            ContainsCaseInsensitiveAscii(hint, token) ||
            ContainsCaseInsensitiveAscii(keywords, token);
        if (!matched)
        {
            return false;
        }
    }
    return true;
}

MenuHubLayout ComputeMenuHubLayout(int screenW, int screenH) noexcept
{
    const HorizontalBand band = ComputeUltrawideBand(screenW, screenH);

    MenuHubLayout out{};
    out.topBar       = LayoutRect{ 0.0f, 0.0f, 1.0f, 0.044f };
    out.brandHeader  = band.Map(LayoutRect{ 0.065f, 0.125f, 0.320f, 0.195f });
    out.navColumn    = band.Map(LayoutRect{ 0.065f, 0.345f, 0.310f, 0.545f });
    out.footerBar    = band.Map(LayoutRect{ 0.065f, 0.915f, 0.310f, 0.050f });
    out.liveHubOuter = band.Map(LayoutRect{ 0.425f, 0.125f, 0.510f, 0.795f });

    // Subdivide liveHubOuter (y: 0.125..0.920) with >= 0.016f vertical gaps and strict inner padding
    constexpr float kInnerX     = 0.445f;
    constexpr float kInnerW     = 0.470f;
    out.seasonCard = band.Map(LayoutRect{ kInnerX, 0.183f, kInnerW, 0.180f }); // 0.183 .. 0.363
    out.dailyCard  = band.Map(LayoutRect{ kInnerX, 0.379f, kInnerW, 0.165f }); // 0.379 .. 0.544 (gap 0.016)
    out.marketCard = band.Map(LayoutRect{ kInnerX, 0.560f, kInnerW, 0.174f }); // 0.560 .. 0.734 (gap 0.016)
    out.b30Card    = band.Map(LayoutRect{ kInnerX, 0.750f, kInnerW, 0.150f }); // 0.750 .. 0.900 (gap 0.016)

    return out;
}

LayoutRect ComputeSafeAspectViewport(int screenW, int screenH, float maxAspect) noexcept
{
    if (screenW <= 0 || screenH <= 0)
    {
        return LayoutRect{ 0.0f, 0.0f, 1.0f, 1.0f };
    }

    const double safeMaxAspect = (std::isfinite(maxAspect) && maxAspect > 0.0f)
        ? static_cast<double>(maxAspect)
        : (18.5 / 9.0);
    const double aspect = static_cast<double>(screenW) / static_cast<double>(screenH);
    if (!std::isfinite(aspect) || aspect <= safeMaxAspect)
    {
        return LayoutRect{ 0.0f, 0.0f, 1.0f, 1.0f };
    }

    const double clampedWidth = std::clamp(safeMaxAspect / aspect, 0.05, 1.0);
    const float safeX         = static_cast<float>((1.0 - clampedWidth) * 0.5);
    const float safeW         = 1.0f - 2.0f * safeX;
    return LayoutRect{ safeX, 0.0f, safeW, 1.0f };
}

SelectScreenLayout ComputeSelectScreenLayout(int screenW, int screenH) noexcept
{
    const LayoutRect safeVp = ComputeSafeAspectViewport(screenW, screenH);
    const HorizontalBand band{ safeVp.x, safeVp.width };

    SelectScreenLayout out{};
    out.topBar        = LayoutRect{ 0.0f, 0.0f, 1.0f, 0.044f };

    // Left column (x: 0.035..0.485): 2-row compact filterBar + spacious songListPanel (height = 0.812 >= 0.78)
    constexpr float kLeftX = 0.035f;
    constexpr float kLeftW = 0.450f;
    out.filterBar     = band.Map(LayoutRect{ kLeftX, 0.048f, kLeftW, 0.078f }); // 0.048 .. 0.126
    out.sourceRow     = band.Map(LayoutRect{ 0.042f, 0.052f, 0.436f, 0.032f }); // 0.052 .. 0.084 (inside filterBar)
    out.searchRow     = band.Map(LayoutRect{ 0.042f, 0.090f, 0.436f, 0.032f }); // 0.090 .. 0.122 (inside filterBar, gap 0.006)
    out.songListPanel = band.Map(LayoutRect{ kLeftX, 0.134f, kLeftW, 0.812f }); // 0.134 .. 0.946 (gap 0.008)

    // Right column (x: 0.502..0.965, symmetric outer margin 0.035)
    out.rightPanel    = band.Map(LayoutRect{ 0.502f, 0.048f, 0.463f, 0.898f }); // 0.048 .. 0.946

    // Subdivide rightPanel cleanly with non-overlapping Y ranges
    constexpr float kInnerX       = 0.518f;
    constexpr float kInnerW       = 0.431f;
    out.songBanner      = band.Map(LayoutRect{ kInnerX, 0.062f, kInnerW, 0.184f }); // 0.062 .. 0.246
    out.diffStrip       = band.Map(LayoutRect{ kInnerX, 0.258f, kInnerW, 0.052f }); // 0.258 .. 0.310 (gap 0.012)
    out.rightTabStrip   = band.Map(LayoutRect{ kInnerX, 0.322f, kInnerW, 0.044f }); // 0.322 .. 0.366 (gap 0.012)
    out.rightTabContent = band.Map(LayoutRect{ kInnerX, 0.378f, kInnerW, 0.430f }); // 0.378 .. 0.808 (gap 0.012)
    out.startButtonArea = band.Map(LayoutRect{ 0.516f, 0.818f, 0.435f, 0.118f }); // 0.818 .. 0.936 (gap 0.010)
    out.secondaryDock   = band.Map(LayoutRect{ kInnerX, 0.820f, kInnerW, 0.044f }); // 0.820 .. 0.864 (inside startButtonArea)
    out.heroStartButton = band.Map(LayoutRect{ kInnerX, 0.872f, kInnerW, 0.062f }); // 0.872 .. 0.934 (inside startButtonArea, gap 0.008)

    return out;
}

} // namespace sakura::ui
