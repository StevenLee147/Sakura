# Phase v3.6 详细规格：双区模组变奏系统（Gameplay Mods）与舞台自定义 HUD

覆盖版本：`v3.6.0`（通道：`stable`，版本钩子升级：`minor`）。

---

## 1. 双区模组变奏系统 `sakura::game::GameplayMods` (`src/game/gameplay_mods.h/.cpp`, `src/game/play_session.*`, `src/game/replay.*`)

### 1.1 跨平台零 SDL 依赖模组引擎 (`src/game/gameplay_mods.h/.cpp` 纳入 `sakura-game-logic`)
- **模块定位与构建注册**：
  - 新建 `src/game/gameplay_mods.h` 与 `src/game/gameplay_mods.cpp`，严格保持零 SDL3 / 零平台窗口依赖，并注册进根 `CMakeLists.txt` 的 `sakura-game-logic` 静态库，确保 Windows MSVC 与 Linux `ci-linux` 单测 100% 共享同一套确定性变换与资格裁定逻辑。
- **`ModFlags` 位掩码定义与组合规则**：
  - 在 `namespace sakura::game` 中定义强类型位掩码 `ModFlags`（底层 `uint32_t`）及位运算辅助函数：

  | 枚举项 | 位值 | 缩写铭牌 | 核心双区作用机制 | 互斥/叠加组 |
  |---|---|---|---|---|
  | `ModFlags::None` | `0u` | — | 标准原谱模式 | — |
  | `ModFlags::Mirror` | `1u << 0` | `MR` | 4K 标准轨镜像 `3 - lane`（保留第 5 轨 `Space` 横梁 `lane == 4` 不变，同步映射 `MouseNote::requireLane ∈ [0..3]` 为 `3 - requireLane`）+ 鼠标区归一化横坐标镜像 `1.0f - x`（含 `Circle` 与 `Slider` 全部 `sliderPath` 锚点） | 与 `Random` 同属轨道变换组（UI 互斥） |
  | `ModFlags::Random` | `1u << 1` | `RD` | 基于 32 位确定性种子对 4K 标准轨 `0..3` 执行 Fisher-Yates 全排列置换，严格保留大拇指横梁轨 `lane == 4` 原位不变，并同步映射 `MouseNote::requireLane ∈ [0..3]` | 与 `Mirror` 同属轨道变换组（UI 互斥） |
  | `ModFlags::Hidden` | `1u << 2` | `HD` | 下隐视觉模组：键盘音符进入下半程后平滑淡出至完全隐形；鼠标音符接近圈收缩至后半程同步淡出 | 可与 `FadeIn` 叠加构成中段窄窗闪烁 |
  | `ModFlags::FadeIn` | `1u << 3` | `FI` | 上隐视觉模组：键盘音符在上半程保持隐形，进入中段后平滑显现；鼠标音符接近圈前半程隐形后淡入 | 可与 `Hidden` 叠加构成中段窄窗闪烁 |
  | `ModFlags::SuddenDeath` | `1u << 4` | `SD` | 暴死严苛模组：任意音符产生 `JudgeResult::Miss` 或 `JudgeResult::Bad` 时立即判定本局挑战失败并中止会话 | 与 `AllPerfectTrial` 同属严苛判定组（UI 互斥） |
  | `ModFlags::AllPerfectTrial` | `1u << 5` | `AP` | 全完美试炼模组：任意音符产生非 `JudgeResult::Perfect` 判定（含 `Great` / `Good` / `Bad` / `Miss`）立即触发失败或无感秒重开 | 与 `SuddenDeath` 同属严苛判定组（UI 互斥） |

- **跨编译器一致的确定性 `Random` 置换算法**：
  - 严禁使用依赖标准库实现细节的 `std::uniform_int_distribution`；必须在 `gameplay_mods.cpp` 内置显式 32 位无符号确定性生成器（`SplitMix32`）：
    - 输入 `uint32_t seed`（若开启 `Random` 时传入 `seed == 0`，在开局初始化阶段生成非零 32 位随机种子并写回 `PlayOptions::modSeed`）；
    - 对初始数组 `{0, 1, 2, 3}` 自 `i = 3` 递减至 `1` 执行 Fisher-Yates 交换；若首次置换恰好退化为恒等排列 `{0, 1, 2, 3}`，自动推进一次 PRNG 重新抽样直至产生非恒等有效重排，确保开启 `Random` 必然带来真实键位变奏，且相同非零 `seed` 在任意平台重放时映射表 `std::array<int, 4>` 100% 逐位一致；
    - `lane == kThumbLaneIndex (4)` 与 `requireLane == 4` / `requireLane == kSynergyRightClick (5)` 始终保持原值不变；
    - 若底层 API 同时传入 `Mirror | Random` 位掩码，按固定规范顺序（先 `Mirror` 后 `Random`）执行变换，杜绝未定义行为。
- **视觉遮蔽透明度纯函数契约**：
  - 提供无渲染依赖的纯计算接口 `float ComputeModNoteAlpha(uint32_t modFlags, float normalizedProgress)`（`normalizedProgress ∈ [0.0f, 1.0f]`，`0.0f` 表示音符生成顶边 / 接近圈起始时刻，`1.0f` 表示到达判定线 / 命中时刻）：
    - `Hidden`：`progress <= 0.42f` 时 `alpha = 1.0f`；`progress ∈ (0.42f, 0.70f)` 沿 `smoothstep` 平滑衰减至 `0.0f`；`progress >= 0.70f` 时保持 `0.0f`；
    - `FadeIn`：`progress <= 0.25f` 时 `alpha = 0.0f`；`progress ∈ (0.25f, 0.52f)` 沿 `smoothstep` 平滑升至 `1.0f`；`progress >= 0.52f` 时保持 `1.0f`；
    - `Hidden | FadeIn` 叠加时取 `std::min(alphaHidden, alphaFadeIn)`，在屏幕中段形成高阶读谱窄窗。

### 1.2 `PlayOptions`、`PlaySession`、`GameResult` 与 `.skr` Replay v3 深度集成
- **数据结构扩展**：
  - `PlayOptions`（`src/game/play_session.h`）：新增 `uint32_t modFlags = 0;` 与 `uint32_t modSeed = 0;`；
  - `GameResult`（`src/game/chart.h`）：新增 `uint32_t modFlags = 0;`、`uint32_t modSeed = 0;` 与 `bool failedByMod = false;`，用于结算页铭牌渲染、本地成绩库标记与在线提交校验；
  - `PlaySession`（`src/game/play_session.h/.cpp`）：
    - 新增 `enum class SessionAbortReason { None = 0, SuddenDeath = 1, AllPerfectTrial = 2 };`；
    - 新增 `void SetMods(uint32_t modFlags, uint32_t modSeed = 0);`、`bool IsAborted() const`、`SessionAbortReason AbortReason() const` 及可选中止回调 `SetOnAbort(std::function<void(SessionAbortReason, const JudgmentEvent&)>)`；
    - **谱面哈希不变量**：`Replay::Hash(baseChart, offsetMs)` 必须在执行 `ApplyModsToChart` **之前**基于原始标准谱面计算，确保开启 `Mirror` 或 `Random` 录制的 `.skr` 回放依然精确关联原谱 `chart_hash`；随后 `PlaySession` 对工作副本应用 `ApplyModsToChart(chartCopy, modFlags, modSeed)`；
    - **严苛模组即时熔断**：在 `PlaySession::Emit(JudgmentEvent event)` 中，若开启 `AllPerfectTrial` 且 `event.result != JudgeResult::Perfect`（忽略 `JudgeResult::None`），立即置位 `m_abortReason = SessionAbortReason::AllPerfectTrial`；若开启 `SuddenDeath` 且 `event.result == JudgeResult::Bad || event.result == JudgeResult::Miss`，立即置位 `m_abortReason = SessionAbortReason::SuddenDeath`，停止后续音符推进并通知 `SceneGame`。
- **`.skr` 回放格式 v3（100% 向下兼容 v1 / v2）**：
  - `struct Replay`（`src/game/replay.h/.cpp`）新增字段 `uint32_t modFlags = 0;` 与 `uint32_t modSeed = 0;`；
  - `Replay::Save`：当 `modFlags == 0 && modSeed == 0` 时保留既有 `version = 1` / `version = 2` 输出逻辑，零破坏既有测试与旧工具；当 `modFlags != 0 || modSeed != 0` 时写入 `"version": 3` 并序列化 `"mod_flags": modFlags` 与 `"mod_seed": modSeed`；
  - `Replay::Load`：合法版本集合扩展为 `version == 1 || version == 2 || version == 3`；读取 v1 / v2 文件时 `modFlags` 与 `modSeed` 安全回退为 `0u`；读取 v3 文件时校验 `modFlags` 仅含已知合法位，回放启动时自动将 `replay.modFlags` 与 `replay.modSeed` 注入 `PlaySession`，保证 `Random` 谱面回放 100% 还原当时轨道置换。

### 1.3 排行榜与排位赛资格裁定契约 (`EvaluateModEligibility`)
- 在 `gameplay_mods.h/.cpp` 中定义统一裁定函数 `ModEligibility EvaluateModEligibility(uint32_t modFlags, float playbackRate, bool assisted)`，供本地 `Database`、`SceneResult`、`ApiClient` 与赛季提交共同调用：
  1. **严苛中止拦截**：凡因 `SuddenDeath` 或 `AllPerfectTrial` 触发中途熔断（`failedByMod == true`）的未完赛对局，一律不写入个人最高分记录、不上传在线排行榜；
  2. **标准 Ranked 完整准入（`Mirror` / `Hidden` / `FadeIn` / `SuddenDeath` / `AllPerfectTrial`）**：在标准倍速（`std::abs(playbackRate - 1.0f) < 0.01f`）且 `assisted == false` 时，上述五类模组不降低谱面物量或判定难度，**保持 100% Ranked 有效资格（`rankedEligible = true`，`seasonEligible = true`）**，并在成绩与回放摘要中附带紧凑铭牌字符串（如 `"MR+HD"`、`"FI+AP"`）；
  3. **随机轨重排标记（`Random`）**：开启 `Random` 时打散了原谱固定键型拓扑，`EvaluateModEligibility` 输出强制模组徽章 `modBadge` 含 `"RD"`（如 `"RD+HD"`），标记 `hasRandomBadge = true`：允许计入带 `[RD]` 模组徽章标识的常规单曲成绩与回放展示，同时在要求固定课题拓扑的樱华赛季排位赛（`isSeasonMatch == true`）中自动禁用 `Random` 选项（置灰提示「排位课题锁定固定轨序」），保障竞技公平性。

---

## 2. 舞台自定义 HUD 与选歌模组抽屉 (`src/scene/scene_select.*`, `src/scene/scene_game.*`, `src/scene/scene_settings.*`, `src/core/config.h`)

### 2.1 配置持久化键扩展 (`src/core/config.h`)
- 在 `sakura::core::ConfigKeys` 中新增以下配置项并在 `Config::ApplyDefaults()` 中注册默认值：
  - `kGameplayModFlags = "gameplay.mod_flags"`（`int`，默认 `0`；注：`SuddenDeath` / `AllPerfectTrial` 可保留会话内记忆或持久化开关）；
  - `kHudAnchorPreset = "hud.anchor_preset"`（`string`，默认 `"center_stage"`，枚举值：`"center_stage"` | `"above_keyboard"` | `"mouse_center"` | `"minimal"`）；
  - `kHudShowMsDelta = "hud.show_ms_delta"`（`bool`，默认 `true`，控制实时 `±ms` 数值偏差显示）；
  - `kHudTargetPaceMode = "hud.target_pace_mode"`（`string`，默认 `"off"`，枚举值：`"off"` | `"s"` | `"ss"` | `"pb"`）；
  - `kHudApAutoRetry = "hud.ap_trial_auto_retry"`（`bool`，默认 `false`，开启后 `AllPerfectTrial` 失误瞬间直接触发无缝重开，否则弹出试炼中断结算浮层）。

### 2.2 `SceneSelect` 模组抽屉（Mod Drawer）交互规范 (`0.0~1.0` 全归一化布局)
- **入口与开合动效**：
  - 在选歌界面底部操作栏新增流光按钮 `模组 Mods [F2]`（归一化区域位于难度选择与开始演奏之间），当 `modFlags != 0` 时按钮高亮显示当前激活缩写（如 `Mods: MR · HD · SD`）及 Ranked 资格状态徽标；
  - 点击按钮或按下快捷键 `F2` 展开毛玻璃模组抽屉浮层（归一化面板区域 `(0.18f, 0.20f, 0.64f, 0.56f)`，`ESC` 或点击遮罩外侧收起）。
- **三栏卡片式开关矩阵**：
  1. **谱面变换栏**：`Mirror 镜像`、`Random 随机 4K`（互斥单选开关；选中 `Random` 时右侧展示种子策略切换：「每局随机」或「固定种子输入/重掷按钮」；若当前处于排位课题上下文则自动锁定 `Random`）；
  2. **视觉读谱栏**：`Hidden 下隐`、`FadeIn 上隐`（独立多选开关，同时开启时副标题动态提示「中段窄窗读谱已激活」）；
  3. **严苛试炼栏**：`Sudden Death 暴死`、`All Perfect Trial 全完美试炼`（互斥单选开关；选中 `All Perfect Trial` 时附带「失误立即重开」子勾选框）与底部快捷按钮 `全部重置 [R]`。

### 2.3 `SceneGame` 舞台 HUD 四大锚点预设、实时 `±ms` 与目标配速条 (`src/scene/scene_game.*`)
- **Combo 与判定主视觉四大锚点预设 (`HudAnchorPreset`)**：
  - 在 `gameplay_mods.h/.cpp` 提供纯归一化布局计算函数 `HudAnchorLayout ComputeHudAnchorLayout(HudAnchorPreset preset)`（所有坐标、字号缩放因子严格位于 `[0.0f, 1.0f]`）：

  | 预设枚举 | 配置键值 | 归一化基准坐标 `(anchorX, anchorY)` | 字号/透明度策略与适用人群 |
  |---|---|---|---|
  | `CenterStage` | `"center_stage"` | `Combo (0.425f, 0.42f)` / `Judge (0.425f, 0.50f)` | `scale = 1.00f, alpha = 0.95f`；位于键鼠双区黄金交界中轴，兼顾双区余光 |
  | `AboveKeyboard` | `"above_keyboard"` | `Combo (0.225f, 0.53f)` / `Judge (0.225f, 0.61f)` | `scale = 0.95f, alpha = 0.92f`；居中悬浮于 4K+Space 轨道（`0.05f~0.40f`）正上方视线焦点 |
  | `MouseCenter` | `"mouse_center"` | `Combo (0.700f, 0.46f)` / `Judge (0.700f, 0.53f)` | `scale = 0.90f, alpha = 0.62f`；柔和嵌入鼠标区（`0.45f~0.95f`）视觉中心，半透明防遮挡接近圈 |
  | `Minimal` | `"minimal"` | `Combo (0.425f, 0.085f)` / `Judge (0.425f, 0.135f)` | `scale = 0.72f, alpha = 0.85f`；收束至舞台顶栏中央并关闭弹跳放大，提供零干扰纯净视野 |

- **实时 `±ms` 数值判定偏差开关**：
  - 当 `hud.show_ms_delta == true` 时，`SceneGame::RenderJudgeFlashes` 在每次具时判定（`timed == true`）文字下方以归一化字号渲染带符号毫秒差值：
    - 偏早（`hitErrorMs > 0`）：暖珀珊瑚色 `#FFB36B` 渲染 `+X ms`；
    - 偏晚（`hitErrorMs < 0`）：霜月青蓝色 `#7AD7FF` 渲染 `-X ms`；
    - 零误差（`hitErrorMs == 0`）：鎏金樱珀色 `#FFE28A` 渲染 `0 ms`。
- **实时目标配速条（Live Target Pace Bar：`S` / `SS` / `PB`）**：
  - 在 `gameplay_mods.h/.cpp` 实现纯计算函数 `PaceDeltaResult ComputeTargetPaceDelta(PaceTargetMode mode, float currentAccuracy, int currentScore, int judgedCount, int totalCount, float pbAccuracy, int pbScore)`：
    - `PaceTargetMode::S`：以 `95.00%` 准确率为基准线，实时输出 `deltaAccuracy = currentAccuracy - 95.0f`；
    - `PaceTargetMode::SS`：以 `99.00%` 准确率为基准线，实时输出 `deltaAccuracy = currentAccuracy - 99.0f`；
    - `PaceTargetMode::PB`：读取本地 `Database` 中当前 `chartId + difficultyIndex` 的历史最佳准确率 `pbAccuracy` 与总分 `pbScore`（若该谱面尚无本地记录，平滑降级为 `S` 目标并标注 `Target: S (No PB)`），按当前已判定进度比例 `ratio = judgedCount / max(1, totalCount)` 计算线性期望分差与实时准确率差；
  - 在 `SceneGame::RenderHUD` 顶部或锚点副区渲染归一化双向流光差值条（宽度 `0.18f`，高度 `0.010f`，中心零点刻度线）：领先目标时向右填充翠樱青 `#6EF2C5` 并显示 `+0.42% (S)`，落后目标时向左填充绯霞红 `#FF6E9C` 并显示 `-0.18% (S)`。
- **`SceneSettings` 舞台 HUD 定制面板同步 (`src/scene/scene_settings.*`)**：
  - 在设置界面的「游戏与界面」分区新增「Combo/判定位置预设」四态切换器、「实时 ±ms 偏差数字」开关、「目标配速条（关 / S / SS / PB）」切换器与「全完美试炼失误秒重开」开关，并提供归一化缩略舞台示意图实时预览当前锚点坐标。

---

## 3. 互斥文件域并行划分与 `v3.6.0` 门禁验收标准

### 3.1 互斥子智能体文件白名单（Disjoint Subagent Scopes）
1. **Subagent A（双区模组引擎与回放 v3 逻辑域）**：
   - 独占写入：`src/game/gameplay_mods.h`、`src/game/gameplay_mods.cpp`、`src/game/play_session.h`、`src/game/play_session.cpp`、`src/game/replay.h`、`src/game/replay.cpp`、`src/game/chart.h`、根 `CMakeLists.txt`。
2. **Subagent B（配置键与选歌模组抽屉 / 设置界面域）**：
   - 独占写入：`src/core/config.h`、`src/core/config.cpp`、`src/scene/scene_select.h`、`src/scene/scene_select.cpp`、`src/scene/scene_settings.h`、`src/scene/scene_settings.cpp`。
3. **Subagent C（演奏舞台自定义 HUD 与结算铭牌联动域）**：
   - 独占写入：`src/scene/scene_game.h`、`src/scene/scene_game.cpp`、`src/scene/scene_result.h`、`src/scene/scene_result.cpp`。
4. **Subagent D（自动化单测与门禁验证域）**：
   - 独占写入：`tests/test_v360_mods_and_hud.cpp`、`tests/CMakeLists.txt`。

### 3.2 `test_v360_mods_and_hud.cpp` 单测与发布门禁标准
- 在 `tests/test_v360_mods_and_hud.cpp` 中建立完整断言矩阵并接入 `SakuraTests`：
  1. **`Mirror` 对合性与双区完备镜像断言**：验证 4K 音符 `lane ∈ [0..3]` 映射为 `3 - lane`、第 5 轨 `lane == 4` 横梁保持不变、`MouseNote` 坐标与 `sliderPath` 所有节点 `x` 映射为 `1.0f - x`、`requireLane ∈ [0..3]` 同步镜像，且连续应用两次 `Mirror` 100% 还原原谱数据；
  2. **`Random` 确定性全排列与横梁保护断言**：验证任意种子下 `{0, 1, 2, 3}` 构成无冲突双射全排列且不退化为恒等映射，`lane == 4` 音符零变动，相同 `(modFlags, modSeed)` 多次初始化与跨 `.skr` v3 保存/加载重放产出的判定序列和最终分数 100% 一致；
  3. **`.skr` v1 / v2 / v3 双向兼容断言**：构造既有 v1 与 v2 JSON 回放验证 `Replay::Load` 正常解析且 `modFlags == 0`；构造携带 `Random | Hidden` 与非零 `modSeed` 的 v3 回放验证 `Save -> Load` 无损往返；
  4. **`Hidden` / `FadeIn` 透明度曲线与严苛熔断断言**：验证 `ComputeModNoteAlpha` 在单独开启及 `Hidden | FadeIn` 叠加时的区间单调性与边界值；验证 `PlaySession` 在 `SuddenDeath` 下遇 `Great/Good` 继续、遇 `Bad/Miss` 立即置位 `SessionAbortReason::SuddenDeath`，在 `AllPerfectTrial` 下遇首个 `Great` 立即置位 `SessionAbortReason::AllPerfectTrial`；
  5. **排行榜资格、锚点布局与配速条断言**：验证 `EvaluateModEligibility` 对 `Mirror/Hidden/FadeIn/SuddenDeath/AllPerfectTrial` 保持 `rankedEligible == true`、对 `Random` 生成 `"RD"` 铭牌且阻断排位课题提交、对 `failedByMod == true` 拒绝入榜；验证 4 种 `HudAnchorPreset` 归一化坐标均严格落在 `[0.0f, 1.0f]` 安全视区内且 `ComputeTargetPaceDelta` 在 `S / SS / PB`（含无 PB 降级）场景下正负差值精确。
- 全量通过 `ctest --output-on-failure`、`Sakura.exe --smoke-test --verify-play` 与 `autopilot_release.py --release --target-tag v3.6.0 --channel stable --bump minor`。
