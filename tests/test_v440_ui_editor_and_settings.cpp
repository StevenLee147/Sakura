// tests/test_v440_ui_editor_and_settings.cpp — v4.4.0 TextFlow UTF-8 ellipsis, marquee math & collision-free editor toolbar layout tests
// Pure C++20 cross-platform unit tests (zero SDL headers/dependencies; Windows MSVC & Linux ci-linux GCC compatible)

#include "test_framework.h"

#include "ui/scroll_layout_math.h"
#include "ui/text_flow.h"
#include "utils/encoding.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using sakura::tests::Matchers::WithinAbs;
using sakura::ui::ComputeEditorToolbarLayout;
using sakura::ui::ComputeMarqueeOffset;
using sakura::ui::EditorToolbarLayout;
using sakura::ui::EllipsizeUtf8;
using sakura::ui::FitOrEllipsizeUtf8;
using sakura::ui::HasSignificantOverlap;
using sakura::ui::LayoutRect;
using sakura::ui::SolvedTextFit;
using sakura::ui::SolveHorizontalToolbar;
using sakura::ui::ToolbarAnchor;
using sakura::ui::ToolbarSlotSpec;

namespace
{

// Deterministic proportional width estimator:
//   1-byte ASCII (<= U+007F)           -> 0.008f
//   2/3-byte BMP (U+0080 .. U+FFFF)    -> 0.016f
//   4-byte astral/emoji (> U+FFFF)     -> 0.018f
float EstimateProportionalUtf8Width(std::string_view utf8) noexcept
{
    if (utf8.empty())
        return 0.0f;

    const std::vector<std::uint32_t> codepoints = sakura::utils::DecodeUtf8Codepoints(utf8);
    float totalWidth = 0.0f;
    for (const std::uint32_t cp : codepoints)
    {
        if (cp <= 0x7FU)
            totalWidth += 0.008f;
        else if (cp <= 0xFFFFU)
            totalWidth += 0.016f;
        else
            totalWidth += 0.018f;
    }
    return totalWidth;
}

float ComputeHorizontalOverlap(const LayoutRect& a, const LayoutRect& b) noexcept
{
    return std::min(a.x + a.width, b.x + b.width) - std::max(a.x, b.x);
}

void RequireZeroPairwiseHorizontalOverlap(std::span<const LayoutRect> rects)
{
    for (std::size_t i = 0U; i < rects.size(); ++i)
    {
        for (std::size_t j = i + 1U; j < rects.size(); ++j)
        {
            const float horizOverlap = ComputeHorizontalOverlap(rects[i], rects[j]);
            REQUIRE(horizOverlap <= 1e-5f);
        }
    }
}

} // namespace

TEST_CASE("v4.4.0 TextFlow: UTF-8 codepoint-safe EllipsizeUtf8 & FitOrEllipsizeUtf8", "[ui][text_flow][utf8][v440]")
{
    const auto measure = [](std::string_view sv) -> float {
        return EstimateProportionalUtf8Width(sv);
    };

    constexpr std::string_view kMixedTitle =
        "Sakura-樱 · 残樱狂想曲 (桜ノ詩) " "\xF0\x9F\x8C\xB8" " Master Lv.15.0";
    REQUIRE(sakura::utils::IsValidUtf8(kMixedTitle));

    const float fullBaseWidth = measure(kMixedTitle);
    REQUIRE(fullBaseWidth > 0.35f);
    REQUIRE(fullBaseWidth < 0.50f);

    constexpr float kMinScale = 0.86f;
    constexpr int   kBudgetSteps = 30;

    // Sweep 30 width budgets across [0.0f, 1.0f]
    for (int step = 0; step < kBudgetSteps; ++step)
    {
        const float maxWidth = static_cast<float>(step) / static_cast<float>(kBudgetSteps - 1);

        const SolvedTextFit fitRes = FitOrEllipsizeUtf8(kMixedTitle, maxWidth, measure, kMinScale);
        REQUIRE(sakura::utils::IsValidUtf8(fitRes.text));
        REQUIRE(std::isfinite(fitRes.scale));
        REQUIRE(fitRes.scale >= kMinScale - 1e-6f);
        REQUIRE(fitRes.scale <= 1.0f + 1e-6f);
        if (!fitRes.text.empty())
        {
            REQUIRE(measure(fitRes.text) * fitRes.scale <= maxWidth + 1e-5f);
        }

        const std::string ellipRes = EllipsizeUtf8(kMixedTitle, maxWidth, measure);
        REQUIRE(sakura::utils::IsValidUtf8(ellipRes));
        if (!ellipRes.empty())
        {
            REQUIRE(measure(ellipRes) <= maxWidth + 1e-5f);
        }

        if (maxWidth >= fullBaseWidth + 1e-5f)
        {
            REQUIRE(fitRes.text == kMixedTitle);
            REQUIRE(!fitRes.truncated);
            REQUIRE_THAT(fitRes.scale, WithinAbs(1.0, 1e-5));
            REQUIRE(ellipRes == kMixedTitle);
        }
    }

    // Mild overflow band [fullBaseWidth * minScale, fullBaseWidth): scales cleanly without truncating
    const float mildBudget = fullBaseWidth * 0.92f;
    const SolvedTextFit mildFit = FitOrEllipsizeUtf8(kMixedTitle, mildBudget, measure, kMinScale);
    REQUIRE(sakura::utils::IsValidUtf8(mildFit.text));
    REQUIRE(mildFit.text == kMixedTitle);
    REQUIRE(!mildFit.truncated);
    REQUIRE(mildFit.scale >= kMinScale - 1e-6f);
    REQUIRE(mildFit.scale < 1.0f);
    REQUIRE(measure(mildFit.text) * mildFit.scale <= mildBudget + 1e-5f);

    // Heavy overflow band (< fullBaseWidth * minScale): truncates at codepoint boundary and appends UTF-8 ellipsis
    constexpr std::string_view kUtf8Ellipsis = "\xE2\x80\xA6";
    const float tightBudget = 0.16f;
    const SolvedTextFit tightFit = FitOrEllipsizeUtf8(kMixedTitle, tightBudget, measure, kMinScale, kUtf8Ellipsis);
    REQUIRE(sakura::utils::IsValidUtf8(tightFit.text));
    REQUIRE(!tightFit.text.empty());
    REQUIRE(tightFit.truncated);
    REQUIRE(tightFit.scale >= kMinScale - 1e-6f);
    REQUIRE(tightFit.scale <= 1.0f + 1e-6f);
    REQUIRE(measure(tightFit.text) * tightFit.scale <= tightBudget + 1e-5f);
    REQUIRE(tightFit.text.size() >= kUtf8Ellipsis.size());
    REQUIRE(std::string_view(tightFit.text).substr(tightFit.text.size() - kUtf8Ellipsis.size()) == kUtf8Ellipsis);

    // Pure 4-byte emoji sequence stress test across fine-grained widths to guard surrogate/4-byte boundaries
    constexpr std::string_view kEmojiChain =
        "\xF0\x9F\x8C\xB8\xF0\x9F\x8C\xB8\xF0\x9F\x8C\xB8\xF0\x9F\x8C\xB8\xF0\x9F\x8C\xB8\xF0\x9F\x8C\xB8";
    REQUIRE(sakura::utils::IsValidUtf8(kEmojiChain));
    for (int i = 0; i <= 24; ++i)
    {
        const float w = static_cast<float>(i) * 0.006f;
        const std::string cut = EllipsizeUtf8(kEmojiChain, w, measure);
        REQUIRE(sakura::utils::IsValidUtf8(cut));
        if (!cut.empty())
        {
            REQUIRE(measure(cut) <= w + 1e-5f);
        }

        const SolvedTextFit emojiFit = FitOrEllipsizeUtf8(kEmojiChain, w, measure, kMinScale);
        REQUIRE(sakura::utils::IsValidUtf8(emojiFit.text));
        REQUIRE(emojiFit.scale >= kMinScale - 1e-6f);
        REQUIRE(emojiFit.scale <= 1.0f + 1e-6f);
        if (!emojiFit.text.empty())
        {
            REQUIRE(measure(emojiFit.text) * emojiFit.scale <= w + 1e-5f);
        }
    }

    // Empty string and negative width edge cases
    const SolvedTextFit emptyFit = FitOrEllipsizeUtf8("", 0.25f, measure, kMinScale);
    REQUIRE(emptyFit.text.empty());
    REQUIRE(!emptyFit.truncated);
    REQUIRE_THAT(emptyFit.scale, WithinAbs(1.0, 1e-5));
    REQUIRE(EllipsizeUtf8("", 0.25f, measure).empty());

    const SolvedTextFit negWidthFit = FitOrEllipsizeUtf8(kMixedTitle, -0.10f, measure, kMinScale);
    REQUIRE(sakura::utils::IsValidUtf8(negWidthFit.text));
    REQUIRE(negWidthFit.scale >= kMinScale - 1e-6f);
    REQUIRE(negWidthFit.scale <= 1.0f + 1e-6f);
}

TEST_CASE("v4.4.0 ComputeMarqueeOffset: dwell pauses, bounds, and wraparound stability", "[ui][text_flow][marquee][v440]")
{
    // 1. Short or equal content (contentW <= viewW) always returns 0.0f for any elapsedSec
    constexpr std::array<float, 9> kProbeTimes = {
        -120.0f, -1.4f, -0.01f, 0.0f, 0.75f, 1.4f, 4.2f, 12.8f, 480.0f
    };
    for (const float t : kProbeTimes)
    {
        REQUIRE_THAT(ComputeMarqueeOffset(0.18f, 0.22f, t, 0.05f, 1.4f), WithinAbs(0.0, 1e-6));
        REQUIRE_THAT(ComputeMarqueeOffset(0.22f, 0.22f, t, 0.05f, 1.4f), WithinAbs(0.0, 1e-6));
        REQUIRE_THAT(ComputeMarqueeOffset(0.0f, 0.22f, t, 0.05f, 1.4f), WithinAbs(0.0, 1e-6));
        REQUIRE_THAT(ComputeMarqueeOffset(-0.05f, 0.22f, t, 0.05f, 1.4f), WithinAbs(0.0, 1e-6));
    }

    // 2. Canonical marquee cycle: contentW = 0.42f, viewW = 0.22f, speed = 0.05f, pause = 1.4f
    //    maxTravel = 0.20f, fwdDur = 4.0f
    constexpr float kContentW  = 0.42f;
    constexpr float kViewW     = 0.22f;
    constexpr float kSpeed     = 0.05f;
    constexpr float kPause     = 1.4f;
    constexpr float kMaxTravel = 0.20f;

    // Initial dwell pause [0.0f, 1.4f)
    REQUIRE_THAT(ComputeMarqueeOffset(kContentW, kViewW, 0.0f, kSpeed, kPause), WithinAbs(0.0, 1e-6));
    REQUIRE_THAT(ComputeMarqueeOffset(kContentW, kViewW, 0.70f, kSpeed, kPause), WithinAbs(0.0, 1e-6));
    REQUIRE_THAT(ComputeMarqueeOffset(kContentW, kViewW, 1.39f, kSpeed, kPause), WithinAbs(0.0, 1e-6));

    // Forward travel strictly monotonic decreasing on (1.4f, 5.4f)
    float prevOffset = ComputeMarqueeOffset(kContentW, kViewW, 1.42f, kSpeed, kPause);
    REQUIRE(prevOffset < 0.0f);
    REQUIRE(prevOffset > -kMaxTravel);
    for (int i = 1; i <= 39; ++i)
    {
        const float t = 1.42f + static_cast<float>(i) * 0.10f; // 1.52f .. 5.32f inside (1.4f, 5.4f)
        const float currOffset = ComputeMarqueeOffset(kContentW, kViewW, t, kSpeed, kPause);
        REQUIRE(std::isfinite(currOffset));
        REQUIRE(currOffset < prevOffset);
        REQUIRE(currOffset >= -kMaxTravel - 1e-5f);
        prevOffset = currOffset;
    }

    // End dwell pause [-0.20f] during [5.4f, 6.8f)
    constexpr std::array<float, 5> kEndDwellTimes = { 5.40f, 5.65f, 6.00f, 6.45f, 6.79f };
    for (const float t : kEndDwellTimes)
    {
        const float dwellOffset = ComputeMarqueeOffset(kContentW, kViewW, t, kSpeed, kPause);
        REQUIRE_THAT(dwellOffset, WithinAbs(-static_cast<double>(kMaxTravel), 1e-5));
    }

    // 3. Long-horizon & negative-time wraparound stability across t in [-50.0f, 500.0f]
    constexpr int kSweepSamples = 2200;
    for (int i = 0; i <= kSweepSamples; ++i)
    {
        const float frac = static_cast<float>(i) / static_cast<float>(kSweepSamples);
        const float t    = -50.0f + frac * 550.0f;
        const float off  = ComputeMarqueeOffset(kContentW, kViewW, t, kSpeed, kPause);
        REQUIRE(std::isfinite(off));
        REQUIRE(off >= -kMaxTravel - 1e-5f);
        REQUIRE(off <= 0.0f + 1e-6f);
        REQUIRE(off <= 0.0f);
    }
}

TEST_CASE("v4.4.0 SolveHorizontalToolbar & ComputeEditorToolbarLayout: zero-collision across 720p..4K & 16:10..21:9", "[ui][editor][toolbar][layout][v440]")
{
    // 1. Direct SolveHorizontalToolbar verification (empty, roomy, and over-constrained elastic shrink)
    const LayoutRect sampleBar{ 0.010f, 0.004f, 0.980f, 0.040f };
    const std::vector<LayoutRect> emptySolved = SolveHorizontalToolbar(sampleBar, {});
    REQUIRE(emptySolved.empty());

    constexpr std::array<ToolbarSlotSpec, 7> kMixedSlots = { {
        { 0, ToolbarAnchor::Left,   0.08f, 0.05f, 0.0f },
        { 1, ToolbarAnchor::Left,   0.26f, 0.10f, 2.0f },
        { 2, ToolbarAnchor::Center, 0.14f, 0.07f, 1.0f },
        { 3, ToolbarAnchor::Center, 0.14f, 0.07f, 1.0f },
        { 4, ToolbarAnchor::Right,  0.16f, 0.08f, 1.5f },
        { 5, ToolbarAnchor::Right,  0.14f, 0.07f, 1.0f },
        { 6, ToolbarAnchor::Right,  0.16f, 0.08f, 0.5f },
    } };

    const std::vector<LayoutRect> crampedSolved = SolveHorizontalToolbar(sampleBar, kMixedSlots, 0.005f, 0.008f);
    REQUIRE(crampedSolved.size() == kMixedSlots.size());
    for (const LayoutRect& r : crampedSolved)
    {
        REQUIRE(std::isfinite(r.x));
        REQUIRE(std::isfinite(r.y));
        REQUIRE(std::isfinite(r.width));
        REQUIRE(std::isfinite(r.height));
        REQUIRE(r.width > 0.0f);
        REQUIRE(r.height > 0.0f);
        REQUIRE(r.x >= sampleBar.x - 1e-5f);
        REQUIRE(r.y >= sampleBar.y - 1e-5f);
        REQUIRE(r.x + r.width <= sampleBar.x + sampleBar.width + 1e-5f);
        REQUIRE(r.y + r.height <= sampleBar.y + sampleBar.height + 1e-5f);
    }
    RequireZeroPairwiseHorizontalOverlap(crampedSolved);

    // 2. ComputeEditorToolbarLayout across 540p/720p..4K and 16:9, 16:10, 21:9 aspect ratios
    constexpr std::array<std::pair<int, int>, 8> kResolutions = { {
        {  960,  540 },
        { 1280,  720 },
        { 1600,  900 },
        { 1920, 1080 },
        { 2560, 1440 },
        { 2560, 1600 },
        { 3440, 1440 },
        { 3840, 2160 },
    } };

    for (const auto& [screenW, screenH] : kResolutions)
    {
        const EditorToolbarLayout layout = ComputeEditorToolbarLayout(screenW, screenH);

        REQUIRE(layout.barOuter.width > 0.0f && layout.barOuter.height > 0.0f);
        REQUIRE(layout.row1Rect.width > 0.0f && layout.row1Rect.height > 0.0f);
        REQUIRE(layout.row2Rect.width > 0.0f && layout.row2Rect.height > 0.0f);

        // Row 1 and Row 2 must never overlap vertically
        REQUIRE(layout.row1Rect.y + layout.row1Rect.height <= layout.row2Rect.y);

        const std::array<LayoutRect, 10> row1Rects = {
            layout.btnBack,
            layout.titleBadge,
            layout.btnDiffPrev,
            layout.diffLabel,
            layout.btnDiffNext,
            layout.btnDiffAdd,
            layout.btnHeaderProps,
            layout.btnSave,
            layout.btnExport,
            layout.btnPublish,
        };

        const std::array<LayoutRect, 13> row2Rects = {
            layout.btnPlay,
            layout.btnPreview,
            layout.btnUndo,
            layout.btnRedo,
            layout.toolBtns[0],
            layout.toolBtns[1],
            layout.toolBtns[2],
            layout.toolBtns[3],
            layout.bpmBadge,
            layout.btnSnapDec,
            layout.snapBadge,
            layout.btnSnapInc,
            layout.btnDoctor,
        };

        for (const LayoutRect& r : row1Rects)
        {
            REQUIRE(r.width > 0.0f && r.height > 0.0f);
            REQUIRE(r.x >= 0.0f && r.y >= 0.0f);
            REQUIRE(r.x + r.width <= 1.0f + 1e-5f);
            REQUIRE(r.y + r.height <= 0.094f + 1e-5f);
        }

        for (const LayoutRect& r : row2Rects)
        {
            REQUIRE(r.width > 0.0f && r.height > 0.0f);
            REQUIRE(r.x >= 0.0f && r.y >= 0.0f);
            REQUIRE(r.x + r.width <= 1.0f + 1e-5f);
            REQUIRE(r.y + r.height <= 0.094f + 1e-5f);
        }

        // Strictly zero horizontal collision within Row 1 and within Row 2
        RequireZeroPairwiseHorizontalOverlap(row1Rects);
        RequireZeroPairwiseHorizontalOverlap(row2Rects);

        // Strictly zero 2D AABB collision between Row 1 controls and Row 2 controls
        for (const LayoutRect& r1 : row1Rects)
        {
            for (const LayoutRect& r2 : row2Rects)
            {
                REQUIRE(!HasSignificantOverlap(r1, r2, 1e-5f));
            }
        }
    }
}
