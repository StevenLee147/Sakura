# Phase v4.5 详细规格：全场景 UI 布局精修（二期：选歌大厅信息层级重塑、在线市场与竞技场状态卡焕新）

覆盖版本：`v4.5.0`（通道：`stable`，版本钩子升级：`minor`）。

---

## 1. `SceneSelect` 选歌大厅减负重构与流光英雄行动栏 (`src/scene/scene_select.*`, `src/ui/scroll_layout_math.*`)

### 1.1 左栏筛选区折叠精简（4 行压缩为清爽 2 行）
- **问题根因**：当前选歌台左上角堆叠了曲单行、来源标签行、搜索行、等级/通关灯筛选行共 4 层密集小方框，压缩了曲目滚动视口高度且视觉嘈杂。
- **重构方案（全 `0.0~1.0` 归一化布局，更新 `SelectScreenLayout`）**：
  - **Row 1 · 来源分段胶囊栏（`y = 0.048 ~ 0.084`）**：`[全部]`、`[官方曲库]`、`[社区导入]`、`[在线市场 ↗]` 四枚流光分段标签 + 右端紧凑曲单下拉胶囊 `[曲单: 全部 ▼]`（将新建/管理收纳进曲单弹出菜单或右侧快捷按钮）；
  - **Row 2 · 一体化搜索与筛选条（`y = 0.090 ~ 0.126`）**：带前置 `IconId::Search` 的圆角搜索框（占左 `62%`）+ 排序胶囊 + 随机轮盘骰子按钮；等级区间与通关灯（`All / FC / AP`）整合为曲目列表顶部的轻量化芯片条；
  - **曲目列表视口扩容（`y = 0.134 ~ 0.946`）**：可容纳更多高颜值曲目卡片，选中卡片左侧呈现流光竖条与 `IconId::Play`，长曲名自动启用 `VisualStyle::DrawTextMarquee` 平滑滚字，右侧清晰展示定数徽章（如 `Master 15.0`）、通关灯铭牌与可点击的 `IconId::StarFilled / StarOutline` 收藏星标。

### 1.2 右栏封面舞台卡与底部英雄行动坞（Hero CTA Dock）
- **右上曲目主视觉横幅卡**：左侧圆角高清曲封（带柔和主色调外发光与试听呼吸脉冲框），右侧分三层排布大字号曲名（走马灯保护）、曲师/谱师与 BPM/时长/物量胶囊，杜绝 `DrawTextFit` 过度压扁字体；
- **难度芯片选择器**：横排展示该曲全部难度（`Easy / Normal / Hard / Expert / Master`），选中难度带对应主题色鎏金描边与个人最高评级徽章（`SS / S / A`）；
- **底部双层行动坞重构**：
  - 次要工具带（紧凑等宽胶囊配 `UIIcon`）：`[收藏]`、`[加入曲单]`、`[导入谱面]`、`[段位道场]`、`[多人对战]`、`[模组矩阵]`；
  - 右下主视觉英雄按钮 **`[开始演奏 ENTER]`**：采用高饱和绯樱金流光渐变、双层柔光投影与 `IconId::Play` 图标，在排位/每日挑战激活时自动切换对应专属微光主题，视觉重心一目了然。

---

## 2. `SceneMarket` 在线工坊与 `SceneArena` 竞技场卡片/空状态升级 (`src/scene/scene_market.*`, `src/scene/scene_arena.*`)

### 2.1 `SceneArena` 离线/空大厅流光引导卡与建房面板修复
- **消除大片黑底空洞感**：当处于离线模式或当前无活跃房间时，在左侧房间列表区居中绘制精致的「竞技场连接状态引导卡」（`VisualStyle::DrawGlassCard` + 顶部 `UIIcon::OfflineRing` 或 `RivalSwords` 徽章 + 清晰状态诊断文案 + `[立即重连服务器]` 与 `[前往选歌挑战幽灵对手]` 双快捷按钮）；
- **右侧建房控制面板精修**：将拥挤变形的选曲/选难度行升级为左右各带正方形 `UIIcon::ChevronLeft / ChevronRight` 图标按钮、中间支持 `DrawTextEllipsis` 的胶囊选择器；玩家席位列表统一展示段位铭牌、RTT 延迟色点与准备状态图标。

### 2.2 `SceneMarket` 谱面市场卡片与试听动态声波指示
- **市场列表卡片精修**：左侧圆角封面缩略图（加载中显示柔和脉冲骨架屏与 `IconId::MusicNote`，加载完成后平滑淡入），标题与作者采用 `DrawTextEllipsis` 防越界，右下角清晰区分 `[已安装 Check]`、`[有更新 SyncSpin]` 与下载大小徽章；
- **右侧详情与试听条**：试听激活时在按钮旁实时渲染 5 柱迷你动态音频跃动条；1~5 星评分升级为直观的金色连排星标组件（悬停高亮前 N 颗星），下载过程展示平滑环形/条形双进度与断点续传速率。

---

## 3. `SceneMenu`、`SceneCourse`、`SceneResult` 与 `SceneStats` 全画幅一致性打磨 (`src/scene/scene_menu.*`, `src/scene/scene_course.*`, `src/scene/scene_result.*`, `src/scene/scene_stats.*`)

- **`SceneMenu` Live Hub**：统一右侧三张实时情报卡（每日挑战、赛季焦点、生涯档案）的内边距、分割线与 `UIIcon` 徽章对齐，长曲名统一走 `DrawTextEllipsis`；
- **`SceneCourse` 道场考级 & `SceneResult` 结算台**：统一继承血槽进度条圆角玻璃质感、结算页 `ALL PERFECT / FULL COMBO` 流光勋章排版与遥测图表图例间距（移除旧版手拼 `●` 字符图例，改用原生渲染色点 + 文字精确对齐）；
- **超宽屏（`21:9`）与 `16:10` 安全区核验**：确保所有二级场景均通过 `SafeAspectLayout` 将核心交互区优雅居中在舒适视野内，两侧自然延展 4K 月夜墨樱背景与飘落花瓣。

---

## 4. 互斥子智能体文件白名单与门禁验收标准

### 4.1 互斥子智能体文件白名单（Disjoint Subagent Scopes）
1. **Subagent A（`SelectScreenLayout` 重构与 `SceneSelect` 选歌大厅升级域）**：
   - 独占写入：`src/ui/scroll_layout_math.h`、`src/ui/scroll_layout_math.cpp`、`src/scene/scene_select.h`、`src/scene/scene_select.cpp`。
2. **Subagent B（`SceneMarket` 与 `SceneArena` 卡片/离线引导卡精修域）**：
   - 独占写入：`src/scene/scene_market.h`、`src/scene/scene_market.cpp`、`src/scene/scene_arena.h`、`src/scene/scene_arena.cpp`。
3. **Subagent C（`SceneMenu`、`SceneCourse`、`SceneResult`、`SceneStats` 视觉统一域）**：
   - 独占写入：`src/scene/scene_menu.cpp`、`src/scene/scene_course.cpp`、`src/scene/scene_result.cpp`、`src/scene/scene_stats.cpp`。
4. **Subagent D（`v4.5.0` 选歌与大厅布局几何单测域）**：
   - 独占写入：`tests/test_v450_ui_select_and_online_hub.cpp`、`tests/CMakeLists.txt`。

### 4.2 `test_v450_ui_select_and_online_hub.cpp` 必测断言
1. **`SelectScreenLayout` 多分辨率零重叠与视口占比断言**：在 `1280×720`、`1920×1080`、`3840×2160`、`3440×1440`、`2560×1600` 下验证选歌左栏筛选头、曲目滚动视口、右栏详情卡、难度行与底部英雄行动坞两两无重叠，且曲目列表可视高度占比 `>= 0.78f`；
2. **超宽屏居中映射对称性断言**：验证 `21:9` 与 `32:9` 下 `SafeAspectLayout` 左右留白完全对称且所有按钮 `NormRect` 处于 `[0.0f, 1.0f]` 内；
3. 实机冒烟截图核验 `select.png`、`market.png`、`arena.png`、`menu.png`、`result.png` 视觉整洁并通过 `autopilot_release.py` 发布 `v4.5.0`。
