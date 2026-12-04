#pragma once

#include <vector>

namespace sakura::effects
{

struct StagePoint
{
    float x = 0.0f;
    float y = 0.0f;
};

struct StageVfxInputs
{
    int  renderWidth    = 1920;
    int  renderHeight   = 1080;
    int  combo          = 0;
    bool feverActive    = false;
    bool reducedMotion  = false;
    bool lowDistraction = false;
};

struct StageVfxParams
{
    int   sliderSubdivisions      = 10;
    int   approachRingSegments    = 44;
    float approachStrokeNorm      = 0.0026f;
    float glowRadiusScale         = 1.0f;
    int   linkArcSamples          = 16;
    float linkArcSagNorm          = 0.042f;
    int   maxActiveParticles      = 360;
    float edgeVignetteIntensity   = 0.0f;
    float cameraShakeScale        = 1.0f;
    float keybeamHeightNorm       = 0.22f;
    float comboMilestoneWaveAlpha = 0.0f;
};

StageVfxParams ComputeStageVfxProfile(const StageVfxInputs& in) noexcept;

std::vector<StagePoint> SampleSynergyLinkArc(StagePoint leftNote,
                                             StagePoint rightNote,
                                             int sampleCount = 16,
                                             float arcLiftNorm = 0.045f,
                                             float timePhase = 0.0f);

float ComputeCurtainBladeAlpha(int bladeIndex,
                               int bladeCount,
                               float progress01,
                               bool reducedMotion = false) noexcept;

} // namespace sakura::effects
