// sfx_generator.cpp — 48kHz 双声道四级物理/谐波建模音效生成器 (sfx-v6)

#include "sfx_generator.h"
#include "utils/logger.h"
#include "utils/utf8_path.h"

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
#include <system_error>
#include <vector>

namespace sakura::audio
{

namespace
{
constexpr float kPi                = std::numbers::pi_v<float>;
constexpr float kTwoPi             = std::numbers::pi_v<float> * 2.0f;
constexpr int   kBitsPerSample     = 16;
constexpr int   kFadeInFrames      = 32;      // >= 24 frames zero-crossing micro fade-in
constexpr int   kMaxPeakPcm        = 29180;   // <= 29200 (-1.0 dBFS ceiling)
constexpr float kMaxPeakFloat      = 29180.0f / 32767.0f;
constexpr float kMinRmsTarget      = 0.032f;  // comfortably > 0.01
constexpr float kCrossoverHz       = 180.0f;

enum class SynthProfile
{
    Default,
    Soft,
    Drum,
    Cyber,
    Pure,
    Ukiyo,
};

SynthProfile DetectSynthProfile(std::string_view path)
{
    const std::filesystem::path fsPath = sakura::utils::Utf8ToPath(path);
    const std::string dirName = sakura::utils::PathToUtf8(fsPath.parent_path().filename());
    if (dirName == "cyber")   return SynthProfile::Cyber;
    if (dirName == "pure")    return SynthProfile::Pure;
    if (dirName == "ukiyo")   return SynthProfile::Ukiyo;
    if (dirName == "drum")    return SynthProfile::Drum;
    if (dirName == "soft")    return SynthProfile::Soft;
    if (dirName == "default" || dirName == "ui") return SynthProfile::Default;

    if (path.find("cyber") != std::string_view::npos) return SynthProfile::Cyber;
    if (path.find("pure")  != std::string_view::npos) return SynthProfile::Pure;
    if (path.find("ukiyo") != std::string_view::npos) return SynthProfile::Ukiyo;
    if (path.find("drum")  != std::string_view::npos) return SynthProfile::Drum;
    if (path.find("soft")  != std::string_view::npos) return SynthProfile::Soft;
    return SynthProfile::Default;
}

bool IsCalibrationMonoExactPath(std::string_view path)
{
    const std::string filename = sakura::utils::PathToUtf8(sakura::utils::Utf8ToPath(path).filename());
    return filename == "calibration_beat.wav" || filename == "calibration_hit.wav";
}

std::uint32_t HashPathSeed(std::string_view path)
{
    std::uint32_t h = 2166136261u;
    for (char ch : path)
    {
        const auto c = static_cast<unsigned char>(ch);
        h ^= static_cast<std::uint32_t>(c);
        h *= 16777619u;
    }
    return h;
}

float NextWhiteNoise(std::uint32_t& state) noexcept
{
    state = state * 1664525u + 1013904223u;
    return static_cast<float>((state >> 9) & 0x7FFFFFu) / 4194303.5f - 1.0f;
}

// State-variable bandpass filter for Stage 1 transient exciter
struct BandpassExciterFilter
{
    float ic1eq = 0.0f;
    float ic2eq = 0.0f;
    float a1    = 0.0f;
    float a2    = 0.0f;
    float a3    = 0.0f;

    void Configure(float centerHz, float q) noexcept
    {
        const float clampedHz = std::clamp(centerHz, 120.0f, 16000.0f);
        const float g = std::tan(kPi * clampedHz / static_cast<float>(SfxGenerator::kMasterSampleRate));
        const float k = 1.0f / std::max(0.35f, q);
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    float Process(float x) noexcept
    {
        const float v3 = x - ic2eq;
        const float v1 = a1 * ic1eq + a2 * v3;
        const float v2 = ic2eq + a2 * ic1eq + a3 * v3;
        ic1eq = 2.0f * v1 - ic1eq;
        ic2eq = 2.0f * v2 - ic2eq;
        return v1;
    }
};

// First-order Schroeder allpass filter for stereo decorrelation
struct FirstOrderAllpass
{
    float g  = 0.35f;
    float x1 = 0.0f;
    float y1 = 0.0f;

    float Process(float x) noexcept
    {
        const float y = -g * x + x1 + g * y1;
        x1 = x;
        y1 = y;
        return y;
    }
};

struct ModalPartial
{
    float ratio     = 1.0f;
    float weight    = 1.0f;
    float decayRate = 40.0f;
};

struct ProfileSpec
{
    float exciterCenterHz    = 3000.0f;
    float exciterQ           = 2.2f;
    float exciterDecaySec    = 0.0018f; // 0.8ms - 4.5ms
    float exciterNoiseGain   = 0.34f;
    float exciterStrikeGain  = 0.42f;
    float exciterStrikeHz    = 2800.0f;
    float pitchSnapAmount    = 0.30f;
    float pitchSnapDecay     = 220.0f;
    float fmAmount           = 0.0f;
    float fmDecay            = 95.0f;
    float tapeDrive          = 1.42f;
    int   partialCount       = 6;
    std::array<ModalPartial, 8> partials{};
};

ProfileSpec GetProfileSpec(SynthProfile profile)
{
    ProfileSpec spec{};
    switch (profile)
    {
        case SynthProfile::Cyber:
            spec.exciterCenterHz   = 4200.0f;
            spec.exciterQ          = 2.8f;
            spec.exciterDecaySec   = 0.0014f; // 1.4ms FM / electronic snap
            spec.exciterNoiseGain  = 0.30f;
            spec.exciterStrikeGain = 0.48f;
            spec.exciterStrikeHz   = 3600.0f;
            spec.pitchSnapAmount   = 0.72f;
            spec.pitchSnapDecay    = 340.0f;
            spec.fmAmount          = 1.25f;
            spec.fmDecay           = 95.0f;
            spec.tapeDrive         = 1.55f;
            spec.partialCount      = 6;
            spec.partials = {{
                { 1.000f, 0.68f,  46.0f },
                { 1.500f, 0.22f,  68.0f },
                { 2.000f, 0.30f,  74.0f },
                { 3.000f, 0.24f,  95.0f },
                { 4.020f, 0.15f, 125.0f },
                { 5.000f, 0.12f, 155.0f },
                { 0.0f,   0.0f,    1.0f },
                { 0.0f,   0.0f,    1.0f },
            }};
            break;

        case SynthProfile::Pure:
            spec.exciterCenterHz   = 2950.0f;
            spec.exciterQ          = 2.4f;
            spec.exciterDecaySec   = 0.0009f; // 0.9ms rosewood mokugyo click
            spec.exciterNoiseGain  = 0.36f;
            spec.exciterStrikeGain = 0.50f;
            spec.exciterStrikeHz   = 2900.0f;
            spec.pitchSnapAmount   = 0.18f;
            spec.pitchSnapDecay    = 420.0f;
            spec.fmAmount          = 0.08f;
            spec.fmDecay           = 180.0f;
            spec.tapeDrive         = 1.32f;
            spec.partialCount      = 5;
            spec.partials = {{
                { 1.000f, 0.76f,  92.0f },
                { 2.420f, 0.34f, 130.0f },
                { 3.850f, 0.18f, 175.0f },
                { 5.120f, 0.10f, 220.0f },
                { 6.300f, 0.06f, 260.0f },
                { 0.0f,   0.0f,    1.0f },
                { 0.0f,   0.0f,    1.0f },
                { 0.0f,   0.0f,    1.0f },
            }};
            break;

        case SynthProfile::Ukiyo:
            spec.exciterCenterHz   = 1750.0f;
            spec.exciterQ          = 1.9f;
            spec.exciterDecaySec   = 0.0028f; // 2.8ms bamboo plectrum & taiko mallet
            spec.exciterNoiseGain  = 0.34f;
            spec.exciterStrikeGain = 0.42f;
            spec.exciterStrikeHz   = 1480.0f;
            spec.pitchSnapAmount   = 0.24f;
            spec.pitchSnapDecay    = 155.0f;
            spec.fmAmount          = 0.14f;
            spec.fmDecay           = 75.0f;
            spec.tapeDrive         = 1.40f;
            spec.partialCount      = 7;
            spec.partials = {{
                { 0.500f, 0.24f,  52.0f },
                { 1.000f, 0.74f,  34.0f },
                { 1.500f, 0.20f,  48.0f },
                { 2.000f, 0.32f,  56.0f },
                { 2.920f, 0.20f,  72.0f },
                { 4.120f, 0.14f,  94.0f },
                { 5.380f, 0.09f, 120.0f },
                { 0.0f,   0.0f,    1.0f },
            }};
            break;

        case SynthProfile::Soft:
            spec.exciterCenterHz   = 1350.0f;
            spec.exciterQ          = 1.5f;
            spec.exciterDecaySec   = 0.0038f; // 3.8ms soft felt hammer
            spec.exciterNoiseGain  = 0.20f;
            spec.exciterStrikeGain = 0.26f;
            spec.exciterStrikeHz   = 1680.0f;
            spec.pitchSnapAmount   = 0.16f;
            spec.pitchSnapDecay    = 170.0f;
            spec.fmAmount          = 0.05f;
            spec.fmDecay           = 60.0f;
            spec.tapeDrive         = 1.28f;
            spec.partialCount      = 5;
            spec.partials = {{
                { 1.000f, 0.80f,  36.0f },
                { 2.000f, 0.26f,  54.0f },
                { 3.000f, 0.14f,  78.0f },
                { 4.010f, 0.08f, 105.0f },
                { 5.020f, 0.05f, 135.0f },
                { 0.0f,   0.0f,    1.0f },
                { 0.0f,   0.0f,    1.0f },
                { 0.0f,   0.0f,    1.0f },
            }};
            break;

        case SynthProfile::Drum:
            spec.exciterCenterHz   = 1950.0f;
            spec.exciterQ          = 1.7f;
            spec.exciterDecaySec   = 0.0034f; // 3.4ms drumhead beater + snare snap
            spec.exciterNoiseGain  = 0.48f;
            spec.exciterStrikeGain = 0.44f;
            spec.exciterStrikeHz   = 1520.0f;
            spec.pitchSnapAmount   = 0.95f;
            spec.pitchSnapDecay    = 120.0f;
            spec.fmAmount          = 0.22f;
            spec.fmDecay           = 90.0f;
            spec.tapeDrive         = 1.58f;
            spec.partialCount      = 6;
            spec.partials = {{
                { 0.500f, 0.34f,  42.0f },
                { 1.000f, 0.78f,  46.0f },
                { 1.593f, 0.32f,  68.0f },
                { 2.135f, 0.24f,  86.0f },
                { 2.653f, 0.18f, 110.0f },
                { 3.600f, 0.14f, 140.0f },
                { 0.0f,   0.0f,    1.0f },
                { 0.0f,   0.0f,    1.0f },
            }};
            break;

        case SynthProfile::Default:
        default:
            spec.exciterCenterHz   = 3200.0f;
            spec.exciterQ          = 2.3f;
            spec.exciterDecaySec   = 0.0019f; // 1.9ms ink-sakura crystal mallet
            spec.exciterNoiseGain  = 0.32f;
            spec.exciterStrikeGain = 0.44f;
            spec.exciterStrikeHz   = 3120.0f;
            spec.pitchSnapAmount   = 0.32f;
            spec.pitchSnapDecay    = 210.0f;
            spec.fmAmount          = 0.18f;
            spec.fmDecay           = 85.0f;
            spec.tapeDrive         = 1.42f;
            spec.partialCount      = 6;
            spec.partials = {{
                { 1.000f, 0.74f,  42.0f },
                { 2.000f, 0.30f,  58.0f },
                { 2.756f, 0.24f,  74.0f },
                { 4.000f, 0.16f,  96.0f },
                { 5.404f, 0.11f, 122.0f },
                { 6.000f, 0.07f, 148.0f },
                { 0.0f,   0.0f,    1.0f },
                { 0.0f,   0.0f,    1.0f },
            }};
            break;
    }
    return spec;
}

void WriteLE16(std::ofstream& f, std::uint16_t v)
{
    f.put(static_cast<char>(v & 0xFFu));
    f.put(static_cast<char>((v >> 8u) & 0xFFu));
}

void WriteLE32(std::ofstream& f, std::uint32_t v)
{
    f.put(static_cast<char>(v & 0xFFu));
    f.put(static_cast<char>((v >> 8u) & 0xFFu));
    f.put(static_cast<char>((v >> 16u) & 0xFFu));
    f.put(static_cast<char>((v >> 24u) & 0xFFu));
}

bool IsExistingValidMasterStereoWav(const std::filesystem::path& fsPath)
{
    std::error_code ec;
    if (!std::filesystem::is_regular_file(fsPath, ec))
        return false;
    const auto fsize = std::filesystem::file_size(fsPath, ec);
    if (ec || fsize < 48)
        return false;

    std::ifstream in(fsPath, std::ios::binary);
    if (!in)
        return false;
    unsigned char hdr[44]{};
    in.read(reinterpret_cast<char*>(hdr), 44);
    if (in.gcount() != 44)
        return false;

    if (std::memcmp(hdr, "RIFF", 4) != 0 ||
        std::memcmp(hdr + 8, "WAVE", 4) != 0 ||
        std::memcmp(hdr + 12, "fmt ", 4) != 0 ||
        std::memcmp(hdr + 36, "data", 4) != 0)
    {
        return false;
    }

    const std::uint16_t formatTag = static_cast<std::uint16_t>(hdr[20]) |
                                    static_cast<std::uint16_t>(static_cast<std::uint16_t>(hdr[21]) << 8u);
    const std::uint16_t channels  = static_cast<std::uint16_t>(hdr[22]) |
                                    static_cast<std::uint16_t>(static_cast<std::uint16_t>(hdr[23]) << 8u);
    const std::uint32_t sampleRate = static_cast<std::uint32_t>(hdr[24]) |
                                     (static_cast<std::uint32_t>(hdr[25]) << 8u) |
                                     (static_cast<std::uint32_t>(hdr[26]) << 16u) |
                                     (static_cast<std::uint32_t>(hdr[27]) << 24u);
    const std::uint16_t bitsPerSample = static_cast<std::uint16_t>(hdr[34]) |
                                        static_cast<std::uint16_t>(static_cast<std::uint16_t>(hdr[35]) << 8u);

    return formatTag == 1u &&
           channels == static_cast<std::uint16_t>(SfxGenerator::kMasterChannels) &&
           sampleRate == static_cast<std::uint32_t>(SfxGenerator::kMasterSampleRate) &&
           bitsPerSample == static_cast<std::uint16_t>(kBitsPerSample);
}

// Stage 3 (Haas Stereo Early Reflections) + Stage 4 (Soft Tape Saturation & Master Ceiling)
bool FinalizeAndWriteStereoWav(const std::filesystem::path& fsPath,
                               const std::vector<float>& mono,
                               float tapeDrive,
                               bool zeroHaas,
                               bool isLoopable,
                               std::uint32_t seed)
{
    const std::size_t frameCount = mono.size();
    if (frameCount == 0)
        return false;

    std::vector<float> left(frameCount, 0.0f);
    std::vector<float> right(frameCount, 0.0f);

    if (zeroHaas)
    {
        left  = mono;
        right = mono;
    }
    else
    {
        // 0.45ms ~ 1.55ms at 48000 Hz => [22, 74] frames
        const int delayShort = 22 + static_cast<int>(seed % 17u);          // 22..38 frames (0.46..0.79ms)
        const int delayLong  = 49 + static_cast<int>((seed >> 5u) % 25u);  // 49..73 frames (1.02..1.52ms)
        const bool leftLeads = ((seed >> 11u) & 1u) == 0u;
        const int delayL     = leftLeads ? delayShort : delayLong;
        const int delayR     = leftLeads ? delayLong  : delayShort;

        const float lpAlpha = kTwoPi * kCrossoverHz /
                              (static_cast<float>(SfxGenerator::kMasterSampleRate) + kTwoPi * kCrossoverHz);
        float lp1 = 0.0f;
        float lp2 = 0.0f;

        std::vector<float> highBuf(frameCount, 0.0f);
        std::vector<float> lowBuf(frameCount, 0.0f);

        if (isLoopable && frameCount > 256)
        {
            const std::size_t warmup = std::min<std::size_t>(frameCount, 1024);
            for (std::size_t k = frameCount - warmup; k < frameCount; ++k)
            {
                lp1 += lpAlpha * (mono[k] - lp1);
                lp2 += lpAlpha * (lp1 - lp2);
            }
        }

        for (std::size_t i = 0; i < frameCount; ++i)
        {
            lp1 += lpAlpha * (mono[i] - lp1);
            lp2 += lpAlpha * (lp1 - lp2);
            lowBuf[i]  = lp2;
            highBuf[i] = mono[i] - lp2;
        }

        FirstOrderAllpass apL{ 0.34f, 0.0f, 0.0f };
        FirstOrderAllpass apR{ -0.37f, 0.0f, 0.0f };

        auto sampleHighDelayed = [&](std::size_t idx, int delay) noexcept -> float {
            const auto d = static_cast<std::size_t>(delay);
            if (idx >= d)
                return highBuf[idx - d];
            if (isLoopable)
                return highBuf[(idx + frameCount - (d % frameCount)) % frameCount];
            return 0.0f;
        };

        if (isLoopable && frameCount > 256)
        {
            const std::size_t warmup = std::min<std::size_t>(frameCount, 1024);
            for (std::size_t k = frameCount - warmup; k < frameCount; ++k)
            {
                (void)apL.Process(sampleHighDelayed(k, delayL));
                (void)apR.Process(sampleHighDelayed(k, delayR));
            }
        }

        for (std::size_t i = 0; i < frameCount; ++i)
        {
            const float wetL = apL.Process(sampleHighDelayed(i, delayL));
            const float wetR = apR.Process(sampleHighDelayed(i, delayR));
            const float highL = 0.84f * highBuf[i] + 0.36f * wetL - 0.14f * wetR;
            const float highR = 0.84f * highBuf[i] + 0.36f * wetR + 0.14f * wetL;
            // Keep <180Hz strictly mono-centered
            left[i]  = lowBuf[i] + highL;
            right[i] = lowBuf[i] + highR;
        }
    }

    // Stage 4: Micro fade-in (>= 24 frames), smooth zero-ending tail for one-shot sounds,
    // soft tape saturation (std::tanh), RMS assurance (> 0.01), and -1.0 dBFS ceiling (peakAbs <= 29200)
    if (!isLoopable)
    {
        const std::size_t fadeInLen = std::min<std::size_t>(static_cast<std::size_t>(kFadeInFrames), frameCount / 2);
        for (std::size_t i = 0; i < fadeInLen; ++i)
        {
            const float w = 0.5f * (1.0f - std::cos(kPi * static_cast<float>(i) / static_cast<float>(fadeInLen)));
            left[i]  *= w;
            right[i] *= w;
        }

        const std::size_t tailLen = std::clamp<std::size_t>(frameCount / 6, 40, 240);
        const std::size_t effTail = std::min<std::size_t>(tailLen, frameCount / 2);
        for (std::size_t k = 0; k < effTail; ++k)
        {
            const std::size_t idx = frameCount - 1 - k;
            const float w = 0.5f * (1.0f - std::cos(kPi * static_cast<float>(k) / static_cast<float>(effTail)));
            left[idx]  *= w;
            right[idx] *= w;
        }
    }

    const float drive    = std::max(0.5f, tapeDrive);
    const float invDrive = 1.0f / std::tanh(drive);
    float peak = 0.0f;
    double sumSq = 0.0;

    for (std::size_t i = 0; i < frameCount; ++i)
    {
        left[i]  = std::tanh(left[i] * drive) * invDrive;
        right[i] = zeroHaas ? left[i] : (std::tanh(right[i] * drive) * invDrive);
        peak = std::max(peak, std::max(std::abs(left[i]), std::abs(right[i])));
        sumSq += static_cast<double>(left[i]) * static_cast<double>(left[i]) +
                 static_cast<double>(right[i]) * static_cast<double>(right[i]);
    }

    const float rms = static_cast<float>(std::sqrt(sumSq / static_cast<double>(frameCount * 2)));
    float postGain = 0.96f * kMaxPeakFloat;
    if (peak > 1e-6f)
    {
        float scale = 1.0f;
        if (peak > kMaxPeakFloat)
            scale = kMaxPeakFloat / peak;
        if (rms * scale < kMinRmsTarget)
            scale = std::min(kMaxPeakFloat / peak, kMinRmsTarget / std::max(rms, 1e-5f));
        postGain = scale;
    }

    std::vector<std::int16_t> interleaved(frameCount * 2, 0);
    for (std::size_t i = 0; i < frameCount; ++i)
    {
        const float lVal = std::clamp(left[i] * postGain, -kMaxPeakFloat, kMaxPeakFloat);
        const float rVal = zeroHaas ? lVal : std::clamp(right[i] * postGain, -kMaxPeakFloat, kMaxPeakFloat);
        const int lPcm = std::clamp(static_cast<int>(std::lrintf(lVal * 32767.0f)), -kMaxPeakPcm, kMaxPeakPcm);
        const int rPcm = zeroHaas ? lPcm : std::clamp(static_cast<int>(std::lrintf(rVal * 32767.0f)), -kMaxPeakPcm, kMaxPeakPcm);
        interleaved[i * 2]     = static_cast<std::int16_t>(lPcm);
        interleaved[i * 2 + 1] = static_cast<std::int16_t>(rPcm);
    }

    if (!isLoopable && frameCount >= 2)
    {
        interleaved[0] = 0;
        interleaved[1] = 0;
        interleaved[(frameCount - 1) * 2]     = 0;
        interleaved[(frameCount - 1) * 2 + 1] = 0;
    }

    std::error_code ec;
    if (fsPath.has_parent_path())
        std::filesystem::create_directories(fsPath.parent_path(), ec);

    std::ofstream f(fsPath, std::ios::binary);
    if (!f)
        return false;

    const auto blockAlign = static_cast<std::uint16_t>(SfxGenerator::kMasterChannels * (kBitsPerSample / 8));
    const auto byteRate   = static_cast<std::uint32_t>(SfxGenerator::kMasterSampleRate) * blockAlign;
    const auto dataSize   = static_cast<std::uint32_t>(interleaved.size() * sizeof(std::int16_t));
    const std::uint32_t chunkSize = 36u + dataSize;

    // Canonical 44-byte RIFF header (fmt size 16, data chunk at byte offset 36)
    f.write("RIFF", 4); WriteLE32(f, chunkSize);
    f.write("WAVE", 4);
    f.write("fmt ", 4); WriteLE32(f, 16u);
    WriteLE16(f, 1u);
    WriteLE16(f, static_cast<std::uint16_t>(SfxGenerator::kMasterChannels));
    WriteLE32(f, static_cast<std::uint32_t>(SfxGenerator::kMasterSampleRate));
    WriteLE32(f, byteRate);
    WriteLE16(f, blockAlign);
    WriteLE16(f, static_cast<std::uint16_t>(kBitsPerSample));
    f.write("data", 4); WriteLE32(f, dataSize);
    f.write(reinterpret_cast<const char*>(interleaved.data()), static_cast<std::streamsize>(dataSize));

    return f.good();
}

} // namespace

float SfxGenerator::ComputeKeyboardLanePan(int lane, bool spatialEnabled) noexcept
{
    if (!spatialEnabled)
        return 0.0f;
    switch (lane)
    {
        case 0:  return -0.22f;
        case 1:  return -0.12f;
        case 2:  return -0.02f;
        case 3:  return +0.08f;
        case 4:
        default: return 0.0f;
    }
}

float SfxGenerator::ComputeMouseHitPan(float normX, bool spatialEnabled) noexcept
{
    if (!spatialEnabled)
        return 0.0f;
    const float safeX    = std::isfinite(normX) ? normX : 0.5f;
    const float clampedX = std::clamp(safeX, 0.0f, 1.0f);
    return 0.02f + 0.26f * clampedX;
}

float SfxGenerator::ComputePolyphonicGainScale(int concurrentTriggers)
{
    if (concurrentTriggers <= 2)
        return 1.0f;
    const float scale = 1.0f / std::sqrt(1.0f + 0.22f * static_cast<float>(concurrentTriggers - 2));
    return std::clamp(scale, 0.55f, 1.0f);
}

int SfxGenerator::LatencyFramesForMode(std::string_view mode)
{
    if (mode == "ultra_low")
        return 128;
    if (mode == "safe")
        return 512;
    return 256;
}

bool SfxGenerator::WriteWav(std::string_view path,
                            float frequency,
                            int   durationMs,
                            float amplitude,
                            float fadeRatio,
                            bool  zeroHaas)
{
    const std::filesystem::path fsPath = sakura::utils::Utf8ToPath(path);
    if (IsExistingValidMasterStereoWav(fsPath))
        return true;

    const bool forceZeroHaas = zeroHaas || IsCalibrationMonoExactPath(path);
    const int numFrames = std::max(64, (kMasterSampleRate * durationMs) / 1000);
    std::vector<float> mono(static_cast<std::size_t>(numFrames), 0.0f);

    const SynthProfile profile = DetectSynthProfile(path);
    const ProfileSpec spec     = GetProfileSpec(profile);
    const float clampedFade    = std::clamp(fadeRatio, 0.05f, 0.95f);
    const int fadeStart        = static_cast<int>(static_cast<float>(numFrames) * (1.0f - clampedFade));
    const float durationSec    = static_cast<float>(numFrames) / static_cast<float>(kMasterSampleRate);
    const float decayScale     = std::clamp(0.055f / std::max(0.020f, durationSec), 0.38f, 1.35f);

    std::uint32_t seed = HashPathSeed(path) ^ static_cast<std::uint32_t>(frequency * 97.0f);
    std::uint32_t rng  = seed | 1u;

    BandpassExciterFilter bpFilter{};
    bpFilter.Configure(spec.exciterCenterHz, spec.exciterQ);

    std::array<float, 8> phases{};
    float strikePhase = 0.0f;
    const float dt = 1.0f / static_cast<float>(kMasterSampleRate);

    for (int i = 0; i < numFrames; ++i)
    {
        const float t = static_cast<float>(i) * dt;
        float env = std::max(0.22f, amplitude);
        if (i >= fadeStart && numFrames > fadeStart)
        {
            const float fadeT = static_cast<float>(i - fadeStart) / static_cast<float>(numFrames - fadeStart);
            env *= (1.0f - fadeT * fadeT);
        }

        // Stage 1: Transient Exciter (0.8ms - 4.5ms bandpass strike / mallet / FM attack)
        const float exciterEnv = std::exp(-t / spec.exciterDecaySec);
        const float bpNoise    = bpFilter.Process(NextWhiteNoise(rng));
        strikePhase += kTwoPi * (spec.exciterStrikeHz * (1.0f + 0.45f * exciterEnv)) * dt;
        const float exciter = exciterEnv * (spec.exciterNoiseGain * bpNoise +
                                            spec.exciterStrikeGain * std::sin(strikePhase));

        // Stage 2: Modal Resonator Bank (5 - 7 decaying harmonic/inharmonic partials)
        const float pitchBase = (profile == SynthProfile::Drum)
                                    ? (0.52f + spec.pitchSnapAmount * std::exp(-t * spec.pitchSnapDecay))
                                    : (1.0f + spec.pitchSnapAmount * std::exp(-t * spec.pitchSnapDecay));
        const float fmMod = (spec.fmAmount > 0.0f)
                                ? (spec.fmAmount * std::exp(-t * spec.fmDecay) * std::sin(phases[0] * 2.0f))
                                : 0.0f;

        float modalSum = 0.0f;
        for (int p = 0; p < spec.partialCount; ++p)
        {
            const ModalPartial& mp = spec.partials[static_cast<std::size_t>(p)];
            const float partialHz  = std::min(19500.0f, frequency * mp.ratio * pitchBase);
            phases[static_cast<std::size_t>(p)] += kTwoPi * partialHz * dt;
            const float pEnv = std::exp(-t * mp.decayRate * decayScale);
            const float mod  = (p == 0) ? fmMod : (fmMod * 0.25f);
            modalSum += mp.weight * pEnv * std::sin(phases[static_cast<std::size_t>(p)] + mod);
        }

        mono[static_cast<std::size_t>(i)] = env * (0.82f * modalSum + 0.58f * exciter);
    }

    return FinalizeAndWriteStereoWav(fsPath, mono, spec.tapeDrive, forceZeroHaas, false, seed);
}

bool SfxGenerator::WriteSweepWav(std::string_view path,
                                 float freqStart,
                                 float freqEnd,
                                 int   durationMs,
                                 float amplitude,
                                 bool  zeroHaas)
{
    const std::filesystem::path fsPath = sakura::utils::Utf8ToPath(path);
    if (IsExistingValidMasterStereoWav(fsPath))
        return true;

    const bool forceZeroHaas = zeroHaas || IsCalibrationMonoExactPath(path);
    const int numFrames = std::max(64, (kMasterSampleRate * durationMs) / 1000);
    std::vector<float> mono(static_cast<std::size_t>(numFrames), 0.0f);

    const SynthProfile profile = DetectSynthProfile(path);
    const ProfileSpec spec     = GetProfileSpec(profile);
    const std::string filename = sakura::utils::PathToUtf8(fsPath.filename());
    const bool isDrawerSlide   = (filename == "drawer_slide.wav");

    std::uint32_t seed = HashPathSeed(path) ^ static_cast<std::uint32_t>((freqStart + freqEnd) * 53.0f);
    std::uint32_t rng  = seed | 1u;

    BandpassExciterFilter bpFilter{};
    bpFilter.Configure(isDrawerSlide ? 1150.0f : spec.exciterCenterHz, isDrawerSlide ? 1.4f : spec.exciterQ);

    std::array<float, 8> phases{};
    const float dt   = 1.0f / static_cast<float>(kMasterSampleRate);
    const int fadeStart = static_cast<int>(static_cast<float>(numFrames) * 0.65f);

    for (int i = 0; i < numFrames; ++i)
    {
        const float norm = static_cast<float>(i) / static_cast<float>(numFrames);
        const float t    = static_cast<float>(i) * dt;
        const float curvedNorm = isDrawerSlide ? std::sin(norm * kPi * 0.5f) : norm;
        const float freq = freqStart + (freqEnd - freqStart) * curvedNorm;

        float env = std::max(0.24f, amplitude);
        if (isDrawerSlide)
            env *= (0.35f + 0.65f * std::sin(norm * kPi));
        else if (i >= fadeStart && numFrames > fadeStart)
            env *= (1.0f - static_cast<float>(i - fadeStart) / static_cast<float>(numFrames - fadeStart));

        if (isDrawerSlide)
            bpFilter.Configure(520.0f + 980.0f * std::sin(norm * kPi), 1.8f);

        const float exciterDecay = isDrawerSlide ? std::exp(-t * 14.0f) : std::exp(-t / spec.exciterDecaySec);
        const float bpNoise      = bpFilter.Process(NextWhiteNoise(rng));
        const float exciter      = exciterDecay * (isDrawerSlide ? 0.36f : spec.exciterNoiseGain) * bpNoise;

        float modalSum = 0.0f;
        for (int p = 0; p < spec.partialCount; ++p)
        {
            const ModalPartial& mp = spec.partials[static_cast<std::size_t>(p)];
            const float partialHz  = std::min(19500.0f, freq * mp.ratio);
            phases[static_cast<std::size_t>(p)] += kTwoPi * partialHz * dt;
            const float pEnv = std::exp(-t * mp.decayRate * 0.35f);
            modalSum += mp.weight * pEnv * std::sin(phases[static_cast<std::size_t>(p)]);
        }

        mono[static_cast<std::size_t>(i)] = env * (0.80f * modalSum + 0.55f * exciter);
    }

    return FinalizeAndWriteStereoWav(fsPath, mono, spec.tapeDrive, forceZeroHaas, false, seed);
}

bool SfxGenerator::WriteChordWav(std::string_view path,
                                 float rootFreq,
                                 float ratio2,
                                 float ratio3,
                                 int durationMs,
                                 float amplitude,
                                 bool upwardShimmer,
                                 bool zeroHaas)
{
    const std::filesystem::path fsPath = sakura::utils::Utf8ToPath(path);
    if (IsExistingValidMasterStereoWav(fsPath))
        return true;

    const bool forceZeroHaas = zeroHaas || IsCalibrationMonoExactPath(path);
    const int numFrames = std::max(64, (kMasterSampleRate * durationMs) / 1000);
    std::vector<float> mono(static_cast<std::size_t>(numFrames), 0.0f);

    const SynthProfile profile = DetectSynthProfile(path);
    const ProfileSpec spec     = GetProfileSpec(profile);
    const int fadeStart        = static_cast<int>(static_cast<float>(numFrames) * 0.48f);
    const float durationSec    = static_cast<float>(numFrames) / static_cast<float>(kMasterSampleRate);
    const float decayScale     = std::clamp(0.090f / std::max(0.030f, durationSec), 0.30f, 1.20f);

    std::uint32_t seed = HashPathSeed(path) ^ static_cast<std::uint32_t>(rootFreq * 61.0f);
    std::uint32_t rng  = seed | 1u;

    BandpassExciterFilter bpFilter{};
    bpFilter.Configure(spec.exciterCenterHz, spec.exciterQ);

    const std::array<float, 3> voiceRatios = { 1.0f, ratio2, ratio3 };
    const std::array<float, 3> voiceGains  = { 0.52f, 0.34f, 0.26f };
    std::array<std::array<float, 5>, 3> phases{};
    float strikePhase = 0.0f;
    const float dt    = 1.0f / static_cast<float>(kMasterSampleRate);

    const int modalSubCount = std::min(5, spec.partialCount);
    for (int i = 0; i < numFrames; ++i)
    {
        const float t    = static_cast<float>(i) * dt;
        const float norm = static_cast<float>(i) / static_cast<float>(numFrames);
        float env = std::max(0.25f, amplitude);
        if (i >= fadeStart && numFrames > fadeStart)
            env *= (1.0f - static_cast<float>(i - fadeStart) / static_cast<float>(numFrames - fadeStart));

        const float bend = upwardShimmer ? (1.0f + 0.08f * norm) : (1.0f + 0.14f * std::exp(-t * 170.0f));
        const float exciterEnv = std::exp(-t / spec.exciterDecaySec);
        strikePhase += kTwoPi * spec.exciterStrikeHz * dt;
        const float exciter = exciterEnv * (spec.exciterNoiseGain * bpFilter.Process(NextWhiteNoise(rng)) +
                                            0.30f * std::sin(strikePhase));

        float chordSum = 0.0f;
        for (std::size_t v = 0; v < 3; ++v)
        {
            const float voiceBaseHz = rootFreq * voiceRatios[v] * bend;
            for (int p = 0; p < modalSubCount; ++p)
            {
                const ModalPartial& mp = spec.partials[static_cast<std::size_t>(p)];
                const float hz = std::min(19500.0f, voiceBaseHz * mp.ratio);
                phases[v][static_cast<std::size_t>(p)] += kTwoPi * hz * dt;
                const float pEnv = std::exp(-t * mp.decayRate * decayScale);
                chordSum += voiceGains[v] * mp.weight * pEnv * std::sin(phases[v][static_cast<std::size_t>(p)]);
            }
        }

        mono[static_cast<std::size_t>(i)] = env * (0.72f * chordSum + 0.48f * exciter);
    }

    return FinalizeAndWriteStereoWav(fsPath, mono, spec.tapeDrive, forceZeroHaas, false, seed);
}

bool SfxGenerator::WriteSliderLoopWav(std::string_view path,
                                      float baseFreq,
                                      int   durationMs,
                                      float amplitude)
{
    const std::filesystem::path fsPath = sakura::utils::Utf8ToPath(path);
    if (IsExistingValidMasterStereoWav(fsPath))
        return true;

    const int numFrames = std::max(2400, (kMasterSampleRate * durationMs) / 1000);
    std::vector<float> mono(static_cast<std::size_t>(numFrames), 0.0f);

    const SynthProfile profile = DetectSynthProfile(path);
    const ProfileSpec spec     = GetProfileSpec(profile);
    const float loopSec        = static_cast<float>(numFrames) / static_cast<float>(kMasterSampleRate);
    const float fundamentalStepHz = 1.0f / loopSec; // 2.0 Hz for 500ms => exact integer cycles

    auto quantizeLoopHz = [fundamentalStepHz](float targetHz) noexcept -> float {
        const float cycles = std::max(60.0f, std::round(targetHz / fundamentalStepHz));
        return std::min(16000.0f, cycles * fundamentalStepHz);
    };

    std::uint32_t seed = HashPathSeed(path) ^ static_cast<std::uint32_t>(baseFreq * 43.0f);

    // Integer-cycle harmonic/modal glide voices
    const std::array<float, 6> glideRatios = {
        0.50f, 1.00f, 1.50f, 2.00f, 2.50f, 3.00f
    };
    const std::array<float, 6> glideWeights = {
        0.22f, 0.44f, 0.30f, 0.22f, 0.14f, 0.10f
    };

    // Integer-cycle airy silk texture partials (incommensurate-sounding prime cycle counts)
    static constexpr std::array<int, 12> kAiryCycles = {
        673, 751, 829, 911, 997, 1087, 1181, 1279, 1381, 1489, 1601, 1723
    };

    const float airyGain = (profile == SynthProfile::Soft)  ? 0.016f :
                           (profile == SynthProfile::Cyber) ? 0.028f : 0.022f;
    const float envAmp   = std::max(0.24f, amplitude);

    for (int i = 0; i < numFrames; ++i)
    {
        const float norm = static_cast<float>(i) / static_cast<float>(numFrames);
        const float t    = norm * loopSec;
        const float lfo1 = 0.88f + 0.12f * std::cos(kTwoPi * 1.0f * norm);
        const float lfo2 = 0.90f + 0.10f * std::sin(kTwoPi * 2.0f * norm);

        float tonal = 0.0f;
        for (std::size_t g = 0; g < glideRatios.size(); ++g)
        {
            const float hz = quantizeLoopHz(baseFreq * glideRatios[g]);
            const float ph = static_cast<float>(g) * 0.6180339f * kTwoPi;
            tonal += glideWeights[g] * std::sin(kTwoPi * hz * t + ph);
        }

        float airy = 0.0f;
        for (std::size_t a = 0; a < kAiryCycles.size(); ++a)
        {
            const float hz = static_cast<float>(kAiryCycles[a]) * fundamentalStepHz;
            const std::uint32_t phaseBits = (static_cast<std::uint32_t>(a + 1u) * 2654435761u) & 0xFFFFu;
            const float ph = (static_cast<float>(phaseBits) / 65536.0f) * kTwoPi;
            airy += std::sin(kTwoPi * hz * t + ph);
        }

        mono[static_cast<std::size_t>(i)] = envAmp * (lfo1 * tonal * 0.62f + lfo2 * airy * airyGain);
    }

    return FinalizeAndWriteStereoWav(fsPath, mono, spec.tapeDrive * 0.92f, false, true, seed);
}

bool SfxGenerator::WriteArpeggioWav(std::string_view path,
                                    float rootFreq,
                                    int   durationMs,
                                    float amplitude,
                                    bool  celebratorySuzu)
{
    const std::filesystem::path fsPath = sakura::utils::Utf8ToPath(path);
    if (IsExistingValidMasterStereoWav(fsPath))
        return true;

    const int numFrames = std::max(128, (kMasterSampleRate * durationMs) / 1000);
    std::vector<float> mono(static_cast<std::size_t>(numFrames), 0.0f);

    const SynthProfile profile = DetectSynthProfile(path);
    const ProfileSpec spec     = GetProfileSpec(profile);
    std::uint32_t seed         = HashPathSeed(path) ^ static_cast<std::uint32_t>(rootFreq * 83.0f);
    std::uint32_t rng          = seed | 1u;

    // Japanese Yo / Miyako-bushi wind-chime pentatonic ratios
    const std::array<float, 5> noteRatios = celebratorySuzu
        ? std::array<float, 5>{ 1.0f, 1.25f, 1.50f, 2.0f, 2.50f }
        : std::array<float, 5>{ 1.0f, 1.125f, 1.50f, 1.6875f, 2.0f };

    const float totalSec   = static_cast<float>(numFrames) / static_cast<float>(kMasterSampleRate);
    const float stepSec    = totalSec * (celebratorySuzu ? 0.135f : 0.125f);
    const float dt         = 1.0f / static_cast<float>(kMasterSampleRate);
    const float envAmp     = std::max(0.28f, amplitude);

    BandpassExciterFilter bpFilter{};
    bpFilter.Configure(celebratorySuzu ? 4800.0f : 3800.0f, 3.0f);

    for (int i = 0; i < numFrames; ++i)
    {
        const float t    = static_cast<float>(i) * dt;
        const float norm = static_cast<float>(i) / static_cast<float>(numFrames);
        const float masterFade = (norm > 0.68f) ? (1.0f - (norm - 0.68f) / 0.32f) : 1.0f;
        const float noiseSample = bpFilter.Process(NextWhiteNoise(rng));

        float sample = 0.0f;
        for (std::size_t n = 0; n < noteRatios.size(); ++n)
        {
            const float onset = static_cast<float>(n) * stepSec;
            if (t < onset)
                continue;
            const float nt = t - onset;
            const float noteHz = std::min(16000.0f, rootFreq * noteRatios[n]);

            // Furin wind-chime / kagura suzu modal partials + transient mallet
            const float strike = std::exp(-nt / 0.0015f) * (0.28f * noiseSample +
                                 0.26f * std::sin(kTwoPi * std::min(18000.0f, noteHz * 3.8f) * nt));
            const float m1 = 0.56f * std::exp(-nt * 11.5f) * std::sin(kTwoPi * noteHz * nt);
            const float m2 = 0.28f * std::exp(-nt * 18.0f) * std::sin(kTwoPi * std::min(18500.0f, noteHz * 2.0f) * nt);
            const float m3 = 0.20f * std::exp(-nt * 25.0f) * std::sin(kTwoPi * std::min(19000.0f, noteHz * 2.756f) * nt);
            const float m4 = (celebratorySuzu ? 0.16f : 0.11f) * std::exp(-nt * 34.0f) *
                             std::sin(kTwoPi * std::min(19500.0f, noteHz * 4.07f) * nt);
            sample += (m1 + m2 + m3 + m4 + strike) * 0.44f;
        }

        mono[static_cast<std::size_t>(i)] = envAmp * masterFade * sample;
    }

    return FinalizeAndWriteStereoWav(fsPath, mono, spec.tapeDrive, false, false, seed);
}

// ── GenerateDefaults ──────────────────────────────────────────────────────────

void SfxGenerator::GenerateDefaults(std::string_view basePath)
{
    std::string base(basePath);

    // ── 6 Hitsound Profiles x 19 48kHz Stereo WAVs ────────────────────────────
    struct SetDef
    {
        const char* dir;
        float tap;
        float hold;
        float circle;
        float thumb;
        float milestoneRoot;
        int   tapMs;
        int   holdMs;
        int   tickMs;
        int   circleMs;
        int   sliderMs;
    };
    const SetDef sets[] = {
        { "default",  880.0f, 660.0f, 1100.0f, 330.0f, 1046.50f, 50, 80, 20, 40, 60 },
        { "soft",     660.0f, 528.0f,  880.0f, 264.0f,  880.00f, 50, 80, 20, 40, 60 },
        { "drum",     220.0f, 180.0f,  440.0f, 138.0f,  783.99f, 52, 82, 20, 42, 62 },
        { "cyber",   1240.0f, 960.0f, 1480.0f, 440.0f, 1174.66f, 44, 70, 18, 38, 52 },
        { "pure",    1040.0f, 780.0f, 1320.0f, 390.0f, 1046.50f, 32, 36, 16, 32, 36 },
        { "ukiyo",    520.0f, 390.0f,  780.0f, 260.0f,  880.00f, 58, 88, 22, 48, 64 },
    };

    for (const auto& s : sets)
    {
        const bool isPure = (std::string_view(s.dir) == "pure");
        std::string d = base + "/" + s.dir + "/";
        WriteWav(d + "tap.wav",               s.tap,            s.tapMs,               0.58f, 0.50f);
        WriteWav(d + "hold_start.wav",        s.hold,           s.holdMs,              0.50f, 0.42f);
        WriteWav(d + "hold_tick.wav",         s.hold * 1.12f,   s.tickMs,              0.32f, 0.25f);
        WriteSweepWav(d + "hold_end.wav",     s.hold,           s.tap * 1.25f,         isPure ? 34 : 52, 0.46f);
        WriteChordWav(d + "thumb_bar.wav",    s.thumb,          1.50f, 2.00f,          isPure ? 42 : 68, 0.60f, false);
        WriteWav(d + "circle.wav",            s.circle,         s.circleMs,            0.56f, 0.50f);
        WriteSweepWav(d + "slider_start.wav", s.hold,           s.tap,                 s.sliderMs, 0.48f);
        WriteWav(d + "slider_tick.wav",       s.circle * 1.18f, isPure ? 15 : 20,      0.30f, 0.30f);
        WriteChordWav(d + "link_chord.wav",   s.tap,            1.50f, 2.00f,          isPure ? 48 : 84, 0.58f, false);
        WriteChordWav(d + "synergy_burst.wav", s.tap,           1.25f, 1.50f,          isPure ? 58 : 105, 0.62f, true);
        WriteChordWav(d + "fever_trigger.wav", 523.25f,         1.25f, 1.50f,          180, 0.60f, true);
        WriteSweepWav(d + "combo_break.wav",  390.0f,           155.0f,                95,  0.46f);

        // 5 Judge SFX
        WriteWav(d + "perfect.wav", 1320.0f, isPure ? 42 : 80, 0.66f, 0.40f);
        WriteWav(d + "great.wav",   1100.0f, isPure ? 38 : 70, 0.58f, 0.40f);
        WriteWav(d + "good.wav",     880.0f, isPure ? 34 : 60, 0.48f, 0.40f);
        WriteWav(d + "bad.wav",      440.0f, isPure ? 32 : 50, 0.42f, 0.30f);
        WriteWav(d + "miss.wav",     220.0f, isPure ? 44 : 80, 0.42f, 0.25f);

        // v3.5 continuous slider tracking loop (500ms) & combo milestone wind-chime arpeggio (280ms)
        WriteSliderLoopWav(d + "slider_loop.wav",    std::max(260.0f, s.hold), 500, 0.36f);
        WriteArpeggioWav(d + "combo_milestone.wav",  s.milestoneRoot,          280, 0.58f, false);
    }

    // ── 12 UI SFX (48kHz Stereo; CalibrationBeat & CalibrationHit strictly L == R) ──
    std::string ui = base + "/ui/";
    WriteWav(ui + "button_hover.wav",      660.0f,  20,  0.32f, 0.35f, false);
    WriteWav(ui + "button_click.wav",      880.0f,  30,  0.48f, 0.40f, false);
    WriteSweepWav(ui + "transition.wav",   440.0f, 880.0f, 120, 0.44f, false);
    WriteWav(ui + "result_score.wav",      660.0f,  15,  0.30f, 0.25f, false);
    WriteChordWav(ui + "result_grade.wav", 880.0f, 1.25f, 1.50f, 200, 0.68f, true, false);
    WriteChordWav(ui + "toast.wav",        880.0f, 1.25f, 1.50f,  60, 0.50f, false, false);
    WriteWav(ui + "calibration_beat.wav", 1760.0f,  35,  0.58f, 0.35f, true);
    WriteWav(ui + "calibration_hit.wav",  1320.0f,  25,  0.45f, 0.30f, true);
    WriteSweepWav(ui + "drawer_slide.wav", 420.0f, 760.0f, 140, 0.42f, false);
    WriteChordWav(ui + "tab_switch.wav",  1046.5f, 1.25f, 1.50f,  36, 0.44f, false, false);
    WriteWav(ui + "roulette_tick.wav",    1180.0f,  24,  0.38f, 0.35f, false);
    WriteArpeggioWav(ui + "rank_promote.wav", 587.33f, 360, 0.64f, true);

    LOG_INFO("[SfxGenerator] 48kHz 双声道合成音效已生成至 {}", basePath);
}

} // namespace sakura::audio
