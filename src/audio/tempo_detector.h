#pragma once

// tempo_detector.h — Cross-platform onset-envelope + harmonic comb-filter BPM & first-beat offset detector

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sakura::audio
{

struct TempoCandidate
{
    float bpm        = 120.0f;
    int   offsetMs   = 0;
    float confidence = 0.0f;
};

struct TempoDetectionResult
{
    bool                        ok         = false;
    std::string                 error;
    float                       bpm        = 120.0f;
    int                         offsetMs   = 0;
    float                       confidence = 0.0f;
    std::vector<TempoCandidate> candidates;
};

class TempoDetector
{
public:
    // Analyzes interleaved float32 PCM samples in [-1.0, 1.0] and returns top-3 ranked BPM + offset candidates.
    static TempoDetectionResult AnalyzePcm(std::span<const float> interleavedPcm,
                                           int sampleRate,
                                           int channels = 1);

    // Decodes an audio file (UTF-8 path) and estimates BPM + first-beat offset.
    static TempoDetectionResult AnalyzeAudioFile(const std::filesystem::path& audioPath);
    static TempoDetectionResult AnalyzeAudioFile(std::string_view utf8AudioPath);
};

} // namespace sakura::audio
