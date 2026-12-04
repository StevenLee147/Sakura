# Phase v4.8 详细规格：Atelier 制谱工坊智能 BPM/首拍侦测、段落书签轴与外部谱面批量导入器 Pro

覆盖版本：`v4.8.0`（通道：`stable`，版本钩子升级：`minor`）。

---

## 1. 音频智能 BPM 与首拍 Offset 侦测引擎 `sakura::audio::TempoDetector` (`src/audio/tempo_detector.h/.cpp`)

### 1.1 跨平台零外部依赖信号分析算法（纳入 `sakura-game-logic`）
- 新建 `src/audio/tempo_detector.h` 与 `src/audio/tempo_detector.cpp`（注册至 `sakura-game-logic`，支持直接传入 PCM 浮点数组或 UTF-8 音频文件路径解码分析）：
  1. **瞬态起振包络提取（Onset Envelope）**：将输入双声道混合降采样为单声道特征流（每帧 `10ms` 步长），通过低频鼓点加重滤波与半波整流一阶差分（Half-Wave Rectified Energy Flux）提取清晰打击乐瞬态序列；
  2. **自相关梳状滤波 BPM 估计与倍频消歧**：在 `[60.0, 240.0]` BPM 区间内执行滞后自相关与谐波梳状共振评分，围绕常见音游速度甜点区（`110~195 BPM`）进行 `0.5x / 2.0x` 八度倍频消歧，输出按置信度排序的前 3 组候选 `TempoCandidate { float bpm; int offsetMs; float confidence; }`（精度达 `0.1 BPM` 与 `1ms` 相位网格搜索对齐首拍鼓点）；
  3. 耗时预算：3 分钟标准曲目分析耗时 `< 150ms`，支持后台工作线程异步执行不卡 UI。

### 1.2 `SceneChartWizard` 与 `SceneEditor` 一键智能测速接入
- 在 `SceneChartWizard` 新建谱面向导选择音频文件后，自动异步运行 `TempoDetector` 并预填最高置信度 `BPM` 与 `Offset`，同时展示前 3 个候选胶囊供一键点击切换；
- 在 `SceneEditor` 顶栏节拍胶囊旁新增 `[智能测速]` 动作，测算完成后经 `CommandHistory` 可撤销命令一键更新首枚 `TimingPoint::bpm` 与 `ChartInfo::offset`（可随时 `Ctrl+Z` 回退）。

---

## 2. 编辑器段落书签系统与底部总览导航升级 (`src/game/chart.h`, `src/game/chart_loader.cpp`, `src/editor/editor_core.*`, `src/scene/scene_editor.*`)

### 2.1 向后兼容的谱面段落书签 `ChartBookmark`
- 在 `ChartData` 中新增可选数组 `std::vector<ChartBookmark> bookmarks`（含 `int timeMs`、`std::string label`、`uint8_t colorIndex`，如 `Intro / Verse / Build / Drop / Finale`）：
  - `ChartLoader` 读取旧版 v1~v4 谱面缺失 `bookmarks` 字段时默认为空数组，100% 向后兼容且**不改变既有音符哈希 `ComputeChartHash`**（确保全曲库既有本地与线上回放 `.skr` 100% 原样有效！）；
  - 在 `SceneEditor` 底部总览进度轴上可视化渲染彩色段落书签旗标，支持快捷键 `M` 在当前游标添加/编辑书签、`Alt + ←/→` 在相邻书签间闪电跳转。

---

## 3. 外部谱面批量导入器 Pro 与缺失媒体自愈 (`src/game/chart_converter.*`, `src/scene/scene_select.*`)

### 3.1 批量多包导入、冲突策略与无封面自动生成
- 升级 `ChartConverter`（结合 `v4.1` 的 `Utf8ToPath` 与 `Encoding::NormalizeToUtf8`）：
  - 新增 `BatchConversionResult ImportExternalBatch(const std::vector<std::filesystem::path>& sources, const std::filesystem::path& destChartsRoot, DuplicatePolicy policy = DuplicatePolicy::OverwriteIfNewer)`：支持一次拖入多个 `.sakura / .pez / .osz / .sm` 包或包含多套谱面的整个文件夹递归扫描批量转换；
  - **缺失封面/背景优雅降级**：若外部旧谱包未附带背景图或封面图，自动生成带曲名与曲师排版的月夜墨樱主题默认封面 `cover.png`，杜绝导入后选歌列表黑块报错；
  - 导入完成后弹出清晰的批量导入汇总通知（成功曲数、转换难度数、编码自动修复数与跳过项）。

---

## 4. 互斥子智能体文件白名单与门禁验收标准

### 4.1 互斥子智能体文件白名单（Disjoint Subagent Scopes）
1. **Subagent A（`TempoDetector` 音频 BPM/Offset 估计算法域）**：
   - 独占写入：`src/audio/tempo_detector.h`、`src/audio/tempo_detector.cpp`、根 `CMakeLists.txt`。
2. **Subagent B（谱面段落书签模型与编辑器总览轴联动域）**：
   - 独占写入：`src/game/chart.h`、`src/game/chart_loader.cpp`、`src/editor/editor_core.h`、`src/editor/editor_core.cpp`、`src/editor/editor_command.h`、`src/editor/editor_command.cpp`、`src/scene/scene_editor.h`、`src/scene/scene_editor.cpp`。
3. **Subagent C（制谱向导智能测速接入与 `ChartConverter` 批量导入 Pro 域）**：
   - 独占写入：`src/scene/scene_chart_wizard.h`、`src/scene/scene_chart_wizard.cpp`、`src/game/chart_converter.h`、`src/game/chart_converter.cpp`、`src/scene/scene_select.cpp`。
4. **Subagent D（`v4.8.0` BPM 侦测精度、回放哈希兼容与批量导谱单测域）**：
   - 独占写入：`tests/test_v480_tempo_ai_and_importer_pro.cpp`、`tests/CMakeLists.txt`。

### 4.2 `test_v480_tempo_ai_and_importer_pro.cpp` 必测断言
1. **合成节拍器 PCM 精确测速与相位对齐断言**：分别构造 `128.0 BPM (offset=135ms)`、`150.0 BPM (offset=60ms)`、`180.0 BPM (offset=210ms)` 的合成鼓点 PCM 缓冲，断言 `TempoDetector` Top-1 估算 `|bpm - trueBpm| <= 0.5f` 且首拍相位误差 `<= 12ms`；
2. **书签序列化往返与 `ComputeChartHash` 零破坏断言**：断言增删 `bookmarks` 前后谱面竞技哈希完全不变，JSON 保存再加载后书签完整一致；
3. **多包混合目录批量导入断言**：构造含 `.osz`、`.sm` 与无封面谱面的批量目录执行 `ImportExternalBatch`，断言全部成功入库且自动补齐默认封面；
4. 全量门禁通过并由 `autopilot_release.py` 自动发布 `v4.8.0`。
