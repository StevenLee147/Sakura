#include "effects/stage_vfx_profile.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace sakura::effects
{

namespace
{

float Clamp01(float value) noexcept
{
    if (std::isnan(value))
    {
        return 0.0f;
    }
    if (value <= 0.0f)
    {
        return 0.0f;
    }
    if (value >= 1.0f)
    {
        return 1.0f;
    }
    return value;
}

float SmoothStep01(float value) noexcept
{
    const float s = Clamp01(value);
    return s * s * (3.0f - 2.0f * s);
}

} // namespace

StageVfxParams ComputeStageVfxProfile(const StageVfxInputs& in) noexcept
{
    StageVfxParams out{};

    const int  safeW     = std::max(in.renderWidth, 1);
    const int  safeH     = std::max(in.renderHeight, 1);
    const int  shortSide = std::min(safeW, safeH);
    const int  combo     = std::max(in.combo, 0);
    const bool quietMode = in.lowDistraction || in.reducedMotion;

    const float res01 = Clamp01(static_cast<float>(shortSide - 720) / 1440.0f);

    // 1. Slider spline subdivisions: 720p->8, 1080p->11, 1440p->14, 2160p+->17, hard cap <= 18
    int subdivisions = 8;
    if (shortSide <= 720)
    {
        subdivisions = 8;
    }
    else if (shortSide <= 1440)
    {
        const float t = static_cast<float>(shortSide - 720) / 720.0f;
        subdivisions  = static_cast<int>(std::lround(8.0f + 6.0f * t));
    }
    else if (shortSide <= 2160)
    {
        const float t = static_cast<float>(shortSide - 1440) / 720.0f;
        subdivisions  = static_cast<int>(std::lround(14.0f + 3.0f * t));
    }
    else
    {
        const float extra = static_cast<float>(std::min(shortSide - 2160, 2160)) / 2160.0f;
        subdivisions      = static_cast<int>(std::lround(17.0f + extra));
    }
    out.sliderSubdivisions = std::clamp(subdivisions, 8, 18);

    // 2. Approach ring tessellation segments: 32..72 (even counts)
    int ringSegments = 32;
    if (shortSide <= 720)
    {
        ringSegments = 32;
    }
    else if (shortSide <= 1440)
    {
        const float t = static_cast<float>(shortSide - 720) / 720.0f;
        ringSegments  = static_cast<int>(std::lround(32.0f + 24.0f * t));
    }
    else
    {
        const float t = Clamp01(static_cast<float>(shortSide - 1440) / 720.0f);
        ringSegments  = static_cast<int>(std::lround(56.0f + 16.0f * t));
    }
    if (ringSegments % 2 != 0)
    {
        ++ringSegments;
    }
    out.approachRingSegments = std::clamp(ringSegments, 32, 72);

    // 3. Approach stroke & halo glow scale
    out.approachStrokeNorm = std::clamp(0.0028f - 0.0006f * res01, 0.0020f, 0.0030f);

    float glowScale = 1.0f + 0.04f * res01;
    if (combo >= 100)
    {
        glowScale += 0.12f;
    }
    else if (combo >= 50)
    {
        glowScale += 0.06f;
    }
    if (in.feverActive)
    {
        glowScale += 0.12f;
    }
    out.glowRadiusScale = quietMode
        ? 0.82f
        : std::clamp(glowScale, 0.80f, 1.35f);

    // 4. Synergy link arc samples: 12..24 across 720p..2160p, hard cap <= 28
    int arcSamples = 12;
    if (shortSide <= 720)
    {
        arcSamples = 12;
    }
    else if (shortSide <= 1440)
    {
        const float t = static_cast<float>(shortSide - 720) / 720.0f;
        arcSamples    = static_cast<int>(std::lround(12.0f + 8.0f * t));
    }
    else if (shortSide <= 2160)
    {
        const float t = static_cast<float>(shortSide - 1440) / 720.0f;
        arcSamples    = static_cast<int>(std::lround(20.0f + 4.0f * t));
    }
    else
    {
        const float extra = static_cast<float>(std::min(shortSide - 2160, 2160)) / 2160.0f;
        arcSamples        = static_cast<int>(std::lround(24.0f + 2.0f * extra));
    }
    if (in.feverActive && !quietMode)
    {
        arcSamples += 2;
    }
    out.linkArcSamples = std::clamp(arcSamples, 12, 28);

    out.linkArcSagNorm = quietMode
        ? 0.028f
        : std::clamp(0.042f + (in.feverActive ? 0.008f : 0.0f) + (combo >= 100 ? 0.004f : 0.0f),
                     0.024f, 0.060f);

    // 5. Concurrent particle budget: 240..520 scaled by resolution, combo, and Fever
    int baseParticles = 240;
    if (shortSide <= 720)
    {
        baseParticles = 240;
    }
    else if (shortSide <= 1440)
    {
        const float t = static_cast<float>(shortSide - 720) / 720.0f;
        baseParticles = static_cast<int>(std::lround(240.0f + 120.0f * t));
    }
    else
    {
        const float t = Clamp01(static_cast<float>(shortSide - 1440) / 720.0f);
        baseParticles = static_cast<int>(std::lround(360.0f + 40.0f * t));
    }

    const int cappedCombo = std::min(combo, 500);
    int comboBonus = 0;
    if (cappedCombo >= 200)
    {
        comboBonus = 70;
    }
    else if (cappedCombo >= 100)
    {
        comboBonus = 50 + ((cappedCombo - 100) * 20) / 100;
    }
    else if (cappedCombo >= 50)
    {
        comboBonus = 25 + ((cappedCombo - 50) * 20) / 50;
    }
    else
    {
        comboBonus = (cappedCombo * 20) / 50;
    }

    const int feverBonus = in.feverActive ? 50 : 0;
    const int fullBudget = std::clamp(baseParticles + comboBonus + feverBonus, 240, 520);

    if (quietMode)
    {
        const int conservativeCap = (in.lowDistraction && in.reducedMotion) ? 120 : 160;
        out.maxActiveParticles    = std::clamp(baseParticles / 2, 96, conservativeCap);
    }
    else
    {
        out.maxActiveParticles = fullBudget;
    }

    // 6. Stage atmosphere & strict accessibility zeroing
    if (quietMode)
    {
        out.edgeVignetteIntensity   = 0.0f;
        out.cameraShakeScale        = 0.0f;
        out.keybeamHeightNorm       = 0.16f;
        out.comboMilestoneWaveAlpha = 0.0f;
    }
    else
    {
        float vignette = 0.08f;
        if (combo >= 200)
        {
            vignette = 0.22f;
        }
        else if (combo >= 100)
        {
            vignette = 0.18f;
        }
        else if (combo >= 50)
        {
            vignette = 0.13f;
        }
        if (in.feverActive)
        {
            vignette += 0.14f;
        }
        out.edgeVignetteIntensity = std::clamp(vignette, 0.0f, 0.38f);

        out.cameraShakeScale = in.feverActive ? 1.10f : 1.0f;

        float keybeam = 0.22f;
        if (combo >= 100)
        {
            keybeam += 0.03f;
        }
        else if (combo >= 50)
        {
            keybeam += 0.015f;
        }
        if (in.feverActive)
        {
            keybeam += 0.03f;
        }
        out.keybeamHeightNorm = std::clamp(keybeam, 0.18f, 0.30f);

        float waveAlpha = 0.0f;
        if (combo >= 200)
        {
            waveAlpha = 0.55f;
        }
        else if (combo >= 100)
        {
            waveAlpha = 0.42f;
        }
        else if (combo >= 50)
        {
            waveAlpha = 0.28f;
        }
        if (in.feverActive)
        {
            waveAlpha = std::max(waveAlpha, 0.40f) + 0.10f;
        }
        out.comboMilestoneWaveAlpha = std::clamp(waveAlpha, 0.0f, 0.70f);
    }

    return out;
}

std::vector<StagePoint> SampleSynergyLinkArc(StagePoint leftNote,
                                             StagePoint rightNote,
                                             int sampleCount,
                                             float arcLiftNorm,
                                             float timePhase)
{
    const StagePoint p0{ Clamp01(leftNote.x), Clamp01(leftNote.y) };
    const StagePoint p2{ Clamp01(rightNote.x), Clamp01(rightNote.y) };

    const float safeLift  = std::isfinite(arcLiftNorm)
        ? std::clamp(arcLiftNorm, -0.5f, 0.5f)
        : 0.045f;
    const float safePhase = std::isfinite(timePhase) ? timePhase : 0.0f;
    const float shimmer   = 0.006f * std::sin(safePhase);

    const float midX = 0.5f * (p0.x + p2.x);
    const float midY = 0.5f * (p0.y + p2.y);
    const StagePoint p1{
        Clamp01(midX),
        Clamp01(midY - (safeLift + shimmer))
    };

    const int  segments   = std::clamp(sampleCount, 2, 4096);
    const auto pointCount = static_cast<std::size_t>(segments) + 1U;

    std::vector<StagePoint> points;
    points.reserve(pointCount);

    points.push_back(p0);
    for (int i = 1; i < segments; ++i)
    {
        const float t   = static_cast<float>(i) / static_cast<float>(segments);
        const float inv = 1.0f - t;
        const float w0  = inv * inv;
        const float w1  = 2.0f * inv * t;
        const float w2  = t * t;

        points.push_back(StagePoint{
            Clamp01(w0 * p0.x + w1 * p1.x + w2 * p2.x),
            Clamp01(w0 * p0.y + w1 * p1.y + w2 * p2.y)
        });
    }
    points.push_back(p2);

    return points;
}

float ComputeCurtainBladeAlpha(int bladeIndex,
                               int bladeCount,
                               float progress01,
                               bool reducedMotion) noexcept
{
    const float t = Clamp01(progress01);
    if (t <= 0.0f)
    {
        return 0.0f;
    }
    if (t >= 1.0f)
    {
        return 1.0f;
    }

    if (reducedMotion || bladeCount <= 1)
    {
        return SmoothStep01(t);
    }

    const int safeCount = std::max(bladeCount, 2);
    const int safeIndex = std::clamp(bladeIndex, 0, safeCount - 1);

    constexpr float kStaggerSpan = 0.35f;
    constexpr float kBladeWindow = 1.0f - kStaggerSpan;

    const float order01 = static_cast<float>(safeIndex) / static_cast<float>(safeCount - 1);
    const float start   = order01 * kStaggerSpan;
    const float local   = Clamp01((t - start) / kBladeWindow);
    return SmoothStep01(local);
}

} // namespace sakura::effects
