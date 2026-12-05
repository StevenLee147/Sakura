#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#ifdef SAKURA_APP_TARGET
#include <SDL3/SDL.h>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#endif

namespace sakura::core
{

struct CoverCacheSourceMeta
{
    std::string   normalizedPathUtf8;
    std::uint64_t fileSizeBytes       = 0;
    std::int64_t  lastWriteEpochTicks = 0;
    int           targetThumbPx       = 256;
};

struct CoverCacheEntryInfo
{
    std::string   key;
    std::size_t   byteSize     = 0;
    std::uint64_t lastUsedTick = 0;
};

// 确定性缩略图缓存键计算（路径 + 修改时间 + 字节大小 + 目标尺寸）
std::string ComputeCoverCacheKey(const CoverCacheSourceMeta& meta);

// 纯函数 LRU 淘汰决策（超出条目数上限或总字节预算时按最小 lastUsedTick 顺序淘汰）
std::vector<std::string> SelectCoverCacheEvictions(
    std::span<const CoverCacheEntryInfo> entries,
    std::size_t maxEntries,
    std::size_t maxTotalBytes);

// 高质量盒式区域积分 RGBA 下采样（任意源尺寸 -> dstW x dstH，中心裁剪正方形封面）
std::vector<std::uint8_t> DownsampleRgbaCoverSquare(
    const std::uint8_t* srcRgba,
    int srcW,
    int srcH,
    int dstSizePx);

#ifdef SAKURA_APP_TARGET
class CoverCache
{
public:
    static CoverCache& GetInstance();

    CoverCache(const CoverCache&) = delete;
    CoverCache& operator=(const CoverCache&) = delete;

    void Initialize(const std::filesystem::path& cacheDir);
    void Shutdown();

    // 请求后台解码并生成 256x256 缩略图；若 GPU 纹理已就绪则立即返回非空指针
    SDL_Texture* GetOrRequestThumbnail(SDL_Renderer* renderer,
                                       const std::string& sourcePathUtf8,
                                       int targetPx = 256);

    // 主线程每帧最多上传 maxUploadsPerFrame 张已解码缩略图至 GPU，消除百曲同屏卡顿
    int PumpUploads(SDL_Renderer* renderer, int maxUploadsPerFrame = 2);

    void ReleaseGpuTextures();

private:
    CoverCache() = default;
    ~CoverCache();

    struct DecodedThumb
    {
        std::string               cacheKey;
        std::string               sourcePathUtf8;
        int                       sizePx = 0;
        std::vector<std::uint8_t> rgbaPixels;
    };

    struct GpuThumbEntry
    {
        SDL_Texture*  texture      = nullptr;
        std::size_t   byteSize     = 0;
        std::uint64_t lastUsedTick = 0;
    };

    void WorkerLoop();
    void TrimGpuCache();

    std::filesystem::path m_cacheDir;
    bool                  m_initialized = false;
    bool                  m_stopping    = false;
    std::thread           m_worker;
    std::mutex            m_mutex;
    std::condition_variable m_cv;

    std::deque<std::pair<std::string, int>> m_pendingJobs;
    std::unordered_set<std::string>         m_inFlightKeys;
    std::unordered_set<std::string>         m_failedPaths;
    std::deque<DecodedThumb>                m_readyUploads;

    SDL_Renderer*                                  m_boundRenderer = nullptr;
    std::uint64_t                                  m_tickCounter   = 0;
    std::unordered_map<std::string, std::string>   m_pathToKey;
    std::unordered_map<std::string, GpuThumbEntry> m_gpuCache;
};
#endif

} // namespace sakura::core
