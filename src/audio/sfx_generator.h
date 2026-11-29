#pragma once

// sfx_generator.h — 48kHz 双声道四级物理/谐波建模音效生成器与双区空间声像纯函数

#include <string_view>

namespace sakura::audio
{

class SfxGenerator
{
public:
    static constexpr int kMasterSampleRate = 48000;
    static constexpr int kMasterChannels   = 2;

    // 生成所有 48kHz 立体声合成音效（若文件已存在且符合 48kHz 双声道规格则跳过）
    // basePath: 例如 "userdata/cache/sfx-v6"
    static void GenerateDefaults(std::string_view basePath);

    // 多复音并发增益缩放与缓冲帧数映射（纯函数，供音频引擎与单元测试共用）
    static float ComputePolyphonicGainScale(int concurrentTriggers);
    static int   LatencyFramesForMode(std::string_view mode);

    // 双区空间声像映射纯函数
    static float ComputeKeyboardLanePan(int lane, bool spatialEnabled = true) noexcept;
    static float ComputeMouseHitPan(float normX, bool spatialEnabled = true) noexcept;

private:
    static bool WriteChordWav(std::string_view path,
                              float rootFreq,
                              float ratio2,
                              float ratio3,
                              int durationMs,
                              float amplitude = 0.55f,
                              bool upwardShimmer = false,
                              bool zeroHaas = false);

    static bool WriteWav(std::string_view path,
                         float frequency,
                         int   durationMs,
                         float amplitude = 0.6f,
                         float fadeRatio = 0.3f,
                         bool  zeroHaas  = false);

    static bool WriteSweepWav(std::string_view path,
                              float freqStart,
                              float freqEnd,
                              int   durationMs,
                              float amplitude = 0.5f,
                              bool  zeroHaas  = false);

    static bool WriteSliderLoopWav(std::string_view path,
                                   float baseFreq,
                                   int   durationMs = 500,
                                   float amplitude  = 0.36f);

    static bool WriteArpeggioWav(std::string_view path,
                                 float rootFreq,
                                 int   durationMs,
                                 float amplitude,
                                 bool  celebratorySuzu);
};

} // namespace sakura::audio
