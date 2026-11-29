# Phase v3.7 详细规格：全息回放剧场（Replay Theater）与深度结算遥测 v2（Performance Analytics）

覆盖版本：`v3.7.0`（通道：`stable`，版本钩子升级：`minor`）。

---

## 1. 全息回放剧场 `sakura::game::ReplayTheater` (`src/game/replay_theater.h/.cpp`, `src/audio/time_stretcher.*`, `src/scene/scene_game.*`)

### 1.1 每 `2000ms` 确定性关键帧快照索引与任意跳转引擎 (`src/game/replay_theater.h/.cpp` 纳入 `sakura-game-logic`)
- **零 SDL 依赖架构设计**：
  - 新建 `src/game/replay_theater.h` 与 `src/game/replay_theater.cpp` 并注册进根 `CMakeLists.txt` 的 `sakura-game-logic` 静态库。
  - 为 `PlaySession`（`src/game/play_session.h/.cpp`）补充轻量级值语义状态快照接口 `PlaySessionSnapshot CaptureSnapshot() const` 与 `void RestoreSnapshot(const PlaySessionSnapshot& snapshot)`，完整捕获：
    - 当前时钟 `m_time`、`m_lastAdvanceMs`、音符游标 `m_keyboardCursor` / `m_mouseCursor`；
    - `ScoreCalculator` 计分与连击/Fever 内部精确累计状态；
    - 活跃长按/滑条容器 `m_holds`、`m_sliders`、跨区同押窗口 `m_recentLinks`、按键状态 `m_lanes` / `m_modifierDownMs` 与光标坐标 `(m_x, m_y, m_mouseDown, m_rightMouseDown)`；
    - 工作谱面 `keyboardNotes` 与 `mouseNotes` 的逐音符已判定标记与判定结果紧凑数组（避免在跳转时整表深拷贝静态路径点）。
- **预索引关键帧构建（`kKeyframeIntervalMs = 2000`）**：
  - `ReplayTheater::Initialize(const ChartData& baseChart, const Replay& replay)` 在载入回放时先依据 `replay.modFlags` 与 `replay.modSeed`（兼容 v3.6 `.skr` v3）构建工作谱面，随后在纯内存中无副作用快速推演整局回放：
    - 每隔 `2000ms`（`0ms, 2000ms, 4000ms, ..., totalDurationMs`）固化一枚不可变关键帧 `ReplayKeyframe { int timeMs; size_t inputCursor; PlaySessionSnapshot sessionSnapshot; }`；
    - 同时收集整局所有失误与高光时间点标记 `std::vector<TimelineMarker>`（记录每次 `Miss`、`Bad` 及 `Fever` 触发毫秒时刻），供回放进度条直接绘制彩色刻度。
- **`SeekToMs(int targetMs)` 瞬时前后拖拽跳转契约**：
  - 对目标时间执行边界钳制 `clampedMs = std::clamp(targetMs, 0, m_totalDurationMs)`；
  - 二分查找满足 `kf.timeMs <= clampedMs` 的最大关键帧索引，调用 `RestoreSnapshot(kf.sessionSnapshot)` 在 $O(1)$ 时间内还原会话与音符状态，再顺序重放 `(kf.timeMs, clampedMs]` 区间内的 `Replay::inputs` 并推进至 `SessionInput{ .time = clampedMs, .kind = InputKind::Tick }`（单次跳转最多只需重算不足 `2000ms` 的事件，CPU 耗时低于 `0.2ms`）；
  - **确定性一致性铁律**：无论向前快进、向后回退、反复跨段拖拽还是从头顺序播放至同一毫秒时刻 `T`，`ReplayTheater::Session().Score()` 的总分、连击数、各判定计数、Fever 能量与实时按键/光标状态必须 **100% 逐位一致**。

### 1.2 `0.25x ~ 2.0x` WSOLA 锁调变速回放、空格暂停/单步与实时 `InputOverlay` HUD
- **宽域锁调变速播放（`0.25x ~ 2.0x`）**：
  - 扩展 `sakura::audio::TimeStretcher`（`src/audio/time_stretcher.h/.cpp`）与 `AudioManager::SetPlaybackSpeed(float speed)` 的支持下限至 `0.25f`，提供 7 档预设速率：`0.25x`、`0.50x`、`0.75x`、`1.00x`、`1.25x`、`1.50x`、`2.00x`；
  - 使用时域波形相似叠加（WSOLA）锁调算法在 `0.25x` 超慢速逐帧拆解高密度复合谱面或 `2.0x` 倍速审阅时始终保持原曲音高不变调，并在每次速率切换或 `SeekToMs` 时与 `AudioManager::SetMusicPosition(clampedMs / 1000.0)` 精确对齐播放头。
- **剧场控制栏与快捷键交互 (`src/scene/scene_game.*` 处于 `PlayMode::Replay`)**：
  - 在回放模式下玩家无需操作演奏键位，绑定直观剧场交互：
    - `Space`：切换暂停 / 继续播放（暂停时冻结音频与 `ReplayTheater` 时钟，保持舞台音符与判定特效定格可察）；
    - `Left` / `Right`：快退 / 快进 `2000ms`；
    - `Shift + Left` / `Shift + Right`（暂停状态下）：以 `16ms`（约 60fps 单帧粒度）向前/向后微步进（Step），支持逐帧复盘极近距判定与跨区连携窗口；
    - `[` / `]`：下调 / 上调一档回放倍速；`I`：显隐 `InputOverlay` 遥测浮层。
  - 舞台底部渲染全 `0.0~1.0` 归一化毛玻璃剧场控制条 `(0.10f, 0.91f, 0.80f, 0.07f)`：支持鼠标左键点击或按住实时拖拽时间轴滑块，滑轨上方绘制 `Miss`（绯红竖刻）与 `Bad`（暗紫竖刻）快速定位锚点。
- **实时 `InputOverlay` 双区输入遥测 HUD**：
  - **左手 5 轨按键状态与持续柱（`L1..L4` + `Space` 横梁）**：在轨道侧翼归一化区域 `(0.01f, 0.56f, 0.035f, 0.28f)` 或可折叠浮层实时渲染 5 枚键位方灯、当前按键上卷瀑布条、瞬时 `KPS`（每秒按键数）与单键累计触发次数；
  - **右手鼠标点击误差矢量（Click Error Vectors）**：在鼠标演奏区叠加最近 `8` 次 `Circle` / `SliderHead` 实际点击落点 `(clickX, clickY)` 到音符圆心 `(noteX, noteY)` 的有向微矢箭头与落点十字星，按判定等级与早晚偏差着色并在 `1.2s` 内平滑淡出，直观暴露甩枪过冲（Overshoot）或欠冲（Undershoot）习惯。

---

## 2. 深度结算遥测 `sakura::game::PerformanceAnalytics` v2 (`src/game/analytics.h/.cpp`, `src/scene/scene_result.*`)

### 2.1 跨平台遥测分析引擎 (`src/game/analytics.h/.cpp` 纳入 `sakura-game-logic`)
- **采样结构无损扩展**：
  - 在 `JudgmentSample`（`src/game/chart.h`）中追加归一化鼠标落点/音符坐标字段 `float x = 0.5f;` 与 `float y = 0.5f;`（带默认值，100% 兼容既有调用点）；`PlaySession::Emit` 与 `ScoreCalculator::OnJudge` 在记录鼠标区判定采样时传入真实归一化坐标 `(x, y)`。
- **四大核心分析算法契约（`src/game/analytics.h/.cpp`）**：
  1. **全曲 `±150ms` 彩色判定偏差散点时间轴 (`BuildScatterTimeline`)**：
     - 遍历全部具时判定采样（`sample.timed == true`），输出归一化时间横轴 `tNorm = clamp(timeMs / max(1, songDurationMs), 0.0f, 1.0f)` 与钳制在 `[-150, +150]` 毫秒的纵轴偏差点，附带 `JudgeResult` 等级与双区标记；非具时 `Miss` 单独标记在顶/底警示边带；
     - 同步使用滑动中位数/均值核生成平滑趋势折线 `driftCurve`，量化玩家整曲后半段体力下降导致的偏晚（Late Drift）或抢拍趋势，并输出全曲均值偏差 `meanOffsetMs` 与不稳定度 `unstableRate = 10.0 * stdDevMs`。
  2. **分轨（`L1..L4` + `Thumb`）准确率与均值偏移柱状统计 (`BuildLaneAnalytics`)**：
     - 针对键盘 5 轨（`lane 0..3` 对应 `A / S / D / F`，`lane 4` 对应 `Space` 樱枝横梁）及鼠标区汇总分别输出 `LaneStats`：
       - `totalNotes`、`weightedAccuracy (0.0~100.0%)`、`meanOffsetMs`、`stdDevMs`、`perfectRatio` 与 `missCount`；
       - 自动标记最薄弱手指轨道 `weakestLaneIndex`（有效音符数 `>= 5` 且准确率最低的轨道）。
  3. **`8x8` 鼠标区归一化空间准确率热力图 (`BuildMouseSpatialHeatmap`)**：
     - 将鼠标操作区归一化平面 `[0.0f, 1.0f] x [0.0f, 1.0f]` 均匀划分为 `8 列 x 8 行` 共 `64` 个网格单元（`col = std::clamp(int(x * 8.0f), 0, 7)`，`row = std::clamp(int(y * 8.0f), 0, 7)`）；
     - 每个单元统计 `noteCount`、`accuracy (0.0~100.0%)`、`meanAbsTimingMs` 与 `missCount`；无音符经过的空白格标记 `populated = false`（渲染为低透明中性底格），有音符格按准确率插值映射色阶（`100%` 极星青金 -> `92%` 樱华粉金 -> `80%` 琥珀橙 -> `< 70%` 绯红警报），精准定位右上远角或左下死角失误区。
  4. **连续滑动窗口最弱 12 秒段落定位器 (`FindWeakestWindow`)**：
     - 升级替代旧版固定四等分粗略分段，实现 `WeakWindowResult FindWeakestWindow(const std::vector<JudgmentSample>& samples, int songDurationMs, int windowDurationMs = 12000)`：
       - 对每个采样赋予精确失分权重：`Perfect = 0.0f`、`Great = 0.30f`、`Good = 0.60f`、`Bad = 0.90f`、`Miss = 1.00f`；
       - 使用双指针滑动窗口在 $O(N)$ 时间内扫描所有长度为 `12000ms` 的连续时间窗 `[tStart, tStart + 12000]`，选出窗口累计失分 `totalLoss` 最高（若并列则取窗口内局部准确率更低、时间更早者）的失误密集区；
       - 输出带 `1000ms` 预备导引缓冲且严格钳制于 `[0, songDurationMs]` 的特训起止区间 `[practiceStartMs, practiceEndMs]`、窗口内失误数与局部准确率（若全曲 `All Perfect` 零失分，则选取音符密度最高或最大绝对毫秒偏差的 12 秒精华段作为进阶控分特训区间）。

### 2.2 `SceneResult` 深度结算分析看板重构与一键特训闭环 (`src/scene/scene_result.*`)
- **多视图全归一化深度遥测弹层（`RenderDetailOverlay`）**：
  - 在结算界面点击「深度分析」展开全归一化琉璃看板 `(0.06f, 0.07f, 0.88f, 0.84f)`，顶部设紧凑分栏切换或三区同屏双层布局：
    1. **上部通栏**：全曲 `±150ms` 彩色判定散点时间轴 + `0ms / ±Perfect / ±Great` 参考虚线 + 平滑早晚漂移曲线，并高亮框出 `FindWeakestWindow` 锁定的 `12s` 最弱窗口阴影带；
    2. **左下分栏**：`L1 / L2 / L3 / L4 / Space 横梁 / Mouse` 分轨准确率柱状图与双向均值偏移指示条（直观显示每根手指偏早或偏晚毫秒数）；
    3. **右下分栏**：`8x8` 鼠标区空间准确率热力矩阵，悬停任意非空热力格可在浮窗查看该格命中数与准确率。
- **一键「特训最弱段落」直通车与「进入回放剧场」联动**：
  - 点击结算页或深度看板上的 `特训最弱段落` 按钮：直接构造 `PlayOptions { .mode = PlayMode::Practice, .rate = m_options.rate, .startMs = m_weakWindow.practiceStartMs, .endMs = m_weakWindow.practiceEndMs, .loop = true, .modFlags = m_options.modFlags, .modSeed = m_options.modSeed }` 切换进入 `SceneGame` 循环攻克该 12 秒瓶颈段；
  - 点击 `回放复盘` 按钮：直接携带本局 `.skr` 回放文件进入 `SceneGame`（`PlayMode::Replay`），无缝激活第 1 节的全息回放剧场。

---

## 3. 互斥文件域并行划分与 `v3.7.0` 门禁验收标准

### 3.1 互斥子智能体文件白名单（Disjoint Subagent Scopes）
1. **Subagent A（回放剧场快照引擎与深度分析核心域）**：
   - 独占写入：`src/game/replay_theater.h`、`src/game/replay_theater.cpp`、`src/game/analytics.h`、`src/game/analytics.cpp`、`src/game/play_session.h`、`src/game/play_session.cpp`、`src/game/score.h`、`src/game/score.cpp`、`src/game/chart.h`、根 `CMakeLists.txt`。
2. **Subagent B（WSOLA `0.25x` 宽域锁调变速音频域）**：
   - 独占写入：`src/audio/time_stretcher.h`、`src/audio/time_stretcher.cpp`、`src/audio/audio_manager.h`、`src/audio/audio_manager.cpp`。
3. **Subagent C（演奏场景回放剧场控制栏与 `InputOverlay` 渲染域）**：
   - 独占写入：`src/scene/scene_game.h`、`src/scene/scene_game.cpp`。
4. **Subagent D（结算场景深度遥测 v2 看板与一键特训域）**：
   - 独占写入：`src/scene/scene_result.h`、`src/scene/scene_result.cpp`。
5. **Subagent E（自动化单测与门禁验证域）**：
   - 独占写入：`tests/test_v370_replay_scrub_and_analytics.cpp`、`tests/CMakeLists.txt`。

### 3.2 `test_v370_replay_scrub_and_analytics.cpp` 单测与发布门禁标准
- 在 `tests/test_v370_replay_scrub_and_analytics.cpp` 中建立完整断言矩阵并接入 `SakuraTests`：
  1. **`2000ms` 关键帧索引与随机前后跳转确定性断言**：构造跨越 `> 20,000ms`、包含 `Tap`、`Hold`、`Circle`、`Slider`、`Thumb` 横梁与 `link_id` 连携音符的混合回放，断言关键帧严格按 `2000ms` 步长生成；执行多次乱序跳转序列（如 `15400ms -> 3200ms -> 18900ms -> 0ms -> 12345ms`），断言每次 `SeekToMs(T)` 后的分数、准确率、连击、各等级判定数、活跃 Hold/Slider 状态与从 `0ms` 线性播放至 `T` 的结果 **100% 相等**；
  2. **`0.25x ~ 2.0x` WSOLA 变速稳定性断言**：验证 `TimeStretcher` 在 `0.25x`、`0.50x`、`1.00x`、`2.00x` 下输出采样帧数与期望拉伸比一致、全段有限无 `NaN/Inf` 且无爆音削波；
  3. **分轨柱状图与 `8x8` 空间热力图精度断言**：构造已知各轨偏移与四个象限特定格点命中数据的合成 `JudgmentSample` 序列，验证 `BuildLaneAnalytics` 对 `L1..L4 + Thumb` 的均值偏移、准确率与最弱轨识别精确无误，验证 `BuildMouseSpatialHeatmap` 精确落入对应 `(col, row)` 网格且边界坐标 `0.0f` / `1.0f` 安全钳制不越界；
  4. **12 秒滑动窗口 `FindWeakestWindow` 极值锁定断言**：在长曲多个时间段注入不同密度的 `Good/Bad/Miss` 簇，断言 `FindWeakestWindow` 准确捕获最高失分 12 秒窗口并保留合法前置导引缓冲，同时覆盖全曲 `AP` 与短曲（`< 12000ms`）边界退化情形。
- 全量通过 `ctest --output-on-failure`、`Sakura.exe --smoke-test --verify-play` 与 `autopilot_release.py --release --target-tag v3.7.0 --channel stable --bump minor`。
