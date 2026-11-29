#include "audio/time_stretcher.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>

namespace sakura::audio
{

std::vector<float> TimeStretcher::StretchInterleaved(
    std::span<const float> inputPcm,
    int channels,
    int sampleRate,
    float playbackRate)
{
    if (inputPcm.empty() || channels <= 0 || sampleRate <= 0)
        return {};

    const std::size_t ch = static_cast<std::size_t>(channels);
    const std::size_t totalInFrames = inputPcm.size() / ch;
    if (totalInFrames == 0)
        return {};

    const float sanitizedRate = std::isfinite(playbackRate) ? playbackRate : 1.0f;
    const float rate = std::clamp(sanitizedRate, kMinRate, kMaxRate);
    if (std::abs(rate - 1.0f) < 0.005f)
    {
        std::vector<float> passThrough(totalInFrames * ch);
        for (std::size_t i = 0; i < passThrough.size(); ++i)
        {
            const float s = inputPcm[i];
            passThrough[i] = std::isfinite(s) ? std::clamp(s, -1.0f, 1.0f) : 0.0f;
        }
        return passThrough;
    }

    const std::size_t targetOutFrames = std::max<std::size_t>(
        1,
        static_cast<std::size_t>(std::llround(static_cast<double>(totalInFrames) / static_cast<double>(rate))));

    std::int64_t winFrames = static_cast<std::int64_t>((std::max(64, (sampleRate * 24) / 1000)) & ~1); // ~24ms even window
    const std::size_t maxAllowedWin = std::min(totalInFrames / 2, targetOutFrames) & ~static_cast<std::size_t>(1);
    if (maxAllowedWin < static_cast<std::size_t>(winFrames))
        winFrames = static_cast<std::int64_t>(maxAllowedWin);

    // Clean linear-interpolation fallback for ultra-short micro-buffers (< 32 frames)
    if (winFrames < 32)
    {
        std::vector<float> out(targetOutFrames * ch, 0.0f);
        for (std::size_t f = 0; f < targetOutFrames; ++f)
        {
            const double srcPos = (targetOutFrames > 1)
                ? (static_cast<double>(f) * static_cast<double>(totalInFrames - 1) / static_cast<double>(targetOutFrames - 1))
                : 0.0;
            const std::size_t f0 = std::min(static_cast<std::size_t>(srcPos), totalInFrames - 1);
            const std::size_t f1 = std::min(f0 + 1, totalInFrames - 1);
            const float frac = static_cast<float>(srcPos - static_cast<double>(f0));
            for (std::size_t c = 0; c < ch; ++c)
            {
                const float v0 = inputPcm[f0 * ch + c];
                const float v1 = inputPcm[f1 * ch + c];
                const float s0 = std::isfinite(v0) ? std::clamp(v0, -1.0f, 1.0f) : 0.0f;
                const float s1 = std::isfinite(v1) ? std::clamp(v1, -1.0f, 1.0f) : 0.0f;
                out[f * ch + c] = std::clamp(s0 + (s1 - s0) * frac, -1.0f, 1.0f);
            }
        }
        return out;
    }

    const std::int64_t hopOut = winFrames / 2; // Exact 50% Hann overlap (COLA)
    const std::int64_t searchTol = std::clamp<std::int64_t>(
        static_cast<std::int64_t>((sampleRate * 10) / 1000),
        16,
        std::max<std::int64_t>(16, winFrames));

    // Sanitize input & build asymmetric-weighted mono proxy for phase-aligned similarity search
    std::vector<float> cleanIn(totalInFrames * ch, 0.0f);
    std::vector<float> mono(totalInFrames, 0.0f);
    const float secondaryWeight = (ch > 1) ? (0.3f / static_cast<float>(ch - 1)) : 0.0f;
    for (std::size_t f = 0; f < totalInFrames; ++f)
    {
        float weightedSum = 0.0f;
        float weightTotal = 0.0f;
        for (std::size_t c = 0; c < ch; ++c)
        {
            const float raw = inputPcm[f * ch + c];
            const float s = std::isfinite(raw) ? std::clamp(raw, -1.0f, 1.0f) : 0.0f;
            cleanIn[f * ch + c] = s;
            const float cw = (c == 0) ? 0.7f : secondaryWeight;
            weightedSum += s * cw;
            weightTotal += cw;
        }
        mono[f] = (weightTotal > 0.0f) ? (weightedSum / weightTotal) : 0.0f;
    }

    std::vector<float> hann(static_cast<std::size_t>(winFrames));
    for (std::int64_t i = 0; i < winFrames; ++i)
    {
        hann[static_cast<std::size_t>(i)] = 0.5f * (1.0f - std::cos(
            2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(winFrames)));
    }

    std::vector<float> out(targetOutFrames * ch, 0.0f);
    std::vector<float> norm(targetOutFrames, 0.0f);

    // Copy first grain at frame 0 with flat-top leading half [0, hopOut) so frame 0 has unity coverage
    const std::size_t firstCopy = std::min<std::size_t>(static_cast<std::size_t>(winFrames), targetOutFrames);
    for (std::size_t i = 0; i < firstCopy; ++i)
    {
        const float w = (static_cast<std::int64_t>(i) < hopOut) ? 1.0f : hann[i];
        norm[i] += w;
        for (std::size_t c = 0; c < ch; ++c)
        {
            out[i * ch + c] += cleanIn[i * ch + c] * w;
        }
    }

    std::int64_t prevChosenIn = 0;
    const std::int64_t maxInStart = static_cast<std::int64_t>(totalInFrames) - winFrames;
    const std::int64_t cmpLen = hopOut;
    const std::int64_t maxNaturalIn = static_cast<std::int64_t>(totalInFrames) - cmpLen;
    const std::int64_t kStride = (sampleRate >= 24000 && cmpLen >= 64) ? 4 : ((cmpLen >= 32) ? 2 : 1);
    const std::int64_t candStride = (sampleRate >= 24000 && searchTol >= 32) ? 4 : 2;

    for (std::size_t outPos = static_cast<std::size_t>(hopOut);
         outPos < targetOutFrames;
         outPos += static_cast<std::size_t>(hopOut))
    {
        const std::int64_t nominalIn = std::clamp<std::int64_t>(
            static_cast<std::int64_t>(std::llround(static_cast<double>(outPos) * static_cast<double>(rate))),
            0, maxInStart);
        const std::int64_t naturalIn = std::clamp<std::int64_t>(prevChosenIn + hopOut, 0, maxNaturalIn);

        const std::int64_t lo = std::max<std::int64_t>(0, nominalIn - searchTol);
        const std::int64_t hi = std::min<std::int64_t>(maxInStart, nominalIn + searchTol);

        double eA = 0.0;
        for (std::int64_t k = 0; k < cmpLen; k += kStride)
        {
            const double a = static_cast<double>(mono[static_cast<std::size_t>(naturalIn + k)]);
            eA += a * a;
        }

        std::int64_t bestIn = nominalIn;
        if (eA >= 1e-12)
        {
            auto evalCand = [&](std::int64_t cand) -> double
            {
                double dot = 0.0;
                double eB  = 0.0;
                for (std::int64_t k = 0; k < cmpLen; k += kStride)
                {
                    const double a = static_cast<double>(mono[static_cast<std::size_t>(naturalIn + k)]);
                    const double b = static_cast<double>(mono[static_cast<std::size_t>(cand + k)]);
                    dot += a * b;
                    eB  += b * b;
                }
                if (eB < 1e-12)
                    return -2.0;
                return dot / std::sqrt(eA * eB);
            };

            double bestCorr = evalCand(nominalIn);
            for (std::int64_t cand = lo; cand <= hi; cand += candStride)
            {
                const double ncc = evalCand(cand);
                if (ncc > bestCorr + 1e-6)
                {
                    bestCorr = ncc;
                    bestIn   = cand;
                }
            }

            const std::int64_t fineLo = std::max<std::int64_t>(lo, bestIn - candStride + 1);
            const std::int64_t fineHi = std::min<std::int64_t>(hi, bestIn + candStride - 1);
            for (std::int64_t cand = fineLo; cand <= fineHi; ++cand)
            {
                if (cand == bestIn)
                    continue;
                const double ncc = evalCand(cand);
                if (ncc > bestCorr)
                {
                    bestCorr = ncc;
                    bestIn   = cand;
                }
            }
        }

        const std::size_t framesToCopy = std::min<std::size_t>(
            static_cast<std::size_t>(winFrames),
            targetOutFrames - outPos);
        for (std::size_t i = 0; i < framesToCopy; ++i)
        {
            const std::size_t dstF = outPos + i;
            const std::size_t srcF = static_cast<std::size_t>(bestIn) + i;
            const float w = hann[i];
            norm[dstF] += w;
            for (std::size_t c = 0; c < ch; ++c)
            {
                out[dstF * ch + c] += cleanIn[srcF * ch + c] * w;
            }
        }
        prevChosenIn = bestIn;
    }

    for (std::size_t f = 0; f < targetOutFrames; ++f)
    {
        const float g = (norm[f] > 1e-4f) ? (1.0f / norm[f]) : 1.0f;
        for (std::size_t c = 0; c < ch; ++c)
        {
            const std::size_t idx = f * ch + c;
            const float val = out[idx] * g;
            out[idx] = std::isfinite(val) ? std::clamp(val, -1.0f, 1.0f) : 0.0f;
        }
    }
    return out;
}

} // namespace sakura::audio
