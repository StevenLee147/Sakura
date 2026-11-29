// tests/test_v350_stereo_sfx_and_loudness.cpp — v3.5.0 48kHz stereo sfx-v6 synthesis, Haas width, dual-zone spatial pan & LoudnessAnalyzer tests

#include "test_framework.h"

#include "audio/loudness_analyzer.h"
#include "audio/sfx_generator.h"
#include "core/config.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;

using sakura::audio::LoudnessAnalyzer;
using sakura::audio::LoudnessMetrics;
using sakura::audio::SfxGenerator;
using sakura::core::Config;
using sakura::tests::Matchers::WithinAbs;

namespace
{

struct StereoWavInspection
{
    bool          validRiff         = false;
    std::uint16_t audioFormat       = 0;
    std::uint16_t nChannels         = 0;
    std::uint32_t nSamplesPerSec    = 0;
    std::uint32_t nAvgBytesPerSec   = 0;
    std::uint16_t nBlockAlign       = 0;
    std::uint16_t wBitsPerSample    = 0;
    std::size_t   frameCount        = 0;
    double        rms               = 0.0;
    int           peakAbs           = 0;
    int           maxChannelDiff    = 0;
    int           finalFramePeakAbs = 0;
};

std::uint16_t ReadLE16(const unsigned char* p) noexcept
{
    return static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(p[0]) |
        static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[1]) << 8U));
}

std::uint32_t ReadLE32(const unsigned char* p) noexcept
{
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8U) |
           (static_cast<std::uint32_t>(p[2]) << 16U) |
           (static_cast<std::uint32_t>(p[3]) << 24U);
}

void WriteLE16(std::ofstream& out, std::uint16_t v)
{
    out.put(static_cast<char>(v & 0xFFU));
    out.put(static_cast<char>((v >> 8U) & 0xFFU));
}

void WriteLE32(std::ofstream& out, std::uint32_t v)
{
    out.put(static_cast<char>(v & 0xFFU));
    out.put(static_cast<char>((v >> 8U) & 0xFFU));
    out.put(static_cast<char>((v >> 16U) & 0xFFU));
    out.put(static_cast<char>((v >> 24U) & 0xFFU));
}

StereoWavInspection InspectStereoPcm16Wav(const fs::path& wavPath)
{
    StereoWavInspection out{};
    std::ifstream f(wavPath, std::ios::binary);
    if (!f)
        return out;

    const std::vector<unsigned char> bytes(
        (std::istreambuf_iterator<char>(f)),
        std::istreambuf_iterator<char>());
    if (bytes.size() < 44U)
        return out;

    if (std::memcmp(bytes.data(), "RIFF", 4) != 0 ||
        std::memcmp(bytes.data() + 8, "WAVE", 4) != 0)
    {
        return out;
    }

    bool        hasFmt     = false;
    bool        hasData    = false;
    std::size_t dataOffset = 0;
    std::size_t dataBytes  = 0;

    std::size_t offset = 12U;
    while (offset + 8U <= bytes.size())
    {
        const unsigned char* chunkHdr  = bytes.data() + offset;
        const std::size_t    chunkSize = static_cast<std::size_t>(ReadLE32(chunkHdr + 4));
        const std::size_t    payload   = offset + 8U;
        if (payload + chunkSize > bytes.size())
            return out;

        if (std::memcmp(chunkHdr, "fmt ", 4) == 0)
        {
            if (chunkSize < 16U)
                return out;
            out.audioFormat     = ReadLE16(bytes.data() + payload + 0U);
            out.nChannels       = ReadLE16(bytes.data() + payload + 2U);
            out.nSamplesPerSec  = ReadLE32(bytes.data() + payload + 4U);
            out.nAvgBytesPerSec = ReadLE32(bytes.data() + payload + 8U);
            out.nBlockAlign     = ReadLE16(bytes.data() + payload + 12U);
            out.wBitsPerSample  = ReadLE16(bytes.data() + payload + 14U);
            hasFmt              = true;
        }
        else if (std::memcmp(chunkHdr, "data", 4) == 0)
        {
            dataOffset = payload;
            dataBytes  = chunkSize;
            hasData    = true;
        }

        if (hasFmt && hasData)
            break;

        const std::size_t paddedSize = chunkSize + (chunkSize & 1U);
        if (payload + paddedSize < payload)
            break;
        offset = payload + paddedSize;
    }

    if (!hasFmt || !hasData)
        return out;

    out.validRiff = true;
    if (out.audioFormat != 1U || out.nChannels != 2U || out.wBitsPerSample != 16U ||
        out.nBlockAlign != 4U || dataBytes < 4U || (dataBytes % 4U) != 0U)
    {
        return out;
    }

    out.frameCount = dataBytes / 4U;
    double sumSq   = 0.0;
    for (std::size_t frame = 0; frame < out.frameCount; ++frame)
    {
        const std::size_t off = dataOffset + frame * 4U;
        const auto leftSample  = static_cast<std::int16_t>(ReadLE16(bytes.data() + off));
        const auto rightSample = static_cast<std::int16_t>(ReadLE16(bytes.data() + off + 2U));

        const int leftInt  = static_cast<int>(leftSample);
        const int rightInt = static_cast<int>(rightSample);
        const int leftAbs  = std::abs(leftInt);
        const int rightAbs = std::abs(rightInt);
        const int framePeak = std::max(leftAbs, rightAbs);

        out.peakAbs        = std::max(out.peakAbs, framePeak);
        out.maxChannelDiff = std::max(out.maxChannelDiff, std::abs(leftInt - rightInt));

        const double normL = static_cast<double>(leftInt) / 32768.0;
        const double normR = static_cast<double>(rightInt) / 32768.0;
        sumSq += normL * normL + normR * normR;

        if (frame + 1U == out.frameCount)
            out.finalFramePeakAbs = framePeak;
    }

    out.rms = std::sqrt(sumSq / static_cast<double>(out.frameCount * 2U));
    return out;
}

bool WriteStereoPcm16Wav(const fs::path& wavPath, const std::vector<float>& interleavedStereo, int sampleRate)
{
    if (interleavedStereo.empty() || (interleavedStereo.size() % 2U) != 0U || sampleRate <= 0)
        return false;

    if (wavPath.has_parent_path())
    {
        std::error_code ec;
        fs::create_directories(wavPath.parent_path(), ec);
    }

    std::ofstream out(wavPath, std::ios::binary);
    if (!out)
        return false;

    const std::size_t   totalSamples = interleavedStereo.size();
    const auto          dataBytes    = static_cast<std::uint32_t>(totalSamples * sizeof(std::int16_t));
    const std::uint32_t riffSize     = 36U + dataBytes;
    const auto          sr           = static_cast<std::uint32_t>(sampleRate);

    out.write("RIFF", 4);
    WriteLE32(out, riffSize);
    out.write("WAVE", 4);
    out.write("fmt ", 4);
    WriteLE32(out, 16U);
    WriteLE16(out, 1U);
    WriteLE16(out, 2U);
    WriteLE32(out, sr);
    WriteLE32(out, sr * 4U);
    WriteLE16(out, 4U);
    WriteLE16(out, 16U);
    out.write("data", 4);
    WriteLE32(out, dataBytes);

    for (const float sample : interleavedStereo)
    {
        const float clamped = std::clamp(sample, -1.0f, 1.0f);
        const auto  pcm     = static_cast<std::int16_t>(std::lround(clamped * 32767.0f));
        WriteLE16(out, static_cast<std::uint16_t>(pcm));
    }

    return out.good();
}

std::vector<float> GenerateStereoSine(std::size_t frameCount, int sampleRate, float freqHz, float amplitude)
{
    std::vector<float> pcm(frameCount * 2U, 0.0f);
    const float phaseStep = 2.0f * std::numbers::pi_v<float> * freqHz / static_cast<float>(sampleRate);
    for (std::size_t i = 0; i < frameCount; ++i)
    {
        const float v = amplitude * std::sin(phaseStep * static_cast<float>(i));
        pcm[i * 2U]      = v;
        pcm[i * 2U + 1U] = v;
    }
    return pcm;
}

} // namespace

TEST_CASE("SfxGenerator v6 synthesizes 6 profiles x 19 stereo 48kHz WAVs and 12 UI WAVs with Haas width vs zero-phase calibration", "[audio][sfx][v350]")
{
    REQUIRE(static_cast<int>(SfxGenerator::kMasterSampleRate) == 48000);
    REQUIRE(static_cast<int>(SfxGenerator::kMasterChannels) == 2);

    std::error_code ec;
    const fs::path tempRoot = fs::current_path() / "build" / "qa" / "test_v350_sfx_v6";
    fs::remove_all(tempRoot, ec);
    fs::create_directories(tempRoot, ec);

    SfxGenerator::GenerateDefaults(tempRoot.string());

    static constexpr std::array<const char*, 6> kProfiles = {
        "default", "cyber", "pure", "ukiyo", "soft", "drum"
    };

    static constexpr std::array<const char*, 19> kProfileWavs = {
        "tap.wav", "hold_start.wav", "hold_tick.wav", "hold_end.wav",
        "thumb_bar.wav", "circle.wav", "slider_start.wav", "slider_tick.wav",
        "link_chord.wav", "synergy_burst.wav", "fever_trigger.wav", "combo_break.wav",
        "perfect.wav", "great.wav", "good.wav", "bad.wav", "miss.wav",
        "slider_loop.wav", "combo_milestone.wav"
    };

    static constexpr std::array<const char*, 12> kHaasHitsounds = {
        "tap.wav", "hold_start.wav", "hold_tick.wav", "hold_end.wav",
        "thumb_bar.wav", "circle.wav", "slider_start.wav", "slider_tick.wav",
        "link_chord.wav", "synergy_burst.wav", "fever_trigger.wav", "combo_milestone.wav"
    };

    for (const char* prof : kProfiles)
    {
        for (const char* wavName : kProfileWavs)
        {
            const fs::path wavPath = tempRoot / prof / wavName;
            REQUIRE(fs::is_regular_file(wavPath, ec));

            const StereoWavInspection info = InspectStereoPcm16Wav(wavPath);
            REQUIRE(info.validRiff);
            REQUIRE(info.audioFormat == 1U);
            REQUIRE(info.nChannels == 2U);
            REQUIRE(info.nSamplesPerSec == 48000U);
            REQUIRE(info.nAvgBytesPerSec == 192000U);
            REQUIRE(info.nBlockAlign == 4U);
            REQUIRE(info.wBitsPerSample == 16U);
            REQUIRE(info.frameCount >= 240U);
            REQUIRE(info.rms > 0.008);
            REQUIRE(info.peakAbs <= 32760);

            if (std::string_view(wavName) != "slider_loop.wav")
            {
                REQUIRE(info.finalFramePeakAbs <= 512);
            }
        }

        for (const char* hitWav : kHaasHitsounds)
        {
            const StereoWavInspection hitInfo = InspectStereoPcm16Wav(tempRoot / prof / hitWav);
            REQUIRE(hitInfo.maxChannelDiff > 150);
        }
    }

    static constexpr std::array<const char*, 12> kUiWavs = {
        "button_hover.wav", "button_click.wav", "transition.wav", "result_score.wav",
        "result_grade.wav", "toast.wav", "calibration_beat.wav", "calibration_hit.wav",
        "drawer_slide.wav", "tab_switch.wav", "roulette_tick.wav", "rank_promote.wav"
    };

    for (const char* uiWav : kUiWavs)
    {
        const fs::path wavPath = tempRoot / "ui" / uiWav;
        REQUIRE(fs::is_regular_file(wavPath, ec));

        const StereoWavInspection info = InspectStereoPcm16Wav(wavPath);
        REQUIRE(info.validRiff);
        REQUIRE(info.audioFormat == 1U);
        REQUIRE(info.nChannels == 2U);
        REQUIRE(info.nSamplesPerSec == 48000U);
        REQUIRE(info.nAvgBytesPerSec == 192000U);
        REQUIRE(info.nBlockAlign == 4U);
        REQUIRE(info.wBitsPerSample == 16U);
        REQUIRE(info.frameCount >= 240U);
        REQUIRE(info.rms > 0.008);
        REQUIRE(info.peakAbs <= 32760);
        REQUIRE(info.finalFramePeakAbs <= 512);
    }

    // Calibration clicks must remain strictly phase-locked L == R (zero Haas delay)
    const StereoWavInspection calBeat = InspectStereoPcm16Wav(tempRoot / "ui" / "calibration_beat.wav");
    const StereoWavInspection calHit  = InspectStereoPcm16Wav(tempRoot / "ui" / "calibration_hit.wav");
    REQUIRE(calBeat.maxChannelDiff == 0);
    REQUIRE(calHit.maxChannelDiff == 0);

    fs::remove_all(tempRoot, ec);
}

TEST_CASE("SfxGenerator dual-zone keyboard lane and mouse hit spatial pan mapping", "[audio][spatial][v350]")
{
    // 4K left-hand lanes 0..3 -> [-0.22, +0.08] and thumb bar lane 4 -> 0.0
    REQUIRE_THAT(SfxGenerator::ComputeKeyboardLanePan(0, true), WithinAbs(-0.22, 1e-4));
    REQUIRE_THAT(SfxGenerator::ComputeKeyboardLanePan(1, true), WithinAbs(-0.12, 1e-4));
    REQUIRE_THAT(SfxGenerator::ComputeKeyboardLanePan(2, true), WithinAbs(-0.02, 1e-4));
    REQUIRE_THAT(SfxGenerator::ComputeKeyboardLanePan(3, true), WithinAbs(+0.08, 1e-4));
    REQUIRE_THAT(SfxGenerator::ComputeKeyboardLanePan(4, true), WithinAbs(0.0, 1e-5));

    // Default spatialEnabled = true overload verification
    REQUIRE_THAT(SfxGenerator::ComputeKeyboardLanePan(0), WithinAbs(-0.22, 1e-4));
    REQUIRE_THAT(SfxGenerator::ComputeKeyboardLanePan(3), WithinAbs(+0.08, 1e-4));
    REQUIRE_THAT(SfxGenerator::ComputeKeyboardLanePan(4), WithinAbs(0.0, 1e-5));

    // Spatial disabled collapses all lanes to center 0.0
    for (int lane = 0; lane <= 4; ++lane)
    {
        REQUIRE_THAT(SfxGenerator::ComputeKeyboardLanePan(lane, false), WithinAbs(0.0, 1e-6));
    }

    // Right-hand mouse hitfield normX [0.0, 1.0] -> [+0.02, +0.28]
    REQUIRE_THAT(SfxGenerator::ComputeMouseHitPan(0.0f, true), WithinAbs(+0.02, 1e-4));
    REQUIRE_THAT(SfxGenerator::ComputeMouseHitPan(0.5f, true), WithinAbs(+0.15, 1e-4));
    REQUIRE_THAT(SfxGenerator::ComputeMouseHitPan(1.0f, true), WithinAbs(+0.28, 1e-4));
    REQUIRE_THAT(SfxGenerator::ComputeMouseHitPan(0.5f), WithinAbs(+0.15, 1e-4));

    // Out-of-bounds normalized coordinates clamp safely into [+0.02, +0.28]
    REQUIRE_THAT(SfxGenerator::ComputeMouseHitPan(-0.35f, true), WithinAbs(+0.02, 1e-4));
    REQUIRE_THAT(SfxGenerator::ComputeMouseHitPan(1.35f, true), WithinAbs(+0.28, 1e-4));

    // Spatial disabled collapses mouse hits to center 0.0
    REQUIRE_THAT(SfxGenerator::ComputeMouseHitPan(0.0f, false), WithinAbs(0.0, 1e-6));
    REQUIRE_THAT(SfxGenerator::ComputeMouseHitPan(0.5f, false), WithinAbs(0.0, 1e-6));
    REQUIRE_THAT(SfxGenerator::ComputeMouseHitPan(1.0f, false), WithinAbs(0.0, 1e-6));
}

TEST_CASE("LoudnessAnalyzer clamps [-6, +6] dB, enforces -0.5 dBFS peak ceiling and gates -80 dBFS silence", "[audio][loudness][v350]")
{
    REQUIRE_THAT(LoudnessAnalyzer::kTargetLoudnessDb, WithinAbs(-14.0, 1e-4));
    REQUIRE_THAT(LoudnessAnalyzer::kMinGainDb, WithinAbs(-6.0, 1e-4));
    REQUIRE_THAT(LoudnessAnalyzer::kMaxGainDb, WithinAbs(+6.0, 1e-4));
    REQUIRE_THAT(LoudnessAnalyzer::kPeakCeilingDbFs, WithinAbs(-0.5, 1e-4));

    // Pure gain normalization math checks
    REQUIRE_THAT(LoudnessAnalyzer::ComputeNormalizedGainDb(-14.0f, -3.0f), WithinAbs(0.0, 1e-4));
    REQUIRE_THAT(LoudnessAnalyzer::ComputeNormalizedGainDb(-26.0f, -12.0f), WithinAbs(6.0, 1e-4));
    REQUIRE_THAT(LoudnessAnalyzer::ComputeNormalizedGainDb(-5.0f, -1.0f), WithinAbs(-6.0, 1e-4));
    REQUIRE_THAT(LoudnessAnalyzer::ComputeNormalizedGainDb(-24.0f, -2.0f), WithinAbs(1.5, 1e-4));

    // Degenerate buffer guards
    REQUIRE(!LoudnessAnalyzer::AnalyzePcmFloat(nullptr, 1024U, 2, 48000).valid);
    const std::array<float, 4> tinyBuf{ 0.0f, 0.0f, 0.0f, 0.0f };
    REQUIRE(!LoudnessAnalyzer::AnalyzePcmFloat(tinyBuf.data(), 0U, 2, 48000).valid);
    REQUIRE(!LoudnessAnalyzer::AnalyzePcmFloat(tinyBuf.data(), 2U, 0, 48000).valid);
    REQUIRE(!LoudnessAnalyzer::AnalyzePcmFloat(tinyBuf.data(), 2U, 2, 0).valid);

    constexpr int         kSr         = 48000;
    constexpr std::size_t kBodyFrames = static_cast<std::size_t>(kSr) * 12U / 5U; // 2.4s = 6 x 400ms blocks

    // 1. Quiet track (~ -30 dBFS peak) boosted up to +6.0 dB
    const std::vector<float> quietPcm = GenerateStereoSine(kBodyFrames, kSr, 1000.0f, 0.0316f);
    const LoudnessMetrics    quiet    = LoudnessAnalyzer::AnalyzePcmFloat(quietPcm.data(), kBodyFrames, 2, kSr);
    REQUIRE(quiet.valid);
    REQUIRE(quiet.integratedDbFs < -22.0f);
    REQUIRE_THAT(quiet.samplePeakLinear, WithinAbs(0.0316, 0.001));
    REQUIRE_THAT(quiet.recommendedGainDb, WithinAbs(6.0, 1e-3));
    REQUIRE_THAT(quiet.recommendedGainLin, WithinAbs(std::pow(10.0, 6.0 / 20.0), 1e-3));

    // 2. Loud track (0.85 linear peak, ~ -4.4 dBFS RMS) attenuated to -6.0 dB
    const std::vector<float> loudPcm = GenerateStereoSine(kBodyFrames, kSr, 1000.0f, 0.85f);
    const LoudnessMetrics    loud    = LoudnessAnalyzer::AnalyzePcmFloat(loudPcm.data(), kBodyFrames, 2, kSr);
    REQUIRE(loud.valid);
    REQUIRE(loud.integratedDbFs > -7.0f);
    REQUIRE_THAT(loud.samplePeakLinear, WithinAbs(0.85, 0.005));
    REQUIRE_THAT(loud.recommendedGainDb, WithinAbs(-6.0, 1e-3));
    REQUIRE_THAT(loud.recommendedGainLin, WithinAbs(std::pow(10.0, -6.0 / 20.0), 1e-3));

    // 3. High-spike quiet track capped by kPeakCeilingDbFs (-0.5 dBFS ceiling)
    std::vector<float> spikyQuietPcm = GenerateStereoSine(kBodyFrames, kSr, 1000.0f, 0.04f);
    const float        spikeAmp      = std::pow(10.0f, -2.0f / 20.0f); // -2.0 dBFS peak -> max +1.5 dB boost
    for (std::size_t i = 0; i < 8U; ++i)
    {
        const std::size_t idx = (kBodyFrames / 2U + i) * 2U;
        spikyQuietPcm[idx]      = spikeAmp;
        spikyQuietPcm[idx + 1U] = -spikeAmp;
    }
    const LoudnessMetrics spiky = LoudnessAnalyzer::AnalyzePcmFloat(spikyQuietPcm.data(), kBodyFrames, 2, kSr);
    REQUIRE(spiky.valid);
    REQUIRE(spiky.integratedDbFs < -21.0f);
    REQUIRE_THAT(spiky.samplePeakDbFs, WithinAbs(-2.0, 0.05));
    REQUIRE(spiky.recommendedGainDb > 0.0f);
    REQUIRE(spiky.recommendedGainDb < 6.0f);
    REQUIRE_THAT(spiky.recommendedGainDb, WithinAbs(1.5, 0.08));
    REQUIRE(spiky.samplePeakDbFs + spiky.recommendedGainDb <= LoudnessAnalyzer::kPeakCeilingDbFs + 1e-3f);
    REQUIRE(spiky.samplePeakLinear * spiky.recommendedGainLin <=
            std::pow(10.0f, LoudnessAnalyzer::kPeakCeilingDbFs / 20.0f) + 1e-3f);

    // 4. Leading & trailing -80 dBFS silence gating invariance
    constexpr std::size_t    kSilenceFrames = static_cast<std::size_t>(kSr) * 8U / 5U; // 1.6s = 4 x 400ms blocks
    const float              kFloor80Db     = std::pow(10.0f, -80.0f / 20.0f);         // 0.0001f (-80 dBFS)
    const std::vector<float> activeBody     = GenerateStereoSine(kBodyFrames, kSr, 1000.0f, 0.15f);
    const std::vector<float> silentFloor    = GenerateStereoSine(kSilenceFrames, kSr, 1000.0f, kFloor80Db);

    std::vector<float> paddedPcm;
    paddedPcm.reserve((kSilenceFrames * 2U + kBodyFrames) * 2U);
    paddedPcm.insert(paddedPcm.end(), silentFloor.begin(), silentFloor.end());
    paddedPcm.insert(paddedPcm.end(), activeBody.begin(), activeBody.end());
    paddedPcm.insert(paddedPcm.end(), silentFloor.begin(), silentFloor.end());

    const LoudnessMetrics bodyMetrics   = LoudnessAnalyzer::AnalyzePcmFloat(activeBody.data(), kBodyFrames, 2, kSr);
    const LoudnessMetrics paddedMetrics = LoudnessAnalyzer::AnalyzePcmFloat(
        paddedPcm.data(), kSilenceFrames * 2U + kBodyFrames, 2, kSr);
    REQUIRE(bodyMetrics.valid);
    REQUIRE(paddedMetrics.valid);
    REQUIRE_THAT(paddedMetrics.integratedDbFs,
                 WithinAbs(static_cast<double>(bodyMetrics.integratedDbFs), 0.5));
    REQUIRE_THAT(paddedMetrics.recommendedGainDb,
                 WithinAbs(static_cast<double>(bodyMetrics.recommendedGainDb), 0.5));
}

TEST_CASE("LoudnessAnalyzer file analysis, cache round-trip and Config v3.5 audio defaults", "[audio][loudness][config][v350]")
{
    std::error_code ec;
    const fs::path qaDir = fs::current_path() / "build" / "qa" / "test_v350_loudness";
    fs::remove_all(qaDir, ec);
    fs::create_directories(qaDir, ec);

    // 1. AnalyzeAudioFile + LoadOrAnalyzeCached round-trip on a generated 48kHz stereo .wav
    constexpr int         kSr     = 48000;
    constexpr std::size_t kFrames = static_cast<std::size_t>(kSr) * 2U;
    const std::vector<float> wavSignal = GenerateStereoSine(kFrames, kSr, 1000.0f, 0.08f);

    const fs::path wavPath   = qaDir / "roundtrip_track.wav";
    const fs::path cachePath = qaDir / "loudness_cache.json";
    REQUIRE(WriteStereoPcm16Wav(wavPath, wavSignal, kSr));

    const LoudnessMetrics memMetrics  = LoudnessAnalyzer::AnalyzePcmFloat(wavSignal.data(), kFrames, 2, kSr);
    const LoudnessMetrics fileMetrics = LoudnessAnalyzer::AnalyzeAudioFile(wavPath);
    REQUIRE(memMetrics.valid);
    REQUIRE(fileMetrics.valid);
    REQUIRE_THAT(fileMetrics.integratedDbFs, WithinAbs(static_cast<double>(memMetrics.integratedDbFs), 0.15));
    REQUIRE_THAT(fileMetrics.samplePeakDbFs, WithinAbs(static_cast<double>(memMetrics.samplePeakDbFs), 0.15));
    REQUIRE_THAT(fileMetrics.recommendedGainDb, WithinAbs(static_cast<double>(memMetrics.recommendedGainDb), 0.15));

    const LoudnessMetrics cachedMiss = LoudnessAnalyzer::LoadOrAnalyzeCached(wavPath, cachePath);
    REQUIRE(cachedMiss.valid);
    REQUIRE(fs::is_regular_file(cachePath, ec));
    REQUIRE(fs::file_size(cachePath, ec) > 10U);
    REQUIRE_THAT(cachedMiss.integratedDbFs, WithinAbs(static_cast<double>(fileMetrics.integratedDbFs), 1e-3));
    REQUIRE_THAT(cachedMiss.samplePeakDbFs, WithinAbs(static_cast<double>(fileMetrics.samplePeakDbFs), 1e-3));
    REQUIRE_THAT(cachedMiss.recommendedGainDb, WithinAbs(static_cast<double>(fileMetrics.recommendedGainDb), 1e-3));
    REQUIRE_THAT(cachedMiss.recommendedGainLin, WithinAbs(static_cast<double>(fileMetrics.recommendedGainLin), 1e-3));

    const LoudnessMetrics cachedHit = LoudnessAnalyzer::LoadOrAnalyzeCached(wavPath, cachePath);
    REQUIRE(cachedHit.valid);
    REQUIRE_THAT(cachedHit.integratedDbFs, WithinAbs(static_cast<double>(cachedMiss.integratedDbFs), 1e-4));
    REQUIRE_THAT(cachedHit.samplePeakDbFs, WithinAbs(static_cast<double>(cachedMiss.samplePeakDbFs), 1e-4));
    REQUIRE_THAT(cachedHit.recommendedGainDb, WithinAbs(static_cast<double>(cachedMiss.recommendedGainDb), 1e-4));
    REQUIRE_THAT(cachedHit.recommendedGainLin, WithinAbs(static_cast<double>(cachedMiss.recommendedGainLin), 1e-4));

    // Modifying the underlying audio file (different size & loud amplitude) invalidates the cache entry
    const std::vector<float> loudReplacement = GenerateStereoSine(kFrames + 24000U, kSr, 1000.0f, 0.85f);
    REQUIRE(WriteStereoPcm16Wav(wavPath, loudReplacement, kSr));
    const LoudnessMetrics cachedUpdated = LoudnessAnalyzer::LoadOrAnalyzeCached(wavPath, cachePath);
    REQUIRE(cachedUpdated.valid);
    REQUIRE_THAT(cachedUpdated.recommendedGainDb, WithinAbs(-6.0, 1e-3));

    REQUIRE(!LoudnessAnalyzer::AnalyzeAudioFile(qaDir / "missing_audio.wav").valid);

    // 2. Config v3.5 spatial hitsounds & auto loudness normalization keys and defaults
    REQUIRE(std::string_view(sakura::core::ConfigKeys::kSpatialHitsounds) == "audio.spatial_hitsounds");
    REQUIRE(std::string_view(sakura::core::ConfigKeys::kAutoLoudnessNorm) == "audio.auto_loudness_norm");

    auto& cfg = Config::GetInstance();
    const auto savedRoot = cfg.GetRoot();
    const fs::path cfgPath = qaDir / "test_v350_settings.json";
    fs::remove(cfgPath, ec);

    REQUIRE(cfg.Load(cfgPath.string()));
    REQUIRE(cfg.Get<bool>(sakura::core::ConfigKeys::kSpatialHitsounds, false) == true);
    REQUIRE(cfg.Get<bool>(sakura::core::ConfigKeys::kAutoLoudnessNorm, false) == true);

    cfg.Set(sakura::core::ConfigKeys::kSpatialHitsounds, false);
    cfg.Set(sakura::core::ConfigKeys::kAutoLoudnessNorm, false);
    REQUIRE(cfg.Save());
    REQUIRE(cfg.Load(cfgPath.string()));
    REQUIRE(cfg.Get<bool>(sakura::core::ConfigKeys::kSpatialHitsounds, true) == false);
    REQUIRE(cfg.Get<bool>(sakura::core::ConfigKeys::kAutoLoudnessNorm, true) == false);

    cfg.Restore(savedRoot);
    fs::remove_all(qaDir, ec);
}
