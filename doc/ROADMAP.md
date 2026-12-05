# Sakura-樱 开发路线图 v7（v0.1.0 → v5.0.0「月夜流光 · 4K 终极版」圆满收官）

- **当前版本：** v5.0.0
- **收官总览：** `v0.1.0 → v5.0.0` 全线 **37 个里程碑版本** 100% 圆满达成 —— **Sakura 5.0「月夜流光 · 4K 终极版」(`stable`) 正式收官发布！**

> 本路线图完整记录并驱动了 Sakura-樱 从 `v0.1.0` 原型引擎迈向 `v5.0.0`「月夜流光 · 4K 终极版」的零人工介入（Unattended Autopilot）持续演进与自动发版闭环。
> 依托 [roadmap/AUTOPILOT_PLAYBOOK.md](roadmap/AUTOPILOT_PLAYBOOK.md) 与 `VERSION.json`，项目已全面交付原生 4K UHD (`3840×2160`) 与 Per-Monitor V2 高 DPI 渲染管线、全链路 UTF-8 零乱码与多语种回退字体栈、流光琉璃多帧图标与 44 枚抗锯齿 `UIIcon`、二维空间焦点导航与全局 `Ctrl+K` 命令面板、Atelier 5.0 智能测速与批量导谱、`VisualQaInspector` (`--verify-4k`) 自动化视觉门禁以及双模 WebSocket 实时在线生态。

---

## 项目概况

| 项目 | 说明 |
|------|------|
| **名称** | Sakura-樱 · 5.0「月夜流光 · 4K 终极版」 |
| **类型** | 混合模式音乐节奏游戏（左手 4K + 空格横梁下落 / 右手鼠标点击滑条 + 双区组合技） |
| **技术栈** | C++20 / SDL3 / 原生 4K UHD + Per-Monitor V2 / CMake / vcpkg / MSVC + TypeScript Hono (WebSocket 在线后端) |
| **目标平台** | Windows 10/11 (64-bit，全矩阵适配 720p ~ 3840×2160 4K UHD 与高 DPI)，核心逻辑兼容 Linux CI |
| **美术风格** | 日系动漫 · 月夜墨樱与流光琉璃 (Moonlit Ink-Sakura & Luminous Glass · 4K Edition) |
| **难度范围** | 1.0 ~ 15.0（含小数定数，内置 21 首官方原创曲目 / 61 张多难度谱面） |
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
      │
      ▼
v4.1.0       (全链路乱码根治：跨平台 UTF-8 路径铁律 + 多语种符号回退字体栈消灭 □ 豆腐块 + GBK/Shift-JIS 智能转码引擎)
      │
      ▼
v4.2.0       (流光琉璃图标重塑：1024 超采样多帧 sakura.ico + 专属 .sakura 谱面图标 + 36 枚抗锯齿 UIIcon 全场景替代伪字符)
      │
      ▼
v4.3.0       (原生 4K 超高清引擎：Per-Monitor V2 高 DPI 坐标精准对齐 + 3840×2160 锐利文字/自适应细分 + 4K 视觉资产与生涯名片)
      │
      ▼
v4.4.0       (UI 布局精修一期：UTF-8 智能省略/走马灯 TextFlow + 制谱工坊双层防碰撞工具栏重构 + 设置中心分类图标与渐隐滚动)
      │
      ▼
v4.5.0       (UI 布局精修二期：选歌大厅双行减负与流光英雄按钮 + 谱面市场动效卡 + 竞技场离线引导卡与全场景 21:9/4K 对齐)
      │
      ▼
v4.6.0       (无障碍导航与效率交互：二维空间键盘焦点环 FocusNavigator + 防穿屏悬浮 Tooltip + 全局 Ctrl+K 模糊命令面板)
      │
      ▼
v4.7.0       (4K 演奏舞台视效进化：4K 高细分丝绸滑条与双区连携能量弦 + 判定星芒爆发层次 + 月影转场帷幕与实时皮肤预览窗)
      │
      ▼
v4.8.0       (Atelier 智能辅助与导谱 Pro：零依赖音频 BPM/首拍自动侦测器 TempoDetector + 谱面段落书签轴 + 多包批量导入自愈)
      │
      ▼
v4.9.0       (自动化视觉门禁与 4K 提速：VisualQaInspector 零缺字/零重叠门禁 + 3840×2160 实机冒烟 + HUD 字形图集合批与异步封面缓存)
      │
      ▼
v5.0.0       (5.0 月夜流光·4K 终极收官：全分辨率/高 DPI 矩阵压测 + 双语安装器与 SHA-256 热更终验 + 全文档同步与 5.0 正式版发布)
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
| v3.1.0 | stable | 全域漫游认证与会话自愈韧性 | `%APPDATA%` 全域漫游凭据双写与便携版自动导入、`BootstrapSessionAsync` 串行续期/静默重登、服务端 60s 令牌轮换宽限期与持久化 JWT 密钥、清理旧弹窗统一 `AccountDrawer` | ✅ 已完成 |
| v3.2.0 | stable | WebSocket 实时竞技场与延迟探针 | `WinHttpWebSocketClient` 与跨平台 `MockWebSocketClient`、服务端同端口 `/api/v1/ws` 实时推送与 250ms 节流比分广播、对手分数平滑插值、HTTP 无感降级与 `TopBar` 实时延迟徽章 | ✅ 已完成 |
| v3.3.0 | stable | 谱面市场流式媒体与断点续传 | 服务端封面/试听派生提取与 HTTP `Range` / `206 Partial Content`、客户端 `.part + .part.meta` 断点续传与 SHA-256 校验、`SceneMarket` 磁盘 LRU 缓存/云端预听与已装谱面一键批量更新 | ✅ 已完成 |
| v3.4.0 | stable | 归一化裁剪滚动与大厅交互精修 | `Renderer` 嵌套裁剪栈与 `ScrollPanel` 弹簧阻尼平滑滚动（含下拉浮层延迟渲染）、`SceneSettings` 跨 6 页实时搜索与视听预览、主菜单「樱华实时看板 (Live Hub)」与三标签零重叠 `SceneSelect` | ✅ 已完成 |
| v3.5.0 | stable | 48kHz 立体声物理音效与响度均衡 | `48kHz` 双声道四级物理合成 `sfx-v6`（6 套音包 + 滑条循环音 + 12 类和风 UI 音效）、双区空间声像定位、`-14 dBFS` 带峰值防爆顶棚的 `LoudnessAnalyzer` 全曲库响度自动归一化 | ✅ 已完成 |
| v3.6.0 | stable | 双区玩法模组与自定义舞台 HUD | `Mirror / Random / Hidden / FadeIn / SuddenDeath / AllPerfectTrial` 模组矩阵、`.skr` Replay v3、四大归一化 HUD 锚点预设、实时早晚 `±ms` 色标与 `S/SS/PB` 目标配速条 | ✅ 已完成 |
| v3.7.0 | stable | 全息回放剧场与深度结算遥测 v2 | 每 `2000ms` 关键帧秒跳与 `0.25x~2.0x` WSOLA 变速的 `ReplayTheater`、`InputOverlay` 遥测、`PerformanceAnalytics` v2（散点漂移曲线、五轨柱状图、`8×8` 热力图与 `12s` 最弱窗口一键特训） | ✅ 已完成 |
| v4.0.0 | stable | 樱华制谱工坊 Atelier 4.0 与正式收官 | 6 级 MIP 频谱分色波形引擎 `WaveformCache`、首拍 `Offset` 拖拽校准、双区框选可逆批处理、6 规则可玩性诊断医官 `Playability Doctor`、一键发谱工坊与 `v4.0.0` 双产物正式收官 | ✅ 已完成 |
| v4.1.0 | stable | 全链路乱码根治与多语种回退字体 | `Utf8ToPath/PathToUtf8` 清零裸 `.string()`、`SakuraFallback` 多符号/日韩繁回退字体栈根除 `□` 豆腐块、`Encoding` 智能转码 `.osz/.pez/.sm` 与 ZIP 文件名、双语安装脚本防乱码 | ✅ 已完成 |
| v4.2.0 | stable | 流光琉璃图标重塑与矢量 UI 图集 | 1024 超采样多帧 `sakura.ico`（含 16/24px 任务栏锐化）与 `.sakura` 专属关联图标 `sakura_chart.ico`、44 枚 1:1 抗锯齿 `UIIcon` 全面替换全界面伪字符图标 | ✅ 已完成 |
| v4.3.0 | stable | 原生 4K UHD 与 Per-Monitor V2 高 DPI | `PerMonitorV2` 清单与高 DPI 逻辑/物理鼠标坐标精准对齐、4K 整像素文字吸附与自适应圆弧细分、`3840×2160` 无边框/窗口预设、4K 背景/徽章资产与 4K 生涯名片导出 | ✅ 已完成 |
| v4.4.0 | stable | 全场景 UI 精修一期（工坊与设置） | `TextFlow` UTF-8 像素省略与走马灯、`SolveHorizontalToolbar` 双层无重叠编辑器工具栏与检查器重构、`ScrollPanel` 上下渐隐留白与 6 大分类带图标设置中心 | ✅ 已完成 |
| v4.5.0 | stable | 全场景 UI 精修二期（选歌与在线中心） | `SceneSelect` 双行筛选减负与右下流光英雄开始按钮、`SceneArena` 离线引导状态卡与建房面板修复、`SceneMarket` 动效预览卡与全大厅 `21:9 / 4K` 对齐 | ✅ 已完成 |
| v4.6.0 | stable | 全界面键盘导航、Tooltip 与命令面板 | `FocusNavigator` 二维空间焦点环与纯键盘丝滑流、`TooltipManager` 防穿屏磨砂提示浮层、全局 `Ctrl+K` 中英模糊搜索命令面板（秒跳场景/曲目/动作） | ✅ 已完成 |
| v4.7.0 | stable | 4K 演奏舞台视效进化与转场演出 | `StageVfxProfile` 4K 高细分丝绸滑条与双区 `Link` 能量弦线、分层判定星芒与低干扰保护、`SceneManager` 月影帷幕转场及设置/选歌内嵌实时动态皮肤预览窗 | ✅ 已完成 |
| v4.8.0 | stable | Atelier 智能测速与外部批量导谱 Pro | 零依赖音频 `TempoDetector` 自动估算 BPM 与首拍 `Offset`、不破坏回放哈希的谱面段落书签轴、`ChartConverter` 多包批量递归导入与缺失封面自动生成 | ✅ 已完成 |
| v4.9.0 | stable | 自动化视觉/乱码门禁与 4K 渲染提速 | `VisualQaInspector` 零缺字/零非法 UTF-8/零控件重叠门禁、`--smoke-test --verify-4k` (`3840×2160`) 实机校验、HUD `GlyphAtlas` 单次合批与 `CoverCache` 异步缩略图预热 | ✅ 已完成 |
| v5.0.0 | stable | Sakura 5.0 月夜流光·4K 终极版收官 | 六大分辨率与高 DPI 全矩阵压测、双产物安装器图标关联与 `Updater` SHA-256 热更新终验、全仓库五大文档升级至 `v5.0.0` 与线上服同步收官 | ✅ 已完成 |

---

## 路线图文件索引

### 自动化执行总控

| 文件 | 说明 |
|------|------|
| [roadmap/AUTOPILOT_PLAYBOOK.md](roadmap/AUTOPILOT_PLAYBOOK.md) | 无人值守连续更新+发布+线上服 SSH 自动部署协议与一键续跑 Prompt |
| [../scripts/autopilot_release.py](../scripts/autopilot_release.py) | 非交互式本地门禁、升版打标、GitHub Release 监控与 `steven-lee.tech` 生产服同步脚本 |

### 分版本实施规范 (v0.8 → v5.0)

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
| [roadmap/V4_1_ENCODING_UTF8_AND_FONT_FALLBACK.md](roadmap/V4_1_ENCODING_UTF8_AND_FONT_FALLBACK.md) | `v4.1.0` | 全链路 UTF-8 路径清零、多语种符号回退字体栈根除 `□` 豆腐块与 GBK/Shift-JIS 智能转码引擎 |
| [roadmap/V4_2_LUMINOUS_ICONS_AND_VECTOR_ATLAS.md](roadmap/V4_2_LUMINOUS_ICONS_AND_VECTOR_ATLAS.md) | `v4.2.0` | 流光琉璃多尺寸桌面/谱面 `.ico` 图标重制与 36 枚抗锯齿 `UIIcon` 全场景去伪字符图标化 |
| [roadmap/V4_3_NATIVE_4K_UHD_AND_HIDPI_ENGINE.md](roadmap/V4_3_NATIVE_4K_UHD_AND_HIDPI_ENGINE.md) | `v4.3.0` | 原生 4K UHD (`3840×2160`) 渲染管线、Per-Monitor V2 高 DPI 坐标对齐、4K 视觉资产与 4K 生涯名片 |
| [roadmap/V4_4_UI_REFINEMENT_EDITOR_AND_SETTINGS.md](roadmap/V4_4_UI_REFINEMENT_EDITOR_AND_SETTINGS.md) | `v4.4.0` | `TextFlow` 省略/走马灯排版、制谱工坊双层零碰撞工具栏重构与设置中心分类图标/渐隐滚动 |
| [roadmap/V4_5_UI_REFINEMENT_SELECT_AND_ONLINE_HUB.md](roadmap/V4_5_UI_REFINEMENT_SELECT_AND_ONLINE_HUB.md) | `v4.5.0` | 选歌大厅层级减负与流光英雄按钮、谱面市场动效卡与竞技场离线状态引导卡精修 |
| [roadmap/V4_6_UX_NAVIGATION_TOOLTIPS_AND_PALETTE.md](roadmap/V4_6_UX_NAVIGATION_TOOLTIPS_AND_PALETTE.md) | `v4.6.0` | 二维空间键盘焦点导航器 `FocusNavigator`、防穿屏悬浮 `Tooltip` 与全局 `Ctrl+K` 命令面板 |
| [roadmap/V4_7_STAGE_4K_VFX_AND_TRANSITIONS.md](roadmap/V4_7_STAGE_4K_VFX_AND_TRANSITIONS.md) | `v4.7.0` | 4K 演奏舞台高清音符/滑条/连携弦线视效、月影转场帷幕与实时动态皮肤预览窗 |
| [roadmap/V4_8_ATELIER_TEMPO_AI_AND_IMPORTER_PRO.md](roadmap/V4_8_ATELIER_TEMPO_AI_AND_IMPORTER_PRO.md) | `v4.8.0` | 音频智能 BPM/首拍自动侦测器 `TempoDetector`、谱面段落书签轴与多包批量导入器 Pro |
| [roadmap/V4_9_VISUAL_QA_GATE_AND_4K_PERFORMANCE.md](roadmap/V4_9_VISUAL_QA_GATE_AND_4K_PERFORMANCE.md) | `v4.9.0` | `VisualQaInspector` 自动化乱码/重叠门禁、`3840×2160` 4K 冒烟校验、HUD 字形图集合批与异步封面缓存 |
| [roadmap/V5_0_ULTIMATE_4K_POLISH_AND_RELEASE.md](roadmap/V5_0_ULTIMATE_4K_POLISH_AND_RELEASE.md) | `v5.0.0` | Sakura 5.0「月夜流光 · 4K 终极版」全分辨率压测、安装热更终验、全文档同步与正式版收官 |

### 历史归档与参考文档

| 文件 | 内容 |
|------|------|
| [old_reference/ROADMAP_v2_phases0-3.md](old_reference/ROADMAP_v2_phases0-3.md) | Phase 0~3 完整开发记录（已归档） |
| [roadmap/PHASE4_CONTENT.md](roadmap/PHASE4_CONTENT.md) ~ [PHASE8_ONLINE.md](roadmap/PHASE8_ONLINE.md) | v3 路线图阶段草稿归档 |
| [RELEASE_REVIEW_0.6.0.md](RELEASE_REVIEW_0.6.0.md) | v0.6.0 全项目修复与交付验证基线 |
| [roadmap/APPENDICES.md](roadmap/APPENDICES.md) | 模块目录与场景流转附录 |

---

## 当前状态

- **终态收官版本：** `v5.0.0`（Sakura 5.0「月夜流光 · 4K 终极版」· `stable` 正式通道）
- **核心终态交付：** 原生 **4K UHD (`3840×2160`) 与 Per-Monitor V2 高 DPI 渲染管线**（含 `ComputeSafeAspectViewport` 超宽屏安全视口、`GlyphAtlas` 单次合批 ASCII HUD、`CoverCache` `.skthumb` 异步缩略图缓存与 `3840×2160` 4K 生涯名片导出）、**全链路 UTF-8 零乱码体系**（`Utf8ToPath/PathToUtf8`、`SakuraFallback` 多语种回退字体栈、UTF-8/GB18030/Shift-JIS 智能转码、1024 超采样多帧流光琉璃图标与 44 枚抗锯齿 `UIIcon`）、**全界面无障碍效率交互**（`TextFlow` 省略/走马灯、`SolveHorizontalToolbar` 双层零重叠工具栏、`FocusNavigator` 二维空间焦点环、`TooltipManager` 磨砂提示与全局 `Ctrl+K` `CommandPalette` 模糊命令面板）、**4K 演奏舞台视效进化**（`StageVfxProfile` 高细分丝绸滑条、双区连携能量弦、月影帷幕转场与实时皮肤预览窗）、**樱华制谱工坊 Atelier 5.0**（6 级 MIP 波形缓存 `WaveformCache`、`TempoDetector` 智能 BPM/首拍侦测、零哈希副作用段落书签 `bookmarks`、`ChartConverter::ImportExternalBatch` 递归批量导入与自动封面生成、6 规则 `Playability Doctor` 与一键工坊发布）、**自动化视觉质量门禁**（`VisualQaInspector` + `--smoke-test --verify-4k`），以及全息回放剧场 `ReplayTheater`、深度结算遥测 `PerformanceAnalytics` v2、48kHz 立体声物理音效 `sfx-v6` + `LoudnessAnalyzer`、原生 WinHTTP WebSocket 实时竞技场、HTTP `Range` 断点续传谱面市场、`Updater` v2 SHA-256 原子热更新、全域漫游 DPAPI `AuthStore` 与 21 首官方原创曲库（共 61 张谱面，最高 Master 15.0）。
- **里程碑状态：** 自 `v0.1.0` 基线至 `v5.0.0`「月夜流光 · 4K 终极版」全部 **37 个里程碑版本** 均已 **✅ 已完成**，双产物发行包（便携 `.zip` + Inno Setup `-setup.exe`）、全仓库五大文档与线上生产服务已全面同步收官。
