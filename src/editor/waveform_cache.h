#pragma once

// waveform_cache.h — 跨平台多分辨率 MIP 频谱波形缓存引擎
// 纯 C++20 实现（无 SDL / miniaudio 直接依赖，可直接链接进 sakura-game-logic）

#include <array>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace sakura::editor
{

struct WaveformBin
{
    float peak     = 0.0f;
    float rms      = 0.0f;
    float lowBand  = 0.0f;
    float highBand = 0.0f;
};

class WaveformCache
{
public:
    static constexpr int kBaseBinDurationMs = 2;
    static constexpr int kMipLevelCount     = 6; // 2ms, 4ms, 8ms, 16ms, 32ms, 64ms

    using ExternalPcmDecoder = std::function<bool(
        const std::filesystem::path& path,
        std::vector<float>& outInterleaved,
        std::size_t& outFrames,
        int& outChannels,
        int& outSampleRate)>;

    static void SetExternalPcmDecoder(ExternalPcmDecoder decoder);

    void Clear() noexcept;

    bool IsLoaded() const noexcept { return m_loaded; }
    int GetDurationMs() const noexcept { return m_durationMs; }
    int GetMipLevelCount() const noexcept { return kMipLevelCount; }

    static constexpr int GetMipBinDurationMs(int level) noexcept
    {
        const int clamped = (level < 0) ? 0 : ((level >= kMipLevelCount) ? (kMipLevelCount - 1) : level);
        return kBaseBinDurationMs << clamped;
    }

    const std::vector<WaveformBin>& GetMipBins(int level) const;

    bool BuildFromPcm(const float* interleavedSamples,
                      std::size_t frameCount,
                      int channels,
                      int sampleRate);

    bool LoadFromAudioFile(const std::string& path);

    void SampleViewport(int startMs,
                        int endMs,
                        int pixelRows,
                        std::vector<WaveformBin>& outBins) const;

private:
    std::array<std::vector<WaveformBin>, kMipLevelCount> m_mipLevels{};
    int  m_durationMs = 0;
    bool m_loaded     = false;
};

} // namespace sakura::editor
