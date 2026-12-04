# Phase v4.9 详细规格：自动化视觉/乱码 QA 门禁防火墙、4K 字形合批图集与异步缩略图缓存提速

覆盖版本：`v4.9.0`（通道：`stable`，版本钩子升级：`minor`）。

---

## 1. 自动化乱码与布局越界巡检门禁 `sakura::ui::VisualQaInspector` (`src/ui/visual_qa_inspector.h/.cpp`, `src/main.cpp`, `scripts/autopilot_release.py`)

### 1.1 零 SDL 依赖的布局几何与文本编码巡检引擎（纳入 `sakura-game-logic`）
- 新建 `src/ui/visual_qa_inspector.h` 与 `src/ui/visual_qa_inspector.cpp`（注册至 `sakura-game-logic`），将「不乱码、无豆腐块、UI 不重叠不穿屏」固化为不可绕过的自动化代码级门禁：
  1. **UTF-8 与全语种字形覆盖审计 `AuditGlyphAndUtf8Corpus`**：
     - 内置全仓库 UI 核心词条、符号集、内置曲库 `info.json` 标题/曲师/歌词及日韩繁样本语料扫描器；
     - 校验每一条字符串均为严格合法 UTF-8、零控制乱码字节（不含 `U+FFFD` 替换字符 ``），并通过回调核验每一个非空白 Unicode 码点在 `ResourceManager::HasGlyphInChain` 中 100% 命中真实字形（一旦出现任何 `□` 缺字立即给出精确码点十六进制报错）；
  2. **同层交互控件几何不变量审计 `AuditInteractiveRects(std::span<const QaWidgetRect> widgets)`**：
     - 自动检测是否存在越出归一化屏幕 `[0.0f, 1.0f]` 的控件、面积退化（`w <= 0 || h <= 0`）的异常控件、以及同层级（相同 `zLayer` 且非显式包含关系）两枚可点击控件之间的非预期矩形交集重叠（容差 `> 1e-4f` 即判定碰撞告警）。

### 1.2 `--smoke-test` 原生 4K (`3840×2160`) 双分辨率实机门禁
- 升级 `src/main.cpp` 的 `--smoke-test` 流程与 `scripts/autopilot_release.py` 的 `verify_local()`：
  - 在 `--smoke-test` 启动阶段自动执行全内置曲库元数据 UTF-8 审计与全字体链字形覆盖审计（失败直接返回非零退出码）；
  - 新增 `--verify-4k` 参数（并在 `autopilot_release.py` 本地门禁中默认启用或自动连跑 `1600×900` 常规窗口 + `3840×2160` 离屏渲染目标校验）：逐一驱动主菜单、选歌、市场、竞技场、道场、编辑器、设置、演奏与结算全场景在 `3840×2160` 像素分辨率下完成完整帧渲染与 PNG 截图落盘，断言无崩溃、无空黑帧、无纹理尺寸溢出。

---

## 2. 4K 高帧率 HUD 字形合批图集 `GlyphAtlas` 与封面缩略图异步缓存 (`src/core/glyph_atlas.h/.cpp`, `src/core/cover_cache.h/.cpp`)

### 2.1 演奏舞台零切换合批数字/判定词图集
- **性能瓶颈治理**：在 `3840×2160` 4K 高刷演奏中，每帧动态变化的分数、连击数、准确率百分比、毫秒误差（`+3.2ms`）与判定词若逐条走 `m_textCache` 独立 `SDL_Texture*`，会频繁触发 `Renderer::Flush()` 打断顶点合批。
- 新建 `src/core/glyph_atlas.h` 与 `src/core/glyph_atlas.cpp`（矩形装箱排布算法 `PackGlyphRects` 纳入 `sakura-game-logic` 可单测）：
  - 在字体初始化或分辨率变更时，将高频 ASCII 字符集（`0-9 . : % + - / x m s A-Z a-z`）一次性预烘焙至单张 `1024×1024` RGBA 纹理图集；
  - 新增 `Renderer::DrawAtlasText(...)`：通过向当前顶点缓冲连续追加带 UV 的四边形而不切换底层纹理句柄，使整屏 HUD 数字、F3 帧率遥测与编辑器时间轴刻度合并为 **单次 Draw Call 合批提交**，大幅降低 4K 帧 CPU 提交开销。

### 2.2 磁盘持久化封面缩略图缓存与后台异步预热 (`CoverCache`)
- 新建 `src/core/cover_cache.h` 与 `src/core/cover_cache.cpp`（缓存键计算与淘汰策略纳入 `sakura-game-logic`）：
  - 对选歌列表与市场列表中展示的小尺寸曲封卡片，首次加载原图（如 `1200×1200`）时在后台工作线程高质量下采样生成 `256×256` 缩略图缓存至用户缓存目录（以源文件路径 + 修改时间 + 文件大小哈希命名），主线程每帧最多上传 `2` 张已就绪 `SDL_Surface*` 为 GPU 纹理，彻底消除百曲库首次打开选歌台时的主线程解码卡顿。

---

## 3. 互斥子智能体文件白名单与门禁验收标准

### 3.1 互斥子智能体文件白名单（Disjoint Subagent Scopes）
1. **Subagent A（`VisualQaInspector` 乱码/字形/几何重叠门禁引擎域）**：
   - 独占写入：`src/ui/visual_qa_inspector.h`、`src/ui/visual_qa_inspector.cpp`、根 `CMakeLists.txt`。
2. **Subagent B（`GlyphAtlas` 单次合批文字渲染与 `Renderer` 接入域）**：
   - 独占写入：`src/core/glyph_atlas.h`、`src/core/glyph_atlas.cpp`、`src/core/renderer.h`、`src/core/renderer.cpp`、`src/scene/scene_game.cpp`。
3. **Subagent C（`CoverCache` 后台异步缩略图解码与选歌列表流畅度域）**：
   - 独占写入：`src/core/cover_cache.h`、`src/core/cover_cache.cpp`、`src/scene/scene_select.cpp`。
4. **Subagent D（`--verify-4k` 冒烟门禁接入与 `v4.9.0` 自动化单测域）**：
   - 独占写入：`src/main.cpp`、`scripts/autopilot_release.py`（仅增强 `verify_local` 的 `--verify-4k` 校验参数，保持发布阶梯不变）、`tests/test_v490_visual_qa_and_4k_perf.cpp`、`tests/CMakeLists.txt`。

### 3.2 `test_v490_visual_qa_and_4k_perf.cpp` 必测断言
1. **乱码与 `U+FFFD` 拦截断言**：向 `AuditGlyphAndUtf8Corpus` 注入截断半截的 UTF-8 序列与 `U+FFFD` 样本，断言 100% 精准检出报错，而全量内置曲库 `resources/charts/*/info.json` 100% 零告警通过；
2. **矩形碰撞检测器精确性断言**：构造正常无重叠工具栏与故意重叠 `2%` 的双按钮样本，断言精准定位碰撞对；
3. **`PackGlyphRects` 装箱零重叠与 UV 边界断言**：对 95 个可打印 ASCII 字形矩形执行图集装箱，断言任意两字形 UV 框带 `2px` 防渗色安全边距且零重叠；
4. 通过 `1600×900` + `3840×2160` 双模实机冒烟门禁并由 `autopilot_release.py` 自动发布 `v4.9.0`。
