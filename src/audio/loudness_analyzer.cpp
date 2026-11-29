// loudness_analyzer.cpp — 跨平台积分响度与真采样峰值扫描及安全防削波归一化实现

#include "audio/loudness_analyzer.h"
#include "utils/file_io.h"
#include "utils/logger.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <nlohmann/json.hpp>
#include <numbers>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace sakura::audio
{

namespace
{
constexpr double kTwoPi        = std::numbers::pi_v<double> * 2.0;
constexpr double kAbsGateDbFs  = -70.0;
constexpr double kRelGateDb    = -10.0;
constexpr float  kSilenceFloor = -96.0f;

std::mutex& ExternalAnalyzerMutex()
{
    static std::mutex m;
    return m;
}

LoudnessAnalyzer::ExternalFileAnalyzer& ExternalAnalyzerSlot()
{
    static LoudnessAnalyzer::ExternalFileAnalyzer fn;
    return fn;
}

std::mutex& CacheFileMutex()
{
    static std::mutex m;
    return m;
}

struct BiquadCoeffs
{
    double b0 = 1.0;
    double b1 = 0.0;
    double b2 = 0.0;
    double a1 = 0.0;
    double a2 = 0.0;
};

struct BiquadState
{
    double z1 = 0.0;
    double z2 = 0.0;

    double Process(double x, const BiquadCoeffs& c) noexcept
    {
        const double y = c.b0 * x + z1;
        z1 = c.b1 * x - c.a1 * y + z2;
        z2 = c.b2 * x - c.a2 * y;
        return y;
    }
};

double EvalBiquadMagnitudeSq(const BiquadCoeffs& c, double freqHz, double sampleRate) noexcept
{
    const double w    = kTwoPi * freqHz / sampleRate;
    const double cos1 = std::cos(w);
    const double sin1 = std::sin(w);
    const double cos2 = std::cos(2.0 * w);
    const double sin2 = std::sin(2.0 * w);

    const double nr = c.b0 + c.b1 * cos1 + c.b2 * cos2;
    const double ni = -(c.b1 * sin1 + c.b2 * sin2);
    const double dr = 1.0 + c.a1 * cos1 + c.a2 * cos2;
    const double di = -(c.a1 * sin1 + c.a2 * sin2);

    const double denom = dr * dr + di * di;
    if (denom <= 1e-18)
        return 1.0;
    return (nr * nr + ni * ni) / denom;
}

BiquadCoeffs MakeHighPassButterworth(double cutoffHz, double sampleRate) noexcept
{
    BiquadCoeffs c{};
    if (sampleRate <= 0.0 || cutoffHz <= 0.0 || cutoffHz >= sampleRate * 0.45)
        return c;

    const double w0    = kTwoPi * cutoffHz / sampleRate;
    const double cosW0 = std::cos(w0);
    const double sinW0 = std::sin(w0);
    const double alpha = sinW0 / std::sqrt(2.0);
    const double a0    = 1.0 + alpha;

    c.b0 = ((1.0 + cosW0) * 0.5) / a0;
    c.b1 = -(1.0 + cosW0) / a0;
    c.b2 = ((1.0 + cosW0) * 0.5) / a0;
    c.a1 = (-2.0 * cosW0) / a0;
    c.a2 = (1.0 - alpha) / a0;
    return c;
}

BiquadCoeffs MakeHighShelf(double shelfHz, double gainDb, double sampleRate) noexcept
{
    BiquadCoeffs c{};
    if (sampleRate <= 0.0 || shelfHz <= 0.0 || shelfHz >= sampleRate * 0.45)
        return c;

    const double A     = std::pow(10.0, gainDb / 40.0);
    const double w0    = kTwoPi * shelfHz / sampleRate;
    const double cosW0 = std::cos(w0);
    const double sinW0 = std::sin(w0);
    const double alpha = sinW0 * 0.5 * std::sqrt(2.0);
    const double twoSqrtAAlpha = 2.0 * std::sqrt(A) * alpha;
    const double a0 = (A + 1.0) - (A - 1.0) * cosW0 + twoSqrtAAlpha;

    c.b0 = (A * ((A + 1.0) + (A - 1.0) * cosW0 + twoSqrtAAlpha)) / a0;
    c.b1 = (-2.0 * A * ((A - 1.0) + (A + 1.0) * cosW0)) / a0;
    c.b2 = (A * ((A + 1.0) + (A - 1.0) * cosW0 - twoSqrtAAlpha)) / a0;
    c.a1 = (2.0 * ((A - 1.0) - (A + 1.0) * cosW0)) / a0;
    c.a2 = ((A + 1.0) - (A - 1.0) * cosW0 - twoSqrtAAlpha) / a0;
    return c;
}

std::uint16_t ReadLE16(const unsigned char* p) noexcept
{
    return static_cast<std::uint16_t>(p[0]) |
           static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[1]) << 8u);
}

std::uint32_t ReadLE32(const unsigned char* p) noexcept
{
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8u) |
           (static_cast<std::uint32_t>(p[2]) << 16u) |
           (static_cast<std::uint32_t>(p[3]) << 24u);
}

bool DecodeNativeRiffWav(const std::filesystem::path& audioPath,
                         std::vector<float>& outSamples,
                         std::size_t& outFrames,
                         int& outChannels,
                         int& outSampleRate)
{
    std::ifstream file(audioPath, std::ios::binary);
    if (!file)
        return false;

    char magic[12]{};
    file.read(magic, 12);
    if (file.gcount() != 12 ||
        std::memcmp(magic, "RIFF", 4) != 0 ||
        std::memcmp(magic + 8, "WAVE", 4) != 0)
    {
        return false;
    }

    file.seekg(0, std::ios::end);
    const auto streamEnd = file.tellg();
    if (streamEnd < 44)
        return false;
    const auto totalBytes = static_cast<std::size_t>(streamEnd);
    file.seekg(0, std::ios::beg);

    std::vector<unsigned char> bytes(totalBytes);
    file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(totalBytes));
    if (static_cast<std::size_t>(file.gcount()) != totalBytes)
        return false;

    bool hasFmt  = false;
    bool hasData = false;
    std::uint16_t formatTag     = 0;
    std::uint16_t channels      = 0;
    std::uint32_t sampleRate    = 0;
    std::uint16_t blockAlign    = 0;
    std::uint16_t bitsPerSample = 0;
    std::size_t   dataOffset    = 0;
    std::size_t   dataByteLen   = 0;

    std::size_t cursor = 12;
    while (cursor + 8 <= totalBytes)
    {
        const unsigned char* chunkHdr = bytes.data() + cursor;
        const std::uint32_t chunkSize = ReadLE32(chunkHdr + 4);
        const std::size_t payloadOff  = cursor + 8;
        const std::size_t availBytes  = totalBytes - payloadOff;
        const std::size_t clampedSize = std::min<std::size_t>(chunkSize, availBytes);

        if (std::memcmp(chunkHdr, "fmt ", 4) == 0)
        {
            if (clampedSize < 16)
                return false;
            const unsigned char* fmt = bytes.data() + payloadOff;
            formatTag     = ReadLE16(fmt + 0);
            channels      = ReadLE16(fmt + 2);
            sampleRate    = ReadLE32(fmt + 4);
            blockAlign    = ReadLE16(fmt + 12);
            bitsPerSample = ReadLE16(fmt + 14);

            if (formatTag == 0xFFFEu && clampedSize >= 40)
            {
                // WAVE_FORMAT_EXTENSIBLE: extract inner SubFormat tag
                formatTag = ReadLE16(fmt + 24);
            }
            hasFmt = true;
        }
        else if (std::memcmp(chunkHdr, "data", 4) == 0)
        {
            dataOffset  = payloadOff;
            dataByteLen = clampedSize;
            hasData     = true;
            break;
        }

        const std::size_t paddedAdvance = static_cast<std::size_t>(chunkSize) + (chunkSize & 1u);
        if (paddedAdvance > availBytes)
            break;
        cursor = payloadOff + paddedAdvance;
    }

    if (!hasFmt || !hasData || channels == 0 || channels > 16 || sampleRate == 0 || bitsPerSample == 0)
        return false;
    if (formatTag != 1u && formatTag != 3u)
        return false;

    const std::size_t bytesPerSample = static_cast<std::size_t>(bitsPerSample / 8u);
    if (bytesPerSample == 0)
        return false;
    const std::size_t effectiveFrameBytes = (blockAlign >= channels * bytesPerSample)
                                                ? static_cast<std::size_t>(blockAlign)
                                                : (static_cast<std::size_t>(channels) * bytesPerSample);
    if (effectiveFrameBytes == 0 || dataByteLen < effectiveFrameBytes)
        return false;

    const std::size_t frameCount = dataByteLen / effectiveFrameBytes;
    outSamples.resize(frameCount * static_cast<std::size_t>(channels));

    const unsigned char* src = bytes.data() + dataOffset;
    for (std::size_t f = 0; f < frameCount; ++f)
    {
        const unsigned char* framePtr = src + f * effectiveFrameBytes;
        for (std::uint16_t c = 0; c < channels; ++c)
        {
            const unsigned char* sp = framePtr + static_cast<std::size_t>(c) * bytesPerSample;
            float val = 0.0f;

            if (formatTag == 1u)
            {
                if (bitsPerSample == 8u)
                {
                    val = (static_cast<float>(sp[0]) - 128.0f) / 128.0f;
                }
                else if (bitsPerSample == 16u)
                {
                    const auto raw = static_cast<std::int16_t>(ReadLE16(sp));
                    val = static_cast<float>(raw) / 32768.0f;
                }
                else if (bitsPerSample == 24u)
                {
                    std::uint32_t u = static_cast<std::uint32_t>(sp[0]) |
                                      (static_cast<std::uint32_t>(sp[1]) << 8u) |
                                      (static_cast<std::uint32_t>(sp[2]) << 16u);
                    if ((u & 0x00800000u) != 0u)
                        u |= 0xFF000000u;
                    const auto raw = static_cast<std::int32_t>(u);
                    val = static_cast<float>(raw) / 8388608.0f;
                }
                else if (bitsPerSample == 32u)
                {
                    const auto raw = static_cast<std::int32_t>(ReadLE32(sp));
                    val = static_cast<float>(static_cast<double>(raw) / 2147483648.0);
                }
                else
                {
                    return false;
                }
            }
            else if (formatTag == 3u)
            {
                if (bitsPerSample == 32u)
                {
                    float fv = 0.0f;
                    std::memcpy(&fv, sp, sizeof(float));
                    val = std::isfinite(fv) ? fv : 0.0f;
                }
                else if (bitsPerSample == 64u)
                {
                    double dv = 0.0;
                    std::memcpy(&dv, sp, sizeof(double));
                    val = std::isfinite(dv) ? static_cast<float>(dv) : 0.0f;
                }
                else
                {
                    return false;
                }
            }

            outSamples[f * static_cast<std::size_t>(channels) + c] = val;
        }
    }

    outFrames     = frameCount;
    outChannels   = static_cast<int>(channels);
    outSampleRate = static_cast<int>(sampleRate);
    return true;
}

std::string NormalizeCacheKey(const std::filesystem::path& p)
{
    std::error_code ec;
    std::filesystem::path canon = std::filesystem::weakly_canonical(p, ec);
    if (ec || canon.empty())
    {
        ec.clear();
        canon = std::filesystem::absolute(p, ec);
    }
    return (canon.empty() ? p : canon).generic_string();
}

} // namespace

void LoudnessAnalyzer::SetExternalFileAnalyzer(ExternalFileAnalyzer analyzer)
{
    std::lock_guard<std::mutex> lock(ExternalAnalyzerMutex());
    ExternalAnalyzerSlot() = std::move(analyzer);
}

float LoudnessAnalyzer::DbToLinear(float db) noexcept
{
    if (!std::isfinite(db))
        return 1.0f;
    return std::pow(10.0f, db / 20.0f);
}

float LoudnessAnalyzer::ComputeNormalizedGainDb(float integratedDbFs, float samplePeakDbFs) noexcept
{
    if (!std::isfinite(integratedDbFs) || !std::isfinite(samplePeakDbFs))
        return 0.0f;
    if (integratedDbFs <= static_cast<float>(kAbsGateDbFs))
        return 0.0f;

    float gainDb = std::clamp(kTargetLoudnessDb - integratedDbFs, kMinGainDb, kMaxGainDb);
    if (gainDb > 0.0f)
    {
        const float maxSafeBoostDb = std::max(0.0f, kPeakCeilingDbFs - samplePeakDbFs);
        gainDb = std::min(gainDb, maxSafeBoostDb);
    }
    return gainDb;
}

LoudnessMetrics LoudnessAnalyzer::AnalyzePcmFloat(const float* interleavedSamples,
                                                  std::size_t frameCount,
                                                  int channels,
                                                  int sampleRate) noexcept
{
    LoudnessMetrics metrics{};
    if (interleavedSamples == nullptr || frameCount == 0 || channels <= 0 || channels > 16 || sampleRate <= 0)
        return metrics;

    try
    {
        const double sr = static_cast<double>(sampleRate);
        const BiquadCoeffs hpCoeffs    = MakeHighPassButterworth(55.0, sr);
        BiquadCoeffs       shelfCoeffs = MakeHighShelf(2400.0, 2.5, sr);

        // Calibrate cascade so a 1 kHz reference tone has exact 0.0 dB filter gain
        const double refHz = std::min(1000.0, sr * 0.25);
        const double magSq1k = EvalBiquadMagnitudeSq(hpCoeffs, refHz, sr) *
                               EvalBiquadMagnitudeSq(shelfCoeffs, refHz, sr);
        if (magSq1k > 1e-9)
        {
            const double invGain = 1.0 / std::sqrt(magSq1k);
            shelfCoeffs.b0 *= invGain;
            shelfCoeffs.b1 *= invGain;
            shelfCoeffs.b2 *= invGain;
        }

        std::vector<BiquadState> hpStates(static_cast<std::size_t>(channels));
        std::vector<BiquadState> shelfStates(static_cast<std::size_t>(channels));

        // 400ms gated blocks (clean non-overlapping windows avoid silence-edge dilution)
        const std::size_t blockFrames = std::max<std::size_t>(
            1, static_cast<std::size_t>(std::llround(0.40 * sr)));

        std::vector<double> blockEnergies;
        blockEnergies.reserve(frameCount / blockFrames + 2);

        float samplePeak = 0.0f;
        const double invCh = 1.0 / static_cast<double>(channels);
        double curBlockSumSq = 0.0;
        std::size_t curBlockFrames = 0;

        for (std::size_t f = 0; f < frameCount; ++f)
        {
            const float* framePtr = interleavedSamples + f * static_cast<std::size_t>(channels);
            double frameMeanSq = 0.0;

            for (int c = 0; c < channels; ++c)
            {
                const float raw = framePtr[c];
                const float safe = std::isfinite(raw) ? raw : 0.0f;
                samplePeak = std::max(samplePeak, std::abs(safe));

                const double afterHp    = hpStates[static_cast<std::size_t>(c)].Process(static_cast<double>(safe), hpCoeffs);
                const double afterShelf = shelfStates[static_cast<std::size_t>(c)].Process(afterHp, shelfCoeffs);
                frameMeanSq += afterShelf * afterShelf;
            }

            curBlockSumSq += frameMeanSq * invCh;
            ++curBlockFrames;
            if (curBlockFrames == blockFrames)
            {
                blockEnergies.push_back(curBlockSumSq / static_cast<double>(curBlockFrames));
                curBlockSumSq  = 0.0;
                curBlockFrames = 0;
            }
        }
        if (curBlockFrames > 0 && (blockEnergies.empty() || curBlockFrames * 2 >= blockFrames))
        {
            blockEnergies.push_back(curBlockSumSq / static_cast<double>(curBlockFrames));
        }

        metrics.samplePeakLinear = samplePeak;
        metrics.samplePeakDbFs   = (samplePeak > 1e-9f)
                                       ? (20.0f * std::log10(samplePeak))
                                       : kSilenceFloor;

        const double absGateLinSq = std::pow(10.0, kAbsGateDbFs / 10.0);
        double ungatedSum = 0.0;
        std::size_t ungatedCount = 0;
        for (double e : blockEnergies)
        {
            if (e > absGateLinSq)
            {
                ungatedSum += e;
                ++ungatedCount;
            }
        }

        if (ungatedCount == 0)
        {
            metrics.valid              = true;
            metrics.integratedDbFs     = kSilenceFloor;
            metrics.recommendedGainDb  = 0.0f;
            metrics.recommendedGainLin = 1.0f;
            return metrics;
        }

        const double ungatedMean  = ungatedSum / static_cast<double>(ungatedCount);
        const double relGateLinSq = ungatedMean * std::pow(10.0, kRelGateDb / 10.0);

        double gatedSum = 0.0;
        std::size_t gatedCount = 0;
        for (double e : blockEnergies)
        {
            if (e > absGateLinSq && e >= relGateLinSq)
            {
                gatedSum += e;
                ++gatedCount;
            }
        }

        const double finalMeanSq = (gatedCount > 0)
                                       ? (gatedSum / static_cast<double>(gatedCount))
                                       : ungatedMean;

        metrics.integratedDbFs     = static_cast<float>(10.0 * std::log10(std::max(finalMeanSq, 1.0e-12)));
        metrics.recommendedGainDb  = ComputeNormalizedGainDb(metrics.integratedDbFs, metrics.samplePeakDbFs);
        metrics.recommendedGainLin = DbToLinear(metrics.recommendedGainDb);
        metrics.valid              = true;
        return metrics;
    }
    catch (...)
    {
        return LoudnessMetrics{};
    }
}

LoudnessMetrics LoudnessAnalyzer::AnalyzeAudioFile(const std::filesystem::path& audioPath)
{
    std::error_code ec;
    if (audioPath.empty() || !std::filesystem::is_regular_file(audioPath, ec))
        return {};

    std::vector<float> pcm;
    std::size_t frames = 0;
    int channels       = 0;
    int sampleRate     = 0;
    if (DecodeNativeRiffWav(audioPath, pcm, frames, channels, sampleRate))
    {
        return AnalyzePcmFloat(pcm.data(), frames, channels, sampleRate);
    }

    ExternalFileAnalyzer extAnalyzer;
    {
        std::lock_guard<std::mutex> lock(ExternalAnalyzerMutex());
        extAnalyzer = ExternalAnalyzerSlot();
    }
    if (extAnalyzer)
    {
        try
        {
            LoudnessMetrics extMetrics = extAnalyzer(audioPath);
            if (extMetrics.valid)
            {
                extMetrics.recommendedGainDb  = ComputeNormalizedGainDb(extMetrics.integratedDbFs, extMetrics.samplePeakDbFs);
                extMetrics.recommendedGainLin = DbToLinear(extMetrics.recommendedGainDb);
                return extMetrics;
            }
        }
        catch (...)
        {
            LOG_WARN("[LoudnessAnalyzer] External analyzer threw exception for {}", audioPath.generic_string());
        }
    }

    return {};
}

LoudnessMetrics LoudnessAnalyzer::LoadOrAnalyzeCached(const std::filesystem::path& audioPath,
                                                      const std::filesystem::path& cacheJsonPath)
{
    std::error_code ec;
    if (audioPath.empty() || !std::filesystem::is_regular_file(audioPath, ec))
        return {};

    if (cacheJsonPath.empty())
        return AnalyzeAudioFile(audioPath);

    const std::string key = NormalizeCacheKey(audioPath);
    const auto fileSize   = static_cast<std::uint64_t>(std::filesystem::file_size(audioPath, ec));
    if (ec)
        return AnalyzeAudioFile(audioPath);

    const auto lastWrite = std::filesystem::last_write_time(audioPath, ec);
    const std::int64_t mtimeUs = ec
        ? 0
        : static_cast<std::int64_t>(
              std::chrono::duration_cast<std::chrono::microseconds>(lastWrite.time_since_epoch()).count());

    {
        std::lock_guard<std::mutex> lock(CacheFileMutex());
        if (std::filesystem::is_regular_file(cacheJsonPath, ec))
        {
            std::ifstream in(cacheJsonPath, std::ios::binary);
            if (in)
            {
                const std::string raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                const nlohmann::json root = nlohmann::json::parse(raw, nullptr, false);
                if (root.is_object() && root.contains("entries") && root["entries"].is_object())
                {
                    const auto& entries = root["entries"];
                    if (entries.contains(key) && entries[key].is_object())
                    {
                        const auto& item = entries[key];
                        const bool sameSize  = item.contains("file_size") && item["file_size"].is_number_integer() &&
                                               item["file_size"].get<std::uint64_t>() == fileSize;
                        const bool sameMtime = item.contains("mtime") && item["mtime"].is_number_integer() &&
                                               item["mtime"].get<std::int64_t>() == mtimeUs;
                        if (sameSize && sameMtime &&
                            item.contains("integrated_dbfs") && item["integrated_dbfs"].is_number() &&
                            item.contains("sample_peak_dbfs") && item["sample_peak_dbfs"].is_number())
                        {
                            LoudnessMetrics cached{};
                            cached.valid              = true;
                            cached.integratedDbFs     = item["integrated_dbfs"].get<float>();
                            cached.samplePeakDbFs     = item["sample_peak_dbfs"].get<float>();
                            cached.samplePeakLinear   = item.value("sample_peak_linear", DbToLinear(cached.samplePeakDbFs));
                            cached.recommendedGainDb  = ComputeNormalizedGainDb(cached.integratedDbFs, cached.samplePeakDbFs);
                            cached.recommendedGainLin = DbToLinear(cached.recommendedGainDb);
                            return cached;
                        }
                    }
                }
            }
        }
    }

    const LoudnessMetrics analyzed = AnalyzeAudioFile(audioPath);
    if (!analyzed.valid)
        return analyzed;

    {
        std::lock_guard<std::mutex> lock(CacheFileMutex());
        nlohmann::json root = nlohmann::json::object();
        if (std::filesystem::is_regular_file(cacheJsonPath, ec))
        {
            std::ifstream in(cacheJsonPath, std::ios::binary);
            if (in)
            {
                const std::string raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                nlohmann::json parsed = nlohmann::json::parse(raw, nullptr, false);
                if (parsed.is_object())
                    root = std::move(parsed);
            }
        }

        root["version"] = 1;
        if (!root.contains("entries") || !root["entries"].is_object())
            root["entries"] = nlohmann::json::object();

        root["entries"][key] = {
            { "path",                 key },
            { "file_size",            fileSize },
            { "mtime",                mtimeUs },
            { "integrated_dbfs",      analyzed.integratedDbFs },
            { "sample_peak_linear",   analyzed.samplePeakLinear },
            { "sample_peak_dbfs",     analyzed.samplePeakDbFs },
            { "recommended_gain_db",  analyzed.recommendedGainDb },
            { "recommended_gain_lin", analyzed.recommendedGainLin },
        };

        if (cacheJsonPath.has_parent_path())
            std::filesystem::create_directories(cacheJsonPath.parent_path(), ec);

        if (!sakura::utils::AtomicWrite(cacheJsonPath, root.dump(2)))
        {
            LOG_WARN("[LoudnessAnalyzer] Failed to persist loudness cache to {}", cacheJsonPath.generic_string());
        }
    }

    return analyzed;
}

} // namespace sakura::audio
