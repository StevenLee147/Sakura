// tests/test_v450_ui_select_and_online_hub.cpp — v4.5.0 SelectScreenLayout & SafeAspectViewport geometry tests
// Pure C++20 cross-platform unit tests (zero SDL headers/dependencies; Windows MSVC & Linux GCC compatible)

#include "test_framework.h"

#include "ui/scroll_layout_math.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <utility>

using sakura::tests::Matchers::WithinAbs;
using sakura::ui::ComputeSafeAspectViewport;
using sakura::ui::ComputeSelectScreenLayout;
using sakura::ui::HasSignificantOverlap;
using sakura::ui::IsWithinUnitScreen;
using sakura::ui::LayoutRect;
using sakura::ui::SelectScreenLayout;

namespace
{

bool IsFiniteRect(const LayoutRect& r) noexcept
{
    return std::isfinite(r.x) && std::isfinite(r.y) &&
           std::isfinite(r.width) && std::isfinite(r.height);
}

bool IsContainedWithin(const LayoutRect& child, const LayoutRect& parent, float tolerance = 1e-4f) noexcept
{
    if (!IsFiniteRect(child) || !IsFiniteRect(parent) || child.IsEmpty() || parent.IsEmpty())
    {
        return false;
    }
    return child.x >= parent.x - tolerance &&
           child.y >= parent.y - tolerance &&
           (child.x + child.width) <= (parent.x + parent.width + tolerance) &&
           (child.y + child.height) <= (parent.y + parent.height + tolerance);
}

LayoutRect MapIntoSafeViewport(const LayoutRect& viewport, const LayoutRect& localRect) noexcept
{
    return LayoutRect{
        viewport.x + localRect.x * viewport.width,
        viewport.y + localRect.y * viewport.height,
        localRect.width * viewport.width,
        localRect.height * viewport.height
    };
}

void RequireValidAndWithinScreen(std::span<const LayoutRect> rects)
{
    for (const LayoutRect& r : rects)
    {
        REQUIRE(IsFiniteRect(r));
        REQUIRE(!r.IsEmpty());
        REQUIRE(IsWithinUnitScreen(r));
    }
}

void RequirePairwiseZeroOverlap(std::span<const LayoutRect> rects)
{
    for (std::size_t i = 0U; i < rects.size(); ++i)
    {
        for (std::size_t j = i + 1U; j < rects.size(); ++j)
        {
            REQUIRE(!HasSignificantOverlap(rects[i], rects[j]));
        }
    }
}

void VerifySelectLayoutInvariants(int screenW, int screenH)
{
    const SelectScreenLayout select = ComputeSelectScreenLayout(screenW, screenH);

    const std::array<LayoutRect, 13> allRects = {
        select.topBar,
        select.filterBar,
        select.sourceRow,
        select.searchRow,
        select.songListPanel,
        select.rightPanel,
        select.songBanner,
        select.diffStrip,
        select.rightTabStrip,
        select.rightTabContent,
        select.startButtonArea,
        select.secondaryDock,
        select.heroStartButton,
    };
    RequireValidAndWithinScreen(allRects);

    // Top-level panels must have strictly zero pairwise overlap
    const std::array<LayoutRect, 4> topLevelPanels = {
        select.topBar,
        select.filterBar,
        select.songListPanel,
        select.rightPanel,
    };
    RequirePairwiseZeroOverlap(topLevelPanels);

    // Right-panel sections must reside within rightPanel with zero pairwise overlap
    const std::array<LayoutRect, 5> rightSections = {
        select.songBanner,
        select.diffStrip,
        select.rightTabStrip,
        select.rightTabContent,
        select.startButtonArea,
    };
    for (const LayoutRect& section : rightSections)
    {
        REQUIRE(IsContainedWithin(section, select.rightPanel));
    }
    RequirePairwiseZeroOverlap(rightSections);

    // Compact 2-row filter bar: sourceRow & searchRow contained in filterBar without overlap
    REQUIRE(IsContainedWithin(select.sourceRow, select.filterBar));
    REQUIRE(IsContainedWithin(select.searchRow, select.filterBar));
    REQUIRE(!HasSignificantOverlap(select.sourceRow, select.searchRow));

    // Hero CTA dock: secondaryDock & heroStartButton contained in startButtonArea without overlap
    REQUIRE(IsContainedWithin(select.secondaryDock, select.startButtonArea));
    REQUIRE(IsContainedWithin(select.heroStartButton, select.startButtonArea));
    REQUIRE(!HasSignificantOverlap(select.secondaryDock, select.heroStartButton));

    // All leaf interactive zones across the screen must be pairwise collision-free
    const std::array<LayoutRect, 10> leafZones = {
        select.topBar,
        select.sourceRow,
        select.searchRow,
        select.songListPanel,
        select.songBanner,
        select.diffStrip,
        select.rightTabStrip,
        select.rightTabContent,
        select.secondaryDock,
        select.heroStartButton,
    };
    RequirePairwiseZeroOverlap(leafZones);

    // Expanded song list viewport height ratio >= 0.78f across all resolutions
    REQUIRE(select.songListPanel.height >= 0.78f);
}

} // namespace

TEST_CASE("v4.5.0 SelectScreenLayout guarantees zero overlap, nested containment and >= 0.78f song list height",
          "[ui][select][layout][v450]")
{
    constexpr std::array<std::pair<int, int>, 8> kResolutions = { {
        { 1280,  720 }, // 16:9 HD
        { 1600,  900 }, // 16:9 HD+
        { 1920, 1080 }, // 16:9 FHD
        { 1920, 1200 }, // 16:10 WUXGA
        { 2560, 1440 }, // 16:9 QHD
        { 2560, 1600 }, // 16:10 WQXGA
        { 3440, 1440 }, // 21:9 UWQHD
        { 3840, 2160 }, // 16:9 4K UHD
    } };

    for (const auto& [screenW, screenH] : kResolutions)
    {
        VerifySelectLayoutInvariants(screenW, screenH);
    }

    // Safe degenerate resolution fallback
    VerifySelectLayoutInvariants(0, 0);
    VerifySelectLayoutInvariants(-1920, -1080);
}

TEST_CASE("v4.5.0 ComputeSafeAspectViewport guarantees 16:9/16:10 full unit bounds, 21:9/32:9 symmetry and fallback",
          "[ui][layout][ultrawide][v450]")
{
    // 1. Standard 16:9 and 16:10 resolutions use the full [0, 0, 1, 1] unit viewport
    constexpr std::array<std::pair<int, int>, 7> kStandardResolutions = { {
        { 1280,  720 }, // 16:9
        { 1600,  900 }, // 16:9
        { 1920, 1080 }, // 16:9
        { 1920, 1200 }, // 16:10
        { 2560, 1440 }, // 16:9
        { 2560, 1600 }, // 16:10
        { 3840, 2160 }, // 16:9
    } };

    for (const auto& [screenW, screenH] : kStandardResolutions)
    {
        const LayoutRect vp = ComputeSafeAspectViewport(screenW, screenH);
        REQUIRE(IsFiniteRect(vp));
        REQUIRE(!vp.IsEmpty());
        REQUIRE(IsWithinUnitScreen(vp));
        REQUIRE_THAT(vp.x, WithinAbs(0.0, 1e-6));
        REQUIRE_THAT(vp.y, WithinAbs(0.0, 1e-6));
        REQUIRE_THAT(vp.width, WithinAbs(1.0, 1e-6));
        REQUIRE_THAT(vp.height, WithinAbs(1.0, 1e-6));
    }

    // 2. Ultrawide 21:9 (3440x1440) and 32:9 (5120x1440): exact left/right margin symmetry within 1e-6f
    constexpr std::array<std::pair<int, int>, 2> kUltrawideResolutions = { {
        { 3440, 1440 }, // 21:9
        { 5120, 1440 }, // 32:9
    } };

    constexpr std::array<LayoutRect, 4> kSampleLocalButtons = { {
        { 0.000f, 0.048f, 0.160f, 0.040f },
        { 0.040f, 0.866f, 0.180f, 0.056f },
        { 0.410f, 0.460f, 0.180f, 0.064f },
        { 0.780f, 0.866f, 0.180f, 0.056f },
    } };

    for (const auto& [screenW, screenH] : kUltrawideResolutions)
    {
        const LayoutRect vp = ComputeSafeAspectViewport(screenW, screenH);
        REQUIRE(IsFiniteRect(vp));
        REQUIRE(!vp.IsEmpty());
        REQUIRE(IsWithinUnitScreen(vp));
        REQUIRE(vp.x > 0.0f);
        REQUIRE(vp.width > 0.0f);
        REQUIRE(vp.width < 1.0f);
        REQUIRE_THAT(vp.y, WithinAbs(0.0, 1e-6));
        REQUIRE_THAT(vp.height, WithinAbs(1.0, 1e-6));

        const float leftMargin  = vp.x;
        const float rightMargin = 1.0f - (vp.x + vp.width);
        REQUIRE(leftMargin > 0.0f);
        REQUIRE(rightMargin > 0.0f);
        REQUIRE(std::fabs(leftMargin - rightMargin) <= 1e-6f);
        REQUIRE_THAT(leftMargin, WithinAbs(static_cast<double>(rightMargin), 1e-6));

        for (const LayoutRect& localBtn : kSampleLocalButtons)
        {
            const LayoutRect mapped = MapIntoSafeViewport(vp, localBtn);
            REQUIRE(!mapped.IsEmpty());
            REQUIRE(IsWithinUnitScreen(mapped));
            REQUIRE(IsContainedWithin(mapped, vp, 1e-6f));
        }

        // Symmetric local button pair maps to symmetric screen margins within 1e-6f
        const LayoutRect mappedLeft  = MapIntoSafeViewport(vp, kSampleLocalButtons[1]);
        const LayoutRect mappedRight = MapIntoSafeViewport(vp, kSampleLocalButtons[3]);
        const float btnLeftMargin    = mappedLeft.x;
        const float btnRightMargin   = 1.0f - (mappedRight.x + mappedRight.width);
        REQUIRE(std::fabs(btnLeftMargin - btnRightMargin) <= 1e-6f);
    }

    const LayoutRect vp21 = ComputeSafeAspectViewport(3440, 1440);
    const LayoutRect vp32 = ComputeSafeAspectViewport(5120, 1440);
    REQUIRE(vp32.x > vp21.x);
    REQUIRE(vp32.width < vp21.width);

    // 3. Safe fallback on (0, 0) and negative dimensions
    constexpr std::array<std::pair<int, int>, 2> kEqualInvalidInputs = { {
        {     0,     0 },
        { -1920, -1080 },
    } };
    for (const auto& [badW, badH] : kEqualInvalidInputs)
    {
        const LayoutRect fallback = ComputeSafeAspectViewport(badW, badH);
        REQUIRE(IsFiniteRect(fallback));
        REQUIRE(!fallback.IsEmpty());
        REQUIRE(IsWithinUnitScreen(fallback));
        REQUIRE_THAT(fallback.x, WithinAbs(0.0, 1e-6));
        REQUIRE_THAT(fallback.y, WithinAbs(0.0, 1e-6));
        REQUIRE_THAT(fallback.width, WithinAbs(1.0, 1e-6));
        REQUIRE_THAT(fallback.height, WithinAbs(1.0, 1e-6));
    }

    constexpr std::array<std::pair<int, int>, 6> kMixedInvalidInputs = { {
        {     0,  1080 },
        {  1920,     0 },
        { -1920,  1080 },
        {  1920, -1080 },
        { -3440,  1440 },
        {  3440, -1440 },
    } };
    for (const auto& [badW, badH] : kMixedInvalidInputs)
    {
        const LayoutRect fallback = ComputeSafeAspectViewport(badW, badH);
        REQUIRE(IsFiniteRect(fallback));
        REQUIRE(!fallback.IsEmpty());
        REQUIRE(IsWithinUnitScreen(fallback));
        REQUIRE_THAT(fallback.y, WithinAbs(0.0, 1e-6));
        REQUIRE_THAT(fallback.height, WithinAbs(1.0, 1e-6));

        const float leftMargin  = fallback.x;
        const float rightMargin = 1.0f - (fallback.x + fallback.width);
        REQUIRE(std::fabs(leftMargin - rightMargin) <= 1e-6f);
    }
}
