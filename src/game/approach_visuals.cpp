#include "approach_visuals.h"

#include <algorithm>
#include <cmath>

namespace sakura::game
{

namespace
{

uint8_t LerpChannel(uint8_t from, uint8_t to, float t)
{
    const float clamped = std::clamp(t, 0.0f, 1.0f);
    const float value = static_cast<float>(from)
        + (static_cast<float>(to) - static_cast<float>(from)) * clamped;
    return static_cast<uint8_t>(std::lround(std::clamp(value, 0.0f, 255.0f)));
}

} // namespace

GuidanceColor LerpGuidanceColor(const GuidanceColor& from,
                                const GuidanceColor& to,
                                float t)
{
    return {
        LerpChannel(from.r, to.r, t),
        LerpChannel(from.g, to.g, t),
        LerpChannel(from.b, to.b, t),
        LerpChannel(from.a, to.a, t)
    };
}

float ComputeApproachColorBlend(int absDiffMs, int approachRangeMs)
{
    if (absDiffMs == 0) return 1.0f;

    const int safeRange = std::max(1, approachRangeMs);
    const float progress = 1.0f - std::clamp(
        static_cast<float>(absDiffMs) / static_cast<float>(safeRange),
        0.0f,
        1.0f);
    const float eased = 1.0f - std::pow(1.0f - progress, 1.8f);
    return std::min(0.92f, 0.12f + eased * 0.80f);
}

ApproachGradient BuildApproachGradient(int noteTimeMs,
                                       int currentTimeMs,
                                       int approachRangeMs,
                                       const GuidanceColor& noteColor,
                                       const GuidanceColor& startAccent,
                                       const GuidanceColor& endAccent)
{
    const int absDiffMs = std::abs(noteTimeMs - currentTimeMs);
    const float blend = ComputeApproachColorBlend(absDiffMs, approachRangeMs);

    return {
        LerpGuidanceColor(startAccent, noteColor, blend),
        LerpGuidanceColor(endAccent, noteColor, blend)
    };
}

float ComputeApproachWarmth(int absDiffMs, int approachRangeMs) noexcept
{
    if (absDiffMs <= 0) return 1.0f;

    const int safeRange = std::max(1, approachRangeMs);
    const float progress = 1.0f - std::clamp(
        static_cast<float>(absDiffMs) / static_cast<float>(safeRange),
        0.0f,
        1.0f);
    const float u = std::clamp((progress - 0.20f) / 0.80f, 0.0f, 1.0f);
    return u * u * (3.0f - 2.0f * u);
}

WarmApproachRingStyle BuildWarmApproachRingStyle(int noteTimeMs,
                                                 int currentTimeMs,
                                                 int approachRangeMs,
                                                 const GuidanceColor& noteColor,
                                                 const GuidanceColor& startAccent,
                                                 const GuidanceColor& endAccent,
                                                 int requestedSegments,
                                                 bool feverActive,
                                                 bool lowDistraction)
{
    const int absDiffMs = std::abs(noteTimeMs - currentTimeMs);
    const ApproachGradient base = BuildApproachGradient(
        noteTimeMs, currentTimeMs, approachRangeMs, noteColor, startAccent, endAccent);
    const float rawWarmth = ComputeApproachWarmth(absDiffMs, approachRangeMs);
    const float warmth = lowDistraction ? (rawWarmth * 0.55f) : rawWarmth;

    const GuidanceColor gildedAmber = feverActive
        ? GuidanceColor{ 255, 238, 172, base.endColor.a }
        : GuidanceColor{ 255, 224, 152, base.endColor.a };
    const GuidanceColor sakuraGold = feverActive
        ? GuidanceColor{ 255, 206, 218, base.startColor.a }
        : GuidanceColor{ 252, 188, 212, base.startColor.a };

    const float warmShift = (absDiffMs == 0)
        ? 0.0f
        : (warmth * (1.0f - 0.38f * warmth) * (feverActive ? 0.68f : 0.52f));
    const GuidanceColor midBase = LerpGuidanceColor(base.startColor, base.endColor, 0.5f);

    WarmApproachRingStyle style;
    style.startColor    = LerpGuidanceColor(base.startColor, sakuraGold, warmShift * 0.72f);
    style.warmMidColor  = (absDiffMs == 0)
        ? noteColor
        : LerpGuidanceColor(midBase, gildedAmber, std::min(0.85f, warmShift * 1.25f));
    style.endColor      = LerpGuidanceColor(base.endColor, gildedAmber, warmShift * 0.85f);
    style.haloColor     = {
        gildedAmber.r,
        gildedAmber.g,
        gildedAmber.b,
        static_cast<uint8_t>(std::lround(std::clamp(
            static_cast<float>(noteColor.a) * (lowDistraction ? 0.14f : 0.34f) * (0.30f + 0.70f * warmth),
            0.0f, 255.0f)))
    };
    style.warmth01      = warmth;
    style.thicknessMult = 1.0f + (lowDistraction ? 0.08f : 0.20f) * warmth;
    style.segmentCount  = std::clamp(requestedSegments, 24, 128);
    return style;
}

GuidanceColor SampleWarmApproachRingColor(const WarmApproachRingStyle& style,
                                          float ringProgress01)
{
    const float wrapped = ringProgress01 - std::floor(ringProgress01);
    const float mirrorT = 1.0f - std::abs(2.0f * wrapped - 1.0f);
    const float smoothT = mirrorT * mirrorT * (3.0f - 2.0f * mirrorT);
    if (smoothT <= 0.5f)
    {
        return LerpGuidanceColor(style.startColor, style.warmMidColor, smoothT * 2.0f);
    }
    return LerpGuidanceColor(style.warmMidColor, style.endColor, (smoothT - 0.5f) * 2.0f);
}

} // namespace sakura::game