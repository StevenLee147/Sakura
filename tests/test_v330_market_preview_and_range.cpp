// tests/test_v330_market_preview_and_range.cpp — v3.3.0 HTTP Range resumable downloads, ETag safety, DiskLruCache & Market media 304 unit tests

#include "test_framework.h"

#include "core/auth_store.h"
#include "core/config.h"
#include "core/paths.h"
#include "core/updater.h"
#include "data/database.h"
#include "net/api_client.h"
#include "net/http_client.h"
#include "utils/archive.h"
#include "utils/file_io.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

using sakura::core::Config;
using sakura::core::Paths;
using sakura::core::StagedUpdateResult;
using sakura::core::UpdateCheckResult;
using sakura::core::UpdateInstallMode;
using sakura::core::Updater;
using sakura::data::Database;
using sakura::net::APIClient;
using sakura::net::CachedMediaResult;
using sakura::net::CancelToken;
using sakura::net::DiskLruCache;
using sakura::net::DiskLruCacheConfig;
using sakura::net::DownloadFileResumable;
using sakura::net::HttpRequest;
using sakura::net::HttpResponse;
using sakura::net::MockHttpTransport;
using sakura::net::ResumableDownloadOptions;
using sakura::net::ResumableDownloadResult;
using sakura::tests::Matchers::WithinAbs;
using sakura::utils::ComputeCrc32;
using sakura::utils::ComputeSha256Hex;
using sakura::utils::CreateZipArchive;

namespace
{

std::string ToLowerAscii(std::string_view input)
{
    std::string out(input);
    for (char& ch : out)
    {
        const auto uc = static_cast<unsigned char>(ch);
        if (uc < 128U)
            ch = static_cast<char>(std::tolower(uc));
    }
    return out;
}

std::string FindRequestHeader(const HttpRequest& req, std::string_view name)
{
    const std::string needle = ToLowerAscii(name);
    for (const auto& [k, v] : req.headers)
    {
        if (ToLowerAscii(k) == needle)
            return v;
    }
    return {};
}

fs::path Utf8ToPath(std::string_view utf8)
{
    const std::u8string u8(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size());
    return fs::path(u8);
}

std::string ReadBinaryFile(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return {};
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::string BuildDeterministicPayload(std::size_t length, std::uint32_t seed)
{
    std::string out(length, '\0');
    std::uint32_t state = seed;
    for (std::size_t i = 0; i < length; ++i)
    {
        state = state * 1664525U + 1013904223U;
        out[i] = static_cast<char>((state >> 16U) & 0xFFU);
    }
    return out;
}

std::string BuildValid1x1Png()
{
    std::string png;
    static constexpr std::array<std::uint8_t, 8> kSig = {
        0x89U, 0x50U, 0x4EU, 0x47U, 0x0DU, 0x0AU, 0x1AU, 0x0AU
    };
    png.append(reinterpret_cast<const char*>(kSig.data()), kSig.size());

    auto putBe32 = [&](std::uint32_t v) {
        png.push_back(static_cast<char>((v >> 24U) & 0xFFU));
        png.push_back(static_cast<char>((v >> 16U) & 0xFFU));
        png.push_back(static_cast<char>((v >> 8U) & 0xFFU));
        png.push_back(static_cast<char>(v & 0xFFU));
    };

    auto appendChunk = [&](const char (&type)[5], const std::uint8_t* data, std::size_t len) {
        putBe32(static_cast<std::uint32_t>(len));
        std::vector<std::uint8_t> crcBuf(4U + len);
        std::copy_n(reinterpret_cast<const std::uint8_t*>(type), 4U, crcBuf.data());
        if (len > 0U && data != nullptr)
            std::copy_n(data, len, crcBuf.data() + 4U);
        png.append(type, 4U);
        if (len > 0U && data != nullptr)
            png.append(reinterpret_cast<const char*>(data), len);
        putBe32(ComputeCrc32(crcBuf.data(), crcBuf.size()));
    };

    static constexpr std::array<std::uint8_t, 13> kIhdr = {
        0x00U, 0x00U, 0x00U, 0x01U,
        0x00U, 0x00U, 0x00U, 0x01U,
        0x08U, 0x06U, 0x00U, 0x00U, 0x00U
    };
    static constexpr std::array<std::uint8_t, 16> kIdat = {
        0x78U, 0x01U, 0x01U, 0x05U, 0x00U, 0xFAU, 0xFFU,
        0x00U, 0xFFU, 0x69U, 0xB4U, 0xFFU,
        0x07U, 0xA3U, 0x03U, 0x1CU
    };
    appendChunk("IHDR", kIhdr.data(), kIhdr.size());
    appendChunk("IDAT", kIdat.data(), kIdat.size());
    appendChunk("IEND", nullptr, 0U);
    return png;
}

std::string BuildValidMinimalWav()
{
    constexpr std::uint32_t kSamples = 2205U;
    std::string out;
    out.reserve(44U + kSamples * 2U);
    auto u16 = [&](std::uint16_t v) {
        out.push_back(static_cast<char>(v & 0xFFU));
        out.push_back(static_cast<char>((v >> 8U) & 0xFFU));
    };
    auto u32 = [&](std::uint32_t v) {
        u16(static_cast<std::uint16_t>(v & 0xFFFFU));
        u16(static_cast<std::uint16_t>((v >> 16U) & 0xFFFFU));
    };
    out.append("RIFF", 4U);
    u32(36U + kSamples * 2U);
    out.append("WAVEfmt ", 8U);
    u32(16U);
    u16(1U);
    u16(1U);
    u32(44100U);
    u32(88200U);
    u16(2U);
    u16(16U);
    out.append("data", 4U);
    u32(kSamples * 2U);
    for (std::uint32_t i = 0; i < kSamples; ++i)
    {
        const auto sample = static_cast<std::int16_t>(std::sin(static_cast<double>(i) * 0.1) * 1200.0);
        u16(static_cast<std::uint16_t>(sample));
    }
    return out;
}

class ScopedEnvVar
{
public:
    ScopedEnvVar(const char* name, const char* value)
        : m_name(name)
    {
#ifdef _WIN32
        char*       existing = nullptr;
        std::size_t len      = 0;
        if (_dupenv_s(&existing, &len, name) == 0 && existing != nullptr)
        {
            m_hadPrevious   = true;
            m_previousValue = existing;
        }
        if (existing != nullptr)
            std::free(existing);
        (void)_putenv_s(name, value != nullptr ? value : "");
#else
        if (const char* existing = std::getenv(name); existing != nullptr)
        {
            m_hadPrevious   = true;
            m_previousValue = existing;
        }
        if (value != nullptr && *value != '\0')
            (void)setenv(name, value, 1);
        else
            (void)unsetenv(name);
#endif
    }

    ~ScopedEnvVar()
    {
#ifdef _WIN32
        (void)_putenv_s(m_name.c_str(), m_hadPrevious ? m_previousValue.c_str() : "");
#else
        if (m_hadPrevious)
            (void)setenv(m_name.c_str(), m_previousValue.c_str(), 1);
        else
            (void)unsetenv(m_name.c_str());
#endif
    }

    ScopedEnvVar(const ScopedEnvVar&)            = delete;
    ScopedEnvVar& operator=(const ScopedEnvVar&) = delete;

private:
    std::string m_name;
    bool        m_hadPrevious = false;
    std::string m_previousValue;
};

struct ScopedV330TempEnv
{
    ScopedEnvVar   clearRoamingEnv{ "SAKURA_ROAMING_AUTH_PATH", nullptr };
    fs::path       dir;
    fs::path       previousUserRoot;
    std::string    previousConfigPath;
    nlohmann::json configSnapshot;

    ScopedV330TempEnv()
    {
        static std::atomic<unsigned long long> seq{ 0ULL };
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto idx   = ++seq;
        dir = fs::path(SAKURA_SOURCE_DIR) / "build" / "qa" /
              ("test_v330_" + std::to_string(stamp) + "_" + std::to_string(idx));
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir / "config", ec);
        fs::create_directories(dir / "data", ec);
        fs::create_directories(dir / "cache", ec);

        auto& cfg          = Config::GetInstance();
        previousConfigPath = cfg.GetFilePath();
        configSnapshot     = cfg.GetRoot();

        previousUserRoot = fs::path(Paths::User());
        Paths::SetUserRoot(dir);
        cfg.Load((dir / "config" / "settings.json").string());
        Database::GetInstance().Shutdown();
    }

    ~ScopedV330TempEnv()
    {
        Database::GetInstance().Shutdown();
        Paths::SetUserRoot(previousUserRoot);
        auto& cfg = Config::GetInstance();
        if (!previousConfigPath.empty())
            cfg.Load(previousConfigPath);
        cfg.Restore(configSnapshot);

        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};

} // namespace

TEST_CASE("DownloadFileResumable resumes mid-flight drop and pre-seeded .part via Range 206 + If-Range", "[net][range][v330]")
{
    ScopedV330TempEnv env;

    const std::string payload     = BuildDeterministicPayload(98304U, 0x33001122U);
    const std::string expectedSha = ComputeSha256Hex(payload);
    const std::size_t splitOffset = 40960U;

    // Case A: Mid-flight network drop (statusCode = 0 after writing splitOffset bytes) -> auto Range + If-Range -> 206
    {
        const fs::path destPath = env.dir / "downloads" / "midflight_chart.sakura";
        fs::path partPath       = destPath;
        partPath += ".part";
        fs::path metaPath       = destPath;
        metaPath += ".part.meta";

        int         callCount      = 0;
        std::string observedRange;
        std::string observedIfRange;

        MockHttpTransport transport([&](const HttpRequest& req) {
            ++callCount;
            HttpResponse res;
            if (callCount == 1)
            {
                REQUIRE(FindRequestHeader(req, "Range").empty());
                const std::vector<std::pair<std::string, std::string>> hdrs = {
                    { "Accept-Ranges", "bytes" },
                    { "ETag", "\"etag-v1\"" },
                    { "Content-Length", std::to_string(payload.size()) },
                    { "X-Sakura-Sha256", expectedSha }
                };
                REQUIRE(req.onHeaders != nullptr);
                REQUIRE(req.onChunk != nullptr);
                REQUIRE(req.onHeaders(200, hdrs));
                REQUIRE(req.onChunk(
                    reinterpret_cast<const std::uint8_t*>(payload.data()),
                    splitOffset));
                res.statusCode = 0;
                res.error      = "Simulated mid-stream TCP reset";
                return res;
            }

            observedRange   = FindRequestHeader(req, "Range");
            observedIfRange = FindRequestHeader(req, "If-Range");
            const std::size_t remLen = payload.size() - splitOffset;
            res.statusCode = 206;
            res.headers = {
                { "Accept-Ranges", "bytes" },
                { "ETag", "\"etag-v1\"" },
                { "Content-Range", "bytes " + std::to_string(splitOffset) + "-" +
                                       std::to_string(payload.size() - 1U) + "/" +
                                       std::to_string(payload.size()) },
                { "Content-Length", std::to_string(remLen) },
                { "X-Sakura-Sha256", expectedSha }
            };
            res.body = payload.substr(splitOffset);
            return res;
        });

        std::uint64_t lastDl    = 0;
        std::uint64_t lastTotal = 0;
        ResumableDownloadOptions opts;
        opts.url            = "https://cdn.sakura.test/api/v1/market/charts/midflight/download";
        opts.destPath       = destPath;
        opts.expectedSha256 = expectedSha;
        opts.maxAutoRetries = 3;
        opts.onProgress     = [&](std::uint64_t dl, std::uint64_t total) {
            lastDl    = dl;
            lastTotal = total;
        };

        const ResumableDownloadResult dl = DownloadFileResumable(transport, opts);
        REQUIRE(dl.ok);
        REQUIRE(dl.resumedFromPart);
        REQUIRE(!dl.restartedOnETagMismatch);
        REQUIRE(dl.httpStatus == 206);
        REQUIRE(dl.totalBytes == payload.size());
        REQUIRE(dl.computedSha256 == expectedSha);
        REQUIRE(dl.etag == "\"etag-v1\"");
        REQUIRE(callCount == 2);
        REQUIRE(observedRange == "bytes=" + std::to_string(splitOffset) + "-");
        REQUIRE(observedIfRange == "\"etag-v1\"");
        REQUIRE(lastDl == payload.size());
        REQUIRE(lastTotal == payload.size());
        REQUIRE(fs::is_regular_file(destPath));
        REQUIRE(!fs::exists(partPath));
        REQUIRE(!fs::exists(metaPath));
        REQUIRE(ReadBinaryFile(destPath) == payload);
    }

    // Case B: Pre-seeded .part (with trailing crash-unflushed bytes) + .part.meta -> truncates to min & resumes cleanly
    {
        const fs::path destPath = env.dir / "downloads" / "preseeded_chart.sakura";
        fs::create_directories(destPath.parent_path());
        fs::path partPath = destPath;
        partPath += ".part";
        fs::path metaPath = destPath;
        metaPath += ".part.meta";

        const std::size_t metaOffset = 32768U;
        const std::string partSeed   = payload.substr(0, metaOffset) + "CRASH_EXTRA_UNRECORDED_TAIL";
        REQUIRE(sakura::utils::AtomicWrite(partPath, partSeed));

        const std::string targetUrl = "https://cdn.sakura.test/api/v1/market/charts/preseeded/download";
        const nlohmann::json sidecar = {
            { "url", targetUrl },
            { "etag", "\"etag-v1\"" },
            { "downloaded_bytes", metaOffset },
            { "total_bytes", payload.size() },
            { "expected_sha256", expectedSha }
        };
        REQUIRE(sakura::utils::AtomicWrite(metaPath, sidecar.dump(2)));

        std::string observedRange;
        std::string observedIfRange;
        MockHttpTransport transport([&](const HttpRequest& req) {
            observedRange   = FindRequestHeader(req, "Range");
            observedIfRange = FindRequestHeader(req, "If-Range");
            HttpResponse res;
            res.statusCode = 206;
            res.headers = {
                { "ETag", "\"etag-v1\"" },
                { "Content-Range", "bytes " + std::to_string(metaOffset) + "-" +
                                       std::to_string(payload.size() - 1U) + "/" +
                                       std::to_string(payload.size()) },
                { "Content-Length", std::to_string(payload.size() - metaOffset) }
            };
            res.body = payload.substr(metaOffset);
            return res;
        });

        ResumableDownloadOptions opts;
        opts.url            = targetUrl;
        opts.destPath       = destPath;
        opts.expectedSha256 = expectedSha;

        const ResumableDownloadResult dl = DownloadFileResumable(transport, opts);
        REQUIRE(dl.ok);
        REQUIRE(dl.resumedFromPart);
        REQUIRE(!dl.restartedOnETagMismatch);
        REQUIRE(dl.httpStatus == 206);
        REQUIRE(dl.computedSha256 == expectedSha);
        REQUIRE(observedRange == "bytes=" + std::to_string(metaOffset) + "-");
        REQUIRE(observedIfRange == "\"etag-v1\"");
        REQUIRE(ReadBinaryFile(destPath) == payload);
        REQUIRE(!fs::exists(partPath));
        REQUIRE(!fs::exists(metaPath));
    }
}

TEST_CASE("DownloadFileResumable ETag mismatch discards stale .part and restarts cleanly", "[net][range][etag][v330]")
{
    ScopedV330TempEnv env;

    const std::string newPayload = BuildDeterministicPayload(49152U, 0x3300CAFEU);
    const std::string newSha     = ComputeSha256Hex(newPayload);
    const std::string stalePart  = std::string(8192U, 'X');

    // Case A: Server honors If-Range mismatch per RFC 9110 by returning 200 OK with full updated payload
    {
        const fs::path destPath = env.dir / "etag_200" / "updated_chart.sakura";
        fs::create_directories(destPath.parent_path());
        fs::path partPath = destPath;
        partPath += ".part";
        fs::path metaPath = destPath;
        metaPath += ".part.meta";

        const std::string url = "https://cdn.sakura.test/api/v1/market/charts/etag200/download";
        REQUIRE(sakura::utils::AtomicWrite(partPath, stalePart));
        REQUIRE(sakura::utils::AtomicWrite(metaPath, nlohmann::json({
            { "url", url },
            { "etag", "\"etag-old\"" },
            { "downloaded_bytes", stalePart.size() },
            { "total_bytes", 32768U },
            { "expected_sha256", "" }
        }).dump(2)));

        std::string observedRange;
        std::string observedIfRange;
        MockHttpTransport transport([&](const HttpRequest& req) {
            observedRange   = FindRequestHeader(req, "Range");
            observedIfRange = FindRequestHeader(req, "If-Range");
            HttpResponse res;
            res.statusCode = 200;
            res.headers = {
                { "ETag", "\"etag-new\"" },
                { "Content-Length", std::to_string(newPayload.size()) },
                { "X-Sakura-Sha256", newSha }
            };
            res.body = newPayload;
            return res;
        });

        ResumableDownloadOptions opts;
        opts.url            = url;
        opts.destPath       = destPath;
        opts.expectedSha256 = newSha;

        const ResumableDownloadResult dl = DownloadFileResumable(transport, opts);
        REQUIRE(dl.ok);
        REQUIRE(!dl.resumedFromPart);
        REQUIRE(dl.restartedOnETagMismatch);
        REQUIRE(dl.httpStatus == 200);
        REQUIRE(dl.etag == "\"etag-new\"");
        REQUIRE(dl.computedSha256 == newSha);
        REQUIRE(observedRange == "bytes=" + std::to_string(stalePart.size()) + "-");
        REQUIRE(observedIfRange == "\"etag-old\"");
        REQUIRE(ReadBinaryFile(destPath) == newPayload);
        REQUIRE(!fs::exists(partPath));
        REQUIRE(!fs::exists(metaPath));
    }

    // Case B: Non-compliant origin returns 206 Partial Content with mismatched "etag-new" -> aborts & restarts from 0
    {
        const fs::path destPath = env.dir / "etag_206" / "updated_chart.sakura";
        fs::create_directories(destPath.parent_path());
        fs::path partPath = destPath;
        partPath += ".part";
        fs::path metaPath = destPath;
        metaPath += ".part.meta";

        const std::string url = "https://cdn.sakura.test/api/v1/market/charts/etag206/download";
        REQUIRE(sakura::utils::AtomicWrite(partPath, stalePart));
        REQUIRE(sakura::utils::AtomicWrite(metaPath, nlohmann::json({
            { "url", url },
            { "etag", "\"etag-old\"" },
            { "downloaded_bytes", stalePart.size() },
            { "total_bytes", newPayload.size() },
            { "expected_sha256", "" }
        }).dump(2)));

        int callCount = 0;
        MockHttpTransport transport([&](const HttpRequest& req) {
            ++callCount;
            HttpResponse res;
            if (callCount == 1)
            {
                REQUIRE(FindRequestHeader(req, "Range") == "bytes=" + std::to_string(stalePart.size()) + "-");
                REQUIRE(FindRequestHeader(req, "If-Range") == "\"etag-old\"");
                res.statusCode = 206;
                res.headers = {
                    { "ETag", "\"etag-new\"" },
                    { "Content-Range", "bytes " + std::to_string(stalePart.size()) + "-" +
                                           std::to_string(newPayload.size() - 1U) + "/" +
                                           std::to_string(newPayload.size()) },
                    { "Content-Length", std::to_string(newPayload.size() - stalePart.size()) },
                    { "X-Sakura-Sha256", newSha }
                };
                res.body = newPayload.substr(stalePart.size());
                return res;
            }

            REQUIRE(FindRequestHeader(req, "Range").empty());
            res.statusCode = 200;
            res.headers = {
                { "ETag", "\"etag-new\"" },
                { "Content-Length", std::to_string(newPayload.size()) },
                { "X-Sakura-Sha256", newSha }
            };
            res.body = newPayload;
            return res;
        });

        ResumableDownloadOptions opts;
        opts.url            = url;
        opts.destPath       = destPath;
        opts.expectedSha256 = newSha;

        const ResumableDownloadResult dl = DownloadFileResumable(transport, opts);
        REQUIRE(dl.ok);
        REQUIRE(!dl.resumedFromPart);
        REQUIRE(dl.restartedOnETagMismatch);
        REQUIRE(callCount == 2);
        REQUIRE(dl.computedSha256 == newSha);
        REQUIRE(ReadBinaryFile(destPath) == newPayload);
        REQUIRE(!fs::exists(partPath));
        REQUIRE(!fs::exists(metaPath));
    }
}

TEST_CASE("DownloadFileResumable rejects corrupted payload on SHA-256 check and deletes .part + .part.meta", "[net][sha256][v330]")
{
    ScopedV330TempEnv env;

    const std::string cleanPayload = BuildDeterministicPayload(24576U, 0x3300BEEFU);
    const std::string expectedSha  = ComputeSha256Hex(cleanPayload);
    std::string       corruptBytes = cleanPayload;
    corruptBytes[corruptBytes.size() / 2U] ^= static_cast<char>(0x5AU);

    const fs::path destPath = env.dir / "corrupt" / "tampered_chart.sakura";
    fs::create_directories(destPath.parent_path());
    fs::path partPath = destPath;
    partPath += ".part";
    fs::path metaPath = destPath;
    metaPath += ".part.meta";

    const std::size_t seedOffset = 8192U;
    const std::string url        = "https://cdn.sakura.test/api/v1/market/charts/tampered/download";
    REQUIRE(sakura::utils::AtomicWrite(partPath, corruptBytes.substr(0, seedOffset)));
    REQUIRE(sakura::utils::AtomicWrite(metaPath, nlohmann::json({
        { "url", url },
        { "etag", "\"etag-corrupt\"" },
        { "downloaded_bytes", seedOffset },
        { "total_bytes", corruptBytes.size() },
        { "expected_sha256", expectedSha }
    }).dump(2)));

    MockHttpTransport transport([&](const HttpRequest&) {
        HttpResponse res;
        res.statusCode = 206;
        res.headers = {
            { "ETag", "\"etag-corrupt\"" },
            { "Content-Range", "bytes " + std::to_string(seedOffset) + "-" +
                                   std::to_string(corruptBytes.size() - 1U) + "/" +
                                   std::to_string(corruptBytes.size()) },
            { "Content-Length", std::to_string(corruptBytes.size() - seedOffset) },
            { "X-Sakura-Sha256", expectedSha }
        };
        res.body = corruptBytes.substr(seedOffset);
        return res;
    });

    ResumableDownloadOptions opts;
    opts.url            = url;
    opts.destPath       = destPath;
    opts.expectedSha256 = expectedSha;

    const ResumableDownloadResult dl = DownloadFileResumable(transport, opts);
    REQUIRE(!dl.ok);
    REQUIRE(dl.computedSha256 == ComputeSha256Hex(corruptBytes));
    REQUIRE(dl.computedSha256 != expectedSha);
    REQUIRE(!dl.error.empty());
    REQUIRE(!fs::exists(destPath));
    REQUIRE(!fs::exists(partPath));
    REQUIRE(!fs::exists(metaPath));
}

TEST_CASE("DiskLruCache evicts by entry-count & total-bytes LRU order and APIClient media fetchers honor ETag 304", "[net][lru][market][v330]")
{
    ScopedV330TempEnv env;

    // 1. Entry-count LRU eviction + index persistence
    {
        DiskLruCacheConfig countCfg;
        countCfg.cacheDir      = env.dir / "lru_count_test";
        countCfg.maxEntries    = 3;
        countCfg.maxTotalBytes = 1024ULL * 1024ULL;

        const std::string blobA(120U, 'A');
        const std::string blobB(140U, 'B');
        const std::string blobC(160U, 'C');
        const std::string blobD(180U, 'D');

        fs::path evictedPathB;
        {
            DiskLruCache cache(countCfg);
            const auto entA = cache.PutBytes("chart_a", ".png", blobA.data(), blobA.size(), "\"ea\"", "image/png");
            const auto entB = cache.PutBytes("chart_b", ".png", blobB.data(), blobB.size(), "\"eb\"", "image/png");
            const auto entC = cache.PutBytes("chart_c", ".png", blobC.data(), blobC.size(), "\"ec\"", "image/png");
            REQUIRE(entA.has_value());
            REQUIRE(entB.has_value());
            REQUIRE(entC.has_value());
            evictedPathB = entB->filePath;
            REQUIRE(cache.EntryCount() == 3U);
            REQUIRE(cache.TotalBytes() == 420ULL);

            // Touch chart_a so LRU order from oldest to newest becomes: chart_b -> chart_c -> chart_a
            const auto touchedA = cache.LookupAndTouch("chart_a");
            REQUIRE(touchedA.has_value());

            const auto entD = cache.PutBytes("chart_d", ".png", blobD.data(), blobD.size(), "\"ed\"", "image/png");
            REQUIRE(entD.has_value());
            REQUIRE(cache.EntryCount() == 3U);
            REQUIRE(!cache.LookupAndTouch("chart_b").has_value());
            REQUIRE(!fs::exists(evictedPathB));
            REQUIRE(cache.LookupAndTouch("chart_a").has_value());
            REQUIRE(cache.LookupAndTouch("chart_c").has_value());
            REQUIRE(cache.LookupAndTouch("chart_d").has_value());
        }

        // Reload index from disk and verify survivors & metadata
        DiskLruCache reloaded(countCfg);
        REQUIRE(reloaded.EntryCount() == 3U);
        const auto checkD = reloaded.LookupAndTouch("chart_d");
        REQUIRE(checkD.has_value());
        REQUIRE(checkD->etag == "\"ed\"");
        REQUIRE(checkD->mimeType == "image/png");
        REQUIRE(ReadBinaryFile(checkD->filePath) == blobD);
    }

    // 2. Total-bytes LRU eviction
    {
        DiskLruCacheConfig bytesCfg;
        bytesCfg.cacheDir      = env.dir / "lru_bytes_test";
        bytesCfg.maxEntries    = 16;
        bytesCfg.maxTotalBytes = 1000ULL;

        DiskLruCache cache(bytesCfg);
        const std::string p1(400U, '1');
        const std::string p2(400U, '2');
        const std::string p3(450U, '3');
        const std::string p4(700U, '4');

        const auto e1 = cache.PutBytes("prev_1", ".ogg", p1.data(), p1.size(), "\"p1\"", "audio/ogg");
        const auto e2 = cache.PutBytes("prev_2", ".ogg", p2.data(), p2.size(), "\"p2\"", "audio/ogg");
        REQUIRE(e1.has_value() && e2.has_value());
        REQUIRE(cache.TotalBytes() == 800ULL);

        // Touch prev_1 so prev_2 is oldest; inserting 450B exceeds 1000B -> evicts prev_2 (leaves 850B)
        REQUIRE(cache.LookupAndTouch("prev_1").has_value());
        const auto e3 = cache.PutBytes("prev_3", ".ogg", p3.data(), p3.size(), "\"p3\"", "audio/ogg");
        REQUIRE(e3.has_value());
        REQUIRE(cache.EntryCount() == 2U);
        REQUIRE(cache.TotalBytes() == 850ULL);
        REQUIRE(!cache.LookupAndTouch("prev_2").has_value());
        REQUIRE(!fs::exists(e2->filePath));
        REQUIRE(cache.LookupAndTouch("prev_1").has_value());
        REQUIRE(cache.LookupAndTouch("prev_3").has_value());

        // Inserting 700B requires evicting both prev_1 and prev_3 to stay <= 1000B
        const auto e4 = cache.PutBytes("prev_4", ".ogg", p4.data(), p4.size(), "\"p4\"", "audio/ogg");
        REQUIRE(e4.has_value());
        REQUIRE(cache.EntryCount() == 1U);
        REQUIRE(cache.TotalBytes() == 700ULL);
        REQUIRE(!cache.LookupAndTouch("prev_1").has_value());
        REQUIRE(!cache.LookupAndTouch("prev_3").has_value());
        REQUIRE(cache.LookupAndTouch("prev_4").has_value());
    }

    // 3. APIClient::FetchMarketChartCover & FetchMarketChartPreview If-None-Match -> 304 Not Modified
    {
        const std::string pngBytes = BuildValid1x1Png();
        const std::string wavBytes = BuildValidMinimalWav();
        int               coverCalls       = 0;
        int               previewCalls     = 0;
        std::string       lastCoverInm;
        std::string       lastPreviewInm;

        auto mock = std::make_shared<MockHttpTransport>([&](const HttpRequest& req) {
            HttpResponse res;
            if (req.url.ends_with("/api/v1/market/charts/mkt_sakura_330/cover"))
            {
                ++coverCalls;
                lastCoverInm = FindRequestHeader(req, "If-None-Match");
                if (lastCoverInm == "\"cover-etag-330\"")
                {
                    res.statusCode = 304;
                    res.headers.emplace_back("ETag", "\"cover-etag-330\"");
                    return res;
                }
                res.statusCode = 200;
                res.headers.emplace_back("Content-Type", "image/png");
                res.headers.emplace_back("ETag", "\"cover-etag-330\"");
                res.body = pngBytes;
                return res;
            }
            if (req.url.ends_with("/api/v1/market/charts/mkt_sakura_330/preview"))
            {
                ++previewCalls;
                lastPreviewInm = FindRequestHeader(req, "If-None-Match");
                if (lastPreviewInm == "\"preview-etag-330\"")
                {
                    res.statusCode = 304;
                    res.headers.emplace_back("ETag", "\"preview-etag-330\"");
                    return res;
                }
                res.statusCode = 200;
                res.headers.emplace_back("Content-Type", "audio/wav");
                res.headers.emplace_back("ETag", "\"preview-etag-330\"");
                res.body = wavBytes;
                return res;
            }
            res.statusCode = 404;
            return res;
        });

        APIClient client(
            mock,
            (env.dir / "data" / "queue_330.json").string(),
            (env.dir / "config" / "auth_330.json").string());
        client.GetAuthStore().SetRoamingSyncEnabled(false);
        client.SetServerUrl("http://127.0.0.1:233");

        const CachedMediaResult cov1 = client.FetchMarketChartCover("mkt_sakura_330");
        REQUIRE(cov1.success);
        REQUIRE(!cov1.notModified);
        REQUIRE(!cov1.fromCache);
        REQUIRE(cov1.mimeType == "image/png");
        REQUIRE(cov1.etag == "\"cover-etag-330\"");
        REQUIRE(coverCalls == 1);
        REQUIRE(lastCoverInm.empty());
        REQUIRE(fs::is_regular_file(Utf8ToPath(cov1.localPath)));
        REQUIRE(ReadBinaryFile(Utf8ToPath(cov1.localPath)) == pngBytes);

        const CachedMediaResult cov2 = client.FetchMarketChartCover("mkt_sakura_330");
        REQUIRE(cov2.success);
        REQUIRE(cov2.notModified);
        REQUIRE(cov2.fromCache);
        REQUIRE(cov2.localPath == cov1.localPath);
        REQUIRE(coverCalls == 2);
        REQUIRE(lastCoverInm == "\"cover-etag-330\"");

        const CachedMediaResult prev1 = client.FetchMarketChartPreview("mkt_sakura_330");
        REQUIRE(prev1.success);
        REQUIRE(!prev1.notModified);
        REQUIRE(!prev1.fromCache);
        REQUIRE(prev1.mimeType == "audio/wav");
        REQUIRE(prev1.etag == "\"preview-etag-330\"");
        REQUIRE(previewCalls == 1);
        REQUIRE(lastPreviewInm.empty());
        REQUIRE(fs::is_regular_file(Utf8ToPath(prev1.localPath)));
        REQUIRE(ReadBinaryFile(Utf8ToPath(prev1.localPath)) == wavBytes);

        const CachedMediaResult prev2 = client.FetchMarketChartPreview("mkt_sakura_330");
        REQUIRE(prev2.success);
        REQUIRE(prev2.notModified);
        REQUIRE(prev2.fromCache);
        REQUIRE(prev2.localPath == prev1.localPath);
        REQUIRE(previewCalls == 2);
        REQUIRE(lastPreviewInm == "\"preview-etag-330\"");

        client.Shutdown();
    }
}

TEST_CASE("Updater::DownloadAndStageUpdate resumes multi-part portable .zip staging via MockHttpTransport 206", "[updater][range][v330]")
{
    ScopedV330TempEnv env;

    const fs::path zipSrcRoot = env.dir / "updater_zip_src";
    const fs::path innerRoot  = zipSrcRoot / "Sakura-v3.3.0-windows-x64";
    fs::create_directories(innerRoot);
    REQUIRE(sakura::utils::AtomicWrite(
        innerRoot / "Sakura.exe",
        "MZ-SAKURA-PORTABLE-V330-" + BuildDeterministicPayload(32768U, 0x33007777U)));
    REQUIRE(sakura::utils::AtomicWrite(
        innerRoot / "VERSION.json",
        R"({"version":"3.3.0","channel":"stable"})"));

    const fs::path zipArchivePath = env.dir / "Sakura-v3.3.0-win64.zip";
    REQUIRE(CreateZipArchive(zipSrcRoot, zipArchivePath));
    const std::string zipBinary     = ReadBinaryFile(zipArchivePath);
    REQUIRE(zipBinary.size() > 16384U);
    const std::string realZipSha256 = ComputeSha256Hex(zipBinary);
    const std::size_t splitPos      = zipBinary.size() / 2U;

    UpdateCheckResult check;
    check.checked         = true;
    check.ok              = true;
    check.hasUpdate       = true;
    check.currentVer      = "v3.2.0";
    check.latestVer       = "v3.3.0";
    check.portableZipUrl  = "https://updates.sakura.test/v3.3.0/Sakura-v3.3.0-win64.zip";
    check.installerExeUrl = "https://updates.sakura.test/v3.3.0/Sakura-v3.3.0-win64-setup.exe";
    check.sha256SumsUrl   = "https://updates.sakura.test/v3.3.0/Sakura-v3.3.0-SHA256SUMS.txt";
    check.downloadUrl     = check.portableZipUrl;

    const std::string sumsBody = realZipSha256 + " *Sakura-v3.3.0-win64.zip\r\n";
    const fs::path appDir      = env.dir / "live_app_v330";
    const fs::path stagingDir  = env.dir / "staging_v330";
    fs::create_directories(appDir);

    // Invocation 1: cancelled mid-download after writing splitPos bytes -> leaves .part + .part.meta in stagingDir
    auto cancelToken = std::make_shared<CancelToken>();
    int  zipAttempts = 0;
    std::string observedResumeRange;
    std::string observedResumeIfRange;

    auto transport = std::make_shared<MockHttpTransport>([&](const HttpRequest& req) {
        HttpResponse res;
        if (req.url == check.sha256SumsUrl)
        {
            res.statusCode = 200;
            res.body       = sumsBody;
            return res;
        }
        if (req.url == check.portableZipUrl)
        {
            ++zipAttempts;
            if (zipAttempts == 1)
            {
                REQUIRE(FindRequestHeader(req, "Range").empty());
                const std::vector<std::pair<std::string, std::string>> hdrs = {
                    { "Accept-Ranges", "bytes" },
                    { "ETag", "\"updater-v330-etag\"" },
                    { "Content-Length", std::to_string(zipBinary.size()) }
                };
                REQUIRE(req.onHeaders != nullptr);
                REQUIRE(req.onChunk != nullptr);
                REQUIRE(req.onHeaders(200, hdrs));
                REQUIRE(req.onChunk(
                    reinterpret_cast<const std::uint8_t*>(zipBinary.data()),
                    splitPos));
                cancelToken->Cancel();
                res.cancelled  = true;
                res.statusCode = 0;
                return res;
            }

            observedResumeRange   = FindRequestHeader(req, "Range");
            observedResumeIfRange = FindRequestHeader(req, "If-Range");
            res.statusCode = 206;
            res.headers = {
                { "Accept-Ranges", "bytes" },
                { "ETag", "\"updater-v330-etag\"" },
                { "Content-Range", "bytes " + std::to_string(splitPos) + "-" +
                                       std::to_string(zipBinary.size() - 1U) + "/" +
                                       std::to_string(zipBinary.size()) },
                { "Content-Length", std::to_string(zipBinary.size() - splitPos) }
            };
            res.body = zipBinary.substr(splitPos);
            return res;
        }
        res.statusCode = 404;
        return res;
    });

    const StagedUpdateResult interrupted = Updater::GetInstance().DownloadAndStageUpdate(
        check,
        UpdateInstallMode::Portable,
        appDir,
        stagingDir,
        transport,
        {},
        4321U,
        cancelToken);
    REQUIRE(!interrupted.ok);
    REQUIRE(fs::is_regular_file(stagingDir / "Sakura-v3.3.0-win64.zip.part"));
    REQUIRE(fs::is_regular_file(stagingDir / "Sakura-v3.3.0-win64.zip.part.meta"));

    // Invocation 2: resumes existing .part + .part.meta in stagingDir via HTTP 206 Partial Content
    float maxProgress  = 0.0f;
    float lastProgress = 0.0f;
    const StagedUpdateResult resumed = Updater::GetInstance().DownloadAndStageUpdate(
        check,
        UpdateInstallMode::Portable,
        appDir,
        stagingDir,
        transport,
        [&](float p) {
            maxProgress  = std::max(maxProgress, p);
            lastProgress = p;
        },
        4321U);

    REQUIRE(resumed.ok);
    REQUIRE(resumed.resumedFromPart);
    REQUIRE(!resumed.restartedOnETagMismatch);
    REQUIRE(resumed.sha256Verified);
    REQUIRE(resumed.sha256Hex == realZipSha256);
    REQUIRE(zipAttempts == 2);
    REQUIRE(observedResumeRange == "bytes=" + std::to_string(splitPos) + "-");
    REQUIRE(observedResumeIfRange == "\"updater-v330-etag\"");
    REQUIRE_THAT(maxProgress, WithinAbs(1.0, 1e-4));
    REQUIRE_THAT(lastProgress, WithinAbs(1.0, 1e-4));
    REQUIRE(fs::is_regular_file(fs::path(resumed.payloadPath) / "Sakura.exe"));
    REQUIRE(fs::is_regular_file(fs::path(resumed.payloadPath) / "VERSION.json"));
    REQUIRE(!fs::exists(stagingDir / "Sakura-v3.3.0-win64.zip.part"));
    REQUIRE(!fs::exists(stagingDir / "Sakura-v3.3.0-win64.zip.part.meta"));
}
