// tests/test_v340_scroll_ui_and_layout.cpp — v3.4.0 ClipRectStack, ScrollPanel math, cross-tab settings search & multi-aspect zero-overlap layout tests

#include "test_framework.h"

#include "ui/scroll_layout_math.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <string_view>
#include <utility>

using sakura::tests::Matchers::WithinAbs;
using sakura::ui::ClampScrollOffset;
using sakura::ui::ClipRectStack;
using sakura::ui::ComputeMenuHubLayout;
using sakura::ui::ComputeScrollbarThumb;
using sakura::ui::ComputeSelectScreenLayout;
using sakura::ui::EnsureItemVisibleOffset;
using sakura::ui::HasSignificantOverlap;
using sakura::ui::IntersectLayoutRect;
using sakura::ui::IsWithinUnitScreen;
using sakura::ui::LayoutRect;
using sakura::ui::MatchesSettingsQuery;
using sakura::ui::MenuHubLayout;
using sakura::ui::ScrollOffsetFromThumbDrag;
using sakura::ui::SelectScreenLayout;
using sakura::ui::StepSmoothScroll;

namespace
{

bool IsContainedWithin(const LayoutRect& child, const LayoutRect& parent, float tolerance = 1e-4f) noexcept
{
    if (child.IsEmpty() || parent.IsEmpty())
        return false;
    return child.x >= parent.x - tolerance &&
           child.y >= parent.y - tolerance &&
           (child.x + child.width) <= (parent.x + parent.width + tolerance) &&
           (child.y + child.height) <= (parent.y + parent.height + tolerance);
}

template <std::size_t N>
void RequireValidAndWithinScreen(const std::array<LayoutRect, N>& rects)
{
    for (std::size_t i = 0; i < N; ++i)
    {
        REQUIRE(!rects[i].IsEmpty());
        REQUIRE(IsWithinUnitScreen(rects[i]));
    }
}

template <std::size_t N>
void RequirePairwiseZeroOverlap(const std::array<LayoutRect, N>& rects)
{
    for (std::size_t i = 0; i < N; ++i)
    {
        for (std::size_t j = i + 1U; j < N; ++j)
        {
            REQUIRE(!HasSignificantOverlap(rects[i], rects[j]));
        }
    }
}

} // namespace

TEST_CASE("ClipRectStack enforces nested intersection clamping, disjoint empty clip, Pop and Reset", "[ui][scroll][v340]")
{
    const LayoutRect degenerateZero{ 0.20f, 0.20f, 0.0f, 0.35f };
    const LayoutRect degenerateNegative{ 0.20f, 0.20f, -0.05f, 0.35f };
    REQUIRE(degenerateZero.IsEmpty());
    REQUIRE(degenerateNegative.IsEmpty());

    const LayoutRect outer{ 0.10f, 0.15f, 0.70f, 0.75f };
    REQUIRE(!outer.IsEmpty());
    REQUIRE(IsWithinUnitScreen(outer));
    REQUIRE(outer.Contains(0.45f, 0.50f));
    REQUIRE(!outer.Contains(0.05f, 0.50f));
    REQUIRE(!outer.Contains(0.45f, 0.95f));

    const LayoutRect childOverflow{ 0.25f, 0.05f, 0.90f, 0.60f };
    const LayoutRect directInter = IntersectLayoutRect(outer, childOverflow);
    REQUIRE(!directInter.IsEmpty());
    REQUIRE_THAT(directInter.x, WithinAbs(0.25, 1e-5));
    REQUIRE_THAT(directInter.y, WithinAbs(0.15, 1e-5));
    REQUIRE_THAT(directInter.width, WithinAbs(0.55, 1e-5));
    REQUIRE_THAT(directInter.height, WithinAbs(0.50, 1e-5));

    const LayoutRect disjointPairA{ 0.05f, 0.05f, 0.20f, 0.20f };
    const LayoutRect disjointPairB{ 0.60f, 0.60f, 0.20f, 0.20f };
    REQUIRE(IntersectLayoutRect(disjointPairA, disjointPairB).IsEmpty());
    REQUIRE(!HasSignificantOverlap(disjointPairA, disjointPairB));
    REQUIRE(HasSignificantOverlap(outer, childOverflow));

    ClipRectStack stack;
    REQUIRE(stack.Empty());
    REQUIRE(stack.Depth() == 0U);

    const LayoutRect pushedOuter = stack.Push(outer);
    REQUIRE(!stack.Empty());
    REQUIRE(stack.Depth() == 1U);
    REQUIRE(!pushedOuter.IsEmpty());
    REQUIRE_THAT(stack.Current().x, WithinAbs(0.10, 1e-5));
    REQUIRE_THAT(stack.Current().y, WithinAbs(0.15, 1e-5));
    REQUIRE_THAT(stack.Current().width, WithinAbs(0.70, 1e-5));
    REQUIRE_THAT(stack.Current().height, WithinAbs(0.75, 1e-5));

    const LayoutRect pushedChild = stack.Push(childOverflow);
    REQUIRE(stack.Depth() == 2U);
    REQUIRE(!pushedChild.IsEmpty());
    REQUIRE_THAT(stack.Current().x, WithinAbs(0.25, 1e-5));
    REQUIRE_THAT(stack.Current().y, WithinAbs(0.15, 1e-5));
    REQUIRE_THAT(stack.Current().width, WithinAbs(0.55, 1e-5));
    REQUIRE_THAT(stack.Current().height, WithinAbs(0.50, 1e-5));

    const LayoutRect innerPanel{ 0.30f, 0.22f, 0.35f, 0.28f };
    const LayoutRect pushedInner = stack.Push(innerPanel);
    REQUIRE(stack.Depth() == 3U);
    REQUIRE(!pushedInner.IsEmpty());
    REQUIRE_THAT(stack.Current().x, WithinAbs(0.30, 1e-5));
    REQUIRE_THAT(stack.Current().y, WithinAbs(0.22, 1e-5));
    REQUIRE_THAT(stack.Current().width, WithinAbs(0.35, 1e-5));
    REQUIRE_THAT(stack.Current().height, WithinAbs(0.28, 1e-5));

    // Disjoint child outside Current() produces an empty active clip
    const LayoutRect disjointChild{ 0.72f, 0.72f, 0.12f, 0.12f };
    const LayoutRect pushedDisjoint = stack.Push(disjointChild);
    REQUIRE(stack.Depth() == 4U);
    REQUIRE(pushedDisjoint.IsEmpty());
    REQUIRE(stack.Current().IsEmpty());

    // Pop restores each ancestor clip rectangle cleanly
    stack.Pop();
    REQUIRE(stack.Depth() == 3U);
    REQUIRE(!stack.Current().IsEmpty());
    REQUIRE_THAT(stack.Current().x, WithinAbs(0.30, 1e-5));
    REQUIRE_THAT(stack.Current().y, WithinAbs(0.22, 1e-5));
    REQUIRE_THAT(stack.Current().width, WithinAbs(0.35, 1e-5));
    REQUIRE_THAT(stack.Current().height, WithinAbs(0.28, 1e-5));

    stack.Pop();
    REQUIRE(stack.Depth() == 2U);
    REQUIRE_THAT(stack.Current().x, WithinAbs(0.25, 1e-5));
    REQUIRE_THAT(stack.Current().y, WithinAbs(0.15, 1e-5));
    REQUIRE_THAT(stack.Current().width, WithinAbs(0.55, 1e-5));
    REQUIRE_THAT(stack.Current().height, WithinAbs(0.50, 1e-5));

    stack.Pop();
    REQUIRE(stack.Depth() == 1U);
    REQUIRE_THAT(stack.Current().x, WithinAbs(0.10, 1e-5));
    REQUIRE_THAT(stack.Current().y, WithinAbs(0.15, 1e-5));
    REQUIRE_THAT(stack.Current().width, WithinAbs(0.70, 1e-5));
    REQUIRE_THAT(stack.Current().height, WithinAbs(0.75, 1e-5));

    // Reset clears multi-depth stack at frame boundaries
    (void)stack.Push(innerPanel);
    REQUIRE(stack.Depth() == 2U);
    stack.Reset();
    REQUIRE(stack.Empty());
    REQUIRE(stack.Depth() == 0U);
}

TEST_CASE("ScrollPanel smooth scroll, scrollbar thumb drag, clipped hit-testing and auto-scroll math", "[ui][scroll][v340]")
{
    // 1. ClampScrollOffset when contentHeight <= viewportHeight and contentHeight > viewportHeight
    REQUIRE_THAT(ClampScrollOffset(-0.20f, 0.658f, 0.420f), WithinAbs(0.0, 1e-6));
    REQUIRE_THAT(ClampScrollOffset(0.35f, 0.658f, 0.420f), WithinAbs(0.0, 1e-6));
    REQUIRE_THAT(ClampScrollOffset(0.18f, 0.658f, 0.658f), WithinAbs(0.0, 1e-6));

    constexpr float kViewportH = 0.600f;
    constexpr float kContentH  = 1.450f;
    constexpr float kMaxScroll = kContentH - kViewportH; // 0.850f
    REQUIRE_THAT(ClampScrollOffset(-0.15f, kViewportH, kContentH), WithinAbs(0.0, 1e-6));
    REQUIRE_THAT(ClampScrollOffset(0.425f, kViewportH, kContentH), WithinAbs(0.425, 1e-6));
    REQUIRE_THAT(ClampScrollOffset(1.400f, kViewportH, kContentH), WithinAbs(static_cast<double>(kMaxScroll), 1e-6));

    // 2. StepSmoothScroll: instant snap on reducedMotion + frame-rate independent monotonic convergence (60 Hz vs 240 Hz)
    constexpr float kTarget = 0.720f;
    REQUIRE_THAT(StepSmoothScroll(0.0f, kTarget, kViewportH, kContentH, 1.0f / 60.0f, true), WithinAbs(0.720, 1e-5));
    REQUIRE_THAT(StepSmoothScroll(0.10f, 2.000f, kViewportH, kContentH, 1.0f / 60.0f, true),
                 WithinAbs(static_cast<double>(kMaxScroll), 1e-5));

    float pos60  = 0.0f;
    float pos240 = 0.0f;
    for (int i = 0; i < 6; ++i)
    {
        const float next = StepSmoothScroll(pos60, kTarget, kViewportH, kContentH, 1.0f / 60.0f, false);
        REQUIRE(next > pos60);
        REQUIRE(next <= kTarget + 1e-5f);
        pos60 = next;
    }
    for (int i = 0; i < 24; ++i)
    {
        const float next = StepSmoothScroll(pos240, kTarget, kViewportH, kContentH, 1.0f / 240.0f, false);
        REQUIRE(next > pos240);
        REQUIRE(next <= kTarget + 1e-5f);
        pos240 = next;
    }
    // Equal elapsed physical time (0.10s) at 60 Hz vs 240 Hz must agree closely
    REQUIRE_THAT(pos60, WithinAbs(static_cast<double>(pos240), 0.03));

    for (int i = 0; i < 54; ++i)
    {
        const float next = StepSmoothScroll(pos60, kTarget, kViewportH, kContentH, 1.0f / 60.0f, false);
        REQUIRE(next >= pos60 - 1e-6f);
        REQUIRE(next <= kTarget + 1e-5f);
        pos60 = next;
    }
    for (int i = 0; i < 216; ++i)
    {
        const float next = StepSmoothScroll(pos240, kTarget, kViewportH, kContentH, 1.0f / 240.0f, false);
        REQUIRE(next >= pos240 - 1e-6f);
        REQUIRE(next <= kTarget + 1e-5f);
        pos240 = next;
    }
    REQUIRE_THAT(pos60, WithinAbs(static_cast<double>(kTarget), 1e-3));
    REQUIRE_THAT(pos240, WithinAbs(static_cast<double>(kTarget), 1e-3));

    // Upward smooth scroll convergence
    float reversePos = 0.720f;
    constexpr float kUpTarget = 0.120f;
    for (int i = 0; i < 60; ++i)
    {
        const float next = StepSmoothScroll(reversePos, kUpTarget, kViewportH, kContentH, 1.0f / 60.0f, false);
        REQUIRE(next <= reversePos + 1e-6f);
        REQUIRE(next >= kUpTarget - 1e-5f);
        reversePos = next;
    }
    REQUIRE_THAT(reversePos, WithinAbs(static_cast<double>(kUpTarget), 1e-3));

    // 3. ComputeScrollbarThumb minimum thumb height (>= 0.048f) & ScrollOffsetFromThumbDrag round-trip
    const LayoutRect viewport{ 0.225f, 0.220f, 0.735f, 0.658f };
    const LayoutRect minThumb = ComputeScrollbarThumb(viewport, 25.0f, 0.0f);
    REQUIRE(!minThumb.IsEmpty());
    REQUIRE(minThumb.height >= 0.048f - 1e-5f);
    REQUIRE_THAT(minThumb.height, WithinAbs(0.048, 1e-4));
    REQUIRE(IsContainedWithin(minThumb, viewport));

    constexpr float kDragContentH = 1.974f;
    const float     kDragMaxScroll = kDragContentH - viewport.height;
    constexpr std::array<float, 5> kFractions = { 0.0f, 0.25f, 0.50f, 0.75f, 1.0f };
    for (const float frac : kFractions)
    {
        const float expectedOffset = frac * kDragMaxScroll;
        const LayoutRect thumb = ComputeScrollbarThumb(viewport, kDragContentH, expectedOffset, 0.008f, 0.048f);
        REQUIRE(!thumb.IsEmpty());
        REQUIRE(thumb.height >= 0.048f - 1e-5f);
        REQUIRE(IsContainedWithin(thumb, viewport));

        const float grabOffset = thumb.height * 0.5f;
        const float recovered  = ScrollOffsetFromThumbDrag(
            viewport, kDragContentH, thumb.height, thumb.y + grabOffset, grabOffset);
        REQUIRE_THAT(recovered, WithinAbs(static_cast<double>(expectedOffset), 1e-4));
    }
    const LayoutRect baseThumb = ComputeScrollbarThumb(viewport, kDragContentH, 0.0f, 0.008f, 0.048f);
    REQUIRE_THAT(ScrollOffsetFromThumbDrag(viewport, kDragContentH, baseThumb.height, 0.0f, 0.0f),
                 WithinAbs(0.0, 1e-5));
    REQUIRE_THAT(ScrollOffsetFromThumbDrag(viewport, kDragContentH, baseThumb.height, 1.0f, 0.0f),
                 WithinAbs(static_cast<double>(kDragMaxScroll), 1e-4));

    // 4. Viewport clipped pointer hit-testing vs unclipped deferred overlay popup bounds
    constexpr float kActiveScroll = 0.200f;
    auto hitTestClippedChild = [&](const LayoutRect& localBounds, float px, float py) -> bool {
        const LayoutRect screenBounds{
            viewport.x + localBounds.x,
            viewport.y + localBounds.y - kActiveScroll,
            localBounds.width,
            localBounds.height
        };
        return viewport.Contains(px, py) && screenBounds.Contains(px, py);
    };

    const LayoutRect itemScrolledAbove{ 0.020f, 0.010f, 0.680f, 0.068f }; // screen y: 0.030..0.098
    const LayoutRect itemVisibleMid{ 0.020f, 0.300f, 0.680f, 0.068f };    // screen y: 0.320..0.388
    const LayoutRect itemScrolledBelow{ 0.020f, 0.900f, 0.680f, 0.068f }; // screen y: 0.920..0.988

    REQUIRE(!viewport.Contains(0.450f, 0.060f));
    REQUIRE(!hitTestClippedChild(itemScrolledAbove, 0.450f, 0.060f));
    REQUIRE(!viewport.Contains(0.450f, 0.950f));
    REQUIRE(!hitTestClippedChild(itemScrolledBelow, 0.450f, 0.950f));
    REQUIRE(viewport.Contains(0.450f, 0.350f));
    REQUIRE(hitTestClippedChild(itemVisibleMid, 0.450f, 0.350f));

    // Expanded Dropdown overlay popup extends past viewport bottom (0.878f -> 0.972f) and still hit-tests cleanly
    const LayoutRect dropdownOverlayPopup{ 0.610f, 0.852f, 0.260f, 0.120f };
    REQUIRE(IsWithinUnitScreen(dropdownOverlayPopup));
    REQUIRE(!viewport.Contains(0.700f, 0.930f));
    REQUIRE(dropdownOverlayPopup.Contains(0.700f, 0.930f));

    // 5. EnsureItemVisibleOffset auto-scrolls items above top edge and below bottom edge into view with padding
    constexpr float kPad = 0.016f;
    // Already visible item does not jump
    REQUIRE_THAT(EnsureItemVisibleOffset(0.200f, viewport.height, 1.500f, 0.350f, 0.068f, kPad),
                 WithinAbs(0.200, 1e-5));

    // Item below bottom edge scrolls down to reveal bottom + padding
    const float scrolledDown = EnsureItemVisibleOffset(0.100f, viewport.height, 1.500f, 0.820f, 0.068f, kPad);
    REQUIRE(scrolledDown > 0.100f);
    REQUIRE_THAT((0.820f + 0.068f) - scrolledDown, WithinAbs(static_cast<double>(viewport.height - kPad), 1e-4));

    // Item above top edge scrolls up to reveal top - padding
    const float scrolledUp = EnsureItemVisibleOffset(0.500f, viewport.height, 1.500f, 0.200f, 0.068f, kPad);
    REQUIRE(scrolledUp < 0.500f);
    REQUIRE_THAT(0.200f - scrolledUp, WithinAbs(static_cast<double>(kPad), 1e-4));

    // Boundary clamping at very top and very bottom of content
    REQUIRE_THAT(EnsureItemVisibleOffset(0.300f, viewport.height, 1.500f, 0.004f, 0.068f, kPad),
                 WithinAbs(0.0, 1e-5));
    const float bottomClamped = EnsureItemVisibleOffset(0.100f, viewport.height, 1.500f, 1.430f, 0.068f, kPad);
    REQUIRE_THAT(bottomClamped, WithinAbs(static_cast<double>(1.500f - viewport.height), 1e-4));
}

TEST_CASE("MatchesSettingsQuery supports empty, CJK, English synonym and multi-token cross-tab search", "[ui][settings][v340]")
{
    constexpr std::string_view kAudioCat      = "声音";
    constexpr std::string_view kAudioTitle    = "低延迟独占音频模式";
    constexpr std::string_view kAudioHint     = "启用低延迟音频管线（48000 Hz · 256f）以降低打击音延迟";
    constexpr std::string_view kAudioKeywords = "audio wasapi exclusive latency 48000";

    constexpr std::string_view kVisualCat      = "视觉";
    constexpr std::string_view kVisualTitle    = "背景压暗度";
    constexpr std::string_view kVisualHint     = "调整演奏舞台背景视频与曲绘压暗比例";
    constexpr std::string_view kVisualKeywords = "dim background bga opacity";

    constexpr std::string_view kDisplayCat      = "显示";
    constexpr std::string_view kDisplayTitle    = "帧率上限";
    constexpr std::string_view kDisplayHint     = "控制垂直同步与最大渲染帧率";
    constexpr std::string_view kDisplayKeywords = "fps framerate vsync hz";

    // Empty or whitespace-only queries match all rows
    REQUIRE(MatchesSettingsQuery("", kAudioCat, kAudioTitle, kAudioHint, kAudioKeywords));
    REQUIRE(MatchesSettingsQuery("   ", kVisualCat, kVisualTitle, kVisualHint, kVisualKeywords));
    REQUIRE(MatchesSettingsQuery("\t  \n", kDisplayCat, kDisplayTitle, kDisplayHint, kDisplayKeywords));

    // Chinese keyword matching
    REQUIRE(MatchesSettingsQuery("独占", kAudioCat, kAudioTitle, kAudioHint, kAudioKeywords));
    REQUIRE(!MatchesSettingsQuery("独占", kVisualCat, kVisualTitle, kVisualHint, kVisualKeywords));
    REQUIRE(MatchesSettingsQuery("压暗", kVisualCat, kVisualTitle, kVisualHint, kVisualKeywords));
    REQUIRE(!MatchesSettingsQuery("压暗", kDisplayCat, kDisplayTitle, kDisplayHint, kDisplayKeywords));

    // Case-insensitive English synonym matching
    REQUIRE(MatchesSettingsQuery("wasapi", kAudioCat, kAudioTitle, kAudioHint, kAudioKeywords));
    REQUIRE(MatchesSettingsQuery("WASAPI", kAudioCat, kAudioTitle, kAudioHint, kAudioKeywords));
    REQUIRE(MatchesSettingsQuery("fps", kDisplayCat, kDisplayTitle, kDisplayHint, kDisplayKeywords));
    REQUIRE(MatchesSettingsQuery("FPS", kDisplayCat, kDisplayTitle, kDisplayHint, kDisplayKeywords));

    // Multi-token matching across category, title, hint and keywords
    REQUIRE(MatchesSettingsQuery("声音 48000", kAudioCat, kAudioTitle, kAudioHint, kAudioKeywords));
    REQUIRE(MatchesSettingsQuery("视觉 bga", kVisualCat, kVisualTitle, kVisualHint, kVisualKeywords));
    REQUIRE(MatchesSettingsQuery("显示 vsync", kDisplayCat, kDisplayTitle, kDisplayHint, kDisplayKeywords));

    // Non-matching single and multi-token queries return false
    REQUIRE(!MatchesSettingsQuery("声音 96000", kAudioCat, kAudioTitle, kAudioHint, kAudioKeywords));
    REQUIRE(!MatchesSettingsQuery("显示 独占", kDisplayCat, kDisplayTitle, kDisplayHint, kDisplayKeywords));
    REQUIRE(!MatchesSettingsQuery("raytracing_xyz", kAudioCat, kAudioTitle, kAudioHint));
}

TEST_CASE("MenuHubLayout and SelectScreenLayout guarantee zero AABB overlap across 16:9, 16:10 and 21:9", "[ui][layout][v340]")
{
    constexpr std::array<std::pair<int, int>, 7> kResolutions = { {
        { 1600, 900 },   // 16:9
        { 1920, 1080 },  // 16:9
        { 2560, 1440 },  // 16:9
        { 3840, 2160 },  // 16:9
        { 1920, 1200 },  // 16:10
        { 2560, 1600 },  // 16:10
        { 3440, 1440 }   // 21:9 ultrawide
    } };

    for (const auto& [screenW, screenH] : kResolutions)
    {
        // 1. MenuHubLayout verification
        const MenuHubLayout menu = ComputeMenuHubLayout(screenW, screenH);
        const std::array<LayoutRect, 9> menuAll = {
            menu.topBar,
            menu.brandHeader,
            menu.navColumn,
            menu.liveHubOuter,
            menu.seasonCard,
            menu.dailyCard,
            menu.marketCard,
            menu.b30Card,
            menu.footerBar
        };
        RequireValidAndWithinScreen(menuAll);

        const std::array<LayoutRect, 5> menuTopLevel = {
            menu.topBar,
            menu.brandHeader,
            menu.navColumn,
            menu.liveHubOuter,
            menu.footerBar
        };
        RequirePairwiseZeroOverlap(menuTopLevel);

        const std::array<LayoutRect, 4> menuSubCards = {
            menu.seasonCard,
            menu.dailyCard,
            menu.marketCard,
            menu.b30Card
        };
        for (const LayoutRect& card : menuSubCards)
        {
            REQUIRE(IsContainedWithin(card, menu.liveHubOuter));
        }
        RequirePairwiseZeroOverlap(menuSubCards);

        // 2. SelectScreenLayout verification
        const SelectScreenLayout select = ComputeSelectScreenLayout(screenW, screenH);
        const std::array<LayoutRect, 9> selectAll = {
            select.topBar,
            select.filterBar,
            select.songListPanel,
            select.rightPanel,
            select.songBanner,
            select.diffStrip,
            select.rightTabStrip,
            select.rightTabContent,
            select.startButtonArea
        };
        RequireValidAndWithinScreen(selectAll);

        const std::array<LayoutRect, 4> selectTopLevel = {
            select.topBar,
            select.filterBar,
            select.songListPanel,
            select.rightPanel
        };
        RequirePairwiseZeroOverlap(selectTopLevel);

        const std::array<LayoutRect, 5> selectRightSections = {
            select.songBanner,
            select.diffStrip,
            select.rightTabStrip,
            select.rightTabContent,
            select.startButtonArea
        };
        for (const LayoutRect& section : selectRightSections)
        {
            REQUIRE(IsContainedWithin(section, select.rightPanel));
        }
        RequirePairwiseZeroOverlap(selectRightSections);
    }
}
