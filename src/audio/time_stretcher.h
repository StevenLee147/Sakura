#pragma once

// time_stretcher.h — Cross-platform WSOLA pitch-preserving time-stretch processor

#include <span>
#include <vector>

namespace sakura::audio
{

class TimeStretcher
{
public:
    static constexpr float kMinRate = 0.25f;
    static constexpr float kMaxRate = 4.0f;

    // Stretches interleaved float32 PCM by playbackRate (0.25x ~ 2.0x, clamped to [0.25x, 4.0x])
    // without altering pitch.
    // playbackRate < 1.0f slows down (produces more output frames);
    // playbackRate > 1.0f speeds up (produces fewer output frames).
    static std::vector<float> StretchInterleaved(
        std::span<const float> inputPcm,
        int channels,
        int sampleRate,
        float playbackRate);
};

} // namespace sakura::audio
