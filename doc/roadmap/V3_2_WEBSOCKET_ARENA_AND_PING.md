# Phase v3.2 详细规格：双端原生 WebSocket 全双工竞技场、实时比分插值与全场景网络延迟探针

覆盖版本：`v3.2.0`（通道：`stable`，版本钩子升级：`minor`）。

---

## 1. 背景与现状痛点剖析

在 `v2.2.0` 至 `v3.0.0` 的多人竞技场（`SceneArena`）与在线演奏（`SceneGame`）架构中，客户端与服务端完全依赖短周期 HTTP 轮询（`FetchArenaRoomState` / `ReportArenaProgress`）同步状态：

1. **房间状态与开赛指令存在轮询感知延迟**：房主切换谱面、玩家点击准备、发送快捷短语以及触发开赛时，房间成员需等待下一轮 HTTP 轮询周期才能感知变化，多人同时起跑的倒计时对齐精度受限。
2. **赛中实时分差跳变感明显**：`SceneGame` 中每隔约 `1.0s` 通过 HTTP 上报与拉取一次对手成绩，导致竞技场实时排名面板上的对手分数呈阶梯状跳变，缺乏高刷音游应有的丝滑滚动与名次超越动效。
3. **缺少全场景可视化的连接模式与实时网络延迟（Ping/RTT）指示**：玩家在主菜单、选歌或进入排位/对战房前，无法在全局 `TopBar` 直观看到当前与在线服使用的是实时全双工通道还是轮询降级通道，也无法获知实时毫秒级延迟。

`v3.2.0` 在不引入笨重第三方 C++ 网络库的前提下，基于 Windows 原生 `WinHTTP WebSocket` 与服务端同端口 `/api/v1/ws` 升级中心构建全双工实时通信层，并保留对受限代理/防火墙环境的 **零中断 HTTP 轮询自动回退**。

---

## 2. 跨平台抽象与原生 WinHTTP WebSocket 客户端 (`src/net/ws_client.h` / `src/net/ws_client.cpp`)

### 2.1 模块归属与构建集成
- 新增 `src/net/ws_client.h` 与 `src/net/ws_client.cpp`，命名空间为 `sakura::net`。
- 将 `src/net/ws_client.cpp` 注册进根 `CMakeLists.txt` 的 `sakura-game-logic` 静态库（主程序 `Sakura` 通过 `GLOB_RECURSE` 自动收录，`WIN32` 分支已链接系统库 `winhttp`），确保 `ci-linux` 与 Windows `SakuraTests` 均零外部依赖编译通过。
- 提供统一端点转换工具函数 `BuildWebSocketUrl(std::string_view serverBaseUrl, std::string_view wsPath = "/api/v1/ws")`：
  - 自动将 `https://steven-lee.tech:233` 转换为 `wss://steven-lee.tech:233/api/v1/ws`，将 `http://127.0.0.1:<port>` 转换为 `ws://127.0.0.1:<port>/api/v1/ws`，完整保留主机名与自定义端口。

### 2.2 `IWebSocketClient` 核心接口与跨平台 `MockWebSocketClient`
```cpp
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
    int         connectTimeoutMs   = 8000;
    int         heartbeatIntervalMs = 15000;
    bool        autoReconnect      = true;
};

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

std::shared_ptr<IWebSocketClient> CreateDefaultWebSocketClient();

} // namespace sakura::net
```
- **`MockWebSocketClient`（全平台编译，服务于 `ci-linux` 与确定性单测）**：
  - 支持内存态模拟握手成功/失败、注入服务端推送帧（`PushServerMessage`）、捕获客户端发出的全部帧（`GetSentMessages`）、模拟断线与自动重连状态流转、以及注入 `ping`/`pong` 往返时延样本验证平滑 `rttMs` 算法。
  - 在非 Windows 平台（`#ifndef _WIN32`），`CreateDefaultWebSocketClient()` 安全返回未连接的空实现或可注入实例，上层 `APIClient` 自动走 HTTP 轮询路径，确保 Linux CI 无头测试 100% 兼容。

### 2.3 `#ifdef _WIN32` `WinHttpWebSocketClient` 原生实现细节
- **标准 WinHTTP 协议升级握手**：
  1. 使用 `ParseHttpUrl` 解析目标主机、端口与 TLS 标志（`wss://` 启用 `WINHTTP_FLAG_SECURE`）；对 `127.0.0.1` / `localhost` 使用 `WINHTTP_ACCESS_TYPE_NO_PROXY`，公网地址使用 `WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY`；
  2. 调用 `WinHttpOpen` → `WinHttpConnect` → `WinHttpOpenRequest(hConnect, L"GET", widePath, ...)`；
  3. 调用 `WinHttpSetOption(hRequest, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0)` 声明 WebSocket 升级意图，并注入 `Authorization: Bearer <token>` 请求头；
  4. 执行 `WinHttpSendRequest` 与 `WinHttpReceiveResponse`，校验 HTTP 状态码严格为 `101`；
  5. 调用 `WinHttpWebSocketCompleteUpgrade(hRequest, 0)` 获取专用 `hWebSocket` 句柄，随即关闭临时 `hRequest` 句柄。
- **全双工收发线程与消息分片重组**：
  - 后台接收线程循环调用 `WinHttpWebSocketReceive`：当收到 `WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE` 时追加至缓冲区（单消息上限保护 `256 KiB`），收到终止帧 `WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE` 后投递完整 UTF-8 字符串至线程安全接收队列，供主线程通过 `DrainMessages()` / `PumpCallbacks()` 无锁风险消费；
  - 发送接口 `SendText` 通过发送互斥锁串行调用 `WinHttpWebSocketSend(hWebSocket, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE, ...)`；
  - `Disconnect()` 与析构函数优雅调用 `WinHttpWebSocketClose` + `WinHttpCloseHandle` 并唤醒重连条件变量汇合后台线程，杜绝进程退出挂起。
- **15 秒心跳 Ping/Pong 与平滑 `rttMs` 测量**：
  - 连接建立后立即发送首帧探针，此后每 **15 秒** 定时发送应用层心跳帧 `{"type":"ping","client_ts_ms":<steady_ms>}`（同时处理底层 `WINHTTP_WEB_SOCKET_PING_BUFFER_TYPE` / `PONG` 控制帧），穿透反向代理保活长连接；
  - 收到服务端回显 `{"type":"pong","client_ts_ms":<steady_ms>}` 后计算单次往返耗时 `sampleMs = std::clamp<int>(nowMs - clientTsMs, 1, 9999)`，采用指数加权移动平均（EWMA：`smoothed = 0.7f * smoothed + 0.3f * sampleMs`，首次采样直接赋值）更新 `m_smoothedRttMs`；
  - 若连续超过 `35 秒` 未收到任何下行帧或 `pong`，判定半开死链并主动触发重连。
- **指数退避自动重连**：
  - 当 `autoReconnect == true` 且非主动 `Disconnect()` 时，断线后转入 `WsState::Reconnecting`，按 `1s → 2s → 4s → 最大 8s` 退避重连；重连成功后使用最新 `accessToken` 握手并通知 `APIClient` 自动恢复当前竞技场房间订阅。

---

## 3. 服务端同端口 WebSocket Hub 与实时竞技协议 (`server/src/ws_hub.ts` + `server/src/index.ts` + `server/src/app.ts`)

### 3.1 同端口 `:233` `/api/v1/ws` 挂载方案
- 新建 `server/src/ws_hub.ts`，并在 `server/src/index.ts`（以及单测使用的临时 HTTP Server 工厂）将 WebSocket 升级处理器直接挂载到 `@hono/node-server` 返回的同一个 Node `http.Server` 实例上（`server.on("upgrade", ...)`），共享生产服现有 `:233` 端口与 TLS 反代，无需额外开放防火墙端口。
- **轻量零原生编译依赖实现**：
  - 可基于 Node 标准库 `node:crypto` / `node:net` 实现标准 RFC 6455 握手与帧编解码器（校验 `Upgrade: websocket`、`Sec-WebSocket-Key` + GUID `258EAFA5-E914-47DA-95CA-C5AB0DC85B11` SHA-1 签名、解析客户端掩码文本帧/Ping/Pong/Close 帧、限制单帧最大负载 `64 KiB` 防内存耗尽攻击），或引入纯 JS 标准包 `ws`（零 C++ 原生插件），确保 Windows 本地测试与 Ubuntu 24.04 生产服 `deploy-systemd.sh` 一键稳定运行。
- **鉴权机制**：
  - 握手阶段优先从 `Authorization: Bearer <jwt>` 请求头提取令牌（兼容 `?token=<jwt>` 查询参数备用），调用 `verifyJwt(token, jwtSecret)` 校验身份；校验失败直接返回 `HTTP/1.1 401 Unauthorized\r\n\r\n` 并关闭套接字。
  - 支持连接存续期间接收 `{"type":"auth.refresh","token":"<new_jwt>"}` 动态刷新绑定身份，无缝衔接 `v3.1.0` 的后台令牌续期。

### 3.2 `/api/v1/ws` 双向消息协议规格

| 方向 | `type` | 负载关键字段 | 服务端/客户端处理逻辑 |
|---|---|---|---|
| C → S | `ping` | `{ client_ts_ms }` | 立即原路回显 `pong`：`{ type: "pong", client_ts_ms, server_ts_ms }`。 |
| C → S | `arena.subscribe` | `{ code }` | 校验房间存在且当前用户已加入（或返回快照），将该连接加入房间广播组，标记玩家 `connected = true` 并推送最新 `arena.room_state`。 |
| C → S | `arena.unsubscribe` | `{ code }` | 将当前连接移出房间订阅组。 |
| C → S | `arena.ready` | `{ code, ready, start_match? }` | 调用存储层 `setArenaReady`；若房主触发 `start_match: true` 使房间进入 `"playing"`，立即向全房广播 `arena.match_start`（附带 `countdown_ms: 3000`、`server_ts_ms` 与最新 `room`）以同步起跑倒计时，否则广播 `arena.room_state`。 |
| C → S | `arena.select_chart` | `{ code, chart_id, chart_title, difficulty, difficulty_level, chart_hash, market_chart_id? }` | 校验房主权限并更新房间选曲（自动关联市场谱面 ID），立即向全房广播 `arena.room_state`，房客零延迟触发缺谱自动下载。 |
| C → S | `arena.chat` | `{ code, phrase_id }` | 复用存储层快捷短语校验与冷却限流，成功后向全房实时广播 `arena.chat_message`（含最新 `revision` 与消息体）。 |
| C → S | `arena.live_score` | `{ code, score, accuracy, combo, max_combo, grade, finished }` | 更新存储层 `reportArenaProgress`；对进行中比分启用 **250ms 节流广播**（`LIVE_SCORE_THROTTLE_MS = 250`，合并高频上报向同房广播 `arena.live_standings`），当 `finished === true` 时绕过节流**立即全量广播**最新名次与完赛状态。 |
| S → C | `error` | `{ code, message, req_type? }` | 非致命业务校验错误（如非房主切歌、发言冷却），不断开底层 WS 连接。 |

### 3.3 WS 与 HTTP REST 双通道状态完全互通
- 在 `AppOptions` 中支持注入可选 `wsHub?: ArenaWsHub`：
  - 当任何客户端通过传统 HTTP REST 端点（`join`、`leave`、`chart`、`ready`、`progress`、`chat`）修改房间状态时，`app.ts` 同步调用 `wsHub.notifyRoomUpdated(room)`（或 `notifyLiveScore`），确保 **WS 玩家与 HTTP 降级玩家处于同一房间时 100% 实时互通**。
  - 当 WS 套接字异常断开时，启动 `5 秒` 重连宽限计时器；若玩家在 `5 秒` 内重连并重新 `arena.subscribe` 则保持在线无抖动，超时未归才标记 `connected = false` 并广播状态变更。

---

## 4. 客户端 `APIClient`、`SceneArena`、`SceneGame` 与 `TopBar` 全链路协同

### 4.1 `APIClient` 双通道调度、无感回退与延迟遥测 (`src/net/api_client.h/.cpp`)
- **WS 生命周期与测试注入**：
  - 新增 `SetWebSocketClient(std::shared_ptr<IWebSocketClient> wsClient)`、`EnsureWebSocketConnected()`、`DisconnectWebSocket()`；
  - 当玩家处于 `AuthenticatedOnline`（`BootstrapSession`、`Login`、`Register`、`LoginGuest`、`RefreshSession` 成功后）自动异步建立 `/api/v1/ws` 长连接；`Logout()`、`Shutdown()` 或 `SetServerUrl()` 变更时优雅重连/关闭。
- **统一延迟与传输状态查询接口**：
  - `bool IsWebSocketConnected() const;` — 当前是否处于活跃全双工 WS 连接；
  - `int GetLatencyMs() const;` — 当 WS 已连接时返回 `m_wsClient->GetSmoothedRttMs()`；当处于 HTTP 在线降级态时返回最近 HTTP 请求测得的平滑往返耗时（并在空闲期支持低频 `/api/v1/health` 测速更新）；离线时返回 `-1`；
  - `std::string GetNetworkBadgeText() const;` — 格式化输出 `"WS · 23ms"`、`"HTTP · 46ms"`（尚未拿到首次样本时显示 `"WS · --ms"` / `"HTTP · --ms"`）或离线时的 `"离线"`。
- **零中断自动降级保障（Zero-Disruption HTTP Fallback）**：
  - 在 `PumpCallbacks()` 中统一分发收到的 WS 推送事件（房间快照、开赛信号、实时比分、快捷短语）；
  - 提供房间订阅管理 `SubscribeArenaRoom(const std::string& code, ArenaWsListener listener)` 与 `UnsubscribeArenaRoom(const std::string& code)`，重连成功后自动补发当前活跃房间的 `arena.subscribe`；
  - 若 `IsWebSocketConnected() == false`（如反向代理拦截 Upgrade 或断线重连途中），所有操作（准备、切歌、快捷聊天、赛中进度上报、房间状态同步）**自动无缝切换回既有的 `sinceRevision` HTTP 轮询与 REST 接口**，绝不中断当前房间或正在进行的对局；即使在 WS 正常连接期间，仍保留 `8.0s` 超低频 `sinceRevision` 对账轮询作为最终一致性保险。

### 4.2 `SceneArena` 实时响应与同步倒计时 (`src/scene/scene_arena.h/.cpp`)
- 进入房间或创建房间成功后立即注册 WS 房间监听：
  - 房主切歌推送到达时立即刷新谱面卡片并触发缺谱自动下载（`UpdateRoomChartSyncState`）；
  - 玩家进出、准备切换与快捷聊天短语气泡在收到 WS 帧的当帧立即更新渲染；
  - 收到 `arena.match_start`（或轮询检测到 `status == "playing"`）时，展示统一的月夜琉璃开赛同步提示并无感切入 `SceneGame`；
  - 动态轮询节拍控制：WS 在线时将后台兜底轮询周期拉长至 `8.0s`，一旦检测到 WS 断开则自动无缝切回 `1.2s` 增量轮询。

### 4.3 `SceneGame` 高频实时上报与对手分数平滑插值 (`src/scene/scene_game.h/.cpp`)
- **双档位自适应上报**：
  - 对战模式下，当 `APIClient::GetInstance().IsWebSocketConnected()` 为真时，每 **`0.25s`** 通过轻量 WS 帧 `arena.live_score` 上报最新分数、准确率、连击与评级（完赛瞬间立即发送 `finished = true` 并双保险调用一次结算确认）；
  - 当处于 HTTP 降级模式时，自动维持 `1.0s` 间隔的异步 HTTP 上报，避免阻塞工作池。
- **对手分数与名次槽位丝滑插值（全 `0.0~1.0` 归一化布局）**：
  - 升级 `SceneGame::ArenaHudTrackEntry`：
    - 新增 `float targetScore = 0.0f`；收到 WS `arena.live_standings` 或 HTTP 快照时更新 `targetScore`（本地玩家直接绑定实时分）；
    - 每帧 `OnUpdate(float dt)` 执行指数平滑追赶：`displayScore += (targetScore - displayScore) * std::min(1.0f, dt * 10.0f)`（差值 `< 1.0f` 或该对手 `finished == true` 时精准吸附至 `targetScore`），消除数字跳格感；
    - 结合已有的 `visualSlot` → `targetSlot` 纵向名次滑移插值与 `rankFlash` 名次反超流光高亮，呈现电竞级实时同屏竞速 HUD。

### 4.4 `TopBar` 全场景实时延迟胶囊徽章 (`src/ui/top_bar.h/.cpp`)
- 在全局顶栏 `TopBar::Render` 的在线账号胶囊左侧（严格使用 `0.0~1.0` 相对归一化坐标计算宽度、圆角、内边距与字号，自适应 `1080p` / `1440p` / `4K` 及超宽屏）新增半透明磨砂琉璃 **网络状态与延迟探针胶囊**：
  - **指示灯与色板分级**：
    - `WS` 已连接且 `rtt < 80ms`：翠樱青绿呼吸点 + `WS · XXms`；
    - `WS` 已连接且 `80ms <= rtt <= 180ms`：暖珀流金点 + `WS · XXms`；
    - `WS` 已连接且 `rtt > 180ms`：绯樱珊瑚预警点 + `WS · XXms`；
    - `HTTP` 在线降级态：霜月银蓝点 + `HTTP · XXms`；
    - 离线态：墨灰暗点 + `离线`。
  - **点击交互**：鼠标点击该延迟胶囊时，若处于在线状态立即触发一次主动测速探针（`TriggerPingNow()` / 健康检查测速），悬停时高亮胶囊描边。

---

## 5. 互斥子智能体文件域划分与门禁验收标准

### 5.1 并行子智能体互斥文件白名单（Disjoint Subagent Scopes）
1. **Subagent 1（跨平台与原生 WinHTTP WebSocket 引擎域）**：独占新增 `src/net/ws_client.h`、`src/net/ws_client.cpp`，修改根 `CMakeLists.txt`。
2. **Subagent 2（服务端同端口 WS Hub 与双通道广播域）**：独占新增 `server/src/ws_hub.ts`，修改 `server/src/index.ts`、`server/src/app.ts`、`server/package.json`（如需）、`server/tests/server.test.ts`。
3. **Subagent 3（客户端 `APIClient` WS 复用、无感降级与 RTT 遥测域）**：独占修改 `src/net/api_client.h`、`src/net/api_client.cpp`。
4. **Subagent 4（竞技场实时推送与全局 `TopBar` 延迟徽章域）**：独占修改 `src/scene/scene_arena.h`、`src/scene/scene_arena.cpp`、`src/ui/top_bar.h`、`src/ui/top_bar.cpp`。
5. **Subagent 5（演奏舞台平滑插值、C++ 单测与 `--verify-online` 门禁域）**：独占修改 `src/scene/scene_game.h`、`src/scene/scene_game.cpp`、`src/main.cpp`、`tests/CMakeLists.txt`，新增 `tests/test_v320_websocket_and_arena_rt.cpp`。

### 5.2 自动化门禁验收清单
1. **跨平台 C++ 单元测试（`tests/test_v320_websocket_and_arena_rt.cpp` 纳入 `SakuraTests`，Windows MSVC 与 `ci-linux` 双绿）**：
   - 验证 `BuildWebSocketUrl` 对 `http`/`https`、自定义端口、末尾斜杠的规范化转换；
   - 验证 `MockWebSocketClient` 连接握手、15s 心跳 `ping`/`pong` 往返 `rttMs` EWMA 平滑计算、断线自动重连与房间自动重订阅；
   - 验证 `APIClient` 在 WS 在线时走实时推送回调、WS 断连或不可用时零报错自动回退至 `sinceRevision` HTTP 轮询，以及 `GetNetworkBadgeText()` 在 `WS` / `HTTP` / `离线` 三态下的精确格式化；
   - 验证对手实时分数指数插值函数在逐帧推进下的单调收敛性与完赛精确吸附。
2. **服务端单测（`npm --prefix server test`）**：
   - 启动真实 Node HTTP+WS 服务，验证 `/api/v1/ws` 携带有效 Bearer JWT 返回 `101 Switching Protocols`、无效令牌返回 `401`；
   - 验证 `ping`/`pong` 毫秒时间戳回显、双客户端 `arena.subscribe` 房间实时同步、房主 `arena.select_chart` 与 `arena.ready` (`start_match`) 瞬时广播、`arena.chat` 推送、赛中 `arena.live_score` 的 `250ms` 节流合并与 `finished: true` 零延迟结算广播，以及「一端 WS + 一端 HTTP REST」混合房间完全互通。
3. **实机冒烟与端到端在线门禁（`Sakura.exe --smoke-test --verify-play` & `Sakura.exe --verify-online`）**：
   - 全场景 `TopBar` 延迟徽章在 `1600x900` 冒烟截图中布局规整、无重叠裁切；
   - `RunVerifyOnline` 新增 `v3.2.0` 实服全双工联调：两个 `APIClient` 实例通过原生 `WinHttpWebSocketClient` 连接本地实服 `/api/v1/ws`，断言 `IsWebSocketConnected() == true` 且 `GetLatencyMs() > 0`，完成实时建房订阅、准备开赛推送、赛中 `arena.live_score` 实时同步与完赛名次校验，随后主动断开一端 WS 并验证 HTTP 轮询无感降级继续正常工作。
