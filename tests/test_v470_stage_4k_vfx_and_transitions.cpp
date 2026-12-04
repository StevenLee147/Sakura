// tests/test_v470_stage_4k_vfx_and_transitions.cpp — v4.7.0 StageVfxProfile 4K geometry, Synergy Link Arc & Curtain Blade transition tests
// Pure C++20 cross-platform unit tests (zero SDL headers/dependencies; Windows MSVC /W4 /WX & Linux GCC compatible)

#include "test_framework.h"

#include "effects/stage_vfx_profile.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

using sakura::effects::ComputeCurtainBladeAlpha;
using sakura::effects::ComputeStageVfxProfile;
using sakura::effects::SampleSynergyLinkArc;
using sakura::effects::StagePoint;
using sakura::effects::StageVfxInputs;
using sakura::effects::StageVfxParams;
using sakura::tests::Matchers::WithinAbs;

namespace
{

bool IsUnitPoint(const StagePoint& pt) noexcept
{
    return std::isfinite(pt.x) && std::isfinite(pt.y) &&
           pt.x >= 0.0f && pt.x <= 1.0f &&
           pt.y >= 0.0f && pt.y <= 1.0f;
}

} // namespace

TEST_CASE("v4.7.0 StageVfxProfile: 720p to 4K/8K resolution scaling, caps, and shortSide symmetry",
          "[effects][stage][4k][v470]")
{
    const StageVfxParams p720  = ComputeStageVfxProfile(StageVfxInputs{ 1280,  720, 0, false, false, false });
    const StageVfxParams p1080 = ComputeStageVfxProfile(StageVfxInputs{ 1920, 1080, 0, false, false, false });
    const StageVfxParams p1440 = ComputeStageVfxProfile(StageVfxInputs{ 2560, 1440, 0, false, false, false });
    const StageVfxParams p2160 = ComputeStageVfxProfile(StageVfxInputs{ 3840, 2160, 0, false, false, false });
    const StageVfxParams p4320 = ComputeStageVfxProfile(StageVfxInputs{ 7680, 4320, 0, false, false, false });

    // Exact sliderSubdivisions targets: 720p->8, 1080p->11, 1440p->14, 2160p->17, hard cap <= 18
    REQUIRE(p720.sliderSubdivisions == 8);
    REQUIRE(p1080.sliderSubdivisions == 11);
    REQUIRE(p1440.sliderSubdivisions == 14);
    REQUIRE(p2160.sliderSubdivisions == 17);
    REQUIRE(p2160.sliderSubdivisions > p720.sliderSubdivisions);
    REQUIRE(p4320.sliderSubdivisions >= 17);
    REQUIRE(p4320.sliderSubdivisions <= 18);

    // Extreme high resolution + Fever still respects strict hard caps
    const StageVfxParams pExtreme = ComputeStageVfxProfile(
        StageVfxInputs{ 15360, 8640, 9999, true, false, false });
    REQUIRE(pExtreme.sliderSubdivisions <= 18);
    REQUIRE(pExtreme.approachRingSegments >= 32);
    REQUIRE(pExtreme.approachRingSegments <= 72);
    REQUIRE(pExtreme.linkArcSamples >= 12);
    REQUIRE(pExtreme.linkArcSamples <= 28);
    REQUIRE(pExtreme.maxActiveParticles >= 240);
    REQUIRE(pExtreme.maxActiveParticles <= 520);

    // approachRingSegments monotonic in [32, 72] and even
    REQUIRE(p720.approachRingSegments == 32);
    REQUIRE(p1080.approachRingSegments >= p720.approachRingSegments);
    REQUIRE(p1440.approachRingSegments >= p1080.approachRingSegments);
    REQUIRE(p2160.approachRingSegments == 72);
    REQUIRE(p720.approachRingSegments % 2 == 0);
    REQUIRE(p1080.approachRingSegments % 2 == 0);
    REQUIRE(p1440.approachRingSegments % 2 == 0);
    REQUIRE(p2160.approachRingSegments % 2 == 0);

    // linkArcSamples monotonic in [12, 24] across 720p..2160p baseline
    REQUIRE(p720.linkArcSamples == 12);
    REQUIRE(p1080.linkArcSamples >= p720.linkArcSamples);
    REQUIRE(p1440.linkArcSamples >= p1080.linkArcSamples);
    REQUIRE(p2160.linkArcSamples == 24);

    // shortSide = min(max(w,1), max(h,1)) holds for ultrawide, portrait, zero, and negative sizes
    const StageVfxParams pUltrawide1440 = ComputeStageVfxProfile(StageVfxInputs{ 3440, 1440, 0, false, false, false });
    const StageVfxParams pPortrait2160  = ComputeStageVfxProfile(StageVfxInputs{ 2160, 3840, 0, false, false, false });
    REQUIRE(pUltrawide1440.sliderSubdivisions == p1440.sliderSubdivisions);
    REQUIRE(pPortrait2160.sliderSubdivisions == p2160.sliderSubdivisions);
    REQUIRE(pPortrait2160.approachRingSegments == p2160.approachRingSegments);

    const StageVfxParams pDegenerate = ComputeStageVfxProfile(StageVfxInputs{ 0, -1080, -25, false, false, false });
    REQUIRE(pDegenerate.sliderSubdivisions == 8);
    REQUIRE(pDegenerate.approachRingSegments == 32);
    REQUIRE(pDegenerate.linkArcSamples == 12);
    REQUIRE(pDegenerate.maxActiveParticles == 240);
}

TEST_CASE("v4.7.0 StageVfxProfile: combo/Fever particle scaling and strict lowDistraction/reducedMotion zeroing",
          "[effects][stage][accessibility][v470]")
{
    const StageVfxParams c0     = ComputeStageVfxProfile(StageVfxInputs{ 1920, 1080,   0, false, false, false });
    const StageVfxParams c50    = ComputeStageVfxProfile(StageVfxInputs{ 1920, 1080,  50, false, false, false });
    const StageVfxParams c100   = ComputeStageVfxProfile(StageVfxInputs{ 1920, 1080, 100, false, false, false });
    const StageVfxParams c200   = ComputeStageVfxProfile(StageVfxInputs{ 1920, 1080, 200, false, false, false });
    const StageVfxParams cFever = ComputeStageVfxProfile(StageVfxInputs{ 1920, 1080, 200,  true, false, false });
    const StageVfxParams c4kMax = ComputeStageVfxProfile(StageVfxInputs{ 3840, 2160, 300,  true, false, false });

    // Particle budget scales monotonically with combo & Fever within [240, 520]
    REQUIRE(c0.maxActiveParticles >= 240);
    REQUIRE(c50.maxActiveParticles > c0.maxActiveParticles);
    REQUIRE(c100.maxActiveParticles > c50.maxActiveParticles);
    REQUIRE(c200.maxActiveParticles > c100.maxActiveParticles);
    REQUIRE(cFever.maxActiveParticles > c200.maxActiveParticles);
    REQUIRE(c4kMax.maxActiveParticles == 520);

    // Normal mode enables atmosphere vignette, camera shake, and milestone waves at 50+ combo
    REQUIRE(c0.edgeVignetteIntensity > 0.0f);
    REQUIRE(c0.cameraShakeScale > 0.0f);
    REQUIRE_THAT(c0.comboMilestoneWaveAlpha, WithinAbs(0.0, 1e-6));
    REQUIRE(c50.comboMilestoneWaveAlpha > 0.0f);
    REQUIRE(c100.comboMilestoneWaveAlpha > c50.comboMilestoneWaveAlpha);
    REQUIRE(c200.comboMilestoneWaveAlpha > c100.comboMilestoneWaveAlpha);
    REQUIRE(cFever.comboMilestoneWaveAlpha >= c200.comboMilestoneWaveAlpha);

    // CRITICAL accessibility gate: lowDistraction OR reducedMotion zeroes vignette, shake, and milestone wave
    constexpr std::array<std::pair<bool, bool>, 3> kQuietFlags = { {
        { false, true  }, // lowDistraction only
        { true,  false }, // reducedMotion only
        { true,  true  }, // both enabled
    } };
    constexpr std::array<std::pair<int, int>, 3> kResolutions = { {
        { 1280,  720 },
        { 1920, 1080 },
        { 3840, 2160 },
    } };

    for (const auto& [resW, resH] : kResolutions)
    {
        const StageVfxParams active = ComputeStageVfxProfile(
            StageVfxInputs{ resW, resH, 250, true, false, false });

        for (const auto& [reducedMotion, lowDistraction] : kQuietFlags)
        {
            const StageVfxParams quiet = ComputeStageVfxProfile(
                StageVfxInputs{ resW, resH, 250, true, reducedMotion, lowDistraction });

            REQUIRE(quiet.edgeVignetteIntensity == 0.0f);
            REQUIRE(quiet.cameraShakeScale == 0.0f);
            REQUIRE(quiet.comboMilestoneWaveAlpha == 0.0f);
            REQUIRE(quiet.maxActiveParticles > 0);
            REQUIRE(quiet.maxActiveParticles < 240);
            REQUIRE(quiet.maxActiveParticles < active.maxActiveParticles);
            // 4K curve crispness is preserved even with accessibility flags on
            REQUIRE(quiet.sliderSubdivisions == active.sliderSubdivisions);
            REQUIRE(quiet.approachRingSegments == active.approachRingSegments);
        }
    }
}

TEST_CASE("v4.7.0 SampleSynergyLinkArc: Bezier lift, shimmer modulation, sample counts, and strict [0, 1] clamping",
          "[effects][synergy][bezier][v470]")
{
    // 1. Sample count contract: max(sampleCount, 2) + 1
    REQUIRE(SampleSynergyLinkArc({ 0.2f, 0.6f }, { 0.8f, 0.6f }, 16).size() == 17U);
    REQUIRE(SampleSynergyLinkArc({ 0.2f, 0.6f }, { 0.8f, 0.6f }, 24).size() == 25U);
    REQUIRE(SampleSynergyLinkArc({ 0.2f, 0.6f }, { 0.8f, 0.6f },  2).size() ==  3U);
    REQUIRE(SampleSynergyLinkArc({ 0.2f, 0.6f }, { 0.8f, 0.6f },  1).size() ==  3U);
    REQUIRE(SampleSynergyLinkArc({ 0.2f, 0.6f }, { 0.8f, 0.6f },  0).size() ==  3U);
    REQUIRE(SampleSynergyLinkArc({ 0.2f, 0.6f }, { 0.8f, 0.6f }, -8).size() ==  3U);

    // 2. Endpoints, upward quadratic Bezier arch, and sin(timePhase) shimmer
    const StagePoint left{ 0.22f, 0.58f };
    const StagePoint right{ 0.78f, 0.58f };
    const std::vector<StagePoint> arcPhase0 = SampleSynergyLinkArc(left, right, 16, 0.05f, 0.0f);
    const std::vector<StagePoint> arcPhasePeak = SampleSynergyLinkArc(left, right, 16, 0.05f, 1.5707963f);

    REQUIRE(arcPhase0.size() == 17U);
    REQUIRE_THAT(arcPhase0.front().x, WithinAbs(left.x, 1e-6));
    REQUIRE_THAT(arcPhase0.front().y, WithinAbs(left.y, 1e-6));
    REQUIRE_THAT(arcPhase0.back().x, WithinAbs(right.x, 1e-6));
    REQUIRE_THAT(arcPhase0.back().y, WithinAbs(right.y, 1e-6));

    // Midpoint (index 8, t=0.5) lifts strictly above chord y=0.58; peak sin(pi/2) lifts slightly further
    REQUIRE_THAT(arcPhase0[8].x, WithinAbs(0.50, 1e-6));
    REQUIRE(arcPhase0[8].y < 0.58f);
    REQUIRE(arcPhasePeak[8].y < arcPhase0[8].y);

    // 3. Exhaustive boundary & out-of-range sweep: every point strictly within [0.0f, 1.0f]
    constexpr std::array<StagePoint, 8> kTestAnchors = { {
        {  0.00f,  0.00f },
        {  1.00f,  0.00f },
        {  0.00f,  1.00f },
        {  1.00f,  1.00f },
        {  0.18f,  0.02f }, // near top border where lift would exceed y < 0 without control-point clamp
        {  0.84f,  0.99f }, // near bottom border
        { -0.45f, -0.30f }, // negative out-of-bounds
        {  1.65f,  1.40f }, // >1 out-of-bounds
    } };
    constexpr std::array<float, 5> kLifts = { -2.0f, -0.06f, 0.0f, 0.06f, 2.0f };

    for (const StagePoint& a : kTestAnchors)
    {
        for (const StagePoint& b : kTestAnchors)
        {
            for (const float lift : kLifts)
            {
                const std::vector<StagePoint> pts = SampleSynergyLinkArc(a, b, 20, lift, 1.1f);
                REQUIRE(pts.size() == 21U);
                for (const StagePoint& pt : pts)
                {
                    REQUIRE(IsUnitPoint(pt));
                }
            }
        }
    }

    // 4. NaN and Infinity resilience
    const float nanVal = std::numeric_limits<float>::quiet_NaN();
    const float infVal = std::numeric_limits<float>::infinity();
    const std::vector<StagePoint> nanArc = SampleSynergyLinkArc(
        StagePoint{ nanVal, -infVal }, StagePoint{ infVal, nanVal }, 8, nanVal, infVal);
    REQUIRE(nanArc.size() == 9U);
    for (const StagePoint& pt : nanArc)
    {
        REQUIRE(IsUnitPoint(pt));
    }
}

TEST_CASE("v4.7.0 ComputeCurtainBladeAlpha: smooth staggered SilkShutter opacity and reducedMotion uniform curve",
          "[effects][transition][curtain][v470]")
{
    constexpr int kBlades = 7;

    // 1. Exact endpoint invariants across all blades (both normal and reducedMotion)
    for (int i = 0; i < kBlades; ++i)
    {
        REQUIRE_THAT(ComputeCurtainBladeAlpha(i, kBlades, -0.25f, false), WithinAbs(0.0, 1e-6));
        REQUIRE_THAT(ComputeCurtainBladeAlpha(i, kBlades,  0.00f, false), WithinAbs(0.0, 1e-6));
        REQUIRE_THAT(ComputeCurtainBladeAlpha(i, kBlades,  1.00f, false), WithinAbs(1.0, 1e-6));
        REQUIRE_THAT(ComputeCurtainBladeAlpha(i, kBlades,  1.35f, false), WithinAbs(1.0, 1e-6));

        REQUIRE_THAT(ComputeCurtainBladeAlpha(i, kBlades,  0.00f, true), WithinAbs(0.0, 1e-6));
        REQUIRE_THAT(ComputeCurtainBladeAlpha(i, kBlades,  1.00f, true), WithinAbs(1.0, 1e-6));
    }

    // 2. Staggered ordering at mid-transition when reducedMotion == false
    for (int i = 0; i + 1 < kBlades; ++i)
    {
        const float aCurr = ComputeCurtainBladeAlpha(i, kBlades, 0.50f, false);
        const float aNext = ComputeCurtainBladeAlpha(i + 1, kBlades, 0.50f, false);
        REQUIRE(aCurr > 0.0f);
        REQUIRE(aNext < 1.0f);
        REQUIRE(aCurr > aNext);
    }

    // 3. Smooth C1 monotonicity across progress01 in [0, 1] for every blade
    constexpr int kSteps = 200;
    for (int i = 0; i < kBlades; ++i)
    {
        float prev = ComputeCurtainBladeAlpha(i, kBlades, 0.0f, false);
        for (int step = 1; step <= kSteps; ++step)
        {
            const float p    = static_cast<float>(step) / static_cast<float>(kSteps);
            const float curr = ComputeCurtainBladeAlpha(i, kBlades, p, false);
            REQUIRE(std::isfinite(curr));
            REQUIRE(curr >= 0.0f);
            REQUIRE(curr <= 1.0f);
            REQUIRE(curr >= prev - 1e-6f);
            // Smooth curve: 1/200 progress step cannot jump abruptly
            REQUIRE((curr - prev) <= 0.03f);
            prev = curr;
        }
    }

    // 4. reducedMotion == true produces uniform non-staggered opacity across all blades
    for (int step = 0; step <= 20; ++step)
    {
        const float p   = static_cast<float>(step) / 20.0f;
        const float ref = ComputeCurtainBladeAlpha(0, kBlades, p, true);
        REQUIRE(ref >= 0.0f);
        REQUIRE(ref <= 1.0f);
        for (int i = 1; i < kBlades; ++i)
        {
            const float alpha = ComputeCurtainBladeAlpha(i, kBlades, p, true);
            REQUIRE_THAT(alpha, WithinAbs(ref, 1e-6));
        }
    }

    // 5. Degenerate blade counts, out-of-range indices, and NaN/Inf safety
    const float nanVal = std::numeric_limits<float>::quiet_NaN();
    const float infVal = std::numeric_limits<float>::infinity();
    REQUIRE_THAT(ComputeCurtainBladeAlpha(0, 0, 0.5f, false), WithinAbs(0.5, 1e-6));
    REQUIRE_THAT(ComputeCurtainBladeAlpha(-4, -2, 0.5f, false), WithinAbs(0.5, 1e-6));
    REQUIRE_THAT(ComputeCurtainBladeAlpha(99, 1, 0.5f, false), WithinAbs(0.5, 1e-6));
    REQUIRE_THAT(ComputeCurtainBladeAlpha(-10, kBlades, 0.5f, false),
                 WithinAbs(ComputeCurtainBladeAlpha(0, kBlades, 0.5f, false), 1e-6));
    REQUIRE_THAT(ComputeCurtainBladeAlpha(999, kBlades, 0.5f, false),
                 WithinAbs(ComputeCurtainBladeAlpha(kBlades - 1, kBlades, 0.5f, false), 1e-6));
    REQUIRE_THAT(ComputeCurtainBladeAlpha(0, kBlades, nanVal, false), WithinAbs(0.0, 1e-6));
    REQUIRE_THAT(ComputeCurtainBladeAlpha(0, kBlades, -infVal, false), WithinAbs(0.0, 1e-6));
    REQUIRE_THAT(ComputeCurtainBladeAlpha(0, kBlades, infVal, false), WithinAbs(1.0, 1e-6));
}
