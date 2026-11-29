#pragma once

// loudness_analyzer.h — 跨平台积分响度与真采样峰值扫描及安全防削波归一化分析器
// 纯 C++20 实现（无 miniaudio 头文件或声卡依赖，可直接链接进 sakura-game-logic）

#include <cstddef>
#include <filesystem>
#include <functional>

namespace sakura::audio
{

struct LoudnessMetrics
{
    bool  valid              = false;
    float integratedDbFs     = -14.0f;
    float samplePeakLinear   = 0.0f;
    float samplePeakDbFs     = -96.0f;
    float recommendedGainDb  = 0.0f;
    float recommendedGainLin = 1.0f;
};

class LoudnessAnalyzer
{
public:
    static constexpr float kTargetLoudnessDb = -14.0f;
    static constexpr float kMinGainDb        = -6.0f;
    static constexpr float kMaxGainDb        = +6.0f;
    static constexpr float kPeakCeilingDbFs  = -0.5f;

    using ExternalFileAnalyzer = std::function<LoudnessMetrics(const std::filesystem::path&)>;

    static void SetExternalFileAnalyzer(ExternalFileAnalyzer analyzer);

    static LoudnessMetrics AnalyzePcmFloat(const float* interleavedSamples,
                                           std::size_t frameCount,
                                           int channels,
                                           int sampleRate) noexcept;

    static LoudnessMetrics AnalyzeAudioFile(const std::filesystem::path& audioPath);

    static LoudnessMetrics LoadOrAnalyzeCached(const std::filesystem::path& audioPath,
                                               const std::filesystem::path& cacheJsonPath);

    static float ComputeNormalizedGainDb(float integratedDbFs, float samplePeakDbFs) noexcept;

    static float DbToLinear(float db) noexcept;
};

} // namespace sakura::audio
