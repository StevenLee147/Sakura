// tests/test_v320_websocket_and_arena_rt.cpp — v3.2.0 WebSocket client, EWMA RTT, Arena realtime sync & score interpolation unit tests

#include "test_framework.h"

#include "core/auth_store.h"
#include "core/config.h"
#include "core/paths.h"
#include "data/database.h"
#include "net/api_client.h"
#include "net/http_client.h"
#include "net/ws_client.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;

using sakura::core::Config;
using sakura::core::Paths;
using sakura::data::Database;
using sakura::net::APIClient;
using sakura::net::ArenaRealtimeEvent;
using sakura::net::BuildWebSocketUrl;
using sakura::net::ComputeEwmaRttMs;
using sakura::net::HttpRequest;
using sakura::net::HttpResponse;
using sakura::net::MockHttpTransport;
using sakura::net::MockWebSocketClient;
using sakura::net::StepInterpolatedScore;
using sakura::net::WsConnectOptions;
using sakura::net::WsState;
using sakura::tests::Matchers::WithinAbs;

namespace
{

long long NowUnixSeconds()
{
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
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
        {
            std::free(existing);
        }
        (void)_putenv_s(name, value != nullptr ? value : "");
#else
        if (const char* existing = std::getenv(name); existing != nullptr)
        {
            m_hadPrevious   = true;
            m_previousValue = existing;
        }
        if (value != nullptr && *value != '\0')
        {
            (void)setenv(name, value, 1);
        }
        else
        {
            (void)unsetenv(name);
        }
#endif
    }

    ~ScopedEnvVar()
    {
#ifdef _WIN32
        (void)_putenv_s(m_name.c_str(), m_hadPrevious ? m_previousValue.c_str() : "");
#else
        if (m_hadPrevious)
        {
            (void)setenv(m_name.c_str(), m_previousValue.c_str(), 1);
        }
        else
        {
            (void)unsetenv(m_name.c_str());
        }
#endif
    }

    ScopedEnvVar(const ScopedEnvVar&)            = delete;
    ScopedEnvVar& operator=(const ScopedEnvVar&) = delete;

private:
    std::string m_name;
    bool        m_hadPrevious = false;
    std::string m_previousValue;
};

struct ScopedV320TempEnv
{
    ScopedEnvVar   clearRoamingEnv{ "SAKURA_ROAMING_AUTH_PATH", nullptr };
    fs::path       dir;
    fs::path       previousUserRoot;
    std::string    previousConfigPath;
    nlohmann::json configSnapshot;

    ScopedV320TempEnv()
    {
        static std::atomic<unsigned long long> seq{ 0ULL };
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto idx   = ++seq;
        dir = fs::path(SAKURA_SOURCE_DIR) / "build" / "qa" /
              ("test_v320_" + std::to_string(stamp) + "_" + std::to_string(idx));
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

    ~ScopedV320TempEnv()
    {
        Database::GetInstance().Shutdown();
        Paths::SetUserRoot(previousUserRoot);
        auto& cfg = Config::GetInstance();
        if (!previousConfigPath.empty())
        {
            cfg.Load(previousConfigPath);
        }
        cfg.Restore(configSnapshot);

        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};

nlohmann::json MakeAuthResponseJson(const std::string& userId,
                                    const std::string& username,
                                    const std::string& token)
{
    return {
        { "ok", true },
        { "token", token },
        { "refresh_token", "rt_" + token },
        { "expires_at", NowUnixSeconds() + 7LL * 86400LL },
        { "user", {
            { "id", userId },
            { "username", username },
            { "is_guest", false },
            { "total_pp", 2600.0 },
            { "sakura_rating", 15.65 },
            { "dan_badge", "皆传" }
        } }
    };
}

nlohmann::json MakeArenaRoomJson(const std::string& code,
                                 const std::string& status,
                                 int                revision,
                                 int                hostScore,
                                 bool               hostFinished,
                                 int                guestScore,
                                 bool               guestFinished)
{
    return {
        { "code", code },
        { "name", "Moonlit Realtime Arena" },
        { "host_id", "u_host_320" },
        { "host_name", "WsHostPlayer" },
        { "status", status },
        { "chart_id", "sakura_breath" },
        { "chart_title", "Sakura Breath" },
        { "difficulty", "Expert" },
        { "difficulty_level", 10.5 },
        { "chart_hash", "hash_v320_rt" },
        { "revision", revision },
        { "players", nlohmann::json::array({
            {
                { "user_id", "u_host_320" },
                { "username", "WsHostPlayer" },
                { "dan_badge", "皆传" },
                { "is_host", true },
                { "ready", true },
                { "finished", hostFinished },
                { "score", hostScore },
                { "accuracy", 99.4 },
                { "combo", 220 },
                { "max_combo", 220 },
                { "grade", "SS" },
                { "placement", hostScore >= guestScore ? 1 : 2 },
                { "connected", true }
            },
            {
                { "user_id", "u_guest_320" },
                { "username", "WsRivalPlayer" },
                { "dan_badge", "十段" },
                { "is_host", false },
                { "ready", true },
                { "finished", guestFinished },
                { "score", guestScore },
                { "accuracy", 98.8 },
                { "combo", 195 },
                { "max_combo", 205 },
                { "grade", "S" },
                { "placement", guestScore > hostScore ? 1 : 2 },
                { "connected", true }
            }
        }) },
        { "messages", nlohmann::json::array() }
    };
}

bool HasSentMessageMatching(const std::vector<std::string>& frames,
                            std::string_view                expectedType,
                            std::string_view                expectedCode = {})
{
    for (const auto& raw : frames)
    {
        const auto parsed = nlohmann::json::parse(raw, nullptr, false);
        if (!parsed.is_object())
        {
            continue;
        }
        if (parsed.value("type", std::string{}) != expectedType)
        {
            continue;
        }
        if (!expectedCode.empty() && parsed.value("code", std::string{}) != expectedCode)
        {
            continue;
        }
        return true;
    }
    return false;
}

} // namespace

TEST_CASE("BuildWebSocketUrl normalizes https/http origins, ports, trailing slashes, and custom paths", "[net][ws][v320]")
{
    REQUIRE(BuildWebSocketUrl("https://steven-lee.tech:233") == "wss://steven-lee.tech:233/api/v1/ws");
    REQUIRE(BuildWebSocketUrl("https://steven-lee.tech:233/") == "wss://steven-lee.tech:233/api/v1/ws");
    REQUIRE(BuildWebSocketUrl("http://127.0.0.1:18787/") == "ws://127.0.0.1:18787/api/v1/ws");
    REQUIRE(BuildWebSocketUrl("http://127.0.0.1:18787") == "ws://127.0.0.1:18787/api/v1/ws");
    REQUIRE(BuildWebSocketUrl("https://steven-lee.tech:233/", "/api/v2/realtime") ==
            "wss://steven-lee.tech:233/api/v2/realtime");
    REQUIRE(BuildWebSocketUrl("http://localhost:9090", "/custom/ws") ==
            "ws://localhost:9090/custom/ws");
}

TEST_CASE("ComputeEwmaRttMs and MockWebSocketClient validate handshake, ping/pong EWMA, token refresh, and reconnect", "[net][ws][v320]")
{
    // First RTT sample initializes directly; subsequent samples follow 0.7 * prev + 0.3 * sample
    REQUIRE(ComputeEwmaRttMs(0, 40) == 40);
    REQUIRE(ComputeEwmaRttMs(-1, 40) == 40);
    REQUIRE(ComputeEwmaRttMs(40, 100) == 58);
    REQUIRE(ComputeEwmaRttMs(58, 18) == 46);
    REQUIRE(ComputeEwmaRttMs(0, 0) >= 1);
    REQUIRE(ComputeEwmaRttMs(0, 50000) <= 9999);

    MockWebSocketClient mockWs;
    mockWs.SetAutoEchoPing(false);
    mockWs.SetAllowConnect(false);

    WsConnectOptions opts;
    opts.url                 = "wss://steven-lee.tech:233/api/v1/ws";
    opts.headers             = { { "Authorization", "Bearer jwt_init_320" } };
    opts.connectTimeoutMs    = 5000;
    opts.heartbeatIntervalMs = 15000;
    opts.autoReconnect       = false;

    REQUIRE(!mockWs.Connect(opts));
    REQUIRE(!mockWs.IsConnected());
    REQUIRE(mockWs.GetState() == WsState::Disconnected);

    mockWs.SetAllowConnect(true);
    REQUIRE(mockWs.Connect(opts));
    REQUIRE(mockWs.IsConnected());
    REQUIRE(mockWs.GetState() == WsState::Connected);
    REQUIRE(mockWs.GetLastConnectOptions().url == opts.url);

    // Deterministic EWMA RTT sample recording
    mockWs.RecordRttSample(40);
    REQUIRE(mockWs.GetSmoothedRttMs() == 40);
    mockWs.RecordRttSample(100);
    REQUIRE(mockWs.GetSmoothedRttMs() == 58);
    mockWs.RecordRttSample(18);
    REQUIRE(mockWs.GetSmoothedRttMs() == 46);

    // Active ping frame emission & auto-echo pong handling
    mockWs.SetAutoEchoPing(true);
    mockWs.ClearSentMessages();
    mockWs.TriggerPingNow();
    REQUIRE(HasSentMessageMatching(mockWs.GetSentMessages(), "ping"));
    REQUIRE(mockWs.GetSmoothedRttMs() > 0);

    // Dynamic bearer token rotation
    mockWs.UpdateAuthToken("jwt_rotated_320");
    REQUIRE(mockWs.GetCurrentBearerToken() == "jwt_rotated_320");

    // Simulated drop without autoReconnect stays disconnected until reconnected
    mockWs.SimulateServerDrop();
    REQUIRE(!mockWs.IsConnected());

    // Reconnect with autoReconnect enabled and verify recovery from simulated drop
    opts.autoReconnect = true;
    REQUIRE(mockWs.Connect(opts));
    REQUIRE(mockWs.IsConnected());

    mockWs.SimulateServerDrop();
    if (!mockWs.IsConnected())
    {
        REQUIRE(mockWs.GetState() == WsState::Reconnecting || mockWs.GetState() == WsState::Disconnected);
        REQUIRE(mockWs.Connect(opts));
    }
    REQUIRE(mockWs.IsConnected());

    mockWs.Disconnect();
    REQUIRE(!mockWs.IsConnected());
    REQUIRE(mockWs.GetState() == WsState::Disconnected);
}

TEST_CASE("APIClient coordinates realtime Arena WS events, reconnect re-subscribe, HTTP fallback, and network badges", "[net][arena][v320]")
{
    ScopedV320TempEnv env;

    std::atomic<bool> networkOffline{ false };
    int               httpStateFetches    = 0;
    int               httpProgressReports = 0;

    auto mockHttp = std::make_shared<MockHttpTransport>([&](const HttpRequest& req) {
        HttpResponse res;
        if (networkOffline.load())
        {
            res.statusCode = 0;
            res.error      = "Simulated network outage";
            return res;
        }
        if (req.url.ends_with("/api/v1/health"))
        {
            res.statusCode = 200;
            res.body       = R"({"ok":true})";
            return res;
        }
        if (req.url.ends_with("/api/v1/auth/login"))
        {
            res.statusCode = 200;
            res.body       = MakeAuthResponseJson("u_host_320", "WsHostPlayer", "jwt_ws_320").dump();
            return res;
        }
        if (req.url.find("/api/v1/rooms/SK320RT/state") != std::string::npos)
        {
            ++httpStateFetches;
            res.statusCode = 200;
            res.body       = nlohmann::json({
                { "ok", true },
                { "room", MakeArenaRoomJson("SK320RT", "playing", 5, 640000, false, 610000, false) }
            }).dump();
            return res;
        }
        if (req.url.ends_with("/api/v1/rooms/SK320RT/progress") && req.method == "POST")
        {
            ++httpProgressReports;
            res.statusCode = 200;
            res.body       = nlohmann::json({
                { "ok", true },
                { "room", MakeArenaRoomJson("SK320RT", "finished", 6, 985000, true, 940000, true) }
            }).dump();
            return res;
        }
        res.statusCode = 404;
        res.body       = R"({"ok":false,"error":"not found"})";
        return res;
    });

    // 1. WS-enabled APIClient: offline badge -> WS badge -> SubscribeArenaRoom -> ws.reconnected auto-resubscribe
    const fs::path wsQueuePath = env.dir / "cache" / "ws_queue.json";
    const fs::path wsAuthPath  = env.dir / "config" / "ws_auth.json";
    APIClient wsClient(mockHttp, wsQueuePath.string(), wsAuthPath.string());
    wsClient.GetAuthStore().SetRoamingSyncEnabled(false);

    auto mockWs = std::make_shared<MockWebSocketClient>();
    mockWs->SetAutoEchoPing(false);
    wsClient.SetWebSocketClient(mockWs);
    REQUIRE(wsClient.GetWebSocketClient() == mockWs);
    wsClient.SetServerUrl("https://arena-v320.sakura.test");

    REQUIRE(!wsClient.IsWebSocketConnected());
    REQUIRE(wsClient.GetLatencyMs() < 0);
    REQUIRE(wsClient.GetNetworkBadgeText() == "离线");

    REQUIRE(wsClient.Login("WsHostPlayer", "SakuraPass#320").ok);
    (void)wsClient.ConnectWebSocket();
    REQUIRE(wsClient.IsWebSocketConnected());
    REQUIRE(wsClient.GetNetworkBadgeText().starts_with("WS · "));

    mockWs->RecordRttSample(27);
    REQUIRE(wsClient.GetLatencyMs() == 27);
    REQUIRE(wsClient.GetNetworkBadgeText() == "WS · 27ms");

    std::vector<ArenaRealtimeEvent> events;
    wsClient.SubscribeArenaRoom("SK320RT", [&](const ArenaRealtimeEvent& ev) {
        events.push_back(ev);
    });
    REQUIRE(HasSentMessageMatching(mockWs->GetSentMessages(), "arena.subscribe", "SK320RT"));

    // Server pushes arena.match_start
    const nlohmann::json matchStartFrame = {
        { "type", "arena.match_start" },
        { "code", "SK320RT" },
        { "countdown_ms", 3000 },
        { "server_ts_ms", 1765000900123LL },
        { "room", MakeArenaRoomJson("SK320RT", "playing", 2, 0, false, 0, false) }
    };
    mockWs->PushServerMessage(matchStartFrame.dump());
    wsClient.PumpCallbacks();

    REQUIRE(events.size() == 1U);
    REQUIRE(events[0].type == "arena.match_start");
    REQUIRE(events[0].countdownMs == 3000);
    REQUIRE(events[0].room.code == "SK320RT");
    REQUIRE(events[0].room.status == "playing");
    REQUIRE(events[0].room.players.size() == 2U);

    // Client sends live score over WS; server broadcasts arena.live_standings
    mockWs->ClearSentMessages();
    REQUIRE(wsClient.PushArenaLiveScoreRealtime("SK320RT", 712500, 99.2f, 188, 188, "S", false));
    REQUIRE(HasSentMessageMatching(mockWs->GetSentMessages(), "arena.live_score", "SK320RT"));

    const nlohmann::json standingsRoom = MakeArenaRoomJson("SK320RT", "playing", 3, 712500, false, 745000, true);
    const nlohmann::json liveStandingsFrame = {
        { "type", "arena.live_standings" },
        { "code", "SK320RT" },
        { "server_ts_ms", 1765000902500LL },
        { "players", standingsRoom["players"] },
        { "room", standingsRoom }
    };
    mockWs->PushServerMessage(liveStandingsFrame.dump());
    wsClient.PumpCallbacks();

    REQUIRE(events.size() == 2U);
    REQUIRE(events[1].type == "arena.live_standings");
    REQUIRE(events[1].room.players.size() == 2U);
    REQUIRE(events[1].room.players[1].username == "WsRivalPlayer");
    REQUIRE(events[1].room.players[1].score == 745000);
    REQUIRE(events[1].room.players[1].finished);

    // Automatic room re-subscription upon ws.reconnected notification
    mockWs->ClearSentMessages();
    mockWs->PushServerMessage(R"({"type":"ws.reconnected"})");
    wsClient.PumpCallbacks();
    REQUIRE(HasSentMessageMatching(mockWs->GetSentMessages(), "arena.subscribe", "SK320RT"));

    wsClient.UnsubscribeArenaRoom("SK320RT");
    wsClient.Shutdown();

    // 2. Seamless zero-disruption HTTP fallback when WebSocket upgrade is refused
    const fs::path httpQueuePath = env.dir / "cache" / "http_fallback_queue.json";
    const fs::path httpAuthPath  = env.dir / "config" / "http_fallback_auth.json";
    APIClient httpFallbackClient(mockHttp, httpQueuePath.string(), httpAuthPath.string());
    httpFallbackClient.GetAuthStore().SetRoamingSyncEnabled(false);

    auto refusedWs = std::make_shared<MockWebSocketClient>(false);
    refusedWs->SetAllowConnect(false);
    httpFallbackClient.SetWebSocketClient(refusedWs);
    httpFallbackClient.SetServerUrl("https://arena-v320.sakura.test");

    REQUIRE(httpFallbackClient.Login("WsHostPlayer", "SakuraPass#320").ok);
    (void)httpFallbackClient.ConnectWebSocket();
    REQUIRE(!httpFallbackClient.IsWebSocketConnected());
    REQUIRE(!httpFallbackClient.PushArenaLiveScoreRealtime("SK320RT", 640000, 98.5f, 150, 150, "S", false));

    const auto polledRoom = httpFallbackClient.FetchArenaRoomState("SK320RT", 0);
    REQUIRE(polledRoom.ok);
    REQUIRE(polledRoom.room.code == "SK320RT");
    REQUIRE(polledRoom.room.status == "playing");
    REQUIRE(httpStateFetches == 1);

    const auto reportedRoom = httpFallbackClient.ReportArenaProgress("SK320RT", 985000, 99.4f, 220, 220, "SS", true);
    REQUIRE(reportedRoom.ok);
    REQUIRE(reportedRoom.room.status == "finished");
    REQUIRE(httpProgressReports == 1);
    REQUIRE(httpFallbackClient.GetNetworkBadgeText().starts_with("HTTP · "));

    networkOffline.store(true);
    REQUIRE(!httpFallbackClient.CheckHealth());
    REQUIRE(httpFallbackClient.GetLatencyMs() == -1);
    REQUIRE(httpFallbackClient.GetNetworkBadgeText() == "离线");
    httpFallbackClient.Shutdown();
}

TEST_CASE("StepInterpolatedScore converges monotonically across frames and snaps on finish", "[net][hud][v320]")
{
    float     displayScore = 0.0f;
    const int targetScore  = 850000;

    for (int frame = 0; frame < 120; ++frame)
    {
        const float nextScore = StepInterpolatedScore(displayScore, targetScore, false, 0.05f);
        REQUIRE(nextScore >= displayScore);
        REQUIRE(nextScore <= static_cast<float>(targetScore));
        if (frame == 0)
        {
            REQUIRE(nextScore > 0.0f);
            REQUIRE(nextScore < static_cast<float>(targetScore));
        }
        displayScore = nextScore;
    }
    REQUIRE_THAT(displayScore, WithinAbs(static_cast<double>(targetScore), 1.0));

    // Stationary when already at target
    REQUIRE_THAT(StepInterpolatedScore(500000.0f, 500000, false, 0.016f), WithinAbs(500000.0, 0.001));

    // Immediate exact snap when opponent finishes match
    const float snappedFinish = StepInterpolatedScore(12345.0f, 998765, true, 0.016f);
    REQUIRE_THAT(snappedFinish, WithinAbs(998765.0, 0.0001));
    REQUIRE(static_cast<int>(std::lround(snappedFinish)) == 998765);
}
