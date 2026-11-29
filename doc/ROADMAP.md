# Sakura-樱 开发路线图 v6（全自动持续迭代与发布版：v0.1 → v4.0）

> 本路线图面向 **零人工介入（Unattended Autopilot）** 持续迭代与自动发版设计。
> 任意 Copilot 会话只需读取 [roadmap/AUTOPILOT_PLAYBOOK.md](roadmap/AUTOPILOT_PLAYBOOK.md) 与 `VERSION.json`，即可自动完成「代码实现 → 本地构建/单测/实机冒烟校验 → 打包 → 非交互升版打标 → 推送 `main` 与 Tag → 监控 GitHub Actions 产出 Release → 自动进入下一版本」完整闭环。

---

## 项目概况

| 项目 | 说明 |
|------|------|
| **名称** | Sakura-樱 |
| **类型** | 混合模式音乐节奏游戏（左手 4K + 空格横梁下落 / 右手鼠标点击滑条 + 双区组合技） |
| **技术栈** | C++20 / SDL3 / CMake / vcpkg / MSVC + TypeScript Hono (v1.1+ 在线后端) |
| **目标平台** | Windows 10/11 (64-bit)，核心逻辑兼容 Linux CI |
| **美术风格** | 日系动漫 · 月夜墨樱与流光琉璃 (Moonlit Ink-Sakura & Luminous Glass) |
| **难度范围** | 1.0 ~ 15.0（含小数） |
| **音符体系** | Tap / Hold / ThumbBar(空格) / Circle / Slider / Link(跨区同押) / Synergy(樱绽组合技) |

---

## 版本演进总览

```text
v0.1~v0.7-alpha (已完成基线)
      │
      ▼
v0.8.0-alpha (空格横梁 + 键鼠组合技 + Fever 满开槽 + Chart v3)
      │
      ▼
v0.8.1-alpha (通用音频分析制谱管线 + 官方精选曲包 8~10 首入库)
      │
      ▼
v0.9.0-beta  (WSOLA 变速不变调 + 全屏深度结算报告 + 工房 v3 / .sakura 谱面包)
      │
      ▼
v0.9.1-beta  (Windows 原生 MP4 背景视频舞台 + F3 性能诊断面板 + 时钟抗漂移)
      │
      ▼
v1.0.0       (正式版收官：全量压测 + Inno Setup .exe 安装器与便携 .zip 双产物 CI)
      │
      ▼
v1.1.0       (在线生态一期：内建 Hono 双模服务端 + WinHTTP 网络层 + 自动更新 + 全球排行榜)
      │
      ▼
v1.2.0       (在线生态二期：游戏内在线谱面市场 SceneMarket + 工房一键发布 + 多端云同步)
      │
      ▼
v1.3.0       (核心手感重塑：全场景小数等级统一 + 3xR防误触 + 锁线消残影强打击感 + 同押多压提示 + Δt自适应重制全曲库)
      │
      ▼
v1.4.0       (竞技挑战进阶：樱华道场段位认定6阶考级 + 继承血槽称号徽章 + 全球每日挑战榜 + 命名多曲单)
      │
      ▼
v1.5.0       (视听演出进化：SkinManager 4套内置皮肤与打击音包 + Chart v4 舞台脉冲滤镜演出与双语同步歌词)
      │
      ▼
v1.6.0       (同场竞速联机：PB/线上回放幽灵对手实时分差与幽灵光标 + SceneArena 在线多人房间对战)
      │
      ▼
v1.7.0       (生态互通扩充：Phira .pez / osu! .osz / SM .sm 双区智能谱面转换器 + 原创曲包 Vol.04 6首新曲)
      │
      ▼
v2.0.0       (2.0 终极收官：游戏内静默流式热更新原子自重启 + B30/R10 Sakura Rating 与高清 PNG 生涯名片导出)
      │
      ▼
v2.1.0       (认证持久化与账户升级：DPAPI 加密 auth_session.json + Refresh Token 轮换 + 游客转正与离线会话保留)
      │
      ▼
v2.2.0       (在线传输与竞技场加固：WinHTTP 长连接池与双工作队列 + SWR ETag 缓存 + 统一离线队列与 Arena 自动下谱重连)
      │
      ▼
v2.3.0       (全场景 UI 焕新与选歌交互：修复选歌记忆覆盖 + 全局 TopBar/AccountDrawer + 平滑滚动/NPS 曲线 + CJK 输入法与超宽屏适配)
      │
      ▼
v2.4.0       (低延迟音频与多维音效：miniaudio 低延迟档位 + 音频设备切换与热插拔自愈 + 10类12路软限幅打击音池 + 双轨选歌交叉淡入与菜单 BGM)
      │
      ▼
v2.5.0       (劲敌社交与全链路打磨：玩家档案卡弹窗 ProfileCardModal + 关注与劲敌排行榜 + 选歌劲敌分差徽章 + Top 100 Rating 天梯榜)
      │
      ▼
v3.0.0       (3.0 赛季排位与曲包收官：Season Ranked 赛季排位与 SP 段位体系 + 官方原创曲包 Vol.05 六首真曲最高 Lv.15.0)
      │
      ▼
v3.1.0       (全域漫游认证与会话韧性：%APPDATA% 漫游保险箱双写与便携版自动导入 + 串行会话自愈 + 60s 刷新宽限窗 + 统一账号抽屉)
      │
      ▼
v3.2.0       (WebSocket 实时竞技场与延迟探针：WinHTTP 原生 WS 全双工连接 + Hono 同端口 WS Hub + 实时比分平滑插值与 RTT 徽章)
      │
      ▼
v3.3.0       (谱面市场流式分发与 Range 续传：HTTP Range 206 分片流式传输 + 断点续传与 SHA-256 校验 + 大体积谱面包高速安装)
      │
      ▼
v3.4.0       (丝滑滚动容器与大厅交互打磨：通用虚拟化惯性滚动组件 + 曲库/市场/天梯高帧率裁剪渲染 + 在线中心导航动效精修)
      │
      ▼
v3.5.0       (立体声母带音频与响度归一化：轨道/光标真立体声声像混音 + LUFS 响度自动均衡 + 母带级防削波动态限幅)
      │
      ▼
v3.6.0       (多维玩法模组与自定义舞台 HUD：Mirror/Random/Hidden/Sudden/Hard 模组矩阵 + 模组倍率规则 + 可定制舞台 HUD 布局)
      │
      ▼
v3.7.0       (回放剧场控制与高阶演奏分析：支持进度跳转与倍速的 Replay Theater + 双区误差散点分布图 + 分段稳定性诊断报告)
      │
      ▼
v4.0.0       (4.0 樱华工房声波精编与正式收官：双声道高精波形包络与瞬态对齐辅助 + 批处理制谱增强 + 全链路压测与 4.0 正式版发布)
```

| 版本 | 通道 | 阶段主题 | 核心交付物 | 状态 |
|------|------|----------|------------|------|
| v0.1 ~ v0.7.0 | dev/alpha | Phase 0~6 基建至琉璃焕新 | 核心引擎、双区玩法、确定性回放、夜樱琉璃视觉、离线录制 | ✅ 已完成 |
| v0.8.0 ~ v0.9.1 | alpha/beta | Chart v3、WSOLA 与 MP4 舞台 | 空格横梁、组合技、曲包、WSOLA 变速、深度结算、MP4 BGA | ✅ 已完成 |
| v1.0.0 ~ v1.2.0 | stable | 双产物正式发行与在线生态 | Inno Setup 双产物、双模后端、排行榜、谱面市场、云同步 | ✅ 已完成 |
| v1.3.0 | stable | 核心手感重塑与全曲库重制 | 难度/小数等级统一、3xR重开、消除左手下落残影、强打击特效音效、多压/跨区同押提示、Δt自适应重制15曲 | ✅ 已完成 |
| v1.4.0 | stable | 樱华道场段位、日榜与曲单 | `SceneCourse` 多曲连奏段位考核（继承血槽+称号徽章）、每日挑战榜、命名多曲单收藏夹 | ✅ 已完成 |
| v1.5.0 | stable | 自定义皮肤包与 Chart v4 演出 | 落地 `skin_path`（4套内置皮肤+打击音包）、Chart v4 舞台演出事件与时间轴双语歌词 | ✅ 已完成 |
| v1.6.0 | stable | 幽灵伴跑竞速与在线多人对战 | 单人 PB/线上回放实时分差条与幽灵光标、`SceneArena` 多人建房同步竞技与领奖台 | ✅ 已完成 |
| v1.7.0 | stable | Phira/osu!/SM 转换与曲包 Vol.04 | 原生解析 Phira `.pez` (Official/RPE)、`.osz`、`.sm` 转双区谱面、6首原创曲包 Vol.04 | ✅ 已完成 |
| v2.0.0 | stable | 静默热更新自重启与 B30 生涯名片 | 后台流式下载+SHA256校验+PowerShell原子热替换自重启、B30/R10 Rating 与高清 PNG 名片导出 | ✅ 已完成 |
| v2.1.0 | stable | 认证持久化与游客账户升级 | Windows DPAPI 加密独立 `auth_session.json`、服务端 Refresh Token 轮换、游客无损升级正式账号、离线登录态保留 | ✅ 已完成 |
| v2.2.0 | stable | 在线传输连接池与 Arena 同步增强 | WinHTTP Keep-Alive 连接池、双工作队列与请求防抖、SWR ETag 缓存、统一离线队列、`SceneArena` 自动下载谱面与断线重连 | ✅ 已完成 |
| v2.3.0 | stable | 全场景 UI 焕新与选歌体验重构 | 修复 `SceneSelect` 末次谱面记忆覆盖、全局 `TopBar` 与 `AccountDrawer`、平滑滚动与 NPS 密度图、CJK IME 光标跟随与密码掩码、超宽屏适配 | ✅ 已完成 |
| v2.4.0 | stable | 低延迟音频管线与打击音效混音 | `miniaudio` 延迟档位控制、输出设备选择与热插拔恢复、10 类 12 路带软限幅打击音效池、选歌双轨交叉淡入淡出与主菜单 BGM | ✅ 已完成 |
| v2.5.0 | stable | 劲敌社交体系与玩家档案名片 | 服务端 `user_follows` 与个人主页接口、`ProfileCardModal` 档案弹窗、劲敌专属排行榜、选歌劲敌分差徽章、全球 Top 100 Rating 天梯 | ✅ 已完成 |
| v3.0.0 | stable | 赛季排位天梯与原创曲包 Vol.05 | Season Ranked 赛季排位模式与 SP 段位晋升体系、官方原创曲包 Vol.05（6 首真实 Suno 曲目，最高定数 Lv.15.0）与 3.0 正式版定稿 | ✅ 已完成 |
| v3.1.0 | stable | 全域漫游认证与会话自愈韧性 | `%APPDATA%` 全域漫游凭据双写与便携版自动导入、`BootstrapSessionAsync` 串行续期/静默重登、服务端 60s 令牌轮换宽限期与持久化 JWT 密钥、清理旧弹窗统一 `AccountDrawer` | ⏳ 待推进 |
| v3.2.0 | stable | WebSocket 实时竞技场与延迟探针 | `WinHttpWebSocketClient` 与跨平台 `MockWebSocketClient`、服务端同端口 `/api/v1/ws` 实时推送与 250ms 节流比分广播、对手分数平滑插值、HTTP 无感降级与 `TopBar` 实时延迟徽章 | ⏳ 待推进 |
| v3.3.0 | stable | 谱面市场流式分发与断点续传 | 服务端流式文件读取与 HTTP `Range` / `206 Partial Content` 支持、客户端分片断点续传与 SHA-256 校验、`SceneMarket` 流式下载进度反馈 | ⏳ 待推进 |
| v3.4.0 | stable | 虚拟化平滑滚动与大厅交互打磨 | 统一惯性滚动与视口裁剪组件、`SceneSelect` / `SceneMarket` / 排行榜列表高帧率滚动优化、在线大厅与导航交互细节精修 | ⏳ 待推进 |
| v3.5.0 | stable | 立体声母带总线与响度归一化 | 键盘轨道与鼠标空间坐标真立体声声像定位、曲目试听与演奏 LUFS 响度自动归一化、母带动态软限幅与频谱表现升级 | ⏳ 待推进 |
| v3.6.0 | stable | 玩法模组矩阵与自定义舞台 HUD | Mirror / Random / Hidden / Sudden / Hard 等 Gameplay Mods 体系、模组分数/PP 结算规则与徽章标记、模块化自定义 HUD 布局 | ⏳ 待推进 |
| v3.7.0 | stable | 回放剧场与高阶判定数据分析 | 时间轴任意拖拽与倍速控制的 Replay Theater、左手轨道偏差直方图与右手点击热力散点、乐段稳定性与失误归因深度报告 | ⏳ 待推进 |
| v4.0.0 | stable | 工房高阶声波精编与 4.0 正式收官 | `SceneEditor` 高精度音频波形包络渲染与拍点瞬态吸附、多音符批处理工具与谱面质检升级、全量回归压测与 `v4.0.0` 双产物正式发行 | ⏳ 待推进 |

---

## 路线图文件索引

### 自动化执行总控

| 文件 | 说明 |
|------|------|
| [roadmap/AUTOPILOT_PLAYBOOK.md](roadmap/AUTOPILOT_PLAYBOOK.md) | 无人值守连续更新+发布+线上服 SSH 自动部署协议与一键续跑 Prompt |
| [../scripts/autopilot_release.py](../scripts/autopilot_release.py) | 非交互式本地门禁、升版打标、GitHub Release 监控与 `steven-lee.tech` 生产服同步脚本 |

### 分版本实施规范 (v0.8 → v4.0)

| 文件 | 覆盖版本 | 内容 |
|------|----------|------|
| [roadmap/V0_8_SYNERGY_AND_SONGS.md](roadmap/V0_8_SYNERGY_AND_SONGS.md) | `v0.8.0-alpha`、`v0.8.1-alpha` | 空格横梁、Link/Synergy 组合技、Fever 槽、Chart v3 与音频自动制谱曲包 |
| [roadmap/V0_9_PRO_TOOLS_AND_BGA.md](roadmap/V0_9_PRO_TOOLS_AND_BGA.md) | `v0.9.0-beta`、`v0.9.1-beta` | WSOLA 变速不变调、全屏详细结算报告、工房 v3、`.sakura` 包与 MP4 视频舞台 |
| [roadmap/V1_0_OFFICIAL_RELEASE.md](roadmap/V1_0_OFFICIAL_RELEASE.md) | `v1.0.0` | Inno Setup 安装器、双产物 GitHub Release 流水线、全量回归与正式版定稿 |
| [roadmap/V1_1_1_2_ONLINE_ECOSYSTEM.md](roadmap/V1_1_1_2_ONLINE_ECOSYSTEM.md) | `v1.1.0`、`v1.2.0` | 内建 Hono 双模后端、WinHTTP 客户端、自动更新、全球排行榜、谱面市场与云同步 |
| [roadmap/V1_3_GAMEPLAY_FEEL_AND_RECHART.md](roadmap/V1_3_GAMEPLAY_FEEL_AND_RECHART.md) | `v1.3.0` | 小数等级统一、`R`键三连防误触、消除下落残影、强打击感视听、同押提示与 Δt 自适应谱面重制 |
| [roadmap/V1_4_COURSE_DAILY_AND_COLLECTIONS.md](roadmap/V1_4_COURSE_DAILY_AND_COLLECTIONS.md) | `v1.4.0` | 樱华道场段位认定、继承血槽称号徽章、每日挑战日榜与命名多曲单 |
| [roadmap/V1_5_SKINS_AND_STAGE_V4.md](roadmap/V1_5_SKINS_AND_STAGE_V4.md) | `v1.5.0` | 自定义皮肤与打击音包系统、Chart Format v4 舞台演出事件与双语歌词 |
| [roadmap/V1_6_GHOST_AND_MULTIPLAYER.md](roadmap/V1_6_GHOST_AND_MULTIPLAYER.md) | `v1.6.0` | 幽灵对手实时分差与幽灵光标、`SceneArena` 在线多人对战房间 |
| [roadmap/V1_7_PHIRA_CONVERTER_AND_VOL4.md](roadmap/V1_7_PHIRA_CONVERTER_AND_VOL4.md) | `v1.7.0` | Phira `.pez` / osu! `.osz` / SM `.sm` 智能双区谱面转换器与曲包 Vol.04 |
| [roadmap/V2_0_SELF_UPDATER_AND_CAREER.md](roadmap/V2_0_SELF_UPDATER_AND_CAREER.md) | `v2.0.0` | 游戏内静默下载热更新自重启、B30/R10 Rating 潜力值与生涯名片 PNG 导出 |
| [roadmap/V2_1_AUTH_PERSISTENCE_AND_ACCOUNT.md](roadmap/V2_1_AUTH_PERSISTENCE_AND_ACCOUNT.md) | `v2.1.0` | Windows DPAPI 持久化会话存储、Refresh Token 轮换、游客账号转正与离线登录态保持 |
| [roadmap/V2_2_ONLINE_TRANSPORT_AND_ARENA.md](roadmap/V2_2_ONLINE_TRANSPORT_AND_ARENA.md) | `v2.2.0` | WinHTTP Keep-Alive 连接池、双工作队列、SWR ETag 缓存、统一离线队列与 `SceneArena` 自动下谱重连 |
| [roadmap/V2_3_UI_OVERHAUL_AND_SELECT_UX.md](roadmap/V2_3_UI_OVERHAUL_AND_SELECT_UX.md) | `v2.3.0` | 选歌记忆修复、全局 `TopBar` / `AccountDrawer`、平滑滚动与 NPS 密度曲线、CJK 输入法跟随与超宽屏布局 |
| [roadmap/V2_4_LOW_LATENCY_AUDIO_AND_SFX.md](roadmap/V2_4_LOW_LATENCY_AUDIO_AND_SFX.md) | `v2.4.0` | `miniaudio` 低延迟档位、输出设备选择与热插拔自愈、10 类 12 路软限幅音效池、选歌双轨交叉淡入与菜单 BGM |
| [roadmap/V2_5_RIVALS_SOCIAL_AND_POLISH.md](roadmap/V2_5_RIVALS_SOCIAL_AND_POLISH.md) | `v2.5.0` | 关注关系与玩家主页接口、`ProfileCardModal` 档案卡、劲敌榜、选歌分差徽章与 Top 100 Rating 天梯 |
| [roadmap/V3_0_SEASON_RANKED_AND_VOL5.md](roadmap/V3_0_SEASON_RANKED_AND_VOL5.md) | `v3.0.0` | Season Ranked 赛季排位与 SP 段位体系、官方原创曲包 Vol.05（6 首新曲最高 Lv.15.0）与 3.0 收官打磨 |
| [roadmap/V3_1_ROAMING_AUTH_AND_SESSION.md](roadmap/V3_1_ROAMING_AUTH_AND_SESSION.md) | `v3.1.0` | `%APPDATA%` 全域漫游凭据保险箱双写、`BootstrapSessionAsync` 串行会话自愈、服务端 60s 令牌轮换宽限窗与统一 `AccountDrawer` |
| [roadmap/V3_2_WEBSOCKET_ARENA_AND_PING.md](roadmap/V3_2_WEBSOCKET_ARENA_AND_PING.md) | `v3.2.0` | WinHTTP 原生 WebSocket 客户端、Hono 同端口 `/api/v1/ws` 实时对战中心、250ms 比分广播平滑插值、HTTP 无感降级与 `TopBar` 延迟探针 |
| [roadmap/V3_3_MARKET_STREAMING_AND_RANGE.md](roadmap/V3_3_MARKET_STREAMING_AND_RANGE.md) | `v3.3.0` | 在线谱面市场流式传输、HTTP `Range` 分片断点续传、SHA-256 完整性校验与大包下载体验升级 |
| [roadmap/V3_4_SCROLL_UI_AND_HUB_POLISH.md](roadmap/V3_4_SCROLL_UI_AND_HUB_POLISH.md) | `v3.4.0` | 全场景虚拟化惯性平滑滚动容器、曲库/市场/排行榜高帧率渲染优化与在线大厅交互打磨 |
| [roadmap/V3_5_STEREO_MASTER_AUDIO_AND_LOUDNESS.md](roadmap/V3_5_STEREO_MASTER_AUDIO_AND_LOUDNESS.md) | `v3.5.0` | 真立体声空间声像打击混音、LUFS 响度自动归一化与母带级防削波动态总线 |
| [roadmap/V3_6_GAMEPLAY_MODS_AND_CUSTOM_HUD.md](roadmap/V3_6_GAMEPLAY_MODS_AND_CUSTOM_HUD.md) | `v3.6.0` | 多维演奏模组（Mirror/Random/Hidden/Sudden/Hard）、模组倍率计分规则与模块化自定义舞台 HUD |
| [roadmap/V3_7_REPLAY_THEATER_AND_ANALYTICS.md](roadmap/V3_7_REPLAY_THEATER_AND_ANALYTICS.md) | `v3.7.0` | 全功能进度跳转与倍速回放剧场、双区判定误差热力散点图与乐段稳定性深度分析 |
| [roadmap/V4_0_ATELIER_WAVEFORM_AND_RELEASE.md](roadmap/V4_0_ATELIER_WAVEFORM_AND_RELEASE.md) | `v4.0.0` | 樱华工房双声道高精波形时轴、瞬态拍点辅助精编、全链路压测与 `v4.0.0` 正式版收官 |

### 历史归档与参考文档

| 文件 | 内容 |
|------|------|
| [old_reference/ROADMAP_v2_phases0-3.md](old_reference/ROADMAP_v2_phases0-3.md) | Phase 0~3 完整开发记录（已归档） |
| [roadmap/PHASE4_CONTENT.md](roadmap/PHASE4_CONTENT.md) ~ [PHASE8_ONLINE.md](roadmap/PHASE8_ONLINE.md) | v3 路线图阶段草稿归档 |
| [RELEASE_REVIEW_0.6.0.md](RELEASE_REVIEW_0.6.0.md) | v0.6.0 全项目修复与交付验证基线 |
| [roadmap/APPENDICES.md](roadmap/APPENDICES.md) | 模块目录与场景流转附录 |

---

## 当前状态

- **当前版本：** v3.7.0
- **当前交付：** 游戏内静默流式热更新与原子自重启引擎（`Updater` v2 自动识别安装版/便携版、`SHA256SUMS.txt` 严格摘要校验与 PowerShell / Inno Setup 保档热替换重启）、双区潜力值 **Sakura Rating (B30 + R10)** 星阶体系与 `SceneStats` 5×6 矩阵及 `1920×1080` 月夜墨樱生涯战绩名片 PNG 导出、跨格式双区智能谱面转换引擎（`ChartConverter` 原生支持 Phira `.pez` Official/RPE、osu! `.osz` Mode 0/3、StepMania `.sm` 拖拽与文件选择器一键转双区 Chart v4，内置 RFC 1951 Deflate ZIP 解压）、15 首纯 Suno OGG 官方原创曲库（Vol.02～Vol.04 共 43 张多难度谱面，零合成 WAV 占位曲）、单人 PB/线上回放幽灵对手同屏竞速（`GhostRunner`）、在线多人对战大厅（`SceneArena`）、完整双域协同演奏（Chart v4 舞台演出与双语同步歌词）、`SkinManager` 4 套内置主题皮肤与 6 套打击音包、樱华道场 6 阶段位认定、UTC+8 每日挑战全球日榜、命名多曲单、在线谱面市场（`SceneMarket`）与多端幂等云存档同步。
- **里程碑状态：** `v0.8.0-alpha` 至 `v3.0.0` 前十九个规划里程碑版本已 100% 完成研发、全链路门禁验证并正式发布上线（GitHub Releases 双产物及官方生产在线服 `https://steven-lee.tech:233` 均已同步运行在 `v3.0.0` 正式版）；下一阶段活跃迭代战役为 `v3.1.0 → v4.0.0` 共八个里程碑版本。
