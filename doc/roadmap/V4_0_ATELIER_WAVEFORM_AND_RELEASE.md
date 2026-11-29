# Phase v4.0 详细规格：樱华制谱工坊 Atelier 波形引擎、双区框选批处理、可玩性诊断医官与 4.0 正式版盛大收官

覆盖版本：`v4.0.0`（通道：`stable`，版本钩子升级：`major`）。

---

## 1. 多分辨率频谱波形缓存引擎 `sakura::editor::WaveformCache` (`src/editor/waveform_cache.h/.cpp`, `src/editor/editor_timeline.*`)

### 1.1 多级 MIP 峰值/RMS 金字塔与高低频瞬态分色 (`src/editor/waveform_cache.h/.cpp` 纳入 `sakura-game-logic`)
- **跨平台零 SDL 依赖实现**：
  - 新建 `src/editor/waveform_cache.h` 与 `src/editor/waveform_cache.cpp`，连同无 SDL 依赖的 `src/editor/editor_core.cpp`、`src/editor/editor_command.cpp` 一并注册进根 `CMakeLists.txt` 的 `sakura-game-logic` 静态库，使编辑器核心算法在 Windows MSVC 与 Linux `ci-linux` 下均可直接接受自动化单元测试。
  - 支持从 PCM 浮点缓冲 `BuildFromPcm(const float* interleavedSamples, size_t frameCount, int channels, int sampleRate)` 以及音频文件路径 `LoadFromAudioFile(const std::string& path)`（支持 `.ogg` / `.wav` / `.mp3` / `.flac` 解码）构建缓存。
- **多分辨率 MIP 金字塔结构**：
  - 基础层（MIP Level 0）以 `kBaseBinDurationMs = 2`（每 `2ms` 一箱）统计立体声合并包络，随后按 2 倍步长逐级聚合生成 `6` 级金字塔（`2ms / 4ms / 8ms / 16ms / 32ms / 64ms`）：
    - 每箱 `WaveformBin` 存储：`float peak`（局部绝对峰值，聚合取 `std::max`）、`float rms`（均方根能量，聚合取平方均值开方）、`float lowBand`（低频底鼓/贝斯瞬态能量，一阶低通 `fc = 200Hz`）、`float highBand`（高频踩镲/军鼓/齿音能量，一阶高通 `fc = 3200Hz`）；
  - 查询接口 `SampleViewport(int startMs, int endMs, int pixelRows, std::vector<WaveformBin>& outBins) const` 根据当前时间窗跨度 `(endMs - startMs) / max(1, pixelRows)` 自动选取最匹配的 MIP 层级，确保时间轴从 `500ms` 显微精校缩放到 `30,000ms` 宏观纵览均保持 $O(	ext{pixelRows})$ 恒定查询开销，杜绝高倍缩小时的摩尔纹闪烁与卡顿。

### 1.2 时间轴频谱底图渲染与首拍 `Offset` 可视化拖拽校准 (`src/editor/editor_timeline.*`)
- **双包络频谱着色底图（全 `0.0~1.0` 归一化坐标）**：
  - 升级 `EditorTimeline::DrawWaveform`，在轨道区背景层居中对称绘制双层包络：外层半透明轮廓对应 `peak`，内层高亮核对应 `rms`；
  - 根据每箱高频占比 `spectralRatio = highBand / (lowBand + highBand + 1e-5f)` 进行月夜墨樱主题插值着色：低频底鼓重拍呈现绯樱琥珀色（`#FF6E9C -> #FFB870`），高频踩镲与瞬态呈现霜月青紫色（`#7AD7FF -> #C49BFF`），让制谱师无需反复盲听即可一眼对齐鼓点起振前沿（Onset）。
- **首拍 `Offset` 可视化拖拽对齐**：
  - 在时间轴左侧标尺区与波形底图上高亮绘制首拍基准锚线（对应 `ChartInfo::offset` 与首枚 `TimingPoint::time`）及可交互旗标手柄 `OFFSET`；
  - 按住手柄或使用 `Alt + 鼠标左键上下拖拽` 可实时平移首拍 `offset`（默认 `1ms` 精细步进，按住 `Shift` 为 `5ms` 步进），整套小节/节拍网格随鼠标实时贴合波形鼓点峰值移动；松开鼠标时自动封装为单步可撤销命令 `ModifyOffsetCommand` 压入 `CommandHistory`（支持 `Ctrl+Z / Ctrl+Y` 无损回退）。

---

## 2. 双区框选批处理、可玩性诊断医官与工坊一键发布 (`src/editor/editor_core.*`, `src/editor/editor_command.*`, `src/editor/editor_mouse_area.*`, `src/scene/scene_editor.*`)

### 2.1 双区矩形框选与全可逆批处理工具链
- **双区多选状态模型（`EditorCore`）**：
  - 将单音符选中状态扩展为有序去重索引集合 `std::vector<int> m_selectedKbNotes` 与 `std::vector<int> m_selectedMouseNotes`（保留 `GetSelectedKbNote()` / `GetSelectedMouseNote()` 在集合非空时返回首元素，100% 兼容既有单音符属性编辑调用）；
  - **键盘时间轴矩形框选（`EditorTimeline`）**：支持 `Shift + 左键拖拽` 拉出半透明樱粉选框，实时选中落在 `[minTimeMs, maxTimeMs] x [minLane, maxLane]` 内的全部 `Tap` / `Hold` 音符；`Ctrl + 左键点击` 增减单个音符；`Ctrl + A` 全选当前区域音符；
  - **鼠标画布矩形框选（`EditorMouseArea`）**：支持 `Shift + 左键拖拽` 拉出归一化选框 `[nx0, nx1] x [ny0, ny1]`，选中当前可见接近时间窗内落入框内的全部 `Circle` / `Slider` 音符。
- **五大原子级可撤销批处理操作（全部经由 `CommandHistory` / `BatchCommand` + 新增 `ModifyMouseNoteCommand` 执行）**：
  1. **小节/节拍吸附复制粘贴（`Ctrl+C / Ctrl+V / Ctrl+Shift+V`）**：
     - `CopySelection()` 将当前选中的键盘与鼠标音符统一以最早选中音符时间为相对零点 `anchorMs` 存入 `EditorClipboard`；
     - `PasteSelection(bool snapToMeasure)` 在当前播放头量化时刻 `QuantizeTime(m_currentTimeMs)`（`Ctrl+Shift+V` 自动对齐至最近小节首拍线）批量生成新音符，自动跳过同轨同毫秒重复冲突，并为剪贴板内成对的 `linkId > 0` 音符重新分配当前谱面未占用的新 `linkId`，保证跨区连携关系完整迁移且不污染原段落；
  2. **批量水平/垂直镜像（`MirrorSelectionHorizontal` / `MirrorSelectionVertical`）**：
     - 水平镜像（`Ctrl+M`）：对选中键盘 4K 音符执行 `lane = 3 - lane`（`lane == 4` 横梁保持不变），同时对选中鼠标音符及 `sliderPath` 执行 `x = 1.0f - x`（并同步镜像 `requireLane ∈ [0..3]`）；
     - 垂直镜像（`Ctrl+Shift+M`）：对选中鼠标音符及全部 `sliderPath` 锚点执行 `y = 1.0f - y`；
  3. **选区时间缩放 `0.5x / 2.0x`（`ScaleSelectionTime(float factor)`）**：
     - 以选区最早音符时刻 $t_0$ 为锚点，对所有选中双区音符执行 $t' = t_0 + \text{round}((t - t_0) \times \text{factor})$（支持 `0.5f` 双倍加密与 `2.0f` 半速舒展），同步按比例缩放 `Hold::duration` 与 `MouseNote::sliderDuration`（下限保护 `>= 30ms`），并在单步 `Undo()` 时精确恢复缩放前的原始毫秒时间戳与时长；
  4. **一键跨区连携同押绑定/解绑（`BindSelectionLinkChord`，快捷键 `L`）**：
     - 当同时选中至少 1 枚键盘音符与 1 枚鼠标音符（且最大时间跨度在协同判定容差内）时，一键分配全新递增 `linkId` 写入所选音符；若所选音符已共享同一非零 `linkId`，再次触发则一键解绑清零。

### 2.2 实时可玩性诊断医官（Playability Doctor）
- 在 `EditorCore`（或同模块辅助函数 `DiagnoseChartPlayability(const ChartData& chart, const ChartInfo& info)`）中实现零 SDL 依赖的静态谱面健康度巡检器，输出按时间戳升序排列的 `std::vector<PlayabilityIssue>`（含 `Severity { Info, Warning, Error }`、`IssueKind`、`timeMs`、`zone`、`message`）：

  | 诊断类别 `IssueKind` | 严重度 | 触发判定阈值与几何/人体工学规则 |
  |---|---|---|
  | `DuplicateNoteOverlap` | `Error` | 同一键盘轨 `|Δt| < 5ms` 重复叠音，或音符落入同轨某枚 `Hold` 的持续区间 `(hold.time, hold.time + hold.duration)` 内部 |
  | `ExtremeJackStrain` | `Warning` | 同一键盘轨连续两次敲击间隔 `Δt < 45ms`（超高速单指纵连过载预警） |
  | `MouseOverlapCollision` | `Warning` | 两枚鼠标音符间隔 `Δt < 120ms` 且圆心欧氏距离 `< 0.044f`（双倍接近圈半径重叠导致点选歧义） |
  | `ExcessiveCursorVelocity` | `Warning` / `Error` | 相邻鼠标音符（含前序 `Slider` 终点到下一音符起点）所需归一化移动速度 $v = \frac{\text{dist}}{\max(\Delta t, 1) / 1000.0}$：当 `v > 4.5f` 屏宽/秒报 `Warning`，当 `v > 6.8f` 屏宽/秒报 `Error` |
  | `OutOfSafeBounds` | `Error` | 鼠标音符或 `sliderPath` 节点超出归一化安全舞台区 `[0.06f, 0.94f]` |
  | `OrphanLinkId` | `Warning` | `linkId > 0` 的音符未能在另一操作区匹配到同组伙伴音符，或同押组伙伴时间差超出连携触发窗口 |

- **`SceneEditor` 诊断面板联动**：
  - 在编辑器右侧面板底部常驻显示实时体检摘要徽章（如 `体检：0 错误 · 2 警告`），展开列表后点击任意条目立即调用 `m_core.SetCurrentTimeMs(issue.timeMs)` 与 `m_timeline.CenterOnTime(issue.timeMs)` 定位并高亮涉事音符。

### 2.3 编辑器内一键 `.sakura` 打包与在线工坊发布/更新 (`src/scene/scene_editor.*`, `src/net/api_client.*`)
- 升级 `SceneEditor::DoExportSakura()` 与 `SceneEditor::DoPublishMarket()` 为完整工作流闭环：
  1. **发布前自动保存与体检门禁**：自动将内存脏数据落盘，重新统计各难度 `noteCount / holdCount / mouseNoteCount / thumbCount / synergyCount` 写回 `info.json`，并运行 `DiagnoseChartPlayability` 与 `ValidateChartData`；若存在 `Severity::Error` 级结构性错误则拦截上传并在面板高亮引导修复；
  2. **确定性 `.sakura` 归档生成**：调用 `sakura::utils::Archive` 将谱面目录内音频、封面、背景、`info.json` 与全部难度谱面一键打包为标准 `.sakura` 包并计算 SHA-256 摘要；
  3. **一键发布/增量更新至在线工坊**：校验 `AuthStore` 登录态后通过 `ApiClient` 异步上传 `.sakura` 包至工坊服务端（若该 `chart_id` 已由当前登录创作者发布，则执行无缝版本覆盖更新并刷新远端哈希与更新时间），完成后弹出带在线谱面编号的成功 Toast。

---

## 3. Sakura `v4.0.0` 正式版全仓库文档收官与门禁验收标准

### 3.1 全仓库五大核心文档同步升级至 `v4.0.0` 终态
- 彻底刷新仓库全部对外与工程文档，确保统计口径、架构图景与版本号全面对齐 `v4.0.0`：
  1. `README.md`：更新 `v4.0.0` 核心特性总表，涵盖双区模组变奏（`Mirror / Random / Hidden / FadeIn / SuddenDeath / AllPerfectTrial`）、舞台自定义 HUD 与目标配速条、全息回放剧场（`2000ms` 快照秒跳 + `0.25x~2.0x` WSOLA + `InputOverlay`）、深度结算遥测 v2（全曲散点、分轨柱状图、`8x8` 空间热力图、12 秒最弱窗口特训）以及 Atelier 制谱工坊 4.0（多级 MIP 频谱波形、双区框选批处理、可玩性诊断医官、一键发布工坊）；
  2. `doc/ARCHITECTURE.md`：补充 `GameplayMods`、`.skr` Replay v3、`ReplayTheater` 快照状态机、`PerformanceAnalytics` v2、`WaveformCache` 多级金字塔及 `EditorCore` 批处理/体检模块架构说明；
  3. `doc/PLAYER_GUIDE.md`：新增玩家模组组合进阶指南、HUD 锚点与配速条设置说明、回放剧场逐帧复盘快捷键表以及 Atelier 制谱师进阶手册（波形校准 `Offset`、框选快捷键、Playability Doctor 排障与一键工坊发谱流程）；
  4. `doc/ROADMAP.md` 与 `doc/roadmap/AUTOPILOT_PLAYBOOK.md`：完整登记 `v3.1.0 -> v4.0.0` 全系列里程碑收官状态与版本钩子阶梯表。

### 3.2 互斥子智能体文件白名单（Disjoint Subagent Scopes）
1. **Subagent A（多级频谱波形缓存引擎域）**：
   - 独占写入：`src/editor/waveform_cache.h`、`src/editor/waveform_cache.cpp`、根 `CMakeLists.txt`。
2. **Subagent B（编辑器多选、剪贴板、批处理命令与可玩性诊断医官域）**：
   - 独占写入：`src/editor/editor_core.h`、`src/editor/editor_core.cpp`、`src/editor/editor_command.h`、`src/editor/editor_command.cpp`。
3. **Subagent C（时间轴频谱底图、Offset 拖拽与双区框选交互域）**：
   - 独占写入：`src/editor/editor_timeline.h`、`src/editor/editor_timeline.cpp`、`src/editor/editor_mouse_area.h`、`src/editor/editor_mouse_area.cpp`。
4. **Subagent D（编辑器场景体检面板与工坊一键打包发布域）**：
   - 独占写入：`src/scene/scene_editor.h`、`src/scene/scene_editor.cpp`、`src/net/api_client.h`、`src/net/api_client.cpp`、`server/src/app.ts`（如需幂等更新路由兼容）。
5. **Subagent E（`v4.0.0` 全仓库收官文档与自动化门禁单测域）**：
   - 独占写入：`tests/test_v400_atelier_waveform_and_batch.cpp`、`tests/CMakeLists.txt`、`README.md`、`doc/ARCHITECTURE.md`、`doc/PLAYER_GUIDE.md`、`doc/ROADMAP.md`、`doc/roadmap/AUTOPILOT_PLAYBOOK.md`。

### 3.3 `test_v400_atelier_waveform_and_batch.cpp` 单测与 4.0 正式版全链路门禁
- 在 `tests/test_v400_atelier_waveform_and_batch.cpp` 中建立完整断言矩阵并接入 `SakuraTests`：
  1. **`WaveformCache` 多级 MIP 与高低频分离断言**：注入合成低频正弦脉冲（`80Hz`）与高频突发脉冲（`6000Hz`）PCM 序列，验证各 MIP 层级 `peak / rms` 单调包络正确、低频段 `lowBand > highBand` 且高频段 `highBand > lowBand`，跨不同缩放跨度 `SampleViewport` 零越界且能量守恒；
  2. **双区框选、复制粘贴、镜像、时间缩放与 `link_id` 绑定可逆性断言**：对含键盘 `Tap/Hold` 与鼠标 `Circle/Slider` 的谱面依次执行框选、`Ctrl+C / Ctrl+V`（含 `linkId` 自动重映射不冲突）、水平/垂直镜像、`0.5x` 与 `2.0x` 时间缩放、一键 `link_id` 绑定，并逐步执行 `EditorCore::Undo()` 与 `Redo()`，断言每一步撤销后谱面数据与初始状态 **100% 逐字段相等**；
  3. **`PlayabilityDoctor` 全规则检出断言**：分别构造同轨叠音、`30ms` 极限纵连、重叠鼠标圆、超速跨屏跳点、越界坐标与孤立 `linkId` 样本谱面，断言精确检出对应 `IssueKind` 与 `Severity`，且全部官方内置谱面零 `Error` 通过巡检；
  4. **`.sakura` 导出往返完整性断言**：验证编辑器打包导出的 `.sakura` 归档可经 `Archive` 解包并通过 `ChartLoader` 与 `ValidateChartData` 零错误加载。
- **4.0 正式版终极全链路门禁**：
  1. `cmake --preset release -DSAKURA_BUILD_TESTS=ON` 编译零错误，且 `ctest --test-dir build/release -C Release --output-on-failure --no-tests=error` 全量单测 100% 通过；
  2. `Sakura.exe --smoke-test build/qa/v4.0.0 --size 1600 900 --verify-play` 实机冒烟全场景通过；
  3. `npm --prefix server test` 与 `Sakura.exe --verify-online` 在线工坊发布/更新、赛季排位、账号社交全链路联调通过；
  4. 通过 `python scripts/autopilot_release.py --release --target-tag v4.0.0 --channel stable --bump major` 完成双产物（便携版 `.zip` + 安装器 `-setup.exe` + `SHA256SUMS.txt`）正式发布，并同步部署验证 `https://steven-lee.tech:233/api/v1/health` 返回 `v4.0.0` 健康终态。
