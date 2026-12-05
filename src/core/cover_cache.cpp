#include "core/cover_cache.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

#ifdef SAKURA_APP_TARGET
#include "utils/file_io.h"
#include "utils/logger.h"
#include "utils/utf8_path.h"
#include <SDL3_image/SDL_image.h>
#include <system_error>
#endif

namespace sakura::core
{

namespace
{

constexpr std::uint64_t kFnvOffsetBasis64 = 0xcbf29ce484222325ULL;
constexpr std::uint64_t kFnvPrime64       = 0x00000100000001b3ULL;

constexpr std::uint64_t Fnv1aByte(std::uint64_t hash, std::uint8_t byteVal) noexcept
{
    hash ^= static_cast<std::uint64_t>(byteVal);
    hash *= kFnvPrime64;
    return hash;
}

constexpr std::uint64_t Fnv1aU64LE(std::uint64_t hash, std::uint64_t value) noexcept
{
    for (int i = 0; i < 8; ++i)
    {
        hash = Fnv1aByte(hash, static_cast<std::uint8_t>((value >> (i * 8)) & 0xFFULL));
    }
    return hash;
}

constexpr std::uint64_t SplitMix64(std::uint64_t x) noexcept
{
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

#ifdef SAKURA_APP_TARGET
constexpr std::size_t   kMaxGpuCacheEntries = 192;
constexpr std::size_t   kMaxGpuCacheBytes   = 64ULL * 1024ULL * 1024ULL; // 64 MiB
constexpr std::size_t   kMaxPendingJobs     = 128;
constexpr std::uint32_t kSkThumbVersion     = 1U;
constexpr std::size_t   kSkThumbHeaderBytes = 12;

void WriteLE32(char* dst, std::uint32_t val) noexcept
{
    dst[0] = static_cast<char>(val & 0xFFU);
    dst[1] = static_cast<char>((val >> 8) & 0xFFU);
    dst[2] = static_cast<char>((val >> 16) & 0xFFU);
    dst[3] = static_cast<char>((val >> 24) & 0xFFU);
}

std::uint32_t ReadLE32(const char* src) noexcept
{
    return static_cast<std::uint32_t>(static_cast<unsigned char>(src[0])) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(src[1])) << 8U) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(src[2])) << 16U) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(src[3])) << 24U);
}

std::string MakeRequestKey(const std::string& sourcePathUtf8, int targetPx)
{
    return sourcePathUtf8 + "#" + std::to_string(targetPx);
}

bool TryLoadSkThumb(const std::filesystem::path& thumbPath,
                    int expectedSizePx,
                    std::vector<std::uint8_t>& outRgba)
{
    outRgba.clear();
    if (expectedSizePx <= 0 || thumbPath.empty())
    {
        return false;
    }

    std::string raw;
    if (!sakura::utils::ReadFileBytes(thumbPath, raw) || raw.size() < kSkThumbHeaderBytes)
    {
        return false;
    }

    if (raw[0] != 'S' || raw[1] != 'K' || raw[2] != 'T' || raw[3] != 'H')
    {
        return false;
    }

    const std::uint32_t version = ReadLE32(raw.data() + 4);
    const std::uint32_t sizePx  = ReadLE32(raw.data() + 8);
    if (version != kSkThumbVersion || sizePx != static_cast<std::uint32_t>(expectedSizePx))
    {
        return false;
    }

    const std::size_t pixelBytes =
        static_cast<std::size_t>(sizePx) * static_cast<std::size_t>(sizePx) * 4ULL;
    if (raw.size() != kSkThumbHeaderBytes + pixelBytes)
    {
        return false;
    }

    outRgba.resize(pixelBytes);
    std::memcpy(outRgba.data(), raw.data() + kSkThumbHeaderBytes, pixelBytes);
    return true;
}

bool TrySaveSkThumb(const std::filesystem::path& thumbPath,
                    int sizePx,
                    const std::vector<std::uint8_t>& rgbaPixels)
{
    if (sizePx <= 0 || thumbPath.empty())
    {
        return false;
    }

    const std::size_t expectedBytes =
        static_cast<std::size_t>(sizePx) * static_cast<std::size_t>(sizePx) * 4ULL;
    if (rgbaPixels.size() != expectedBytes)
    {
        return false;
    }

    std::string payload(kSkThumbHeaderBytes + expectedBytes, '\0');
    payload[0] = 'S';
    payload[1] = 'K';
    payload[2] = 'T';
    payload[3] = 'H';
    WriteLE32(payload.data() + 4, kSkThumbVersion);
    WriteLE32(payload.data() + 8, static_cast<std::uint32_t>(sizePx));
    std::memcpy(payload.data() + kSkThumbHeaderBytes, rgbaPixels.data(), expectedBytes);

    return sakura::utils::AtomicWrite(thumbPath, payload);
}

void SafeDestroyTexture(SDL_Texture* texture) noexcept
{
    if (texture != nullptr && SDL_WasInit(SDL_INIT_VIDEO) != 0)
    {
        SDL_DestroyTexture(texture);
    }
}
#endif

} // namespace

std::string ComputeCoverCacheKey(const CoverCacheSourceMeta& meta)
{
    const int clampedThumbPx = std::max(1, meta.targetThumbPx);

    std::uint64_t hA = kFnvOffsetBasis64;
    hA = Fnv1aU64LE(hA, static_cast<std::uint64_t>(meta.normalizedPathUtf8.size()));
    for (unsigned char ch : meta.normalizedPathUtf8)
    {
        hA = Fnv1aByte(hA, static_cast<std::uint8_t>(ch));
    }
    hA = Fnv1aByte(hA, 0xFFU);
    hA = Fnv1aU64LE(hA, meta.fileSizeBytes);
    hA = Fnv1aU64LE(hA, static_cast<std::uint64_t>(meta.lastWriteEpochTicks));
    hA = Fnv1aU64LE(hA, static_cast<std::uint64_t>(static_cast<std::int64_t>(meta.targetThumbPx)));
    hA = Fnv1aU64LE(hA, static_cast<std::uint64_t>(static_cast<std::uint32_t>(clampedThumbPx)));

    std::uint64_t hB = SplitMix64(meta.fileSizeBytes ^ 0x243f6a8885a308d3ULL);
    hB ^= SplitMix64(static_cast<std::uint64_t>(meta.lastWriteEpochTicks) ^ 0x13198a2e03707344ULL);
    hB ^= SplitMix64(static_cast<std::uint64_t>(static_cast<std::int64_t>(meta.targetThumbPx)) ^ 0xa4093822299f31d0ULL);

    const std::uint64_t digest = SplitMix64(hA ^ hB);

    static constexpr char kHexDigits[] = "0123456789abcdef";
    std::string key;
    key.reserve(24);
    for (int shift = 60; shift >= 0; shift -= 4)
    {
        key.push_back(kHexDigits[(digest >> shift) & 0x0FULL]);
    }
    key.push_back('_');
    key += std::to_string(clampedThumbPx);
    return key;
}

std::vector<std::string> SelectCoverCacheEvictions(
    std::span<const CoverCacheEntryInfo> entries,
    std::size_t maxEntries,
    std::size_t maxTotalBytes)
{
    if (entries.empty())
    {
        return {};
    }

    std::size_t totalBytes = 0;
    bool overflowed        = false;
    for (const auto& entry : entries)
    {
        if (entry.byteSize > std::numeric_limits<std::size_t>::max() - totalBytes)
        {
            overflowed = true;
            totalBytes = std::numeric_limits<std::size_t>::max();
        }
        else
        {
            totalBytes += entry.byteSize;
        }
    }

    if (entries.size() <= maxEntries && !overflowed && totalBytes <= maxTotalBytes)
    {
        return {};
    }

    std::vector<std::size_t> order(entries.size());
    for (std::size_t i = 0; i < entries.size(); ++i)
    {
        order[i] = i;
    }

    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        if (entries[a].lastUsedTick != entries[b].lastUsedTick)
        {
            return entries[a].lastUsedTick < entries[b].lastUsedTick;
        }
        return entries[a].key < entries[b].key;
    });

    std::vector<bool> evictedMask(entries.size(), false);
    auto recomputeRemainingBytes = [&]() noexcept -> std::pair<bool, std::size_t> {
        std::size_t sum = 0;
        for (std::size_t i = 0; i < entries.size(); ++i)
        {
            if (evictedMask[i])
            {
                continue;
            }
            if (entries[i].byteSize > std::numeric_limits<std::size_t>::max() - sum)
            {
                return { true, std::numeric_limits<std::size_t>::max() };
            }
            sum += entries[i].byteSize;
        }
        return { false, sum };
    };

    std::size_t remainingCount = entries.size();
    std::size_t remainingBytes = totalBytes;
    bool        remOverflow    = overflowed;

    std::vector<std::string> evictedKeys;
    evictedKeys.reserve(entries.size());

    for (std::size_t idx : order)
    {
        if (remainingCount <= maxEntries && !remOverflow && remainingBytes <= maxTotalBytes)
        {
            break;
        }

        evictedMask[idx] = true;
        evictedKeys.push_back(entries[idx].key);
        --remainingCount;

        if (remOverflow)
        {
            const auto [stillOverflow, exactSum] = recomputeRemainingBytes();
            remOverflow    = stillOverflow;
            remainingBytes = exactSum;
        }
        else
        {
            remainingBytes = (remainingBytes >= entries[idx].byteSize)
                ? (remainingBytes - entries[idx].byteSize)
                : 0;
        }
    }

    return evictedKeys;
}

std::vector<std::uint8_t> DownsampleRgbaCoverSquare(
    const std::uint8_t* srcRgba,
    int srcW,
    int srcH,
    int dstSizePx)
{
    if (srcRgba == nullptr || srcW <= 0 || srcH <= 0 || dstSizePx <= 0 || dstSizePx > 16384)
    {
        return {};
    }

    const std::size_t dstSide = static_cast<std::size_t>(dstSizePx);
    if (dstSide > std::numeric_limits<std::size_t>::max() / (dstSide * 4ULL))
    {
        return {};
    }

    const int cropSide    = std::min(srcW, srcH);
    const int cropOffsetX = (srcW - cropSide) / 2;
    const int cropOffsetY = (srcH - cropSide) / 2;

    struct FilterTap
    {
        int    srcIndex = 0;
        double weight   = 0.0;
    };

    auto buildAxisSpans = [&](int cropOffset) {
        std::vector<std::size_t> spanOffsets(dstSide + 1U, 0U);
        std::vector<FilterTap>   taps;
        const std::size_t approxTapsPerOut =
            static_cast<std::size_t>((cropSide + dstSizePx - 1) / dstSizePx) + 2U;
        taps.reserve(dstSide * approxTapsPerOut);

        const int cropEnd = cropOffset + cropSide;
        for (int d = 0; d < dstSizePx; ++d)
        {
            spanOffsets[static_cast<std::size_t>(d)] = taps.size();
            const double p0 = static_cast<double>(cropOffset) +
                (static_cast<double>(d) * static_cast<double>(cropSide)) / static_cast<double>(dstSizePx);
            const double p1 = static_cast<double>(cropOffset) +
                (static_cast<double>(d + 1) * static_cast<double>(cropSide)) / static_cast<double>(dstSizePx);

            const int sFirst = std::clamp(static_cast<int>(std::floor(p0)), cropOffset, cropEnd - 1);
            const int sLast  = std::clamp(static_cast<int>(std::ceil(p1)) - 1, sFirst, cropEnd - 1);

            const std::size_t beforeCount = taps.size();
            for (int s = sFirst; s <= sLast; ++s)
            {
                const double segStart = std::max(p0, static_cast<double>(s));
                const double segEnd   = std::min(p1, static_cast<double>(s + 1));
                const double overlap  = segEnd - segStart;
                if (overlap > 1e-12)
                {
                    taps.push_back(FilterTap{ s, overlap });
                }
            }
            if (taps.size() == beforeCount)
            {
                taps.push_back(FilterTap{ sFirst, 1.0 });
            }
        }
        spanOffsets[dstSide] = taps.size();
        return std::pair{ std::move(spanOffsets), std::move(taps) };
    };

    const auto [xOffsets, xTaps] = buildAxisSpans(cropOffsetX);
    const auto [yOffsets, yTaps] = buildAxisSpans(cropOffsetY);

    std::vector<std::uint8_t> out(dstSide * dstSide * 4ULL, 0U);
    const std::size_t srcStride = static_cast<std::size_t>(srcW) * 4ULL;

    for (std::size_t dy = 0; dy < dstSide; ++dy)
    {
        const std::size_t yBegin = yOffsets[dy];
        const std::size_t yEnd   = yOffsets[dy + 1U];

        for (std::size_t dx = 0; dx < dstSide; ++dx)
        {
            const std::size_t xBegin = xOffsets[dx];
            const std::size_t xEnd   = xOffsets[dx + 1U];

            double sumR = 0.0;
            double sumG = 0.0;
            double sumB = 0.0;
            double sumA = 0.0;
            double sumW = 0.0;

            for (std::size_t yi = yBegin; yi < yEnd; ++yi)
            {
                const FilterTap&    yTap = yTaps[yi];
                const std::uint8_t* row  = srcRgba + static_cast<std::size_t>(yTap.srcIndex) * srcStride;

                for (std::size_t xi = xBegin; xi < xEnd; ++xi)
                {
                    const FilterTap&    xTap = xTaps[xi];
                    const double        w    = yTap.weight * xTap.weight;
                    const std::uint8_t* px   = row + static_cast<std::size_t>(xTap.srcIndex) * 4ULL;

                    sumR += static_cast<double>(px[0]) * w;
                    sumG += static_cast<double>(px[1]) * w;
                    sumB += static_cast<double>(px[2]) * w;
                    sumA += static_cast<double>(px[3]) * w;
                    sumW += w;
                }
            }

            std::uint8_t* dstPx = out.data() + (dy * dstSide + dx) * 4ULL;
            if (sumW > 0.0)
            {
                const double invW = 1.0 / sumW;
                auto toByte = [invW](double acc) noexcept -> std::uint8_t {
                    const long rounded = std::lround(std::clamp(acc * invW, 0.0, 255.0));
                    return static_cast<std::uint8_t>(std::clamp(rounded, 0L, 255L));
                };
                dstPx[0] = toByte(sumR);
                dstPx[1] = toByte(sumG);
                dstPx[2] = toByte(sumB);
                dstPx[3] = toByte(sumA);
            }
        }
    }

    return out;
}

#ifdef SAKURA_APP_TARGET

CoverCache& CoverCache::GetInstance()
{
    static CoverCache instance;
    return instance;
}

CoverCache::~CoverCache()
{
    Shutdown();
}

void CoverCache::Initialize(const std::filesystem::path& cacheDir)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!cacheDir.empty())
    {
        m_cacheDir = cacheDir;
        std::error_code ec;
        std::filesystem::create_directories(m_cacheDir, ec);
    }
    m_failedPaths.clear();

    if (m_initialized && m_worker.joinable())
    {
        return;
    }

    if (m_worker.joinable())
    {
        m_worker.join();
    }

    m_stopping    = false;
    m_initialized = true;
    m_worker      = std::thread(&CoverCache::WorkerLoop, this);
}

void CoverCache::Shutdown()
{
    std::thread workerToJoin;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stopping = true;
        m_cv.notify_all();
        if (m_worker.joinable())
        {
            workerToJoin = std::move(m_worker);
        }
    }

    if (workerToJoin.joinable())
    {
        workerToJoin.join();
    }

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (auto& [key, entry] : m_gpuCache)
        {
            SafeDestroyTexture(entry.texture);
        }
        m_gpuCache.clear();
        m_pathToKey.clear();
        m_pendingJobs.clear();
        m_inFlightKeys.clear();
        m_failedPaths.clear();
        m_readyUploads.clear();
        m_boundRenderer = nullptr;
        m_initialized   = false;
        m_stopping      = false;
    }
}

void CoverCache::ReleaseGpuTextures()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto& [key, entry] : m_gpuCache)
    {
        SafeDestroyTexture(entry.texture);
    }
    m_gpuCache.clear();
    m_pathToKey.clear();
    m_boundRenderer = nullptr;
}

SDL_Texture* CoverCache::GetOrRequestThumbnail(SDL_Renderer* renderer,
                                               const std::string& sourcePathUtf8,
                                               int targetPx)
{
    if (renderer == nullptr || sourcePathUtf8.empty())
    {
        return nullptr;
    }

    const int clampedPx      = std::clamp(targetPx > 0 ? targetPx : 256, 16, 1024);
    const std::string reqKey = MakeRequestKey(sourcePathUtf8, clampedPx);

    std::lock_guard<std::mutex> lock(m_mutex);

    if (renderer != m_boundRenderer)
    {
        for (auto& [key, entry] : m_gpuCache)
        {
            SafeDestroyTexture(entry.texture);
        }
        m_gpuCache.clear();
        m_pathToKey.clear();
        m_boundRenderer = renderer;
    }

    if (auto pathIt = m_pathToKey.find(reqKey); pathIt != m_pathToKey.end())
    {
        if (auto gpuIt = m_gpuCache.find(pathIt->second);
            gpuIt != m_gpuCache.end() && gpuIt->second.texture != nullptr)
        {
            gpuIt->second.lastUsedTick = ++m_tickCounter;
            return gpuIt->second.texture;
        }
        m_pathToKey.erase(pathIt);
    }

    if (m_failedPaths.contains(reqKey))
    {
        return nullptr;
    }

    if (!m_initialized && !m_stopping)
    {
        m_initialized = true;
        if (m_worker.joinable())
        {
            m_worker.join();
        }
        m_worker = std::thread(&CoverCache::WorkerLoop, this);
    }

    if (!m_initialized || m_stopping)
    {
        return nullptr;
    }

    if (!m_inFlightKeys.contains(reqKey))
    {
        while (m_pendingJobs.size() >= kMaxPendingJobs)
        {
            const auto dropped = std::move(m_pendingJobs.front());
            m_pendingJobs.pop_front();
            m_inFlightKeys.erase(MakeRequestKey(dropped.first, dropped.second));
        }
        m_inFlightKeys.insert(reqKey);
        m_pendingJobs.emplace_back(sourcePathUtf8, clampedPx);
        m_cv.notify_one();
    }

    return nullptr;
}

int CoverCache::PumpUploads(SDL_Renderer* renderer, int maxUploadsPerFrame)
{
    if (renderer == nullptr || maxUploadsPerFrame <= 0)
    {
        return 0;
    }

    int uploadedCount = 0;
    while (uploadedCount < maxUploadsPerFrame)
    {
        DecodedThumb ready;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (renderer != m_boundRenderer)
            {
                for (auto& [key, entry] : m_gpuCache)
                {
                    SafeDestroyTexture(entry.texture);
                }
                m_gpuCache.clear();
                m_pathToKey.clear();
                m_boundRenderer = renderer;
            }

            if (m_readyUploads.empty())
            {
                break;
            }

            ready = std::move(m_readyUploads.front());
            m_readyUploads.pop_front();

            const std::string reqKey = MakeRequestKey(ready.sourcePathUtf8, ready.sizePx);
            if (auto gpuIt = m_gpuCache.find(ready.cacheKey);
                gpuIt != m_gpuCache.end() && gpuIt->second.texture != nullptr)
            {
                gpuIt->second.lastUsedTick = ++m_tickCounter;
                m_pathToKey[reqKey]        = ready.cacheKey;
                m_inFlightKeys.erase(reqKey);
                continue;
            }
        }

        const std::string reqKey = MakeRequestKey(ready.sourcePathUtf8, ready.sizePx);
        const std::size_t expectedBytes =
            static_cast<std::size_t>(ready.sizePx) * static_cast<std::size_t>(ready.sizePx) * 4ULL;

        SDL_Texture* tex = nullptr;
        if (ready.sizePx > 0 && ready.rgbaPixels.size() == expectedBytes)
        {
            tex = SDL_CreateTexture(
                renderer,
                SDL_PIXELFORMAT_RGBA32,
                SDL_TEXTUREACCESS_STATIC,
                ready.sizePx,
                ready.sizePx);
            if (tex != nullptr)
            {
                if (!SDL_UpdateTexture(tex, nullptr, ready.rgbaPixels.data(), ready.sizePx * 4))
                {
                    SDL_DestroyTexture(tex);
                    tex = nullptr;
                }
                else
                {
                    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
                    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
                }
            }
        }

        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_inFlightKeys.erase(reqKey);
            if (renderer != m_boundRenderer)
            {
                SafeDestroyTexture(tex);
                break;
            }

            if (tex == nullptr)
            {
                m_failedPaths.insert(reqKey);
                LOG_WARN("[CoverCache] 缩略图纹理创建失败 [{}]: {}", ready.sourcePathUtf8, SDL_GetError());
                continue;
            }

            auto [insIt, inserted] = m_gpuCache.emplace(
                ready.cacheKey,
                GpuThumbEntry{ tex, expectedBytes, ++m_tickCounter });
            if (!inserted)
            {
                if (insIt->second.texture != nullptr)
                {
                    SafeDestroyTexture(tex);
                }
                else
                {
                    insIt->second.texture  = tex;
                    insIt->second.byteSize = expectedBytes;
                }
                insIt->second.lastUsedTick = ++m_tickCounter;
            }
            else
            {
                ++uploadedCount;
            }

            m_pathToKey[reqKey] = ready.cacheKey;
            TrimGpuCache();
        }
    }

    return uploadedCount;
}

void CoverCache::WorkerLoop()
{
    for (;;)
    {
        std::pair<std::string, int> job;
        std::filesystem::path       cacheDirSnap;
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_cv.wait(lock, [this] {
                return m_stopping || !m_pendingJobs.empty();
            });
            if (m_stopping)
            {
                return;
            }
            job          = std::move(m_pendingJobs.front());
            m_pendingJobs.pop_front();
            cacheDirSnap = m_cacheDir;
        }

        const std::string& sourcePathUtf8 = job.first;
        const int          targetPx       = job.second;
        const std::string  reqKey         = MakeRequestKey(sourcePathUtf8, targetPx);

        const std::filesystem::path srcPath = sakura::utils::Utf8ToPath(sourcePathUtf8);
        std::error_code ec;
        if (srcPath.empty() || !std::filesystem::is_regular_file(srcPath, ec) || ec)
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_inFlightKeys.erase(reqKey);
            m_failedPaths.insert(reqKey);
            continue;
        }

        const std::uint64_t fileSize = static_cast<std::uint64_t>(std::filesystem::file_size(srcPath, ec));
        if (ec || fileSize == 0)
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_inFlightKeys.erase(reqKey);
            m_failedPaths.insert(reqKey);
            continue;
        }

        ec.clear();
        const auto ftime = std::filesystem::last_write_time(srcPath, ec);
        const std::int64_t writeTicks = ec
            ? 0
            : static_cast<std::int64_t>(ftime.time_since_epoch().count());

        CoverCacheSourceMeta meta;
        meta.normalizedPathUtf8  = sakura::utils::PathToGenericUtf8(srcPath);
        meta.fileSizeBytes       = fileSize;
        meta.lastWriteEpochTicks = writeTicks;
        meta.targetThumbPx       = targetPx;
        const std::string cacheKey = ComputeCoverCacheKey(meta);

        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_stopping)
            {
                return;
            }
            if (auto gpuIt = m_gpuCache.find(cacheKey);
                gpuIt != m_gpuCache.end() && gpuIt->second.texture != nullptr)
            {
                gpuIt->second.lastUsedTick = ++m_tickCounter;
                m_pathToKey[reqKey]        = cacheKey;
                m_inFlightKeys.erase(reqKey);
                continue;
            }
        }

        std::vector<std::uint8_t> rgbaPixels;
        std::filesystem::path     thumbDiskPath;
        if (!cacheDirSnap.empty())
        {
            thumbDiskPath = cacheDirSnap / sakura::utils::Utf8ToPath(cacheKey + ".skthumb");
            TryLoadSkThumb(thumbDiskPath, targetPx, rgbaPixels);
        }

        if (rgbaPixels.empty())
        {
            SDL_Surface* loaded = IMG_Load(sakura::utils::PathToUtf8(srcPath).c_str());
            if (loaded == nullptr)
            {
                std::string rawImgBytes;
                if (sakura::utils::ReadFileBytes(srcPath, rawImgBytes) && !rawImgBytes.empty())
                {
                    if (SDL_IOStream* io = SDL_IOFromConstMem(rawImgBytes.data(), rawImgBytes.size()))
                    {
                        loaded = IMG_Load_IO(io, true);
                    }
                }
            }

            if (loaded != nullptr)
            {
                SDL_Surface* rgbaSurf = (loaded->format == SDL_PIXELFORMAT_RGBA32)
                    ? loaded
                    : SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);

                if (rgbaSurf != nullptr && rgbaSurf->pixels != nullptr && rgbaSurf->w > 0 && rgbaSurf->h > 0)
                {
                    const int srcW       = rgbaSurf->w;
                    const int srcH       = rgbaSurf->h;
                    const int tightPitch = srcW * 4;
                    if (rgbaSurf->pitch == tightPitch)
                    {
                        rgbaPixels = DownsampleRgbaCoverSquare(
                            static_cast<const std::uint8_t*>(rgbaSurf->pixels),
                            srcW,
                            srcH,
                            targetPx);
                    }
                    else
                    {
                        std::vector<std::uint8_t> tightBuffer(
                            static_cast<std::size_t>(srcW) * static_cast<std::size_t>(srcH) * 4ULL);
                        const auto* srcBytes = static_cast<const std::uint8_t*>(rgbaSurf->pixels);
                        for (int row = 0; row < srcH; ++row)
                        {
                            std::memcpy(
                                tightBuffer.data() + static_cast<std::size_t>(row) * static_cast<std::size_t>(tightPitch),
                                srcBytes + static_cast<std::ptrdiff_t>(row) * static_cast<std::ptrdiff_t>(rgbaSurf->pitch),
                                static_cast<std::size_t>(tightPitch));
                        }
                        rgbaPixels = DownsampleRgbaCoverSquare(tightBuffer.data(), srcW, srcH, targetPx);
                    }
                }

                if (rgbaSurf != nullptr && rgbaSurf != loaded)
                {
                    SDL_DestroySurface(rgbaSurf);
                }
                SDL_DestroySurface(loaded);
            }

            if (!rgbaPixels.empty() && !thumbDiskPath.empty())
            {
                TrySaveSkThumb(thumbDiskPath, targetPx, rgbaPixels);
            }
        }

        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_stopping)
            {
                return;
            }

            if (rgbaPixels.empty())
            {
                m_inFlightKeys.erase(reqKey);
                m_failedPaths.insert(reqKey);
                LOG_WARN("[CoverCache] 封面缩略图解码失败: {}", sourcePathUtf8);
                continue;
            }

            DecodedThumb decoded;
            decoded.cacheKey       = cacheKey;
            decoded.sourcePathUtf8 = sourcePathUtf8;
            decoded.sizePx         = targetPx;
            decoded.rgbaPixels     = std::move(rgbaPixels);
            m_readyUploads.push_back(std::move(decoded));
        }
    }
}

void CoverCache::TrimGpuCache()
{
    if (m_gpuCache.empty())
    {
        return;
    }

    std::vector<CoverCacheEntryInfo> infos;
    infos.reserve(m_gpuCache.size());
    for (const auto& [key, entry] : m_gpuCache)
    {
        infos.push_back(CoverCacheEntryInfo{ key, entry.byteSize, entry.lastUsedTick });
    }

    const std::vector<std::string> victims =
        SelectCoverCacheEvictions(infos, kMaxGpuCacheEntries, kMaxGpuCacheBytes);
    if (victims.empty())
    {
        return;
    }

    const std::unordered_set<std::string> victimSet(victims.begin(), victims.end());
    for (const auto& key : victims)
    {
        if (auto it = m_gpuCache.find(key); it != m_gpuCache.end())
        {
            SafeDestroyTexture(it->second.texture);
            m_gpuCache.erase(it);
        }
    }

    for (auto it = m_pathToKey.begin(); it != m_pathToKey.end();)
    {
        if (victimSet.contains(it->second))
        {
            it = m_pathToKey.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

#endif // SAKURA_APP_TARGET

} // namespace sakura::core
