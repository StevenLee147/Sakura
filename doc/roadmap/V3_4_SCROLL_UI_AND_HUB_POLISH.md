# Phase v3.4 详细规格：通用裁剪滚动容器 ScrollPanel、偏好设置实时检索重构与主菜单/选歌台布局精修

覆盖版本：`v3.4.0`（通道：`stable`，版本钩子升级：`minor`）。

---

## 1. 渲染器归一化裁剪栈与通用 `sakura::ui::ScrollPanel` 组件 (`src/core/renderer.*`, `src/ui/scroll_panel.*`)

### 1.1 `Renderer` 嵌套归一化裁剪矩形栈 (`src/core/renderer.h` / `src/core/renderer.cpp`)
- **几何合批冲刷与 `SDL_SetRenderClipRect` 严格同步**：
  - 由于 `Renderer` 将基礎图元暂存于 `m_vertices` / `m_indices` 批量提交，每次压入或弹出裁剪矩形前**必须先调用 `Flush()` 提交前序批次**，确保裁剪边界精确作用于目标子树。
  - 在 `sakura::core::Renderer` 中新增完全基于 `0.0~1.0` 归一化比例的裁剪栈接口：
    ```cpp
    void PushClipRect(NormRect normRect);
    void PopClipRect();
    void ResetClipRects();
    bool HasActiveClipRect() const noexcept { return !m_clipStack.empty(); }
    NormRect GetCurrentClipRect() const noexcept;
    ```
- **嵌套交集与帧边界安全**：
  - 提供纯数学求交函数 `NormRect IntersectNormRect(NormRect a, NormRect b)`：`PushClipRect(rect)` 在栈非空时自动与栈顶裁剪框求交集并钳制于 `[0.0f, 1.0f]`，随后按当前屏幕像素宽高（叠加 `m_shakeOffsetX` / `m_shakeOffsetY`）换算为 `SDL_Rect` 并调用 `SDL_SetRenderClipRect(m_renderer, &pxRect)`（若交集宽高 `<= 0` 则传入宽高为 `0` 的退化像素矩形阻断绘制）；
  - `PopClipRect()` 先 `Flush()` 再弹栈，栈空时调用 `SDL_SetRenderClipRect(m_renderer, nullptr)` 还原全屏视口；`BeginFrame()` 与 `EndFrame()` 自动调用 `ResetClipRects()` 保证零状态残留。

### 1.2 通用归一化滚动容器 `sakura::ui::ScrollPanel` (`src/ui/scroll_panel.h` / `src/ui/scroll_panel.cpp`)
- **100% 归一化坐标体系与纯算法内核可测性**：
  - 新建 `sakura::ui::ScrollPanel : public UIBase`，视口矩形、内容总高 `m_contentHeight`、滚动偏移 `m_scrollOffset`、滑块最小高度与留白间距全部使用 `0.0~1.0` 相对比例表示，严禁任何绝对像素硬编码；
  - 将滚动弹簧积分、滑块几何映射、裁剪命中判定与焦点自动滚入可视区纯数学逻辑编入 `sakura-game-logic`，支持无窗口单元测试直接断言。
- **五大核心交互与渲染机制**：
  1. **弹簧阻尼平滑滚轮滚动（Spring-Damped Smooth Wheel Scrolling）**：
     - 维护连续归一化偏移 `m_scrollOffset` 与目标值 `m_scrollTarget`（钳制于 `[0.0f, std::max(0.0f, m_contentHeight - m_bounds.height)]`），在 `Update(float dt)` 中采用帧率无关指数/临界弹簧阻尼插值平滑推进（`graphics.reduced_motion == true` 时即时无动画到位）。
  2. **可拖拽流光滚动条（Draggable Luminous Scrollbar）**：
     - 当 `m_contentHeight > m_bounds.height` 时在面板右缘渲染月夜细轨与流光渐变滑块（滑块高度按 `viewportH / contentH` 比例计算并设最小归一化高度下限 `0.048f`），支持悬停发光、点击轨道翻页及左键按住滑块跨边界连续拖拽。
  3. **裁剪指针命中测试（Clipped Pointer Hit-Testing）**：
     - 子控件维护相对内容顶部的 `localBounds`，每帧动态平移至屏幕归一化位置 `y = m_bounds.y + localBounds.y - m_scrollOffset`；
     - 鼠标点击与悬停事件必须先通过 `m_bounds` 视口裁剪命中检查后才向子控件分发（已处于拖拽捕获态的滑块除外），彻底防止滚出视口上下边缘的隐藏控件被误触。
  4. **键盘焦点自动跟随滚动（Keyboard Focus Auto-Scroll）**：
     - 提供 `EnsureVisible(NormRect localItemRect, float normPadding = 0.016f)`：当通过 `Tab` / `↑` / `↓` / `PageUp` / `PageDown` / `Home` / `End` 移动焦点时，若焦点行超出可视上下界则自动调整 `m_scrollTarget` 将其平滑滚入视野。
  5. **延迟浮层渲染通道（Deferred Overlay Pass，确保展开态 `Dropdown` 永不被裁剪）**：
     - 主通道 `ScrollPanel::Render(renderer)` 在 `PushClipRect(m_bounds)` 与 `PopClipRect()` 之间仅绘制可见子项本体与滚动条；
     - 独立浮层通道 `ScrollPanel::RenderOverlays(renderer)` 在 `PopClipRect()` **之后**无裁剪状态下专门绘制当前展开的 `Dropdown` 弹出菜单，并在 `HandleEvent` 最顶层优先分发点击与滚轮收起逻辑，彻底消除底部下拉框展开后被滚动容器下边缘截断的顽疾。

---

## 2. `SceneSettings` 全标签页 `ScrollPanel` 重构、跨页实时检索与视听预览 (`src/scene/scene_settings.*`)

### 2.1 移除 `page.size() > 8` 行高挤压妥协并包裹全部 6 大标签页
- **清理历史挤压代码**：
  - 彻底删除 `src/scene/scene_settings.cpp` 中当 `page.size() > 8` 时强行按 `0.630f / page.size()` 压扁行高与控件高度的旧版妥协逻辑。
- **全标签页统一 `ScrollPanel` 舒展排版**：
  - 将 `游玩`、`声音`、`操作`、`显示`、`视觉`、`数据` 全部 6 个标签页统一挂载至 `sakura::ui::ScrollPanel`（安全视口区域 `NormRect{ 0.225f, 0.220f, 0.735f, 0.658f }`），恢复恒定舒展行高 `0.068f` 与行间距 `0.014f`（行步进 `0.082f`）；
  - 无论单页容纳 8 项还是扩展至 15+ 项设置，标题、副标题说明与右侧 `Slider` / `Toggle` / `Dropdown` / `Button` 均保持充裕呼吸感，并在主渲染末尾调用 `m_scrollPanel->RenderOverlays(renderer)` 保障所有下拉菜单完整悬浮展开。

### 2.2 顶部实时跨标签搜索框 (`搜索设置项...`)
- **实时检索栏交互**：
  - 在设置页右上角标题区（`NormRect{ 0.635f, 0.134f, 0.325f, 0.046f }`）新增 `TextInput m_searchInput`（占位符 **`搜索设置项...`**，支持中文输入法跟随、`Ctrl+F` 快捷聚焦与右侧 `×` 一键清空）。
- **跨 6 页即时过滤聚合视图**：
  - 为每条设置项关联所属标签名、中文标题、说明文案及英文同义检索词（如 `fps`、`vsync`、`offset`、`wasapi`、`latency`、`skin`、`bga`、`loudness`、`spatial` 等）；
  - 输入检索词时在同一个 `ScrollPanel` 内实时呈现跨全部 6 个标签页的匹配项，每行附带所属分类胶囊（如 `[声音]`、`[视觉]`），支持原地直接修改参数并同步标记 `m_dirty`；无匹配结果时展示友好空态提示，清空搜索词后无缝还原原标签页与滚动位置。

### 2.3 实时视觉与音频预览指示器
- **游玩与视觉实时微缩预览舱**：在设置面板头部内联绘制全归一化动态微缩预览条，实时反映当前 `下落速度`、`鼠标预读接近圈缩圈速率`、`背景压暗度`、`轨道不透明度` 与 `辉光/特效强度` 的真实舞台视觉效果。
- **声音实时电平与管线遥测指示器**：在声音设置区实时渲染双通道动态输出电平条与低延迟管线遥测胶囊（`48000 Hz · 256f · ~5.3 ms`），拖动打击音/界面音滑条时按 `120 ms` 节流触发轻柔试听脉冲反馈。

---

## 3. `SceneMenu`「樱华实时看板 (Live Hub)」与 `SceneSelect` 三栏无重叠重构 (`src/scene/scene_menu.*`, `src/scene/scene_select.*`, `src/ui/visual_style.*`)

### 3.1 `SceneMenu` 右侧统一月夜琉璃「樱华实时看板 (Live Hub)」与微视差动效
- **月夜琉璃看板卡片重构 (`src/scene/scene_menu.*`, `src/ui/visual_style.*`)**：
  - 保留左侧品牌主标题与 6 枚阶梯滑入主菜单按钮，将右侧零散入口重构为统一协调的 Moonlit Glass **`樱华实时看板 (Live Hub)`** 复合琉璃大卡（映射于 `SafeAspectLayout` 右半区 `NormRect{ 0.425f, 0.135f, 0.505f, 0.785f }`），内含四大实时模块：
    1. **赛季排位进度区（Season Ranked Progress）**：展示当前赛季主题、五阶段位徽章（`青铜樱` ～ `极星神乐`）、`totalSP` 流光进度条与一键前往排位大厅入口；
    2. **今日挑战速启区（Daily Challenge Quick-Launch）**：展示当日课题曲目、定数胶囊、目标分数与个人达成状态，支持一键直达挑战；
    3. **谱面市场焦点区（Market Spotlight）**：展示云端热门/精选社区谱面缩略封面、作者、星级与市场/道场快捷跳转按钮；
    4. **个人 B30 战力摘要区（B30 Summary）**：精炼展示玩家 `Sakura Rating ★ XX.XX`、`B30 均值` 与最高段位铭牌，点击直通 `SceneStats`。
- **柔和鼠标微视差（Subtle Mouse Parallax）**：
  - 基于归一化光标偏移 `(mx - 0.5f, my - 0.5f)` 经指数平滑驱动背景夜樱远山（`±0.0065f`）、中景花瓣（`±0.0035f`）与 `Live Hub` 琉璃高光层（`±0.0022f`）的多层景深微视差；当启用 `graphics.reduced_motion` 时自动归零。

### 3.2 `SceneSelect` 紧凑筛选胶囊栏与右侧三标签面板精修（16:9 / 16:10 / 21:9 零重叠）
- **顶部筛选胶囊栏 + 右侧三标签架构 (`src/scene/scene_select.*`)**：
  - **筛选胶囊栏（Filter Pill Bar，`y = 0.064f, h = 0.050f`）**：整合搜索输入框与单排流光筛选胶囊（`曲单`、`定数区间`、`通关灯`、`排序`、`随机 F2`），彻底消除顶部小按钮挤压曲目列表的现象；
  - **右侧三标签详情面板（3-Tab Right Panel，`x = 0.502f, y = 0.126f, w = 0.463f, h = 0.790f`）**：顶部常驻曲绘横幅、自适应防截断曲名信息与难度胶囊，主体按三大清晰职责分页，底部锚定醒目的 `开始演奏` 主按钮：
    1. **`曲目详情`**：展示 `BPM` / 时长 / 键鼠物量分布、个人最佳成绩大卡（评级、分数、准确率、连击、PP）与双区 NPS 密度曲线图；
    2. **`排行天梯`**：内置 `本地 / 全球 / 劲敌` 切换胶囊，列表接入 `ScrollPanel` 丝滑展示前 50 名记录、劲敌分差徽章、玩家名片弹窗与一键回放观战；
    3. **`练习与回放`**：收纳游玩模式切换、`0.50x ~ 2.00x` 倍速滑条、NPS 曲线可拖拽练习区间手柄（与起止秒数输入框实时双向同步）、幽灵对手配置及本地回放滚动列表。
- **跨宽高比零重叠几何验证**：
  - 抽离纯布局计算函数 `ComputeSelectLayout(int screenW, int screenH)`，结合 `Layout::SafeAspectLayout` 确保在 **`16:9`**（1080p / 1440p / 4K）、**`16:10`**（1920×1200 / 2560×1600）与 **`21:9` 超宽带鱼屏**（3440×1440）下所有功能面板、胶囊栏、文本区与按钮热区 100% 无重叠、无越界。

---

## 4. 并行子智能体切分与 `v3.4.0` 验收清单

### 4.1 互斥文件域并行建议
1. **渲染裁剪栈与 `ScrollPanel` 基础组件域**：独占 `src/core/renderer.*`、`src/ui/scroll_panel.*`、`src/ui/visual_style.*`、根 `CMakeLists.txt`。
2. **偏好设置滚动化、实时搜索与预览域**：独占 `src/scene/scene_settings.h`、`src/scene/scene_settings.cpp`。
3. **主菜单「樱华实时看板」与微视差域**：独占 `src/scene/scene_menu.h`、`src/scene/scene_menu.cpp`。
4. **选歌台筛选胶囊栏与三标签面板域**：独占 `src/scene/scene_select.h`、`src/scene/scene_select.cpp`。
5. **UI 滚动与多比例布局单测及文档域**：独占 `tests/test_v340_scroll_ui_and_layout.cpp`、`tests/CMakeLists.txt`、`doc/*`。

### 4.2 门禁验收标准
- `tests/test_v340_scroll_ui_and_layout.cpp`（编入 `SakuraTests`）验证：
  1. 嵌套裁剪矩形栈求交、退化空裁剪框与帧边界复位正确性；
  2. `ScrollPanel` 弹簧阻尼滚轮收敛、比例滚动条拖拽映射、视口外点击拦截、键盘焦点自动滚入可视区，以及展开态 `Dropdown` 延迟浮层不裁剪命中优先级；
  3. `SceneSettings` 跨 6 标签页实时关键词过滤匹配与恢复逻辑；
  4. `SceneMenu` 与 `SceneSelect` 在 `16:9`、`16:10`、`21:9` 典型分辨率下的全区块 AABB 两两零重叠断言。
- 本地 Release 构建、全量 `ctest`、`Sakura.exe --smoke-test`（验证主菜单 `Live Hub`、选歌三标签面板、设置页滚动检索及下拉框无裁剪渲染）与 `Sakura.exe --verify-online` 全绿。
- 通过 `autopilot_release.py --release --target-tag v3.4.0 --channel stable --bump minor` 完成双产物打包发布与在线服同步。
