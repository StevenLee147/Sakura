// tempo_detector.cpp — Cross-platform onset-envelope + harmonic comb-filter BPM & first-beat offset detector

#include "audio/tempo_detector.h"
#include "utils/utf8_path.h"

#if defined(SAKURA_APP_TARGET) && __has_include(<miniaudio.h>)
#if defined(_MSC_VER)
#pragma warning(push, 0)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#endif
#include <miniaudio.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
#endif

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sakura::audio
{

namespace
{

constexpr double kMinBpm             = 60.0;
constexpr double kMaxBpm             = 240.0;
constexpr double kSweetMinBpm        = 110.0;
constexpr double kSweetMaxBpm        = 195.0;
constexpr double kMaxAnalyzeSeconds  = 210.0;
constexpr double kAcfAnalyzeSeconds  = 120.0;
constexpr double kEnv2msRateHz       = 500.0;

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

void InPlaceRadix2Fft(std::vector<std::complex<double>>& values, bool inverse)
{
    const std::size_t n = values.size();
    if (n < 2)
    {
        return;
    }

    for (std::size_t i = 1, j = 0; i < n; ++i)
    {
        std::size_t bit = n >> 1u;
        while ((j & bit) != 0u)
        {
            j ^= bit;
            bit >>= 1u;
        }
        j ^= bit;
        if (i < j)
        {
            std::swap(values[i], values[j]);
        }
    }

    const double sign = inverse ? 1.0 : -1.0;
    std::complex<double>* data = values.data();

    for (std::size_t len = 2; len <= n; len <<= 1u)
    {
        const double angle = sign * 2.0 * std::numbers::pi_v<double> / static_cast<double>(len);
        const std::complex<double> wlen(std::cos(angle), std::sin(angle));
        const std::size_t half = len >> 1u;

        for (std::size_t start = 0; start < n; start += len)
        {
            std::complex<double> w(1.0, 0.0);
            for (std::size_t j = 0; j < half; ++j)
            {
                if ((j & 255u) == 0u && j > 0u)
                {
                    const double theta = angle * static_cast<double>(j);
                    w = std::complex<double>(std::cos(theta), std::sin(theta));
                }
                const std::complex<double> u = data[start + j];
                const std::complex<double> v = data[start + j + half] * w;
                data[start + j]        = u + v;
                data[start + j + half] = u - v;
                w *= wlen;
            }
        }
    }

    if (inverse)
    {
        const double invN = 1.0 / static_cast<double>(n);
        for (std::size_t i = 0; i < n; ++i)
        {
            data[i] *= invN;
        }
    }
}

struct OnsetFeatures
{
    std::vector<float> sharp1ms;
    std::vector<float> smooth2ms;
    std::size_t        firstStrongMs = 0;
    float              maxSharp1ms   = 0.0f;
};

bool ComputeOnsetFeatures(std::span<const float> interleavedPcm,
                          int sampleRate,
                          int channels,
                          OnsetFeatures& out)
{
    const std::size_t totalFrames = interleavedPcm.size() / static_cast<std::size_t>(channels);
    const std::size_t maxFrames   = static_cast<std::size_t>(
        std::llround(static_cast<double>(sampleRate) * kMaxAnalyzeSeconds));
    const std::size_t framesToUse = std::min(totalFrames, maxFrames);
    const std::size_t totalMs     = static_cast<std::size_t>(
        (static_cast<std::uint64_t>(framesToUse) * 1000ULL) / static_cast<std::uint64_t>(sampleRate));

    if (totalMs < 500u)
    {
        return false;
    }

    const double invChannels = 1.0 / static_cast<double>(channels);
    const double lpAlpha     = 1.0 - std::exp(-2.0 * std::numbers::pi_v<double> * 180.0 / static_cast<double>(sampleRate));
    double lpState           = 0.0;

    std::vector<float> rmsFull(totalMs, 0.0f);
    std::vector<float> rmsLow(totalMs, 0.0f);
    float maxFull = 0.0f;
    float maxLow  = 0.0f;

    const float* pcmPtr = interleavedPcm.data();
    for (std::size_t ms = 0; ms < totalMs; ++ms)
    {
        const std::size_t fStart = static_cast<std::size_t>(
            (static_cast<std::uint64_t>(ms) * static_cast<std::uint64_t>(sampleRate)) / 1000ULL);
        const std::size_t fEnd = std::min(
            framesToUse,
            static_cast<std::size_t>(((static_cast<std::uint64_t>(ms) + 1ULL) * static_cast<std::uint64_t>(sampleRate)) / 1000ULL));
        if (fEnd <= fStart)
        {
            continue;
        }

        double sumSqFull = 0.0;
        double sumSqLow  = 0.0;
        for (std::size_t f = fStart; f < fEnd; ++f)
        {
            const float* frameBase = pcmPtr + f * static_cast<std::size_t>(channels);
            double mono = 0.0;
            for (int c = 0; c < channels; ++c)
            {
                const float sample = frameBase[c];
                if (std::isfinite(sample))
                {
                    mono += static_cast<double>(sample);
                }
            }
            mono *= invChannels;
            lpState += lpAlpha * (mono - lpState);
            sumSqFull += mono * mono;
            sumSqLow  += lpState * lpState;
        }

        const double invCount = 1.0 / static_cast<double>(fEnd - fStart);
        const float rf = static_cast<float>(std::sqrt(sumSqFull * invCount));
        const float rl = static_cast<float>(std::sqrt(sumSqLow * invCount));
        rmsFull[ms] = rf;
        rmsLow[ms]  = rl;
        if (rf > maxFull)
        {
            maxFull = rf;
        }
        if (rl > maxLow)
        {
            maxLow = rl;
        }
    }

    if (maxFull <= 1e-6f)
    {
        return false;
    }

    constexpr float kNoiseFloor = 0.012f;
    constexpr float kLogGamma   = 38.0f;
    const float invMaxFull      = 1.0f / maxFull;
    const float effectiveMaxLow = std::max(maxLow, 0.05f * maxFull);
    const float invMaxLow       = 1.0f / effectiveMaxLow;

    std::vector<float> rawFlux1ms(totalMs, 0.0f);
    float prevLogFull = 0.0f;
    float prevLogLow  = 0.0f;

    for (std::size_t ms = 0; ms < totalMs; ++ms)
    {
        const float nf = std::max(0.0f, rmsFull[ms] * invMaxFull - kNoiseFloor);
        const float nl = std::max(0.0f, rmsLow[ms]  * invMaxLow  - kNoiseFloor);
        const float curLogFull = std::log1p(kLogGamma * nf);
        const float curLogLow  = std::log1p(kLogGamma * nl);

        const float dFull = std::max(0.0f, curLogFull - prevLogFull);
        const float dLow  = std::max(0.0f, curLogLow  - prevLogLow);
        prevLogFull = curLogFull;
        prevLogLow  = curLogLow;

        rawFlux1ms[ms] = 1.40f * dLow + 1.00f * dFull;
    }

    // Subtract local moving-average floor (+/-50ms) to suppress slow swells while keeping ~1-2ms drum attacks
    std::vector<double> prefix(totalMs + 1u, 0.0);
    for (std::size_t ms = 0; ms < totalMs; ++ms)
    {
        prefix[ms + 1u] = prefix[ms] + static_cast<double>(rawFlux1ms[ms]);
    }

    out.sharp1ms.assign(totalMs, 0.0f);
    out.maxSharp1ms = 0.0f;
    constexpr std::size_t kHalfWinMs = 50u;
    for (std::size_t ms = 0; ms < totalMs; ++ms)
    {
        const std::size_t w0 = (ms > kHalfWinMs) ? (ms - kHalfWinMs) : 0u;
        const std::size_t w1 = std::min(totalMs, ms + kHalfWinMs + 1u);
        const float localMean = static_cast<float>((prefix[w1] - prefix[w0]) / static_cast<double>(w1 - w0));
        const float val = std::max(0.0f, rawFlux1ms[ms] - 1.15f * localMean);
        out.sharp1ms[ms] = val;
        if (val > out.maxSharp1ms)
        {
            out.maxSharp1ms = val;
        }
    }

    if (out.maxSharp1ms <= 1e-6f)
    {
        return false;
    }

    out.firstStrongMs = 0;
    const float strongThreshold = 0.45f * out.maxSharp1ms;
    for (std::size_t ms = 0; ms < totalMs; ++ms)
    {
        if (out.sharp1ms[ms] >= strongThreshold)
        {
            out.firstStrongMs = ms;
            break;
        }
    }

    // Pool to 2ms (500 Hz) percussive envelope and apply symmetric zero-phase smoothing
    const std::size_t maxEnv2ms = static_cast<std::size_t>(kAcfAnalyzeSeconds * kEnv2msRateHz);
    const std::size_t rawEnv2msCount = std::min(maxEnv2ms, totalMs / 2u);
    if (rawEnv2msCount < 128u)
    {
        return false;
    }

    std::vector<float> pooled2ms(rawEnv2msCount, 0.0f);
    const float* sharpPtr = out.sharp1ms.data();
    for (std::size_t i = 0; i < rawEnv2msCount; ++i)
    {
        pooled2ms[i] = 0.5f * (sharpPtr[i * 2u] + sharpPtr[i * 2u + 1u]);
    }

    static constexpr float kSmoothKernel[7] = {0.15f, 0.40f, 0.75f, 1.00f, 0.75f, 0.40f, 0.15f};
    out.smooth2ms.assign(rawEnv2msCount, 0.0f);
    const float* pooledPtr = pooled2ms.data();
    float* smoothPtr       = out.smooth2ms.data();
    for (std::size_t i = 0; i < rawEnv2msCount; ++i)
    {
        float acc = 0.0f;
        for (int d = -3; d <= 3; ++d)
        {
            const std::ptrdiff_t idx = static_cast<std::ptrdiff_t>(i) + static_cast<std::ptrdiff_t>(d);
            if (idx >= 0 && static_cast<std::size_t>(idx) < rawEnv2msCount)
            {
                acc += kSmoothKernel[d + 3] * pooledPtr[idx];
            }
        }
        smoothPtr[i] = acc;
    }

    return true;
}

std::vector<double> ComputeNormalizedAutocorrelation(const std::vector<float>& env2ms)
{
    const std::size_t m = env2ms.size();
    if (m < 128u)
    {
        return {};
    }

    const float* envPtr = env2ms.data();
    double sum = 0.0;
    for (std::size_t i = 0; i < m; ++i)
    {
        sum += static_cast<double>(envPtr[i]);
    }
    const double mean = sum / static_cast<double>(m);

    std::vector<double> centered(m, 0.0);
    std::vector<double> prefixSq(m + 1u, 0.0);
    for (std::size_t i = 0; i < m; ++i)
    {
        const double v = static_cast<double>(envPtr[i]) - mean;
        centered[i]     = v;
        prefixSq[i + 1u] = prefixSq[i] + v * v;
    }

    const double totalSq = prefixSq[m];
    if (totalSq <= 1e-12)
    {
        return {};
    }

    std::size_t fftLen = 1u;
    while (fftLen < m * 2u)
    {
        fftLen <<= 1u;
    }

    std::vector<std::complex<double>> fftBuf(fftLen, std::complex<double>(0.0, 0.0));
    for (std::size_t i = 0; i < m; ++i)
    {
        fftBuf[i] = std::complex<double>(centered[i], 0.0);
    }

    InPlaceRadix2Fft(fftBuf, false);
    for (std::size_t i = 0; i < fftLen; ++i)
    {
        const double re = fftBuf[i].real();
        const double im = fftBuf[i].imag();
        fftBuf[i] = std::complex<double>(re * re + im * im, 0.0);
    }
    InPlaceRadix2Fft(fftBuf, true);

    const std::size_t maxLag = std::min<std::size_t>((m * 4u) / 5u, static_cast<std::size_t>(14.0 * kEnv2msRateHz));
    std::vector<double> acf(maxLag + 1u, 0.0);
    acf[0] = 1.0;

    const double reg = 1e-6 * totalSq;
    for (std::size_t lag = 1u; lag <= maxLag; ++lag)
    {
        const double eHead = prefixSq[m - lag];
        const double eTail = totalSq - prefixSq[lag];
        const double denom = std::sqrt(std::max(0.0, eHead * eTail)) + reg;
        acf[lag] = std::clamp(fftBuf[lag].real() / denom, -1.0, 1.0);
    }

    return acf;
}

double SampleAcfCubic(const std::vector<double>& acf, double lagFrames) noexcept
{
    if (lagFrames <= 0.0 || acf.size() < 4u)
    {
        return 0.0;
    }
    const double maxIdx = static_cast<double>(acf.size() - 1u);
    if (lagFrames >= maxIdx)
    {
        return 0.0;
    }

    const std::size_t i1 = static_cast<std::size_t>(lagFrames);
    const double frac    = lagFrames - static_cast<double>(i1);
    const double* p      = acf.data();
    if (i1 == 0u || i1 + 2u >= acf.size())
    {
        const std::size_t i2 = std::min(i1 + 1u, acf.size() - 1u);
        return p[i1] + frac * (p[i2] - p[i1]);
    }

    const double y0 = p[i1 - 1u];
    const double y1 = p[i1];
    const double y2 = p[i1 + 1u];
    const double y3 = p[i1 + 2u];
    const double a0 = -0.5 * y0 + 1.5 * y1 - 1.5 * y2 + 0.5 * y3;
    const double a1 = y0 - 2.5 * y1 + 2.0 * y2 - 0.5 * y3;
    const double a2 = -0.5 * y0 + 0.5 * y2;
    const double a3 = y1;
    return ((a0 * frac + a1) * frac + a2) * frac + a3;
}

double EvalHarmonicCombScore(const std::vector<double>& acf,
                             double bpm,
                             int maxHarmonics) noexcept
{
    if (bpm < kMinBpm || bpm > kMaxBpm || acf.size() < 8u)
    {
        return 0.0;
    }

    const double periodFrames = (60.0 / bpm) * kEnv2msRateHz;
    const double maxLag       = static_cast<double>(acf.size() - 2u);

    double onSum   = 0.0;
    double halfSum = 0.0;
    double wSum    = 0.0;

    for (int k = 1; k <= maxHarmonics; ++k)
    {
        const double onLag = static_cast<double>(k) * periodFrames;
        if (onLag >= maxLag)
        {
            break;
        }
        const double w = (k == 1) ? 1.25 : (1.0 / std::pow(static_cast<double>(k), 0.55));
        onSum += w * SampleAcfCubic(acf, onLag);

        const double halfLag = (static_cast<double>(k) - 0.5) * periodFrames;
        if (halfLag > 1.0 && halfLag < maxLag)
        {
            halfSum += w * std::max(0.0, SampleAcfCubic(acf, halfLag));
        }
        wSum += w;
    }

    if (wSum <= 1e-9)
    {
        return 0.0;
    }

    const double onAvg   = onSum / wSum;
    const double halfAvg = halfSum / wSum;
    return onAvg - 0.24 * halfAvg;
}

double EvalPulseGridContrast(const std::vector<float>& smooth2ms,
                             std::size_t startFrame2ms,
                             double envMean,
                             double bpm) noexcept
{
    if (smooth2ms.empty() || envMean <= 1e-9)
    {
        return 0.0;
    }

    const double periodFrames = (60.0 / bpm) * kEnv2msRateHz;
    const int periodInt       = std::max(1, static_cast<int>(std::llround(periodFrames)));
    const std::size_t n       = smooth2ms.size();
    const std::size_t base    = std::min(startFrame2ms, (n > 64u) ? (n - 64u) : 0u);
    const float* ptr          = smooth2ms.data();

    constexpr int kMaxBeats = 56;
    double bestAvg = 0.0;

    for (int phi = 0; phi < periodInt; ++phi)
    {
        double sum   = 0.0;
        int count    = 0;
        for (int k = 0; k < kMaxBeats; ++k)
        {
            const std::size_t idx = base + static_cast<std::size_t>(
                std::llround(static_cast<double>(phi) + static_cast<double>(k) * periodFrames));
            if (idx >= n)
            {
                break;
            }
            sum += static_cast<double>(ptr[idx]);
            ++count;
        }
        if (count > 0)
        {
            const double avg = sum / static_cast<double>(count);
            if (avg > bestAvg)
            {
                bestAvg = avg;
            }
        }
    }

    const double ratio = bestAvg / (envMean + 1e-9);
    return std::clamp((ratio - 1.0) / 5.5, 0.0, 1.0);
}

double TempoPriorWeight(double bpm) noexcept
{
    if (bpm >= kSweetMinBpm && bpm <= kSweetMaxBpm)
    {
        const double mid  = 0.5 * (kSweetMinBpm + kSweetMaxBpm);
        const double half = 0.5 * (kSweetMaxBpm - kSweetMinBpm);
        const double norm = (bpm - mid) / half;
        return 1.00 + 0.03 * (1.0 - norm * norm);
    }
    if (bpm < kSweetMinBpm)
    {
        const double t = std::clamp((kSweetMinBpm - bpm) / (kSweetMinBpm - kMinBpm), 0.0, 1.0);
        return 1.00 - 0.20 * (t * t * (3.0 - 2.0 * t));
    }
    const double t = std::clamp((bpm - kSweetMaxBpm) / (kMaxBpm - kSweetMaxBpm), 0.0, 1.0);
    return 1.00 - 0.16 * (t * t * (3.0 - 2.0 * t));
}

int FindBestOffsetMs(const std::vector<float>& sharp1ms,
                     std::size_t firstStrongMs,
                     double bpm) noexcept
{
    const double beatPeriodMs = 60000.0 / bpm;
    const int periodInt       = std::max(1, static_cast<int>(std::llround(beatPeriodMs)));
    if (sharp1ms.empty() || periodInt <= 1)
    {
        return 0;
    }

    const auto totalMsSigned = static_cast<std::ptrdiff_t>(sharp1ms.size());
    const float* onsetPtr    = sharp1ms.data();

    auto sampleAt = [&](std::ptrdiff_t idx) noexcept -> double
    {
        if (idx < 0 || idx >= totalMsSigned)
        {
            return 0.0;
        }
        return static_cast<double>(onsetPtr[idx]);
    };

    const int firstBeatIndex = std::max(
        0,
        static_cast<int>(std::floor(static_cast<double>(firstStrongMs) / beatPeriodMs)) - 1);
    constexpr int kMaxGridBeats = 64;

    double bestScore = -1.0;
    int bestPhi      = 0;

    for (int phi = 0; phi < periodInt; ++phi)
    {
        double gridSum = 0.0;
        for (int b = 0; b < kMaxGridBeats; ++b)
        {
            const int k = firstBeatIndex + b;
            const double beatTimeMs = static_cast<double>(phi) + static_cast<double>(k) * beatPeriodMs;
            const auto center = static_cast<std::ptrdiff_t>(std::llround(beatTimeMs));
            if (center >= totalMsSigned)
            {
                break;
            }
            if (center + 2 < 0)
            {
                continue;
            }

            // Causal-biased percussive attack kernel aligned to exact leading transient onset
            const double hit = 0.18 * sampleAt(center - 1)
                             + 1.00 * sampleAt(center)
                             + 0.62 * sampleAt(center + 1)
                             + 0.28 * sampleAt(center + 2);
            const double decayWeight = std::exp(-static_cast<double>(b) / 36.0);
            gridSum += decayWeight * hit;
        }

        // Favor the grid phase anchored to the earliest strong beat when off-beat subdivisions compete
        double anchorBonus = 1.0;
        if (static_cast<double>(phi) <= static_cast<double>(firstStrongMs) + 6.0)
        {
            const double nearestK = std::round(
                (static_cast<double>(firstStrongMs) - static_cast<double>(phi)) / beatPeriodMs);
            if (nearestK >= 0.0)
            {
                const double gridBeatMs = static_cast<double>(phi) + nearestK * beatPeriodMs;
                const double distMs     = std::abs(gridBeatMs - static_cast<double>(firstStrongMs));
                if (distMs <= 6.0)
                {
                    anchorBonus = 1.0 + 0.12 * (1.0 - distMs / 6.0);
                }
            }
        }

        const double totalScore = gridSum * anchorBonus;
        if (totalScore > bestScore)
        {
            bestScore = totalScore;
            bestPhi   = phi;
        }
    }

    return std::clamp(bestPhi, 0, periodInt - 1);
}

struct ScoredTempo
{
    double bpm        = 120.0;
    double rawClarity = 0.0;
    double finalScore = 0.0;
};

bool DecodeRiffWavFromMemory(const unsigned char* bytes,
                             std::size_t totalBytes,
                             std::vector<float>& outInterleaved,
                             int& outSampleRate,
                             int& outChannels)
{
    if (bytes == nullptr || totalBytes < 44u)
    {
        return false;
    }
    if (std::memcmp(bytes, "RIFF", 4u) != 0 || std::memcmp(bytes + 8u, "WAVE", 4u) != 0)
    {
        return false;
    }

    bool hasFmt  = false;
    bool hasData = false;
    std::uint16_t formatTag     = 0;
    std::uint16_t channels      = 0;
    std::uint32_t sampleRate    = 0;
    std::uint16_t blockAlign    = 0;
    std::uint16_t bitsPerSample = 0;
    std::size_t   dataOffset    = 0;
    std::size_t   dataByteLen   = 0;

    std::size_t cursor = 12u;
    while (cursor + 8u <= totalBytes)
    {
        const unsigned char* chunkHdr = bytes + cursor;
        const std::uint32_t chunkSize = ReadLE32(chunkHdr + 4u);
        const std::size_t payloadOff  = cursor + 8u;
        const std::size_t availBytes  = totalBytes - payloadOff;
        const std::size_t clampedSize = std::min<std::size_t>(chunkSize, availBytes);

        if (std::memcmp(chunkHdr, "fmt ", 4u) == 0)
        {
            if (clampedSize < 16u)
            {
                return false;
            }
            const unsigned char* fmt = bytes + payloadOff;
            formatTag     = ReadLE16(fmt + 0u);
            channels      = ReadLE16(fmt + 2u);
            sampleRate    = ReadLE32(fmt + 4u);
            blockAlign    = ReadLE16(fmt + 12u);
            bitsPerSample = ReadLE16(fmt + 14u);

            if (formatTag == 0xFFFEu && clampedSize >= 40u)
            {
                formatTag = ReadLE16(fmt + 24u);
            }
            hasFmt = true;
        }
        else if (std::memcmp(chunkHdr, "data", 4u) == 0)
        {
            dataOffset  = payloadOff;
            dataByteLen = clampedSize;
            hasData     = true;
            break;
        }

        const std::size_t paddedAdvance = static_cast<std::size_t>(chunkSize) + static_cast<std::size_t>(chunkSize & 1u);
        if (paddedAdvance > availBytes)
        {
            break;
        }
        cursor = payloadOff + paddedAdvance;
    }

    if (!hasFmt || !hasData || channels == 0u || channels > 32u ||
        sampleRate < 1000u || sampleRate > 384000u || bitsPerSample == 0u)
    {
        return false;
    }
    if (formatTag != 1u && formatTag != 3u)
    {
        return false;
    }

    const std::size_t bytesPerSample = static_cast<std::size_t>(bitsPerSample / 8u);
    if (bytesPerSample == 0u)
    {
        return false;
    }
    const std::size_t minFrameBytes = static_cast<std::size_t>(channels) * bytesPerSample;
    const std::size_t effectiveFrameBytes = (static_cast<std::size_t>(blockAlign) >= minFrameBytes)
                                                ? static_cast<std::size_t>(blockAlign)
                                                : minFrameBytes;
    if (effectiveFrameBytes == 0u || dataByteLen < effectiveFrameBytes)
    {
        return false;
    }

    const std::size_t maxFrames = static_cast<std::size_t>(sampleRate) * 300u;
    const std::size_t frameCount = std::min(dataByteLen / effectiveFrameBytes, maxFrames);
    if (frameCount == 0u)
    {
        return false;
    }

    outInterleaved.resize(frameCount * static_cast<std::size_t>(channels));
    const unsigned char* src = bytes + dataOffset;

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
                    val = std::isfinite(fv) ? std::clamp(fv, -2.0f, 2.0f) : 0.0f;
                }
                else if (bitsPerSample == 64u)
                {
                    double dv = 0.0;
                    std::memcpy(&dv, sp, sizeof(double));
                    val = std::isfinite(dv) ? static_cast<float>(std::clamp(dv, -2.0, 2.0)) : 0.0f;
                }
                else
                {
                    return false;
                }
            }

            outInterleaved[f * static_cast<std::size_t>(channels) + static_cast<std::size_t>(c)] = val;
        }
    }

    outSampleRate = static_cast<int>(sampleRate);
    outChannels   = static_cast<int>(channels);
    return true;
}

#if defined(SAKURA_APP_TARGET) && __has_include(<miniaudio.h>)
bool DecodeMiniaudioFromMemory(const void* data,
                               std::size_t byteCount,
                               std::vector<float>& outInterleaved,
                               int& outSampleRate,
                               int& outChannels)
{
    if (data == nullptr || byteCount == 0u)
    {
        return false;
    }

    ma_decoder_config decCfg = ma_decoder_config_init(ma_format_f32, 0, 0);
    ma_decoder decoder{};
    if (ma_decoder_init_memory(data, byteCount, &decCfg, &decoder) != MA_SUCCESS)
    {
        return false;
    }

    const int channels   = static_cast<int>(decoder.outputChannels);
    const int sampleRate = static_cast<int>(decoder.outputSampleRate);
    if (channels <= 0 || channels > 32 || sampleRate < 1000)
    {
        ma_decoder_uninit(&decoder);
        return false;
    }

    constexpr std::size_t kChunkFrames = 16384u;
    const std::size_t maxSamples       = static_cast<std::size_t>(sampleRate) * static_cast<std::size_t>(channels) * 300u;
    outInterleaved.clear();
    outInterleaved.reserve(static_cast<std::size_t>(sampleRate) * static_cast<std::size_t>(channels) * 60u);
    std::vector<float> chunk(kChunkFrames * static_cast<std::size_t>(channels));

    while (outInterleaved.size() < maxSamples)
    {
        ma_uint64 framesRead = 0;
        const ma_result readRes = ma_decoder_read_pcm_frames(&decoder, chunk.data(), kChunkFrames, &framesRead);
        if ((readRes != MA_SUCCESS && readRes != MA_AT_END) || framesRead == 0)
        {
            break;
        }
        const std::size_t samplesRead = static_cast<std::size_t>(framesRead) * static_cast<std::size_t>(channels);
        const std::size_t canAppend   = std::min(samplesRead, maxSamples - outInterleaved.size());
        outInterleaved.insert(
            outInterleaved.end(),
            chunk.begin(),
            chunk.begin() + static_cast<std::ptrdiff_t>(canAppend));
        if (readRes == MA_AT_END)
        {
            break;
        }
    }

    ma_decoder_uninit(&decoder);
    if (outInterleaved.empty())
    {
        return false;
    }

    outSampleRate = sampleRate;
    outChannels   = channels;
    return true;
}
#endif

} // namespace

TempoDetectionResult TempoDetector::AnalyzePcm(std::span<const float> interleavedPcm,
                                               int sampleRate,
                                               int channels)
{
    TempoDetectionResult result{};
    if (sampleRate < 1000 || channels <= 0 || channels > 32)
    {
        result.error = "Invalid PCM sample rate or channel count";
        return result;
    }
    if (interleavedPcm.size() < static_cast<std::size_t>(channels) * static_cast<std::size_t>(sampleRate / 2))
    {
        result.error = "PCM buffer is too short for tempo estimation";
        return result;
    }

    OnsetFeatures features{};
    if (!ComputeOnsetFeatures(interleavedPcm, sampleRate, channels, features))
    {
        result.error = "Audio signal contains insufficient percussive energy";
        return result;
    }

    const std::vector<double> acf = ComputeNormalizedAutocorrelation(features.smooth2ms);
    if (acf.empty())
    {
        result.error = "Failed to compute onset autocorrelation";
        return result;
    }

    double envSum = 0.0;
    for (float v : features.smooth2ms)
    {
        envSum += static_cast<double>(v);
    }
    const double envMean = envSum / static_cast<double>(features.smooth2ms.size());
    const std::size_t startFrame2ms = features.firstStrongMs / 2u;

    // Stage 1: Coarse scan across [60.0, 240.0] BPM at 0.25 BPM resolution
    constexpr int kCoarseSteps = 720;
    std::vector<double> coarseScores(static_cast<std::size_t>(kCoarseSteps) + 1u, 0.0);
    for (int i = 0; i <= kCoarseSteps; ++i)
    {
        const double bpm = kMinBpm + 0.25 * static_cast<double>(i);
        coarseScores[static_cast<std::size_t>(i)] = EvalHarmonicCombScore(acf, bpm, 8);
    }

    std::vector<std::pair<double, double>> coarsePeaks;
    for (int i = 0; i <= kCoarseSteps; ++i)
    {
        const double cur  = coarseScores[static_cast<std::size_t>(i)];
        const double prev = (i > 0) ? coarseScores[static_cast<std::size_t>(i - 1)] : (cur - 1e-6);
        const double next = (i < kCoarseSteps) ? coarseScores[static_cast<std::size_t>(i + 1)] : (cur - 1e-6);
        if (cur >= prev && cur >= next && cur > 0.0)
        {
            const double bpm = kMinBpm + 0.25 * static_cast<double>(i);
            coarsePeaks.emplace_back(cur * TempoPriorWeight(bpm), bpm);
        }
    }

    if (coarsePeaks.empty())
    {
        coarsePeaks.emplace_back(0.01, 120.0);
    }

    std::sort(coarsePeaks.begin(), coarsePeaks.end(),
              [](const auto& a, const auto& b) { return a.first > b.first; });

    // Seed fine search with top coarse peaks plus 0.5x / 2.0x octave relatives
    std::vector<double> seeds;
    auto addSeed = [&](double candidateBpm)
    {
        if (candidateBpm < kMinBpm || candidateBpm > kMaxBpm)
        {
            return;
        }
        for (double existing : seeds)
        {
            if (std::abs(existing - candidateBpm) < 1.2)
            {
                return;
            }
        }
        seeds.push_back(candidateBpm);
    };

    for (const auto& pk : coarsePeaks)
    {
        if (seeds.size() >= 10u)
        {
            break;
        }
        addSeed(pk.second);
    }

    const std::size_t baseSeedsCount = std::min<std::size_t>(seeds.size(), 5u);
    for (std::size_t i = 0; i < baseSeedsCount; ++i)
    {
        const double b = seeds[i];
        addSeed(b * 2.0);
        addSeed(b * 0.5);
    }

    auto scoreBpmFine = [&](double bpm) noexcept -> ScoredTempo
    {
        const double combScore  = std::max(0.0, EvalHarmonicCombScore(acf, bpm, 12));
        const double pulseScore = EvalPulseGridContrast(features.smooth2ms, startFrame2ms, envMean, bpm);
        const double rawClarity = 0.65 * combScore + 0.35 * pulseScore;
        const double finalScore = rawClarity * TempoPriorWeight(bpm);
        return ScoredTempo{bpm, rawClarity, finalScore};
    };

    // Stage 2: 0.1 BPM fine search around all candidate seeds
    std::vector<ScoredTempo> finePeaks;
    finePeaks.reserve(seeds.size());

    for (double seed : seeds)
    {
        const int minTenths = std::max(600, static_cast<int>(std::llround((seed - 1.4) * 10.0)));
        const int maxTenths = std::min(2400, static_cast<int>(std::llround((seed + 1.4) * 10.0)));

        ScoredTempo bestLocal{};
        bestLocal.finalScore = -1.0;

        for (int tenths = minTenths; tenths <= maxTenths; ++tenths)
        {
            const double bpm = 0.1 * static_cast<double>(tenths);
            const ScoredTempo s = scoreBpmFine(bpm);
            if (s.finalScore > bestLocal.finalScore)
            {
                bestLocal = s;
            }
        }

        if (bestLocal.finalScore > 0.0)
        {
            finePeaks.push_back(bestLocal);
        }
    }

    std::sort(finePeaks.begin(), finePeaks.end(),
              [](const ScoredTempo& a, const ScoredTempo& b) { return a.finalScore > b.finalScore; });

    std::vector<ScoredTempo> distinct;
    auto tryAddDistinct = [&](const ScoredTempo& cand)
    {
        if (cand.bpm < kMinBpm || cand.bpm > kMaxBpm)
        {
            return;
        }
        for (const auto& d : distinct)
        {
            if (std::abs(d.bpm - cand.bpm) < 1.8)
            {
                return;
            }
        }
        distinct.push_back(cand);
    };

    for (const auto& fp : finePeaks)
    {
        tryAddDistinct(fp);
        if (distinct.size() >= 3u)
        {
            break;
        }
    }

    if (!distinct.empty() && distinct.size() < 3u)
    {
        const double primary = distinct[0].bpm;
        const double fallbacks[4] = {
            std::round(primary * 0.5 * 10.0) / 10.0,
            std::round(primary * 2.0 * 10.0) / 10.0,
            std::round(primary * 0.75 * 10.0) / 10.0,
            std::round(primary * 1.5 * 10.0) / 10.0
        };
        for (double fb : fallbacks)
        {
            if (distinct.size() >= 3u)
            {
                break;
            }
            if (fb >= kMinBpm && fb <= kMaxBpm)
            {
                tryAddDistinct(scoreBpmFine(fb));
            }
        }
    }

    std::sort(distinct.begin(), distinct.end(),
              [](const ScoredTempo& a, const ScoredTempo& b) { return a.finalScore > b.finalScore; });
    if (distinct.size() > 3u)
    {
        distinct.resize(3u);
    }

    if (distinct.empty())
    {
        result.error = "Unable to determine valid BPM candidates";
        return result;
    }

    // Stage 3: Calibrate [0..1] confidence and compute 1ms-precision first-beat offsetMs
    const double topFinal = std::max(1e-6, distinct[0].finalScore);
    const double topConf  = std::clamp(0.12 + 1.05 * distinct[0].rawClarity, 0.05, 0.99);

    result.candidates.reserve(distinct.size());
    float prevConf = 1.0f;
    for (std::size_t i = 0; i < distinct.size(); ++i)
    {
        const double rel = std::clamp(distinct[i].finalScore / topFinal, 0.0, 1.0);
        float conf = (i == 0u)
                         ? static_cast<float>(topConf)
                         : static_cast<float>(std::clamp(topConf * rel * 0.92, 0.01, topConf));
        conf = std::clamp(std::min(conf, prevConf), 0.0f, 1.0f);
        prevConf = conf;

        TempoCandidate cand{};
        cand.bpm        = static_cast<float>(std::round(distinct[i].bpm * 10.0) / 10.0);
        cand.offsetMs   = FindBestOffsetMs(features.sharp1ms, features.firstStrongMs, static_cast<double>(cand.bpm));
        cand.confidence = conf;
        result.candidates.push_back(cand);
    }

    result.ok         = true;
    result.bpm        = result.candidates[0].bpm;
    result.offsetMs   = result.candidates[0].offsetMs;
    result.confidence = result.candidates[0].confidence;
    return result;
}

TempoDetectionResult TempoDetector::AnalyzeAudioFile(std::string_view utf8AudioPath)
{
    if (utf8AudioPath.empty())
    {
        TempoDetectionResult res{};
        res.error = "Audio file path is empty";
        return res;
    }
    return AnalyzeAudioFile(sakura::utils::Utf8ToPath(utf8AudioPath));
}

TempoDetectionResult TempoDetector::AnalyzeAudioFile(const std::filesystem::path& audioPath)
{
    TempoDetectionResult res{};
    if (audioPath.empty())
    {
        res.error = "Audio file path is empty";
        return res;
    }

    std::string fileBytes;
    if (!sakura::utils::ReadFileBytes(audioPath, fileBytes) || fileBytes.empty())
    {
        res.error = "Failed to read audio file: " + sakura::utils::PathToUtf8(audioPath);
        return res;
    }

    std::vector<float> pcmSamples;
    int sampleRate = 0;
    int channels   = 0;

    if (DecodeRiffWavFromMemory(
            reinterpret_cast<const unsigned char*>(fileBytes.data()),
            fileBytes.size(),
            pcmSamples,
            sampleRate,
            channels))
    {
        return AnalyzePcm(pcmSamples, sampleRate, channels);
    }

#if defined(SAKURA_APP_TARGET) && __has_include(<miniaudio.h>)
    if (DecodeMiniaudioFromMemory(fileBytes.data(), fileBytes.size(), pcmSamples, sampleRate, channels))
    {
        return AnalyzePcm(pcmSamples, sampleRate, channels);
    }
#endif

    res.error = "Unsupported or corrupted audio format: " + sakura::utils::PathToUtf8(audioPath);
    return res;
}

} // namespace sakura::audio
