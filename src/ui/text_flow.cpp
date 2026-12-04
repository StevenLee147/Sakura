// text_flow.cpp — UTF-8 codepoint-safe ellipsis truncation, smooth marquee math, and collision-free toolbar solver (zero SDL dependency)

#include "ui/text_flow.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sakura::ui
{

SolvedTextFit FitOrEllipsizeUtf8(std::string_view utf8Text,
                                 float maxWidth,
                                 const TextWidthMeasureFn& measureAtBaseSize,
                                 float minScale,
                                 std::string_view ellipsis)
{
    const float clampedMinScale = std::isfinite(minScale)
        ? std::clamp(minScale, 0.50f, 1.0f)
        : 0.86f;

    if (utf8Text.empty())
    {
        return SolvedTextFit{ {}, 1.0f, false };
    }
    if (!std::isfinite(maxWidth) || maxWidth <= 0.0f)
    {
        return SolvedTextFit{ {}, clampedMinScale, true };
    }
    if (!measureAtBaseSize)
    {
        return SolvedTextFit{ std::string(utf8Text), 1.0f, false };
    }

    const float fullW = measureAtBaseSize(utf8Text);
    if (!std::isfinite(fullW) || fullW <= maxWidth)
    {
        return SolvedTextFit{ std::string(utf8Text), 1.0f, false };
    }

    if (fullW * clampedMinScale <= maxWidth)
    {
        const float fitScale = std::clamp(maxWidth / fullW, clampedMinScale, 1.0f);
        return SolvedTextFit{ std::string(utf8Text), fitScale, false };
    }

    std::vector<std::size_t> offsets;
    offsets.reserve(utf8Text.size() + 1U);
    for (std::size_t i = 0; i < utf8Text.size(); ++i)
    {
        const unsigned char byte = static_cast<unsigned char>(utf8Text[i]);
        if (i == 0U || (byte & 0xC0u) != 0x80u)
        {
            offsets.push_back(i);
        }
    }
    offsets.push_back(utf8Text.size());

    const float targetBaseBudget = maxWidth / clampedMinScale;
    if (measureAtBaseSize(ellipsis) > targetBaseBudget)
    {
        return SolvedTextFit{ {}, clampedMinScale, true };
    }

    const std::size_t numCodepoints = offsets.size() - 1U;
    std::size_t lo = 0U;
    std::size_t hi = numCodepoints;
    while (lo + 1U < hi)
    {
        const std::size_t mid = lo + (hi - lo) / 2U;
        std::string candidate;
        candidate.reserve(offsets[mid] + ellipsis.size());
        candidate.append(utf8Text.substr(0U, offsets[mid]));
        candidate.append(ellipsis);
        if (measureAtBaseSize(candidate) <= targetBaseBudget)
        {
            lo = mid;
        }
        else
        {
            hi = mid;
        }
    }

    std::string result;
    result.reserve(offsets[lo] + ellipsis.size());
    result.append(utf8Text.substr(0U, offsets[lo]));
    result.append(ellipsis);
    return SolvedTextFit{ std::move(result), clampedMinScale, true };
}

std::string EllipsizeUtf8(std::string_view utf8Text,
                          float maxWidth,
                          const TextWidthMeasureFn& measureFn,
                          std::string_view ellipsis)
{
    return FitOrEllipsizeUtf8(utf8Text, maxWidth, measureFn, 1.0f, ellipsis).text;
}

float ComputeMarqueeOffset(float contentWidth,
                           float viewportWidth,
                           float elapsedSec,
                           float speedNormPerSec,
                           float pauseSec) noexcept
{
    if (!std::isfinite(contentWidth) || !std::isfinite(viewportWidth) ||
        !std::isfinite(elapsedSec) || !std::isfinite(speedNormPerSec) ||
        contentWidth <= viewportWidth || viewportWidth <= 0.0f || speedNormPerSec <= 0.0f)
    {
        return 0.0f;
    }

    const float maxTravel = contentWidth - viewportWidth;
    const float pause     = std::isfinite(pauseSec) ? std::max(0.0f, pauseSec) : 0.0f;
    const float fwdDur    = maxTravel / speedNormPerSec;
    const float retDur    = std::max(0.25f, fwdDur * 0.45f);
    const float period    = pause + fwdDur + pause + retDur;
    if (!std::isfinite(period) || period <= 0.0f)
    {
        return 0.0f;
    }

    float t = std::fmod(elapsedSec, period);
    if (t < 0.0f)
    {
        t += period;
    }
    if (t >= period)
    {
        t = 0.0f;
    }

    // Segment 1: start dwell [0, pause)
    if (t < pause)
    {
        return 0.0f;
    }

    // Segment 2: linear forward glide [pause, pause + fwdDur)
    if (t < pause + fwdDur)
    {
        const float u = (fwdDur > 0.0f) ? std::clamp((t - pause) / fwdDur, 0.0f, 1.0f) : 1.0f;
        return std::clamp(-maxTravel * u, -maxTravel, 0.0f);
    }

    // Segment 3: end dwell [pause + fwdDur, 2*pause + fwdDur)
    if (t < pause + fwdDur + pause)
    {
        return -maxTravel;
    }

    // Segment 4: smoothstep return to 0.0f
    const float u      = (retDur > 0.0f) ? std::clamp((t - (pause + fwdDur + pause)) / retDur, 0.0f, 1.0f) : 1.0f;
    const float smooth = u * u * (3.0f - 2.0f * u);
    return std::clamp(-maxTravel * (1.0f - smooth), -maxTravel, 0.0f);
}

std::vector<LayoutRect> SolveHorizontalToolbar(LayoutRect barRect,
                                               std::span<const ToolbarSlotSpec> slots,
                                               float minGap,
                                               float horizontalPadding)
{
    std::vector<LayoutRect> out(slots.size());
    if (slots.empty())
    {
        return out;
    }

    if (!std::isfinite(barRect.x) || !std::isfinite(barRect.y) ||
        !std::isfinite(barRect.width) || !std::isfinite(barRect.height) ||
        barRect.width <= 0.0f || barRect.height <= 0.0f)
    {
        const float safeX = std::isfinite(barRect.x) ? barRect.x : 0.0f;
        const float safeY = std::isfinite(barRect.y) ? barRect.y : 0.0f;
        const float safeH = std::isfinite(barRect.height) ? std::max(0.0f, barRect.height) : 0.0f;
        std::fill(out.begin(), out.end(), LayoutRect{ safeX, safeY, 0.0f, safeH });
        return out;
    }

    std::vector<std::size_t> leftIdx;
    std::vector<std::size_t> centerIdx;
    std::vector<std::size_t> rightIdx;
    leftIdx.reserve(slots.size());
    centerIdx.reserve(slots.size());
    rightIdx.reserve(slots.size());

    std::vector<float> widths(slots.size(), 0.0f);
    std::vector<float> minWidths(slots.size(), 0.0f);
    std::vector<float> shrinkWeights(slots.size(), 0.0f);

    for (std::size_t i = 0; i < slots.size(); ++i)
    {
        const float pref = std::isfinite(slots[i].preferredW) ? std::max(0.0f, slots[i].preferredW) : 0.0f;
        const float minW = std::isfinite(slots[i].minW) ? std::clamp(slots[i].minW, 0.0f, pref) : 0.0f;
        const float flex = std::isfinite(slots[i].flexShrink) ? std::max(0.0f, slots[i].flexShrink) : 0.0f;
        widths[i]        = pref;
        minWidths[i]     = minW;
        shrinkWeights[i] = flex;

        switch (slots[i].anchor)
        {
        case ToolbarAnchor::Center:
            centerIdx.push_back(i);
            break;
        case ToolbarAnchor::Right:
            rightIdx.push_back(i);
            break;
        case ToolbarAnchor::Left:
        default:
            leftIdx.push_back(i);
            break;
        }
    }

    float effectiveGap = std::isfinite(minGap) ? std::max(0.0f, minGap) : 0.0f;
    float effectivePad = std::isfinite(horizontalPadding) ? std::max(0.0f, horizontalPadding) : 0.0f;

    const std::size_t intraGapCount =
        (leftIdx.size() > 1U ? leftIdx.size() - 1U : 0U) +
        (centerIdx.size() > 1U ? centerIdx.size() - 1U : 0U) +
        (rightIdx.size() > 1U ? rightIdx.size() - 1U : 0U);
    const std::size_t nonEmptyGroups =
        (leftIdx.empty() ? 0U : 1U) +
        (centerIdx.empty() ? 0U : 1U) +
        (rightIdx.empty() ? 0U : 1U);
    const std::size_t interGroupCount = (nonEmptyGroups > 1U) ? (nonEmptyGroups - 1U) : 0U;

    auto sumWidths = [&widths]() noexcept -> float
    {
        float total = 0.0f;
        for (const float w : widths)
        {
            total += w;
        }
        return total;
    };

    const float totalGaps  = static_cast<float>(intraGapCount) * effectiveGap +
                             static_cast<float>(interGroupCount) * (effectiveGap * 1.5f);
    const float innerAvail = barRect.width - 2.0f * effectivePad;

    // Stage 1: weighted flex-shrink toward minW
    if (innerAvail > 0.0f && (sumWidths() + totalGaps) > innerAvail)
    {
        for (std::size_t iter = 0; iter < slots.size(); ++iter)
        {
            const float deficit = (sumWidths() + totalGaps) - innerAvail;
            if (deficit <= 1e-7f)
            {
                break;
            }

            float activeWeightSum = 0.0f;
            for (std::size_t i = 0; i < slots.size(); ++i)
            {
                if (widths[i] > minWidths[i] + 1e-7f && shrinkWeights[i] > 0.0f)
                {
                    activeWeightSum += shrinkWeights[i];
                }
            }
            if (activeWeightSum <= 0.0f)
            {
                break;
            }

            bool clampedAny = false;
            for (std::size_t i = 0; i < slots.size(); ++i)
            {
                if (widths[i] > minWidths[i] + 1e-7f && shrinkWeights[i] > 0.0f)
                {
                    const float proposed = widths[i] - deficit * (shrinkWeights[i] / activeWeightSum);
                    if (proposed <= minWidths[i])
                    {
                        widths[i]  = minWidths[i];
                        clampedAny = true;
                    }
                }
            }

            if (!clampedAny)
            {
                for (std::size_t i = 0; i < slots.size(); ++i)
                {
                    if (widths[i] > minWidths[i] + 1e-7f && shrinkWeights[i] > 0.0f)
                    {
                        widths[i] = std::max(minWidths[i], widths[i] - deficit * (shrinkWeights[i] / activeWeightSum));
                    }
                }
                break;
            }
        }
    }

    // Stage 2: proportional scale-down of widths, gaps, and padding if minimum widths + gaps still overflow
    float effectiveGroupGap = effectiveGap * 1.5f;
    const float totalNeeded = 2.0f * effectivePad + sumWidths() +
                              static_cast<float>(intraGapCount) * effectiveGap +
                              static_cast<float>(interGroupCount) * effectiveGroupGap;
    if (totalNeeded > barRect.width && totalNeeded > 0.0f)
    {
        const float scale = (barRect.width / totalNeeded) * 0.99999f;
        for (float& w : widths)
        {
            w *= scale;
        }
        effectiveGap      *= scale;
        effectiveGroupGap *= scale;
        effectivePad      *= scale;
    }

    const float barRight   = barRect.x + barRect.width;
    const float innerLeft  = std::min(barRect.x + effectivePad, barRight);
    const float innerRight = std::max(innerLeft, barRight - effectivePad);

    auto groupTotalWidth = [&](const std::vector<std::size_t>& group) noexcept -> float
    {
        if (group.empty())
        {
            return 0.0f;
        }
        float w = static_cast<float>(group.size() - 1U) * effectiveGap;
        for (const std::size_t idx : group)
        {
            w += widths[idx];
        }
        return w;
    };

    // 1. Position Left flush-left
    float curLeftX = innerLeft;
    for (std::size_t k = 0; k < leftIdx.size(); ++k)
    {
        const std::size_t idx = leftIdx[k];
        const float w = std::min(widths[idx], std::max(0.0f, innerRight - curLeftX));
        out[idx] = LayoutRect{ curLeftX, barRect.y, w, barRect.height };
        curLeftX = out[idx].x + out[idx].width + (k + 1U < leftIdx.size() ? effectiveGap : 0.0f);
    }
    const float leftGroupRightEdge = leftIdx.empty()
        ? innerLeft
        : (out[leftIdx.back()].x + out[leftIdx.back()].width);

    // 2. Position Right flush-right
    const float rightGroupW    = groupTotalWidth(rightIdx);
    const float minRightStartX = leftIdx.empty()
        ? innerLeft
        : std::min(innerRight, leftGroupRightEdge + effectiveGroupGap);
    const float rightStartX = rightIdx.empty()
        ? innerRight
        : std::clamp(innerRight - rightGroupW, minRightStartX, innerRight);
    float curRightX = rightStartX;
    for (std::size_t k = 0; k < rightIdx.size(); ++k)
    {
        const std::size_t idx = rightIdx[k];
        const float w = std::min(widths[idx], std::max(0.0f, innerRight - curRightX));
        out[idx] = LayoutRect{ curRightX, barRect.y, w, barRect.height };
        curRightX = out[idx].x + out[idx].width + (k + 1U < rightIdx.size() ? effectiveGap : 0.0f);
    }
    const float rightGroupLeftEdge = rightIdx.empty()
        ? innerRight
        : out[rightIdx.front()].x;

    // 3. Position Center around bar midpoint, strictly clamped between Left and Right
    if (!centerIdx.empty())
    {
        const float minCenterLeft = leftIdx.empty()
            ? innerLeft
            : (leftGroupRightEdge + effectiveGroupGap);
        const float maxCenterRight = rightIdx.empty()
            ? innerRight
            : std::max(minCenterLeft, rightGroupLeftEdge - effectiveGroupGap);
        const float availCenterSpan = std::max(0.0f, maxCenterRight - minCenterLeft);

        float centerGroupW = groupTotalWidth(centerIdx);
        float centerGap    = effectiveGap;
        float centerScale  = 1.0f;
        if (centerGroupW > availCenterSpan && centerGroupW > 0.0f)
        {
            centerScale  = (availCenterSpan / centerGroupW) * 0.99999f;
            centerGap   *= centerScale;
            centerGroupW *= centerScale;
        }

        const float idealCenterStart = (barRect.x + barRect.width * 0.5f) - centerGroupW * 0.5f;
        const float maxCenterStart   = std::max(minCenterLeft, maxCenterRight - centerGroupW);
        float curCenterX             = std::clamp(idealCenterStart, minCenterLeft, maxCenterStart);

        for (std::size_t k = 0; k < centerIdx.size(); ++k)
        {
            const std::size_t idx = centerIdx[k];
            const float w = std::min(widths[idx] * centerScale, std::max(0.0f, maxCenterRight - curCenterX));
            out[idx] = LayoutRect{ curCenterX, barRect.y, w, barRect.height };
            curCenterX = out[idx].x + out[idx].width + (k + 1U < centerIdx.size() ? centerGap : 0.0f);
        }
    }

    return out;
}

EditorToolbarLayout ComputeEditorToolbarLayout(int screenWidth, int screenHeight) noexcept
{
    EditorToolbarLayout layout{};
    layout.barOuter = LayoutRect{ 0.0f, 0.0f, 1.0f, 0.092f };
    layout.row1Rect = LayoutRect{ 0.0f, 0.005f, 1.0f, 0.038f };
    layout.row2Rect = LayoutRect{ 0.0f, 0.049f, 1.0f, 0.038f };

    const float safeW      = static_cast<float>(std::max(1, screenWidth));
    const float safeH      = static_cast<float>(std::max(1, screenHeight));
    const float aspect     = safeW / safeH;
    constexpr float kRefAspect = 16.0f / 9.0f;
    const float widthScale = std::clamp(kRefAspect / aspect, 0.72f, 1.25f);

    // Row 1: Left (btnBack, titleBadge, btnDiffPrev, diffLabel, btnDiffNext, btnDiffAdd),
    //        Right (btnHeaderProps, btnSave, btnExport, btnPublish)
    const std::array<ToolbarSlotSpec, 10> row1Specs{{
        { 0, ToolbarAnchor::Left,  0.064f * widthScale, 0.048f,              0.5f },
        { 1, ToolbarAnchor::Left,  0.230f,              0.110f,              2.4f },
        { 2, ToolbarAnchor::Left,  0.026f * widthScale, 0.022f * widthScale, 0.0f },
        { 3, ToolbarAnchor::Left,  0.118f * widthScale, 0.080f,              1.2f },
        { 4, ToolbarAnchor::Left,  0.026f * widthScale, 0.022f * widthScale, 0.0f },
        { 5, ToolbarAnchor::Left,  0.058f * widthScale, 0.044f,              0.7f },
        { 6, ToolbarAnchor::Right, 0.088f * widthScale, 0.064f,              0.8f },
        { 7, ToolbarAnchor::Right, 0.088f * widthScale, 0.064f,              0.8f },
        { 8, ToolbarAnchor::Right, 0.096f * widthScale, 0.068f,              0.8f },
        { 9, ToolbarAnchor::Right, 0.092f * widthScale, 0.068f,              0.6f }
    }};

    const std::vector<LayoutRect> row1 = SolveHorizontalToolbar(layout.row1Rect, row1Specs, 0.005f, 0.008f);
    if (row1.size() == row1Specs.size())
    {
        layout.btnBack        = row1[0];
        layout.titleBadge     = row1[1];
        layout.btnDiffPrev    = row1[2];
        layout.diffLabel      = row1[3];
        layout.btnDiffNext    = row1[4];
        layout.btnDiffAdd     = row1[5];
        layout.btnHeaderProps = row1[6];
        layout.btnSave        = row1[7];
        layout.btnExport      = row1[8];
        layout.btnPublish     = row1[9];
    }

    // Row 2: Left (btnPlay, btnPreview, btnUndo, btnRedo),
    //        Center (toolBtns[0..3]),
    //        Right (bpmBadge, btnSnapDec, snapBadge, btnSnapInc, btnDoctor)
    const std::array<ToolbarSlotSpec, 13> row2Specs{{
        {  0, ToolbarAnchor::Left,   0.078f * widthScale, 0.056f,              0.6f },
        {  1, ToolbarAnchor::Left,   0.082f * widthScale, 0.058f,              0.7f },
        {  2, ToolbarAnchor::Left,   0.068f * widthScale, 0.050f,              0.8f },
        {  3, ToolbarAnchor::Left,   0.068f * widthScale, 0.050f,              0.8f },
        {  4, ToolbarAnchor::Center, 0.066f * widthScale, 0.048f,              0.8f },
        {  5, ToolbarAnchor::Center, 0.066f * widthScale, 0.048f,              0.8f },
        {  6, ToolbarAnchor::Center, 0.066f * widthScale, 0.048f,              0.8f },
        {  7, ToolbarAnchor::Center, 0.066f * widthScale, 0.048f,              0.8f },
        {  8, ToolbarAnchor::Right,  0.092f * widthScale, 0.066f,              1.0f },
        {  9, ToolbarAnchor::Right,  0.026f * widthScale, 0.022f * widthScale, 0.0f },
        { 10, ToolbarAnchor::Right,  0.054f * widthScale, 0.040f,              0.6f },
        { 11, ToolbarAnchor::Right,  0.026f * widthScale, 0.022f * widthScale, 0.0f },
        { 12, ToolbarAnchor::Right,  0.122f * widthScale, 0.086f,              1.4f }
    }};

    const std::vector<LayoutRect> row2 = SolveHorizontalToolbar(layout.row2Rect, row2Specs, 0.005f, 0.008f);
    if (row2.size() == row2Specs.size())
    {
        layout.btnPlay      = row2[0];
        layout.btnPreview   = row2[1];
        layout.btnUndo      = row2[2];
        layout.btnRedo      = row2[3];
        layout.toolBtns[0]  = row2[4];
        layout.toolBtns[1]  = row2[5];
        layout.toolBtns[2]  = row2[6];
        layout.toolBtns[3]  = row2[7];
        layout.bpmBadge     = row2[8];
        layout.btnSnapDec   = row2[9];
        layout.snapBadge    = row2[10];
        layout.btnSnapInc   = row2[11];
        layout.btnDoctor    = row2[12];
    }

    return layout;
}

} // namespace sakura::ui
