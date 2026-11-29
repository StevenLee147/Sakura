// waveform_cache.cpp — 跨平台多分辨率 MIP 频谱波形缓存实现

#include "editor/waveform_cache.h"
#include "utils/logger.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <mutex>
#include <numbers>
#include <string_view>
#include <system_error>
#include <utility>

namespace sakura::editor
{

namespace
{
constexpr double kPi              = std::numbers::pi_v<double>;
constexpr double kLowPassCutoffHz = 200.0;
constexpr double kHighPassCutoffHz = 3200.0;

std::mutex& ExternalDecoderMutex()
{
    static std::mutex m;
    return m;
}

WaveformCache::ExternalPcmDecoder& ExternalDecoderSlot()
{
    static WaveformCache::ExternalPcmDecoder fn;
    return fn;
}

struct FirstOrderIirCoeffs
{
    double b0 = 1.0;
    double b1 = 0.0;
    double a1 = 0.0;
};

FirstOrderIirCoeffs MakeFirstOrderLowPass(double cutoffHz, double sampleRate) noexcept
{
    FirstOrderIirCoeffs c{};
    if (sampleRate <= 0.0)
    {
        return c;
    }
    const double clampedFc = std::clamp(cutoffHz, 1.0, sampleRate * 0.45);
    const double k         = std::tan(kPi * clampedFc / sampleRate);
    const double norm      = 1.0 / (1.0 + k);
    c.b0                   = k * norm;
    c.b1                   = c.b0;
    c.a1                   = (k - 1.0) * norm;
    return c;
}

FirstOrderIirCoeffs MakeFirstOrderHighPass(double cutoffHz, double sampleRate) noexcept
{
    FirstOrderIirCoeffs c{};
    if (sampleRate <= 0.0)
    {
        return c;
    }
    const double clampedFc = std::clamp(cutoffHz, 1.0, sampleRate * 0.45);
    const double k         = std::tan(kPi * clampedFc / sampleRate);
    const double norm      = 1.0 / (1.0 + k);
    c.b0                   = norm;
    c.b1                   = -norm;
    c.a1                   = (k - 1.0) * norm;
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

std::filesystem::path ResolveAudioPath(const std::string& rawPath)
{
    if (rawPath.empty())
    {
        return {};
    }

    std::error_code ec;
    const std::u8string_view u8View(
        reinterpret_cast<const char8_t*>(rawPath.data()), rawPath.size());
    std::filesystem::path u8Path(u8View);
    if (std::filesystem::exists(u8Path, ec))
    {
        return u8Path;
    }

    ec.clear();
    std::filesystem::path nativePath(rawPath);
    if (std::filesystem::exists(nativePath, ec))
    {
        return nativePath;
    }

    return u8Path;
}

bool DecodeNativeRiffWav(const std::filesystem::path& audioPath,
                         std::vector<float>& outSamples,
                         std::size_t& outFrames,
                         int& outChannels,
                         int& outSampleRate)
{
    std::ifstream file(audioPath, std::ios::binary);
    if (!file)
    {
        return false;
    }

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
    {
        return false;
    }
    const auto totalBytes = static_cast<std::size_t>(streamEnd);
    file.seekg(0, std::ios::beg);

    std::vector<unsigned char> bytes(totalBytes);
    file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(totalBytes));
    if (static_cast<std::size_t>(file.gcount()) != totalBytes)
    {
        return false;
    }

    bool hasFmt                   = false;
    bool hasData                  = false;
    std::uint16_t formatTag       = 0;
    std::uint16_t channels        = 0;
    std::uint32_t sampleRate      = 0;
    std::uint16_t blockAlign      = 0;
    std::uint16_t bitsPerSample   = 0;
    std::size_t   dataOffset      = 0;
    std::size_t   dataByteLen     = 0;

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
            {
                return false;
            }
            const unsigned char* fmt = bytes.data() + payloadOff;
            formatTag     = ReadLE16(fmt + 0);
            channels      = ReadLE16(fmt + 2);
            sampleRate    = ReadLE32(fmt + 4);
            blockAlign    = ReadLE16(fmt + 12);
            bitsPerSample = ReadLE16(fmt + 14);

            if (formatTag == 0xFFFEu && clampedSize >= 40)
            {
                // WAVE_FORMAT_EXTENSIBLE: extract SubFormat GUID tag
                formatTag = ReadLE16(fmt + 24);
            }
            hasFmt = true;
        }
        else if (std::memcmp(chunkHdr, "data", 4) == 0)
        {
            dataOffset  = payloadOff;
            dataByteLen = clampedSize;
            hasData     = true;
        }

        if (hasFmt && hasData)
        {
            break;
        }

        const std::size_t paddedAdvance = static_cast<std::size_t>(chunkSize) + (chunkSize & 1u);
        if (paddedAdvance > availBytes)
        {
            break;
        }
        cursor = payloadOff + paddedAdvance;
    }

    if (!hasFmt || !hasData || channels == 0 || channels > 16 || sampleRate == 0 || bitsPerSample == 0)
    {
        return false;
    }
    if (formatTag != 1u && formatTag != 3u)
    {
        return false;
    }

    const std::size_t bytesPerSample = static_cast<std::size_t>(bitsPerSample / 8u);
    if (bytesPerSample == 0)
    {
        return false;
    }
    const std::size_t minFrameBytes       = static_cast<std::size_t>(channels) * bytesPerSample;
    const std::size_t effectiveFrameBytes = (blockAlign >= minFrameBytes)
                                                ? static_cast<std::size_t>(blockAlign)
                                                : minFrameBytes;
    if (effectiveFrameBytes == 0 || dataByteLen < effectiveFrameBytes)
    {
        return false;
    }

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
                    {
                        u |= 0xFF000000u;
                    }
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

WaveformBin AggregatePair(const WaveformBin& a, const WaveformBin& b) noexcept
{
    WaveformBin out{};
    out.peak = std::max(a.peak, b.peak);
    out.rms  = static_cast<float>(std::sqrt(
        0.5 * (static_cast<double>(a.rms) * static_cast<double>(a.rms) +
               static_cast<double>(b.rms) * static_cast<double>(b.rms))));
    out.lowBand = static_cast<float>(std::sqrt(
        0.5 * (static_cast<double>(a.lowBand) * static_cast<double>(a.lowBand) +
               static_cast<double>(b.lowBand) * static_cast<double>(b.lowBand))));
    out.highBand = static_cast<float>(std::sqrt(
        0.5 * (static_cast<double>(a.highBand) * static_cast<double>(a.highBand) +
               static_cast<double>(b.highBand) * static_cast<double>(b.highBand))));
    return out;
}

struct BinAccum
{
    float       peak    = 0.0f;
    double      sumSq   = 0.0;
    double      sumLpSq = 0.0;
    double      sumHpSq = 0.0;
    std::size_t count   = 0;
};

} // namespace

void WaveformCache::SetExternalPcmDecoder(ExternalPcmDecoder decoder)
{
    std::lock_guard<std::mutex> lock(ExternalDecoderMutex());
    ExternalDecoderSlot() = std::move(decoder);
}

void WaveformCache::Clear() noexcept
{
    for (auto& levelBins : m_mipLevels)
    {
        levelBins.clear();
    }
    m_durationMs = 0;
    m_loaded     = false;
}

const std::vector<WaveformBin>& WaveformCache::GetMipBins(int level) const
{
    static const std::vector<WaveformBin> kEmptyBins;
    if (level < 0 || level >= kMipLevelCount)
    {
        return kEmptyBins;
    }
    return m_mipLevels[static_cast<std::size_t>(level)];
}

bool WaveformCache::BuildFromPcm(const float* interleavedSamples,
                                 std::size_t frameCount,
                                 int channels,
                                 int sampleRate)
{
    Clear();
    if (interleavedSamples == nullptr || frameCount == 0 || channels <= 0 || channels > 16 || sampleRate <= 0)
    {
        return false;
    }

    const std::uint64_t srU64    = static_cast<std::uint64_t>(sampleRate);
    const std::uint64_t binDenom = srU64 * static_cast<std::uint64_t>(kBaseBinDurationMs);
    if (binDenom == 0)
    {
        return false;
    }

    const std::uint64_t durationMsU64 = (static_cast<std::uint64_t>(frameCount) * 1000ULL + srU64 - 1ULL) / srU64;
    const std::size_t   lastBinIdx    = static_cast<std::size_t>(
        (static_cast<std::uint64_t>(frameCount - 1) * 1000ULL) / binDenom);
    const std::size_t   level0Count   = lastBinIdx + 1;

    std::vector<BinAccum> accums(level0Count);

    const double sr          = static_cast<double>(sampleRate);
    const double invChannels = 1.0 / static_cast<double>(channels);
    const FirstOrderIirCoeffs lpCoeffs = MakeFirstOrderLowPass(kLowPassCutoffHz, sr);
    const FirstOrderIirCoeffs hpCoeffs = MakeFirstOrderHighPass(kHighPassCutoffHz, sr);

    double prevX  = 0.0;
    double prevLp = 0.0;
    double prevHp = 0.0;

    const std::size_t chStride = static_cast<std::size_t>(channels);
    for (std::size_t f = 0; f < frameCount; ++f)
    {
        const float* framePtr = interleavedSamples + f * chStride;
        double monoSum        = 0.0;
        for (int c = 0; c < channels; ++c)
        {
            const float s = framePtr[c];
            if (std::isfinite(s))
            {
                monoSum += static_cast<double>(s);
            }
        }

        const double x  = monoSum * invChannels;
        const double lp = lpCoeffs.b0 * x + lpCoeffs.b1 * prevX - lpCoeffs.a1 * prevLp;
        const double hp = hpCoeffs.b0 * x + hpCoeffs.b1 * prevX - hpCoeffs.a1 * prevHp;
        prevX           = x;
        prevLp          = lp;
        prevHp          = hp;

        const std::size_t binIdx = static_cast<std::size_t>(
            (static_cast<std::uint64_t>(f) * 1000ULL) / binDenom);
        BinAccum& acc = accums[binIdx];
        acc.peak      = std::max(acc.peak, static_cast<float>(std::abs(x)));
        acc.sumSq    += x * x;
        acc.sumLpSq  += lp * lp;
        acc.sumHpSq  += hp * hp;
        ++acc.count;
    }

    auto& level0 = m_mipLevels[0];
    level0.resize(level0Count);
    for (std::size_t i = 0; i < level0Count; ++i)
    {
        const BinAccum& acc = accums[i];
        WaveformBin& bin    = level0[i];
        bin.peak            = acc.peak;
        if (acc.count > 0)
        {
            const double invCount = 1.0 / static_cast<double>(acc.count);
            bin.rms               = static_cast<float>(std::sqrt(acc.sumSq * invCount));
            bin.lowBand           = static_cast<float>(std::sqrt(acc.sumLpSq * invCount));
            bin.highBand          = static_cast<float>(std::sqrt(acc.sumHpSq * invCount));
        }
    }

    for (int level = 1; level < kMipLevelCount; ++level)
    {
        const auto& prev = m_mipLevels[static_cast<std::size_t>(level - 1)];
        auto& curr       = m_mipLevels[static_cast<std::size_t>(level)];
        const std::size_t prevCount = prev.size();
        const std::size_t currCount = (prevCount + 1) / 2;
        curr.resize(currCount);

        for (std::size_t i = 0; i < currCount; ++i)
        {
            const std::size_t srcIdx = i * 2;
            if (srcIdx + 1 < prevCount)
            {
                curr[i] = AggregatePair(prev[srcIdx], prev[srcIdx + 1]);
            }
            else
            {
                curr[i] = prev[srcIdx];
            }
        }
    }

    m_durationMs = static_cast<int>(std::max<std::uint64_t>(1ULL, std::min<std::uint64_t>(durationMsU64, 0x7FFFFFFFULL)));
    m_loaded     = true;
    return true;
}

bool WaveformCache::LoadFromAudioFile(const std::string& path)
{
    Clear();
    const std::filesystem::path audioPath = ResolveAudioPath(path);
    std::error_code ec;
    if (audioPath.empty() || !std::filesystem::is_regular_file(audioPath, ec))
    {
        return false;
    }

    std::vector<float> pcm;
    std::size_t frames = 0;
    int channels       = 0;
    int sampleRate     = 0;

    if (DecodeNativeRiffWav(audioPath, pcm, frames, channels, sampleRate))
    {
        return BuildFromPcm(pcm.data(), frames, channels, sampleRate);
    }

    ExternalPcmDecoder extDecoder;
    {
        std::lock_guard<std::mutex> lock(ExternalDecoderMutex());
        extDecoder = ExternalDecoderSlot();
    }
    if (extDecoder)
    {
        pcm.clear();
        frames     = 0;
        channels   = 0;
        sampleRate = 0;
        try
        {
            if (extDecoder(audioPath, pcm, frames, channels, sampleRate))
            {
                return BuildFromPcm(pcm.data(), frames, channels, sampleRate);
            }
        }
        catch (...)
        {
            LOG_WARN("[WaveformCache] External PCM decoder threw exception for {}",
                     audioPath.generic_string());
        }
    }

    return false;
}

void WaveformCache::SampleViewport(int startMs,
                                   int endMs,
                                   int pixelRows,
                                   std::vector<WaveformBin>& outBins) const
{
    const int safeRows = std::max(0, pixelRows);
    outBins.assign(static_cast<std::size_t>(safeRows), WaveformBin{});

    if (!m_loaded || safeRows <= 0 || endMs <= startMs || m_durationMs <= 0)
    {
        return;
    }

    const double spanMs   = static_cast<double>(static_cast<std::int64_t>(endMs) - static_cast<std::int64_t>(startMs));
    const double msPerRow = spanMs / static_cast<double>(safeRows);

    int mipLevel = 0;
    while (mipLevel + 1 < kMipLevelCount &&
           static_cast<double>(kBaseBinDurationMs << (mipLevel + 1)) <= msPerRow)
    {
        ++mipLevel;
    }

    const auto& bins = m_mipLevels[static_cast<std::size_t>(mipLevel)];
    if (bins.empty())
    {
        return;
    }

    const int         binMs      = kBaseBinDurationMs << mipLevel;
    const double      binMsD     = static_cast<double>(binMs);
    const double      invBinMs   = 1.0 / binMsD;
    const double      durationD  = static_cast<double>(m_durationMs);
    const std::size_t maxBinIdx  = bins.size() - 1;

    for (int r = 0; r < safeRows; ++r)
    {
        const double rowStartMs = static_cast<double>(startMs) + (spanMs * static_cast<double>(r)) / static_cast<double>(safeRows);
        const double rowEndMs   = static_cast<double>(startMs) + (spanMs * static_cast<double>(r + 1)) / static_cast<double>(safeRows);
        const double rowSpanMs  = rowEndMs - rowStartMs;

        if (rowEndMs <= 0.0 || rowStartMs >= durationD || rowSpanMs <= 0.0)
        {
            continue;
        }

        const double clampedStart = std::clamp(rowStartMs, 0.0, durationD);
        const double clampedEnd   = std::clamp(rowEndMs, 0.0, durationD);
        if (clampedEnd <= clampedStart)
        {
            continue;
        }

        std::size_t firstBin = static_cast<std::size_t>(std::floor(clampedStart * invBinMs));
        if (firstBin > maxBinIdx)
        {
            firstBin = maxBinIdx;
        }

        const double endProbe = std::max(clampedStart, clampedEnd - 1e-6);
        std::size_t lastBin   = static_cast<std::size_t>(std::floor(endProbe * invBinMs));
        if (lastBin > maxBinIdx)
        {
            lastBin = maxBinIdx;
        }
        if (lastBin < firstBin)
        {
            lastBin = firstBin;
        }

        if (firstBin == lastBin && rowStartMs >= 0.0 && rowEndMs <= durationD)
        {
            outBins[static_cast<std::size_t>(r)] = bins[firstBin];
            continue;
        }

        float  peak     = 0.0f;
        double sumRmsSq = 0.0;
        double sumLpSq  = 0.0;
        double sumHpSq  = 0.0;
        double weightSum = 0.0;

        for (std::size_t b = firstBin; b <= lastBin; ++b)
        {
            const double binStart = static_cast<double>(b) * binMsD;
            const double binEnd   = static_cast<double>(b + 1) * binMsD;
            const double overlap  = std::min(clampedEnd, binEnd) - std::max(clampedStart, binStart);
            if (overlap <= 0.0)
            {
                continue;
            }

            const WaveformBin& src = bins[b];
            peak      = std::max(peak, src.peak);
            sumRmsSq += overlap * static_cast<double>(src.rms) * static_cast<double>(src.rms);
            sumLpSq  += overlap * static_cast<double>(src.lowBand) * static_cast<double>(src.lowBand);
            sumHpSq  += overlap * static_cast<double>(src.highBand) * static_cast<double>(src.highBand);
            weightSum += overlap;
        }

        WaveformBin& dst = outBins[static_cast<std::size_t>(r)];
        if (weightSum > 0.0)
        {
            const double invRowSpan = 1.0 / rowSpanMs;
            dst.peak     = peak;
            dst.rms      = static_cast<float>(std::sqrt(sumRmsSq * invRowSpan));
            dst.lowBand  = static_cast<float>(std::sqrt(sumLpSq * invRowSpan));
            dst.highBand = static_cast<float>(std::sqrt(sumHpSq * invRowSpan));
        }
        else
        {
            dst = bins[firstBin];
        }
    }
}

} // namespace sakura::editor
