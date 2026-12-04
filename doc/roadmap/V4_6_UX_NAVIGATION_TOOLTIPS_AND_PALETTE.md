# Phase v4.6 详细规格：全界面无死角键盘导航、磨砂悬浮 Tooltip 系统与全局 Ctrl+K 命令面板

覆盖版本：`v4.6.0`（通道：`stable`，版本钩子升级：`minor`）。

---

## 1. 跨场景二维空间焦点导航器 `sakura::ui::FocusNavigator` (`src/ui/focus_navigator.h/.cpp`, `src/ui/visual_style.*`)

### 1.1 零 SDL 依赖的二维方向焦点求解器（纳入 `sakura-game-logic`）
- 新建 `src/ui/focus_navigator.h` 与 `src/ui/focus_navigator.cpp`（注册至 `sakura-game-logic`）：
  - 定义可聚焦节点描述 `FocusableNode { int id; NormRect bounds; int groupOrder; bool enabled; }`；
  - 实现 `Tab / Shift+Tab` 确定性环状序切换（按 `groupOrder` -> `bounds.y` -> `bounds.x` 稳定排序，自动跳过 `!enabled` 项）；
  - 实现方向键 `Up / Down / Left / Right` 空间最近邻评分算法（在主方向半平面锥角内综合轴向主距离与正交偏离惩罚 $d_{\text{primary}} + 2.4 \times d_{\text{ortho}}$ 选取最自然目标，若锥内无目标则支持同组环绕回卷）；
  - 鼠标接管与键盘唤醒协同：鼠标移动悬停时平顺隐藏强焦点框，按下任意导航键立即唤醒鎏金呼吸焦点环，做到键鼠无缝切换。

### 1.2 流光呼吸焦点环与全大厅场景接入
- 在 `VisualStyle` 中新增 `DrawFocusRing(Renderer&, NormRect targetRect, float cornerRadius, float pulseTimeSec)`：绘制带柔和暖金外发光（`#FAD89D`）与四角星芒微标的圆角描边；
- 将 `FocusNavigator` 接入 `SceneMenu`、`SceneSelect`（支持键盘流畅切换筛选/模组/右侧详情操作）、`SceneSettings`（`Tab` 切分类、方向键调滑块/切开关）、`SceneCourse`、`SceneResult` 及确认弹窗，实现全流程免鼠标亦可丝滑游走。

---

## 2. 智能边界自适应悬浮提示系统 `sakura::ui::TooltipManager` (`src/ui/tooltip.h/.cpp`)

### 2.1 视口防溢出定位数学层与多行磨砂浮层
- 新建 `src/ui/tooltip.h` 与 `src/ui/tooltip.cpp`（其中纯几何边界翻转函数 `ComputeTooltipPlacement(NormPoint anchor, float boxW, float boxH, NormRect safeViewport)` 纳入 `sakura-game-logic` 可独立单测）：
  - **悬停防抖与平滑淡入**：光标在带提示目标上静止满 `0.36s` 后以 `0.14s` EaseOut 淡入，移出立即消隐；
  - **自动防穿屏翻转**：默认置于锚点右下方，当靠近屏幕右边缘（`x + w > 0.985f`）或底边缘（`y + h > 0.985f`）时自动向左/上方翻转，保证在任意分辨率（含 4K）下 100% 落在安全视口内；
  - **全场景高价值提示覆盖**：
    1. 选歌模组缩写芯片（`MR / RD / HD / FI / SD / AP`）悬停展示详细倍率规则与 Ranked 计分影响；
    2. 所有被 `DrawTextEllipsis` 截断的超长曲名/路径/成就描述，悬停自动展开完整原文；
    3. `SceneEditor` 工具栏图标按钮与 `Playability Doctor` 指标悬停展示功能说明与快捷键角标（如 `Ctrl+Shift+V 对齐小节首拍粘贴`）；
    4. `TopBar` 网络延迟胶囊悬停展示当前传输通道（`WebSocket 全双工 / HTTP 回退`）、RTT 毫秒数与离线队列待同步明细。

---

## 3. 全局快捷命令面板 `CommandPalette` (`Ctrl+K`) (`src/ui/command_palette.h/.cpp`, `src/core/app.*`)

### 3.1 模糊检索引擎与跨场景瞬移
- 新建 `src/ui/command_palette.h` 与 `src/ui/command_palette.cpp`（其中 UTF-8 子序列与前缀加权评分器 `ScoreCommandMatch(std::string_view query, std::string_view title, std::string_view keywords)` 注册至 `sakura-game-logic`）：
  - 在除 `SceneGame` 实时演奏中以外的任意场景按下 `Ctrl+K`（或点击 `TopBar` 搜索快捷入口），在屏幕中上方（`x = 0.26f, y = 0.14f, w = 0.48f`）弹出流光琉璃命令面板；
  - 支持实时输入中英文关键词模糊检索并一键回车直达：
    - **场景直达**：主菜单、选歌大厅、在线谱面市场、多人竞技场、樱华道场、制谱工坊、延迟校准、生涯统计、系统设置；
    - **曲目秒选**：检索本地已装任意曲名/曲师，回车直接跳转 `SceneSelect` 并自动定位选中该曲目；
    - **快捷系统动作**：切换全屏/无边框 4K、切换 4K 分辨率预设、立即同步离线成绩、检查版本热更新、打开玩家档案名片。

---

## 4. 互斥子智能体文件白名单与门禁验收标准

### 4.1 互斥子智能体文件白名单（Disjoint Subagent Scopes）
1. **Subagent A（`FocusNavigator` 二维空间导航与 `VisualStyle` 焦点环域）**：
   - 独占写入：`src/ui/focus_navigator.h`、`src/ui/focus_navigator.cpp`、`src/ui/visual_style.h`、`src/ui/visual_style.cpp`、根 `CMakeLists.txt`。
2. **Subagent B（`TooltipManager` 防穿屏悬浮提示与 `CommandPalette` 核心域）**：
   - 独占写入：`src/ui/tooltip.h`、`src/ui/tooltip.cpp`、`src/ui/command_palette.h`、`src/ui/command_palette.cpp`、`src/core/app.h`、`src/core/app.cpp`。
3. **Subagent C（全场景焦点环与高价值 Tooltip 注入域）**：
   - 独占写入：`src/ui/top_bar.cpp`、`src/scene/scene_menu.cpp`、`src/scene/scene_select.cpp`、`src/scene/scene_settings.cpp`、`src/scene/scene_editor.cpp`、`src/scene/scene_course.cpp`、`src/scene/scene_result.cpp`。
4. **Subagent D（`v4.6.0` 空间焦点、Tooltip 翻转与命令模糊匹配单测域）**：
   - 独占写入：`tests/test_v460_navigation_tooltips_palette.cpp`、`tests/CMakeLists.txt`。

### 4.2 `test_v460_navigation_tooltips_palette.cpp` 必测断言
1. **二维焦点导航拓扑断言**：构造网格+不规则按钮矩阵，验证四方向键跳转准确命中最近邻、禁用按钮严格跳过、`Tab / Shift+Tab` 正反遍历构成完整闭合置换；
2. **Tooltip 四角极限防溢出断言**：在锚点位于 `(0.0f, 0.0f)`、`(0.99f, 0.01f)`、`(0.01f, 0.99f)`、`(0.99f, 0.99f)` 时断言 `ComputeTooltipPlacement` 输出矩形 `x >= 0.01f && y >= 0.01f && x + w <= 0.99f && y + h <= 0.99f`；
3. **命令面板 UTF-8 中英混合模糊搜索排序断言**：验证精确前缀得分 `>` 连续子串得分 `>` 跳跃子序列得分，中文检索（如 `"校准"`、`"工坊"`、`"4K"`）Top-1 命中率 100%；
4. 全量门禁通过并由 `autopilot_release.py` 自动发布 `v4.6.0`。
