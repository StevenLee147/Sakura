#include "net/ws_client.h"

#include "net/http_client.h"
#include "utils/logger.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <winhttp.h>
#endif

namespace sakura::net
{

namespace
{
constexpr std::size_t MAX_QUEUED_MESSAGES = 4096;

std::string_view TrimAscii(std::string_view sv) noexcept
{
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front())))
    {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back())))
    {
        sv.remove_suffix(1);
    }
    return sv;
}

std::string ToLowerAscii(std::string_view input)
{
    std::string out(input);
    for (char& ch : out)
    {
        if (static_cast<unsigned char>(ch) < 128)
        {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
    }
    return out;
}

bool StartsWithIgnoreCase(std::string_view text, std::string_view prefix) noexcept
{
    if (text.size() < prefix.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < prefix.size(); ++i)
    {
        const unsigned char a = static_cast<unsigned char>(text[i]);
        const unsigned char b = static_cast<unsigned char>(prefix[i]);
        if (std::tolower(a) != std::tolower(b))
        {
            return false;
        }
    }
    return true;
}

std::string NormalizeBearerToken(std::string_view raw)
{
    std::string_view trimmed = TrimAscii(raw);
    if (StartsWithIgnoreCase(trimmed, "Bearer "))
    {
        trimmed = TrimAscii(trimmed.substr(7));
    }
    return std::string(trimmed);
}

long long SteadyNowMs() noexcept
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string BuildPingPayload(long long clientTsMs)
{
    return nlohmann::json{
        { "type", "ping" },
        { "client_ts_ms", clientTsMs }
    }.dump();
}

} // namespace

std::string BuildWebSocketUrl(std::string_view serverBaseUrl, std::string_view wsPath)
{
    std::string_view base = TrimAscii(serverBaseUrl);
    if (base.empty())
    {
        return {};
    }

    std::string scheme;
    if (StartsWithIgnoreCase(base, "https://"))
    {
        scheme = "wss://";
        base.remove_prefix(8);
    }
    else if (StartsWithIgnoreCase(base, "http://"))
    {
        scheme = "ws://";
        base.remove_prefix(7);
    }
    else if (StartsWithIgnoreCase(base, "wss://"))
    {
        scheme = "wss://";
        base.remove_prefix(6);
    }
    else if (StartsWithIgnoreCase(base, "ws://"))
    {
        scheme = "ws://";
        base.remove_prefix(5);
    }
    else
    {
        scheme = "ws://";
    }

    while (!base.empty() && base.back() == '/')
    {
        base.remove_suffix(1);
    }
    if (base.empty())
    {
        return {};
    }

    const std::string_view trimmedPath = TrimAscii(wsPath);
    if (trimmedPath.empty())
    {
        return scheme + std::string(base);
    }

    std::string normPath;
    if (trimmedPath.front() == '/' || trimmedPath.front() == '?')
    {
        normPath.assign(trimmedPath);
    }
    else
    {
        normPath.reserve(trimmedPath.size() + 1);
        normPath.push_back('/');
        normPath.append(trimmedPath);
    }

    if (normPath != "/" && base.ends_with(normPath))
    {
        return scheme + std::string(base);
    }

    return scheme + std::string(base) + normPath;
}

int ComputeEwmaRttMs(int previousSmoothedMs, int sampleMs) noexcept
{
    const int clampedSample = std::clamp(sampleMs, 1, 9999);
    if (previousSmoothedMs <= 0)
    {
        return clampedSample;
    }
    const double weighted = 0.7 * static_cast<double>(previousSmoothedMs)
                          + 0.3 * static_cast<double>(clampedSample);
    return std::clamp(static_cast<int>(std::lround(weighted)), 1, 9999);
}

float StepInterpolatedScore(float displayScore,
                            int targetScore,
                            bool finished,
                            float dt) noexcept
{
    const float target = static_cast<float>(targetScore);
    if (finished || std::abs(target - displayScore) < 1.0f || dt <= 0.0f)
    {
        return target;
    }
    return displayScore + (target - displayScore) * std::min(1.0f, dt * 10.0f);
}

// ============================================================================
// MockWebSocketClient
// ============================================================================

MockWebSocketClient::MockWebSocketClient(bool allowConnect)
    : m_allowConnect(allowConnect)
{
}

bool MockWebSocketClient::Connect(const WsConnectOptions& options)
{
    std::lock_guard lock(m_mutex);
    m_lastOptions = options;
    for (const auto& [k, v] : options.headers)
    {
        if (ToLowerAscii(k) == "authorization")
        {
            m_bearerToken = NormalizeBearerToken(v);
        }
    }

    if (!m_allowConnect)
    {
        m_state = WsState::Disconnected;
        return false;
    }

    m_state = WsState::Connected;
    return true;
}

void MockWebSocketClient::Disconnect()
{
    std::lock_guard lock(m_mutex);
    m_state         = WsState::Disconnected;
    m_smoothedRttMs = 0;
    m_incoming.clear();
}

bool MockWebSocketClient::SendText(std::string_view payload)
{
    std::lock_guard lock(m_mutex);
    if (m_state != WsState::Connected)
    {
        return false;
    }

    m_sent.emplace_back(payload);

    if (payload.find("\"ping\"") != std::string_view::npos
        || payload.find("\"auth.refresh\"") != std::string_view::npos)
    {
        const auto parsed = nlohmann::json::parse(payload, nullptr, false);
        if (parsed.is_object())
        {
            const std::string type = parsed.value("type", "");
            if (type == "ping" && m_autoEchoPing)
            {
                m_smoothedRttMs = ComputeEwmaRttMs(m_smoothedRttMs, m_simulatedRttMs);
            }
            else if (type == "auth.refresh" && parsed.contains("token") && parsed["token"].is_string())
            {
                m_bearerToken = NormalizeBearerToken(parsed["token"].get<std::string>());
            }
        }
    }
    return true;
}

std::vector<std::string> MockWebSocketClient::DrainMessages()
{
    std::lock_guard lock(m_mutex);
    std::vector<std::string> out;
    out.reserve(m_incoming.size());
    while (!m_incoming.empty())
    {
        out.push_back(std::move(m_incoming.front()));
        m_incoming.pop_front();
    }
    return out;
}

WsState MockWebSocketClient::GetState() const
{
    std::lock_guard lock(m_mutex);
    return m_state;
}

int MockWebSocketClient::GetSmoothedRttMs() const
{
    std::lock_guard lock(m_mutex);
    return m_smoothedRttMs;
}

void MockWebSocketClient::TriggerPingNow()
{
    std::lock_guard lock(m_mutex);
    if (m_state != WsState::Connected)
    {
        return;
    }

    m_sent.push_back(BuildPingPayload(SteadyNowMs()));
    if (m_autoEchoPing)
    {
        m_smoothedRttMs = ComputeEwmaRttMs(m_smoothedRttMs, m_simulatedRttMs);
    }
}

void MockWebSocketClient::UpdateAuthToken(std::string_view bearerToken)
{
    std::lock_guard lock(m_mutex);
    m_bearerToken = NormalizeBearerToken(bearerToken);
}

void MockWebSocketClient::SetAllowConnect(bool allow)
{
    std::lock_guard lock(m_mutex);
    m_allowConnect = allow;
}

void MockWebSocketClient::SetAutoEchoPing(bool autoEcho, int simulatedRttMs)
{
    std::lock_guard lock(m_mutex);
    m_autoEchoPing   = autoEcho;
    m_simulatedRttMs = std::clamp(simulatedRttMs, 1, 9999);
}

void MockWebSocketClient::PushServerMessage(std::string payload)
{
    std::lock_guard lock(m_mutex);
    if (payload.find("\"pong\"") != std::string::npos)
    {
        const auto parsed = nlohmann::json::parse(payload, nullptr, false);
        if (parsed.is_object() && parsed.value("type", "") == "pong")
        {
            const auto it = parsed.find("client_ts_ms");
            if (it != parsed.end() && it->is_number())
            {
                const long long clientTsMs  = it->get<long long>();
                const long long nowSteadyMs = SteadyNowMs();
                const long long rawDiff     = std::max<long long>(1LL, nowSteadyMs - clientTsMs);
                const int sampleMs          = static_cast<int>(std::min<long long>(rawDiff, 9999LL));
                m_smoothedRttMs             = ComputeEwmaRttMs(m_smoothedRttMs, sampleMs);
            }
            return;
        }
    }

    if (m_incoming.size() >= MAX_QUEUED_MESSAGES)
    {
        m_incoming.pop_front();
    }
    m_incoming.push_back(std::move(payload));
}

void MockWebSocketClient::SimulateServerDrop(bool autoReconnectComplete)
{
    std::lock_guard lock(m_mutex);
    if (autoReconnectComplete && m_allowConnect)
    {
        m_state = WsState::Connected;
        if (m_incoming.size() >= MAX_QUEUED_MESSAGES)
        {
            m_incoming.pop_front();
        }
        m_incoming.emplace_back("{\"type\":\"ws.reconnected\"}");
        return;
    }

    m_state = m_lastOptions.autoReconnect ? WsState::Reconnecting : WsState::Disconnected;
}

void MockWebSocketClient::RecordRttSample(int sampleMs)
{
    std::lock_guard lock(m_mutex);
    m_smoothedRttMs = ComputeEwmaRttMs(m_smoothedRttMs, sampleMs);
}

std::vector<std::string> MockWebSocketClient::GetSentMessages() const
{
    std::lock_guard lock(m_mutex);
    return m_sent;
}

void MockWebSocketClient::ClearSentMessages()
{
    std::lock_guard lock(m_mutex);
    m_sent.clear();
}

WsConnectOptions MockWebSocketClient::GetLastConnectOptions() const
{
    std::lock_guard lock(m_mutex);
    return m_lastOptions;
}

std::string MockWebSocketClient::GetCurrentBearerToken() const
{
    std::lock_guard lock(m_mutex);
    return m_bearerToken;
}

// ============================================================================
// WinHttpWebSocketClient (Windows native full-duplex WebSocket)
// ============================================================================

#ifdef _WIN32
namespace
{
constexpr std::size_t MAX_WS_MESSAGE_BYTES = 256ULL * 1024ULL;

std::wstring Utf8ToWide(std::string_view str)
{
    if (str.empty())
    {
        return {};
    }
    const int needed = MultiByteToWideChar(
        CP_UTF8, 0, str.data(), static_cast<int>(str.size()), nullptr, 0);
    if (needed <= 0)
    {
        return {};
    }
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(
        CP_UTF8, 0, str.data(), static_cast<int>(str.size()), out.data(), needed);
    return out;
}

std::string ConvertWsUrlToHttpUrl(std::string_view rawUrl)
{
    std::string_view trimmed = TrimAscii(rawUrl);
    if (StartsWithIgnoreCase(trimmed, "wss://"))
    {
        return "https://" + std::string(trimmed.substr(6));
    }
    if (StartsWithIgnoreCase(trimmed, "ws://"))
    {
        return "http://" + std::string(trimmed.substr(5));
    }
    if (StartsWithIgnoreCase(trimmed, "https://") || StartsWithIgnoreCase(trimmed, "http://"))
    {
        return std::string(trimmed);
    }
    return {};
}

struct ScopedWinHttpHandle
{
    HINTERNET handle = nullptr;

    explicit ScopedWinHttpHandle(HINTERNET h = nullptr) noexcept : handle(h) {}
    ~ScopedWinHttpHandle() { Close(); }

    ScopedWinHttpHandle(const ScopedWinHttpHandle&) = delete;
    ScopedWinHttpHandle& operator=(const ScopedWinHttpHandle&) = delete;

    ScopedWinHttpHandle(ScopedWinHttpHandle&& other) noexcept
        : handle(std::exchange(other.handle, nullptr))
    {}

    ScopedWinHttpHandle& operator=(ScopedWinHttpHandle&& other) noexcept
    {
        if (this != &other)
        {
            Close();
            handle = std::exchange(other.handle, nullptr);
        }
        return *this;
    }

    void Close() noexcept
    {
        if (handle)
        {
            WinHttpCloseHandle(handle);
            handle = nullptr;
        }
    }

    HINTERNET Release() noexcept
    {
        return std::exchange(handle, nullptr);
    }

    explicit operator bool() const noexcept { return handle != nullptr; }
};

} // namespace

struct WinHttpWebSocketClient::ConnectionContext
{
    HINTERNET         hSession   = nullptr;
    HINTERNET         hConnect   = nullptr;
    HINTERNET         hWebSocket = nullptr;
    std::mutex        sendMutex;
    std::atomic<bool> closed{ false };

    void ShutdownAndCloseSocket(bool graceful) noexcept
    {
        std::lock_guard sendLock(sendMutex);
        if (closed.exchange(true, std::memory_order_acq_rel))
        {
            return;
        }
        if (hWebSocket)
        {
            if (graceful)
            {
                WinHttpWebSocketShutdown(
                    hWebSocket,
                    WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS,
                    nullptr,
                    0);
            }
            WinHttpCloseHandle(hWebSocket);
            hWebSocket = nullptr;
        }
    }

    ~ConnectionContext()
    {
        ShutdownAndCloseSocket(false);
        if (hConnect)
        {
            WinHttpCloseHandle(hConnect);
            hConnect = nullptr;
        }
        if (hSession)
        {
            WinHttpCloseHandle(hSession);
            hSession = nullptr;
        }
    }
};

WinHttpWebSocketClient::~WinHttpWebSocketClient()
{
    Disconnect();
}

std::shared_ptr<WinHttpWebSocketClient::ConnectionContext>
WinHttpWebSocketClient::PerformHandshake(const WsConnectOptions& options,
                                         const std::string& bearerToken)
{
    const std::string httpUrl = ConvertWsUrlToHttpUrl(options.url);
    const auto parsed = ParseHttpUrl(httpUrl);
    if (!parsed)
    {
        LOG_WARN("[WS] Invalid WebSocket URL: {}", options.url);
        return nullptr;
    }

    const std::string lowerHost = ToLowerAscii(parsed->host);
    const bool isLoopback = (lowerHost == "127.0.0.1" || lowerHost == "localhost" || lowerHost == "::1");
    const DWORD accessType = isLoopback
        ? WINHTTP_ACCESS_TYPE_NO_PROXY
        : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY;

    ScopedWinHttpHandle hSession(WinHttpOpen(
        L"Sakura-RhythmGame/3.2",
        accessType,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0));
    if (!hSession && !isLoopback)
    {
        hSession = ScopedWinHttpHandle(WinHttpOpen(
            L"Sakura-RhythmGame/3.2",
            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0));
    }
    if (!hSession)
    {
        LOG_WARN("[WS] WinHttpOpen failed with error {}", GetLastError());
        return nullptr;
    }

    const std::string connectHost = (parsed->host.find(':') != std::string::npos && parsed->host.front() != '[')
        ? ("[" + parsed->host + "]")
        : parsed->host;
    const std::wstring wideHost = Utf8ToWide(connectHost);
    const std::wstring widePath = Utf8ToWide(parsed->pathAndQuery);

    ScopedWinHttpHandle hConnect(WinHttpConnect(
        hSession.handle,
        wideHost.c_str(),
        parsed->port,
        0));
    if (!hConnect)
    {
        LOG_WARN("[WS] WinHttpConnect failed for {}:{} (err={})", parsed->host, parsed->port, GetLastError());
        return nullptr;
    }

    const DWORD openFlags = parsed->secure ? WINHTTP_FLAG_SECURE : 0;
    ScopedWinHttpHandle hRequest(WinHttpOpenRequest(
        hConnect.handle,
        L"GET",
        widePath.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        openFlags));
    if (!hRequest)
    {
        LOG_WARN("[WS] WinHttpOpenRequest failed (err={})", GetLastError());
        return nullptr;
    }

    const int timeoutMs = std::clamp(options.connectTimeoutMs, 500, 60000);
    WinHttpSetTimeouts(hRequest.handle, timeoutMs, timeoutMs, timeoutMs, timeoutMs);

    if (!WinHttpSetOption(hRequest.handle, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0))
    {
        LOG_WARN("[WS] WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET failed (err={})", GetLastError());
        return nullptr;
    }

    std::wstring headerBlock;
    for (const auto& [k, v] : options.headers)
    {
        if (ToLowerAscii(k) == "authorization")
        {
            continue;
        }
        headerBlock += Utf8ToWide(k);
        headerBlock += L": ";
        headerBlock += Utf8ToWide(v);
        headerBlock += L"\r\n";
    }
    if (!bearerToken.empty())
    {
        headerBlock += L"Authorization: Bearer ";
        headerBlock += Utf8ToWide(bearerToken);
        headerBlock += L"\r\n";
    }

    LPCWSTR headersPtr = headerBlock.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headerBlock.c_str();
    const DWORD headersLen = headerBlock.empty() ? 0 : static_cast<DWORD>(headerBlock.size());

    if (!WinHttpSendRequest(
            hRequest.handle,
            headersPtr,
            headersLen,
            WINHTTP_NO_REQUEST_DATA,
            0,
            0,
            0))
    {
        LOG_DEBUG("[WS] WinHttpSendRequest failed for {} (err={})", options.url, GetLastError());
        return nullptr;
    }

    if (!WinHttpReceiveResponse(hRequest.handle, nullptr))
    {
        LOG_DEBUG("[WS] WinHttpReceiveResponse failed for {} (err={})", options.url, GetLastError());
        return nullptr;
    }

    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    if (!WinHttpQueryHeaders(
            hRequest.handle,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &statusCode,
            &statusSize,
            WINHTTP_NO_HEADER_INDEX)
        || statusCode != 101)
    {
        LOG_DEBUG("[WS] Upgrade rejected for {} (HTTP status={})", options.url, statusCode);
        return nullptr;
    }

    HINTERNET rawWebSocket = WinHttpWebSocketCompleteUpgrade(hRequest.handle, 0);
    hRequest.Close();
    if (!rawWebSocket)
    {
        LOG_WARN("[WS] WinHttpWebSocketCompleteUpgrade failed (err={})", GetLastError());
        return nullptr;
    }

    const int hbMs = std::clamp(options.heartbeatIntervalMs, 100, 120000);
    const int recvTimeoutMs = static_cast<int>(
        std::max<long long>(35000LL, static_cast<long long>(hbMs) * 2LL + 5000LL) + 10000LL);
    WinHttpSetTimeouts(rawWebSocket, timeoutMs, timeoutMs, 5000, recvTimeoutMs);

    auto ctx        = std::make_shared<ConnectionContext>();
    ctx->hSession   = hSession.Release();
    ctx->hConnect   = hConnect.Release();
    ctx->hWebSocket = rawWebSocket;
    return ctx;
}

bool WinHttpWebSocketClient::SendRawText(const std::shared_ptr<ConnectionContext>& ctx,
                                         std::string_view payload)
{
    if (!ctx || payload.size() > 16ULL * 1024ULL * 1024ULL)
    {
        return false;
    }

    std::lock_guard sendLock(ctx->sendMutex);
    if (ctx->closed.load(std::memory_order_acquire) || !ctx->hWebSocket)
    {
        return false;
    }

    PVOID bufferPtr = payload.empty() ? nullptr : const_cast<char*>(payload.data());
    const DWORD bufferLen = static_cast<DWORD>(payload.size());
    const DWORD err = WinHttpWebSocketSend(
        ctx->hWebSocket,
        WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,
        bufferPtr,
        bufferLen);
    return err == ERROR_SUCCESS;
}

void WinHttpWebSocketClient::SendPingProbe(const std::shared_ptr<ConnectionContext>& ctx,
                                           long long nowMs)
{
    const std::string pingMsg = BuildPingPayload(nowMs);
    if (SendRawText(ctx, pingMsg))
    {
        m_lastPingSteadyMs.store(nowMs, std::memory_order_release);
    }
}

bool WinHttpWebSocketClient::Connect(const WsConnectOptions& options)
{
    Disconnect();

    WsConnectOptions sanitizedOptions = options;
    std::string tokenToUse;
    {
        std::lock_guard lock(m_stateMutex);
        std::vector<std::pair<std::string, std::string>> filteredHeaders;
        filteredHeaders.reserve(options.headers.size());
        for (const auto& [k, v] : options.headers)
        {
            if (ToLowerAscii(k) == "authorization")
            {
                m_bearerToken = NormalizeBearerToken(v);
            }
            else
            {
                filteredHeaders.emplace_back(k, v);
            }
        }
        sanitizedOptions.headers = std::move(filteredHeaders);
        m_options                = sanitizedOptions;
        m_stopRequested          = false;
        m_workerExited           = false;
        tokenToUse               = m_bearerToken;
    }

    {
        std::lock_guard queueLock(m_queueMutex);
        m_incoming.clear();
    }

    m_pingRequested.store(false, std::memory_order_release);
    m_smoothedRttMs.store(0, std::memory_order_release);
    m_state.store(WsState::Connecting, std::memory_order_release);

    auto ctx = PerformHandshake(sanitizedOptions, tokenToUse);
    if (!ctx)
    {
        m_state.store(WsState::Disconnected, std::memory_order_release);
        return false;
    }

    const long long nowMs = SteadyNowMs();
    {
        std::lock_guard lock(m_stateMutex);
        if (m_stopRequested)
        {
            ctx->ShutdownAndCloseSocket(false);
            m_state.store(WsState::Disconnected, std::memory_order_release);
            return false;
        }
        m_activeConn = ctx;
        m_lastRecvSteadyMs.store(nowMs, std::memory_order_release);
        m_lastPingSteadyMs.store(nowMs, std::memory_order_release);
        m_state.store(WsState::Connected, std::memory_order_release);
    }

    SendPingProbe(ctx, nowMs);

    m_workerThread    = std::thread(&WinHttpWebSocketClient::WorkerLoop, this, std::move(ctx));
    m_heartbeatThread = std::thread(&WinHttpWebSocketClient::HeartbeatLoop, this);
    return true;
}

void WinHttpWebSocketClient::Disconnect()
{
    std::shared_ptr<ConnectionContext> ctx;
    {
        std::lock_guard lock(m_stateMutex);
        m_stopRequested = true;
        ctx             = std::move(m_activeConn);
    }
    m_state.store(WsState::Disconnected, std::memory_order_release);
    m_cv.notify_all();

    if (ctx)
    {
        ctx->ShutdownAndCloseSocket(true);
    }

    if (m_heartbeatThread.joinable() && m_heartbeatThread.get_id() != std::this_thread::get_id())
    {
        m_heartbeatThread.join();
    }
    if (m_workerThread.joinable() && m_workerThread.get_id() != std::this_thread::get_id())
    {
        m_workerThread.join();
    }

    m_smoothedRttMs.store(0, std::memory_order_release);
    {
        std::lock_guard queueLock(m_queueMutex);
        m_incoming.clear();
    }
}

bool WinHttpWebSocketClient::SendText(std::string_view payload)
{
    if (m_state.load(std::memory_order_acquire) != WsState::Connected)
    {
        return false;
    }

    std::shared_ptr<ConnectionContext> ctx;
    {
        std::lock_guard lock(m_stateMutex);
        ctx = m_activeConn;
    }
    return SendRawText(ctx, payload);
}

std::vector<std::string> WinHttpWebSocketClient::DrainMessages()
{
    std::lock_guard lock(m_queueMutex);
    std::vector<std::string> out;
    out.reserve(m_incoming.size());
    while (!m_incoming.empty())
    {
        out.push_back(std::move(m_incoming.front()));
        m_incoming.pop_front();
    }
    return out;
}

WsState WinHttpWebSocketClient::GetState() const
{
    return m_state.load(std::memory_order_acquire);
}

int WinHttpWebSocketClient::GetSmoothedRttMs() const
{
    return m_smoothedRttMs.load(std::memory_order_acquire);
}

void WinHttpWebSocketClient::TriggerPingNow()
{
    if (m_state.load(std::memory_order_acquire) != WsState::Connected)
    {
        return;
    }
    {
        std::lock_guard lock(m_stateMutex);
        m_pingRequested.store(true, std::memory_order_release);
    }
    m_cv.notify_all();
}

void WinHttpWebSocketClient::UpdateAuthToken(std::string_view bearerToken)
{
    const std::string normalized = NormalizeBearerToken(bearerToken);
    std::shared_ptr<ConnectionContext> ctx;
    {
        std::lock_guard lock(m_stateMutex);
        m_bearerToken = normalized;
        ctx           = m_activeConn;
    }

    if (!normalized.empty() && ctx && m_state.load(std::memory_order_acquire) == WsState::Connected)
    {
        const std::string refreshPayload = nlohmann::json{
            { "type", "auth.refresh" },
            { "token", normalized }
        }.dump();
        SendRawText(ctx, refreshPayload);
    }
}

void WinHttpWebSocketClient::UpdateSmoothedRtt(int sampleMs) noexcept
{
    int prev = m_smoothedRttMs.load(std::memory_order_relaxed);
    for (;;)
    {
        const int next = ComputeEwmaRttMs(prev, sampleMs);
        if (m_smoothedRttMs.compare_exchange_weak(
                prev, next, std::memory_order_release, std::memory_order_relaxed))
        {
            break;
        }
    }
}

void WinHttpWebSocketClient::HandleIncomingMessage(std::string message)
{
    if (message.empty())
    {
        return;
    }

    if (message.find("\"pong\"") != std::string::npos)
    {
        const auto parsed = nlohmann::json::parse(message, nullptr, false);
        if (parsed.is_object() && parsed.value("type", "") == "pong")
        {
            const auto it = parsed.find("client_ts_ms");
            if (it != parsed.end() && it->is_number())
            {
                const long long clientTsMs  = it->get<long long>();
                const long long nowSteadyMs = SteadyNowMs();
                const long long rawDiff     = std::max<long long>(1LL, nowSteadyMs - clientTsMs);
                const int sampleMs          = static_cast<int>(std::min<long long>(rawDiff, 9999LL));
                UpdateSmoothedRtt(sampleMs);
            }
            return;
        }
    }

    std::lock_guard lock(m_queueMutex);
    if (m_incoming.size() >= MAX_QUEUED_MESSAGES)
    {
        m_incoming.pop_front();
    }
    m_incoming.push_back(std::move(message));
}

void WinHttpWebSocketClient::ReceiveLoop(const std::shared_ptr<ConnectionContext>& ctx)
{
    std::array<char, 16384> chunk{};
    std::string utf8Accumulator;
    bool discardOversizedMessage = false;

    while (!ctx->closed.load(std::memory_order_acquire))
    {
        HINTERNET hWs = ctx->hWebSocket;
        if (!hWs)
        {
            break;
        }

        DWORD bytesRead = 0;
        WINHTTP_WEB_SOCKET_BUFFER_TYPE bufferType = WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE;
        const DWORD err = WinHttpWebSocketReceive(
            hWs,
            chunk.data(),
            static_cast<DWORD>(chunk.size()),
            &bytesRead,
            &bufferType);

        if (err != ERROR_SUCCESS)
        {
            break;
        }

        m_lastRecvSteadyMs.store(SteadyNowMs(), std::memory_order_release);

        if (bufferType == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE)
        {
            break;
        }

        if (bufferType == WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE)
        {
            if (!discardOversizedMessage)
            {
                if (utf8Accumulator.size() + bytesRead <= MAX_WS_MESSAGE_BYTES)
                {
                    utf8Accumulator.append(chunk.data(), bytesRead);
                }
                else
                {
                    utf8Accumulator.clear();
                    discardOversizedMessage = true;
                    LOG_WARN("[WS] Dropping oversized UTF-8 WebSocket message (> 256 KiB)");
                }
            }
        }
        else if (bufferType == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE)
        {
            if (discardOversizedMessage)
            {
                discardOversizedMessage = false;
                utf8Accumulator.clear();
            }
            else if (utf8Accumulator.empty())
            {
                if (bytesRead <= MAX_WS_MESSAGE_BYTES)
                {
                    HandleIncomingMessage(std::string(chunk.data(), bytesRead));
                }
                else
                {
                    LOG_WARN("[WS] Dropping oversized UTF-8 WebSocket frame (> 256 KiB)");
                }
            }
            else
            {
                if (utf8Accumulator.size() + bytesRead <= MAX_WS_MESSAGE_BYTES)
                {
                    utf8Accumulator.append(chunk.data(), bytesRead);
                    HandleIncomingMessage(std::move(utf8Accumulator));
                }
                else
                {
                    LOG_WARN("[WS] Dropping oversized UTF-8 WebSocket message (> 256 KiB)");
                }
                utf8Accumulator.clear();
            }
        }
    }

    ctx->ShutdownAndCloseSocket(false);
}

void WinHttpWebSocketClient::WorkerLoop(std::shared_ptr<ConnectionContext> currentCtx)
{
    while (currentCtx)
    {
        ReceiveLoop(currentCtx);

        bool shouldReconnect = false;
        {
            std::lock_guard lock(m_stateMutex);
            if (m_activeConn == currentCtx)
            {
                m_activeConn.reset();
            }
            shouldReconnect = !m_stopRequested && m_options.autoReconnect;
            if (!shouldReconnect)
            {
                m_workerExited = true;
                m_state.store(WsState::Disconnected, std::memory_order_release);
            }
        }
        currentCtx.reset();

        if (!shouldReconnect)
        {
            m_cv.notify_all();
            return;
        }

        m_state.store(WsState::Reconnecting, std::memory_order_release);

        int backoffMs = 1000;
        while (!currentCtx)
        {
            WsConnectOptions optsCopy;
            std::string tokenCopy;
            {
                std::unique_lock lock(m_stateMutex);
                m_cv.wait_for(lock, std::chrono::milliseconds(backoffMs), [this] {
                    return m_stopRequested;
                });
                if (m_stopRequested)
                {
                    m_workerExited = true;
                    m_state.store(WsState::Disconnected, std::memory_order_release);
                    lock.unlock();
                    m_cv.notify_all();
                    return;
                }
                optsCopy  = m_options;
                tokenCopy = m_bearerToken;
            }

            currentCtx = PerformHandshake(optsCopy, tokenCopy);
            if (!currentCtx)
            {
                backoffMs = std::min(backoffMs * 2, 8000);
            }
        }

        const long long nowMs = SteadyNowMs();
        {
            std::lock_guard lock(m_stateMutex);
            if (m_stopRequested)
            {
                currentCtx->ShutdownAndCloseSocket(false);
                m_workerExited = true;
                m_state.store(WsState::Disconnected, std::memory_order_release);
                m_cv.notify_all();
                return;
            }
            m_activeConn = currentCtx;
            m_lastRecvSteadyMs.store(nowMs, std::memory_order_release);
            m_lastPingSteadyMs.store(nowMs, std::memory_order_release);
            m_state.store(WsState::Connected, std::memory_order_release);
        }

        SendPingProbe(currentCtx, nowMs);

        {
            std::lock_guard queueLock(m_queueMutex);
            if (m_incoming.size() >= MAX_QUEUED_MESSAGES)
            {
                m_incoming.pop_front();
            }
            m_incoming.emplace_back("{\"type\":\"ws.reconnected\"}");
        }
        m_cv.notify_all();
    }
}

void WinHttpWebSocketClient::HeartbeatLoop()
{
    for (;;)
    {
        WsConnectOptions optsSnapshot;
        std::shared_ptr<ConnectionContext> ctx;
        bool doImmediatePing = false;

        {
            std::unique_lock lock(m_stateMutex);
            const int hbMs = std::clamp(m_options.heartbeatIntervalMs, 100, 120000);
            const int waitSliceMs = std::clamp(hbMs / 4, 50, 500);

            m_cv.wait_for(lock, std::chrono::milliseconds(waitSliceMs), [this] {
                return m_stopRequested || m_workerExited || m_pingRequested.load(std::memory_order_acquire);
            });

            if (m_stopRequested || m_workerExited)
            {
                return;
            }

            optsSnapshot    = m_options;
            ctx             = m_activeConn;
            doImmediatePing = m_pingRequested.exchange(false, std::memory_order_acq_rel);
        }

        if (!ctx || m_state.load(std::memory_order_acquire) != WsState::Connected)
        {
            continue;
        }

        const long long nowMs = SteadyNowMs();
        const long long hbIntervalMs = static_cast<long long>(
            std::clamp(optsSnapshot.heartbeatIntervalMs, 100, 120000));
        const long long deadPeerTimeoutMs = std::max<long long>(
            35000LL, hbIntervalMs * 2LL + 5000LL);

        const long long lastRecv = m_lastRecvSteadyMs.load(std::memory_order_acquire);
        if (lastRecv > 0 && (nowMs - lastRecv) > deadPeerTimeoutMs)
        {
            LOG_WARN("[WS] Dead-peer timeout ({} ms without incoming frames); closing socket",
                     nowMs - lastRecv);
            ctx->ShutdownAndCloseSocket(false);
            continue;
        }

        const long long lastPing = m_lastPingSteadyMs.load(std::memory_order_acquire);
        if (doImmediatePing || (nowMs - lastPing) >= hbIntervalMs)
        {
            SendPingProbe(ctx, nowMs);
        }
    }
}
#endif

std::shared_ptr<IWebSocketClient> CreateDefaultWebSocketClient()
{
#ifdef _WIN32
    return std::make_shared<WinHttpWebSocketClient>();
#else
    return std::make_shared<MockWebSocketClient>(false);
#endif
}

} // namespace sakura::net
