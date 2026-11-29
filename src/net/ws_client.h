#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace sakura::net
{

enum class WsState
{
    Disconnected,
    Connecting,
    Connected,
    Reconnecting
};

struct WsConnectOptions
{
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers;
    int         connectTimeoutMs    = 8000;
    int         heartbeatIntervalMs = 15000;
    bool        autoReconnect       = true;
};

std::string BuildWebSocketUrl(std::string_view serverBaseUrl,
                              std::string_view wsPath = "/api/v1/ws");

int ComputeEwmaRttMs(int previousSmoothedMs, int sampleMs) noexcept;

float StepInterpolatedScore(float displayScore,
                            int targetScore,
                            bool finished,
                            float dt) noexcept;

class IWebSocketClient
{
public:
    virtual ~IWebSocketClient() = default;

    virtual bool Connect(const WsConnectOptions& options) = 0;
    virtual void Disconnect() = 0;
    virtual bool SendText(std::string_view payload) = 0;
    virtual std::vector<std::string> DrainMessages() = 0;

    virtual WsState GetState() const = 0;
    virtual bool IsConnected() const { return GetState() == WsState::Connected; }
    virtual int GetSmoothedRttMs() const = 0;
    virtual void TriggerPingNow() = 0;
    virtual void UpdateAuthToken(std::string_view bearerToken) = 0;
};

class MockWebSocketClient final : public IWebSocketClient
{
public:
    explicit MockWebSocketClient(bool allowConnect = true);

    bool Connect(const WsConnectOptions& options) override;
    void Disconnect() override;
    bool SendText(std::string_view payload) override;
    std::vector<std::string> DrainMessages() override;

    WsState GetState() const override;
    int GetSmoothedRttMs() const override;
    void TriggerPingNow() override;
    void UpdateAuthToken(std::string_view bearerToken) override;

    void SetAllowConnect(bool allow);
    void SetAutoEchoPing(bool autoEcho, int simulatedRttMs = 18);
    void PushServerMessage(std::string payload);
    void SimulateServerDrop(bool autoReconnectComplete = false);
    void RecordRttSample(int sampleMs);
    std::vector<std::string> GetSentMessages() const;
    void ClearSentMessages();
    WsConnectOptions GetLastConnectOptions() const;
    std::string GetCurrentBearerToken() const;

private:
    mutable std::mutex       m_mutex;
    bool                     m_allowConnect   = true;
    bool                     m_autoEchoPing   = true;
    int                      m_simulatedRttMs = 18;
    WsState                  m_state          = WsState::Disconnected;
    int                      m_smoothedRttMs  = 0;
    WsConnectOptions         m_lastOptions;
    std::string              m_bearerToken;
    std::deque<std::string>  m_incoming;
    std::vector<std::string> m_sent;
};

#ifdef _WIN32
class WinHttpWebSocketClient final : public IWebSocketClient
{
public:
    WinHttpWebSocketClient() = default;
    ~WinHttpWebSocketClient() override;

    WinHttpWebSocketClient(const WinHttpWebSocketClient&) = delete;
    WinHttpWebSocketClient& operator=(const WinHttpWebSocketClient&) = delete;
    WinHttpWebSocketClient(WinHttpWebSocketClient&&) = delete;
    WinHttpWebSocketClient& operator=(WinHttpWebSocketClient&&) = delete;

    bool Connect(const WsConnectOptions& options) override;
    void Disconnect() override;
    bool SendText(std::string_view payload) override;
    std::vector<std::string> DrainMessages() override;

    WsState GetState() const override;
    int GetSmoothedRttMs() const override;
    void TriggerPingNow() override;
    void UpdateAuthToken(std::string_view bearerToken) override;

private:
    struct ConnectionContext;

    static std::shared_ptr<ConnectionContext> PerformHandshake(
        const WsConnectOptions& options,
        const std::string& bearerToken);
    static bool SendRawText(const std::shared_ptr<ConnectionContext>& ctx,
                            std::string_view payload);
    void SendPingProbe(const std::shared_ptr<ConnectionContext>& ctx,
                       long long nowMs);
    void HandleIncomingMessage(std::string message);
    void UpdateSmoothedRtt(int sampleMs) noexcept;
    void ReceiveLoop(const std::shared_ptr<ConnectionContext>& ctx);
    void WorkerLoop(std::shared_ptr<ConnectionContext> initialCtx);
    void HeartbeatLoop();

    mutable std::mutex                 m_stateMutex;
    std::condition_variable            m_cv;
    WsConnectOptions                   m_options;
    std::string                        m_bearerToken;
    std::shared_ptr<ConnectionContext> m_activeConn;
    bool                               m_stopRequested = false;
    bool                               m_workerExited  = false;

    mutable std::mutex                 m_queueMutex;
    std::deque<std::string>            m_incoming;

    std::atomic<WsState>               m_state{ WsState::Disconnected };
    std::atomic<int>                   m_smoothedRttMs{ 0 };
    std::atomic<bool>                  m_pingRequested{ false };
    std::atomic<long long>             m_lastPingSteadyMs{ 0 };
    std::atomic<long long>             m_lastRecvSteadyMs{ 0 };

    std::thread                        m_workerThread;
    std::thread                        m_heartbeatThread;
};
#endif

std::shared_ptr<IWebSocketClient> CreateDefaultWebSocketClient();

} // namespace sakura::net
