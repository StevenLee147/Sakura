# Phase v4.4 详细规格：全场景 UI 布局精修（一期：智能省略/走马灯排版、制谱工坊防重叠重构与设置中心焕新）

覆盖版本：`v4.4.0`（通道：`stable`，版本钩子升级：`minor`）。

---

## 1. UTF-8 智能省略截断、走马灯与弹性防碰撞布局器 (`src/ui/text_flow.h/.cpp`, `src/ui/visual_style.*`, `src/ui/label.*`)

### 1.1 跨平台排版与弹性行布局数学引擎 `sakura::ui::TextFlow`（纳入 `sakura-game-logic`）
- **问题根因**：现有 `VisualStyle::DrawTextFit` 对超长文本采取无下限等比缩小字号策略，导致超长曲名或提示语缩成难以辨认的蚂蚁字；而未包裹 `DrawTextFit` 的控件（如 `SceneEditor` 顶栏）在窄间距下直接发生相邻控件重叠（如 `1/4` 细分下拉盖住 `[保存]` 按钮）。
- 新建零 SDL 依赖模块 `src/ui/text_flow.h` 与 `src/ui/text_flow.cpp`（注册至 `sakura-game-logic`）：
  1. **UTF-8 安全像素省略器 `EllipsizeUtf8`**：接收自定义宽度测量回调 `MeasureFn(std::string_view) -> float` 与 `maxWidth`：当文本总宽 `<= maxWidth` 原样返回；当超出且缩字比例低于可读阈值（`minScale = 0.86f`）时，使用码点级二分查找定位最大可容纳前缀并追加标准省略号 `"…"`（绝不截断 UTF-8 多字节中间字节）；
  2. **平滑往返走马灯状态机 `ComputeMarqueeOffset(float contentWidth, float viewportWidth, float elapsedSec, float speedNormPerSec, float pauseSec = 1.4f)`**：计算超长标题在裁剪视口内的水平平滑滚动偏移（起点停留 `1.4s` -> 匀速左滑至末尾对齐 -> 终点停留 `1.4s` -> 平滑归位），供焦点曲目与顶栏状态使用；
  3. **零碰撞弹性工具栏求解器 `SolveHorizontalToolbar(NormRect barRect, std::span<const ToolbarSlotSpec> slots)`**：支持 `Left / Center / Right` 三锚区与最小间距 `minGap` 约束，当窗口窄比（如 `16:10` / 小窗）空间紧张时自动按优先级收缩弹性槽位宽度而**在数学上严格保证任意两枚槽位 `NormRect` 零交集重叠**。

### 1.2 `VisualStyle` 高阶文本绘制扩展
- 在 `VisualStyle` 中新增：
  - `DrawTextEllipsis(Renderer&, FontHandle, std::string_view text, float x, float y, float fontSize, float maxWidth, Color color, TextAlign align = TextAlign::Left)`（轻度超宽 `<= 14%` 时微缩字号，重度超宽时保持清晰字号并优雅省略 `…`）；
  - `DrawTextMarquee(Renderer&, FontHandle, std::string_view text, NormRect clipBox, float fontSize, Color color, float animTimeSec, bool active)`（内部利用 `Renderer::PushClipRect(clipBox)` 实现硬件裁剪丝滑滚字）。

---

## 2. `SceneEditor` 双层流光工具栏与右侧检查器重构 (`src/scene/scene_editor.*`, `src/editor/editor_timeline.*`, `src/editor/editor_mouse_area.*`)

### 2.1 彻底消除顶栏重叠：双层归一化顶栏架构
- 重构 `SceneEditor::SetupToolbar()` 与 `RenderToolbar()`，将原拥挤在单行 `y = 0.00 ~ 0.08` 的十余个控件拆分为层次分明、基于 `SolveHorizontalToolbar` 动态求解的双层流光工具带（占 `y = 0.000 ~ 0.092`，下方工作区自适应起于 `y = 0.094`）：
  - **第一层 · 档案与发布顶带（`y = 0.004 ~ 0.044`）**：
    - 左区：带 `IconId::Back` 的 `[返回]` 胶囊 + 脏状态圆点徽章 + 支持 `DrawTextEllipsis` 的谱面标题/曲师胶囊 + 难度切换组（`[◀] Expert Lv.12.4 [▶] [+新建]`）；
    - 右区：`[谱面属性]`、`[保存 Ctrl+S]`、`[导出 .sakura]`、`[发布工坊]`（主高光胶囊），各按钮均配专属 `UIIcon` 与固定安全间距；
  - **第二层 · 走带控制与制谱参数带（`y = 0.048 ~ 0.088`）**：
    - 左区：走带控制组（`[播放/暂停 Space]`、`[试玩预览 F5]`、`[撤销]`、`[重做]`）；
    - 中区：音符工具分段选择器（`1 Tap` / `2 Hold` / `3 Circle` / `4 Slider`，选中态带流光底色与快捷键小标）；
    - 右区：节拍网格胶囊（`BPM` 数值徽章、`拍号 4/4`、`细分 1/1 ~ 1/16` 步进器）+ 右端常驻 `Playability Doctor` 健康度胶囊（`0 错误 · N 警告`，零错误呈翠绿徽章，有错误呈绯红呼吸警示）。

### 2.2 右侧属性检查器与底部总览轴视觉精修
- 重绘 `SceneEditor::RenderPropertyPanel()`：
  - 使用 `VisualStyle::DrawGlassCard` 将右侧面板划分为三张清晰卡片：①「当前选区摘要 / 单音符精确参数卡」（无选中时展示精致快捷键速查矩阵，不再留大片空洞灰底）、②「演出事件与歌词快捷注入卡」、③「批处理快捷动作网格（镜像 / 0.5x / 2.0x / 连携绑定 L）」；
- 升级 `RenderDoctorOverlay()`：支持按严重度筛选（全部 / 仅错误 / 仅警告）、每行使用 `UIIcon` 标识级别并通过 `DrawTextEllipsis` 防止长诊断描述穿出面板右边界。

---

## 3. `SceneSettings` 分类图标化、`ScrollPanel` 渐隐边缘与下拉菜单打磨 (`src/scene/scene_settings.*`, `src/ui/scroll_panel.*`, `src/ui/dropdown.*`)

### 3.1 `ScrollPanel` 上下边缘柔光渐隐与底部安全留白
- 升级 `sakura::ui::ScrollPanel`：
  - 新增可配置内边距 `bottomSafePadding`（默认预留半行高度缓冲），彻底解决 `SceneSettings` 滚动到底前最后一行控件紧贴底栏被生硬腰斩的问题；
  - 当 `scrollOffset > 0` 时在视口顶边绘制 `0.018f` 高的柔和顶遮罩渐隐带，当存在未滚完余量时在视口底边绘制底遮罩渐隐带 + 圆角纤细鎏金滚动指示条，提升视觉呼吸感。

### 3.2 `SceneSettings` 六大分类图标与双列网格对齐
- 为左侧 6 个分类导航项注入专属 `UIIcon`（音频 `Volume`、显示 `Display`、操控 `Controls`、游戏与舞台 `Sparkle`、视觉与皮肤 `Palette`、数据与更新 `Data`），选中态左侧带流光竖条；
- 统一右侧设置行的两列栅格比例（左 `58%` 标题+副文案采用 `DrawTextEllipsis` 保护，右 `38%` 滑块/开关/下拉框宽度对齐），并升级 `Dropdown` 展开浮层的圆角深色磨砂遮罩投影，确保展开项高对比度压住底层文字而不产生透底杂乱感。

---

## 4. 互斥子智能体文件白名单与门禁验收标准

### 4.1 互斥子智能体文件白名单（Disjoint Subagent Scopes）
1. **Subagent A（`TextFlow` 省略/走马灯与防碰撞工具栏求解器域）**：
   - 独占写入：`src/ui/text_flow.h`、`src/ui/text_flow.cpp`、`src/ui/visual_style.h`、`src/ui/visual_style.cpp`、`src/ui/label.h`、`src/ui/label.cpp`、根 `CMakeLists.txt`。
2. **Subagent B（`SceneEditor` 双层工具栏与右侧检查器重构域）**：
   - 独占写入：`src/scene/scene_editor.h`、`src/scene/scene_editor.cpp`、`src/editor/editor_timeline.cpp`、`src/editor/editor_mouse_area.cpp`。
3. **Subagent C（`ScrollPanel` 渐隐留白、`Dropdown` 与 `SceneSettings` 精修域）**：
   - 独占写入：`src/ui/scroll_panel.h`、`src/ui/scroll_panel.cpp`、`src/ui/dropdown.h`、`src/ui/dropdown.cpp`、`src/scene/scene_settings.h`、`src/scene/scene_settings.cpp`。
4. **Subagent D（`v4.4.0` 布局零碰撞与文本排版单测域）**：
   - 独占写入：`tests/test_v440_ui_editor_and_settings.cpp`、`tests/CMakeLists.txt`。

### 4.2 `test_v440_ui_editor_and_settings.cpp` 必测断言
1. **`EllipsizeUtf8` 多字节安全断言**：输入超长中日英混合字符串（含 3 字节汉字与 4 字节 Emoji），遍历任意宽度阈值断言返回结果恒为合法 UTF-8、测量宽度 `<= maxWidth` 且不产生半截乱码字节；
2. **`ComputeMarqueeOffset` 周期单调与边界断言**：验证短文本偏移恒为 `0.0f`，长文本偏移严格处于 `[-(contentW - viewW), 0.0f]` 闭区间内且首尾停顿准确；
3. **`SolveHorizontalToolbar` 零碰撞几何断言**：在 `1280×720`、`1600×900`、`1920×1080`、`3840×2160`、`2560×1600` 下对编辑器双层工具栏全部按钮矩形两两检测水平交集，断言 `IntersectionArea == 0.0f` 且全部位于 `[0.0f, 1.0f]` 视口内；
4. 实机冒烟截图核验 `editor.png` 与 `settings.png` 零重叠并通过 `autopilot_release.py` 发布 `v4.4.0`。
