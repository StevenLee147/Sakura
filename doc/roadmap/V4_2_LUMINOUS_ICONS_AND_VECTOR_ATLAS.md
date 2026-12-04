# Phase v4.2 详细规格：流光琉璃桌面/安装包图标重塑与全游戏抗锯齿矢量 UI 图标体系

覆盖版本：`v4.2.0`（通道：`stable`，版本钩子升级：`minor`）。

---

## 1. 「月夜墨樱 · 流光琉璃」桌面、任务栏与 `.sakura` 文件关联图标重制 (`scripts/build_visual_assets.py`, `resources/images/`, `resources/windows/sakura.rc`, `installer/sakura.iss`)

### 1.1 `1024×1024` 超采样母版与小尺寸光学增强多帧 `.ico`
- **视觉风格锚定（Luminous Glass Crest）**：
  - 升级 `scripts/build_visual_assets.py` 中的图标生成管线，废除旧版扁平单色五瓣剪影，采用 `1024×1024` 浮点 SDF + 超采样合成主应用图标母版：
    1. **深靛紫流光晶石圆角底座（Squircle Gem Base）**：超椭圆曲率圆角底座，从夜空靛蓝 `#0E1328` 渐变至暮紫 `#2A1C48`，内嵌柔光极光丝带与顶部高光玻璃折射弧；
    2. **鎏金星轨内环（Gilded Astrolabe Ring）**：细腻暖金 `#FAD89D` 双层星轨刻度环与四角微星芒；
    3. **立体流光五瓣夜樱核心（Iridescent 5-Petal Blossom）**：带标准樱瓣尖端缺口（Apical Cleft）的立体花瓣，中心珍珠白向瓣尖绯樱粉 `#FF8EB8` 柔和过渡，配鎏金花蕊束与中心高光晶核。
- **多尺寸独立锐化多帧 `sakura.ico`**：
  - 输出 `resources/images/app_icon.png`（`512×512` RGBA，供 `SDL_SetWindowIcon` 与关于页展示）及标准多帧 `resources/images/sakura.ico`（完整内嵌 `16×16`、`20×20`、`24×24`、`32×32`、`40×40`、`48×48`、`64×64`、`128×128`、`256×256` 共 9 档 PNG/BMP 帧）；
  - **小尺寸任务栏专项增亮锐化**：针对 `<= 32px` 档位自动切换高对比度微缩渲染分支（隐藏极细星轨刻度、加粗外圈鎏金描边与五瓣轮廓对比度、施加轻度 UnsharpMask），确保在 Windows 10/11 任务栏、窗口左上角与 Alt+Tab 列表中 16px/24px 依然棱角分明、一眼可辨。

### 1.2 独立 `.sakura` 谱面包文件关联图标 `sakura_chart.ico`
- 在 `scripts/build_visual_assets.py` 中同步生成 `resources/images/sakura_chart.ico`（多帧 `16~256px`）：采用折角琉璃乐谱卷轴底座 + 鎏金音符与夜樱火漆印章设计，与主程序启动图标一眼区分。
- 更新 `resources/windows/sakura.rc`：
  - `101 ICON "../images/sakura.ico"`（主执行文件图标，索引 `,0`）；
  - `102 ICON "../images/sakura_chart.ico"`（谱面归档关联图标，索引 `,1`）。
- 更新 `installer/sakura.iss`：
  - 将 `SakuraChartPackage\DefaultIcon` 指向 `"{app}\{#MyAppExeName},1"`，使玩家资源管理器中的 `.sakura` 谱面包展示专属琉璃乐谱图标。

---

## 2. 游戏内抗锯齿 UI 图标系统 `sakura::ui::UIIcon` (`src/ui/icon_catalog.h/.cpp`, `src/ui/ui_icon.h/.cpp`, `resources/images/ui/icons/`)

### 2.1 跨平台图标目录契约 `IconCatalog`（纳入 `sakura-game-logic`）
- 新建零 SDL 依赖的 `src/ui/icon_catalog.h` 与 `src/ui/icon_catalog.cpp`（注册至 `sakura-game-logic`），定义统一语义枚举 `sakura::ui::IconId`（共 36 枚标准图标）及其资源路径、回退矢量几何描述与无障碍标签：
  - **媒体与传输**：`Play`、`Pause`、`Stop`、`Replay`、`Volume`、`MusicNote`；
  - **方向与导航**：`Back`、`Forward`、`ChevronLeft`、`ChevronRight`、`ChevronUp`、`ChevronDown`、`Home`、`External`；
  - **状态与反馈**：`Check`、`Close`、`Warning`、`Info`、`OnlineDot`、`OfflineRing`、`SyncSpin`、`Doctor`；
  - **收藏与竞技**：`StarFilled`、`StarOutline`、`Sparkle`、`Trophy`、`Crown`、`RivalSwords`、`DanCrest`；
  - **工具与系统**：`Search`、`Filter`、`Sort`、`Folder`、`Download`、`Upload`、`Settings`、`Display`、`Controls`、`Palette`、`Data`、`Eye`、`EyeOff`、`Lock`、`EditPen`。

### 2.2 双模高清渲染器 `UIIcon` (`src/ui/ui_icon.h/.cpp`)
- **高清预烘焙白色 Alpha 精灵 + 纯几何抗锯齿双模保障**：
  - 在 `scripts/build_visual_assets.py` 中以 `512×512` 浮点 SDF 超采样渲染全部 36 枚纯白（`RGB=255,255,255` + 平滑距离场 Alpha）图标精灵至 `resources/images/ui/icons/<slug>.png`（`128×128` 高清 PNG，支持任意顶点 `Color` 着色染色）；
  - `UIIcon::Draw(sakura::core::Renderer& renderer, IconId icon, sakura::core::NormRect slotRect, sakura::core::Color tint, float scale = 1.0f)`：
    1. **严格 1:1 正方形宽高比锁定**：无论当前窗口是 `16:9`、`16:10` 还是 `21:9` 超宽屏，始终基于 `renderer.GetScreenWidth()` 与 `renderer.GetScreenHeight()` 在 `slotRect` 中心解算等像素宽高的正方形绘制框，彻底杜绝图标被横向拉伸变形；
    2. 优先使用缓存的高清平滑纹理（`SDL_SCALEMODE_LINEAR`）着色绘制；当无头环境或贴图未就绪时自动回退至 `Renderer` 原生多边形/圆弧几何矢量绘制，确保任何环境下 100% 清晰可见。

---

## 3. UI 基础组件扩展与全场景去伪字符图标化 (`src/ui/*`, `src/scene/*`)

### 3.1 基础控件原生图标槽位
- **`sakura::ui::Button` (`src/ui/button.h/.cpp`)**：
  - 新增 `void SetIcon(IconId icon, float iconRatio = 0.46f)` 与纯图标按钮模式（当 `text.empty()` 且 `icon != IconId::None` 时居中绘制图标；当图文并存时自动计算「图标 + 间距 + 文本」整体水平居中布局，无需调用方手写空格拼接伪符号）。
- **`sakura::ui::ToastManager` (`src/ui/toast.h/.cpp`)**：
  - 移除 `GetTypeIcon` 返回字符的旧逻辑，改为按 `ToastType` 在左侧圆形光晕徽章中心直接绘制 `UIIcon`（`Info / Check / Trophy / Warning / Close`）。
- **`sakura::ui::TopBar` (`src/ui/top_bar.h/.cpp`) & `TextInput` (`src/ui/text_input.h/.cpp`)**：
  - `TopBar` 返回胶囊接入 `IconId::Back`、传输胶囊接入 `IconId::Download`、账号胶囊接入段位/在线状态图标；
  - `TextInput` 新增可选前置图标（如搜索框左侧 `IconId::Search`）并将密码显隐按钮升级为清晰的 `IconId::Eye` / `IconId::EyeOff` 图标。

### 3.2 全场景伪符号清理覆盖
- 全面升级以下场景中的按钮、徽章与列表项，用 `UIIcon` 替代所有旧版硬编码符号字符：
  - `SceneMenu`：Live Hub 在线/离线胶囊、Season 段位星章、Sakura Rating 星标、最近游玩列表项（选中播放箭头/音乐音符/自制谱星芒）；
  - `SceneSelect`：曲目列表左侧播放/音符指示器、右侧收藏星标按钮（实心金星/空心描边星）、模组勾选状态、Ranked 星章与底部开始演奏按钮；
  - `SceneMarket`：无封面占位音符图标、`试听预览 / 停止试听` 按钮、1~5 星评分按钮与已安装状态标；
  - `SceneArena`：选曲/选难度左右切换箭头按钮（`ChevronLeft / ChevronRight`）、房主皇冠、准备勾选与在线状态灯；
  - `SceneEditor`：顶栏播放/暂停按钮（`Play / Pause`）、内嵌预览按钮、返回按钮与体检医官徽章；
  - `SceneSettings` & `ProfileCardModal`：底部已同步状态栏（`Check` / `OnlineDot`）、挑战幽灵回放与劲敌锁定按钮。

---

## 4. 互斥子智能体文件白名单与门禁验收标准

### 4.1 互斥子智能体文件白名单（Disjoint Subagent Scopes）
1. **Subagent A（桌面/安装包琉璃图标与 UI 精灵资产生成域）**：
   - 独占写入：`scripts/build_visual_assets.py`、`resources/images/app_icon.png`、`resources/images/sakura.ico`、`resources/images/sakura_chart.ico`、`resources/images/ui/icons/*`、`resources/windows/sakura.rc`、`installer/sakura.iss`。
2. **Subagent B（`IconCatalog` 与 `UIIcon` 渲染核心及基础控件域）**：
   - 独占写入：`src/ui/icon_catalog.h`、`src/ui/icon_catalog.cpp`、`src/ui/ui_icon.h`、`src/ui/ui_icon.cpp`、`src/ui/button.h`、`src/ui/button.cpp`、`src/ui/toast.h`、`src/ui/toast.cpp`、`src/ui/top_bar.h`、`src/ui/top_bar.cpp`、`src/ui/text_input.h`、`src/ui/text_input.cpp`、根 `CMakeLists.txt`。
3. **Subagent C（主菜单、选歌与统计名片图标迁移域）**：
   - 独占写入：`src/scene/scene_menu.cpp`、`src/scene/scene_select.cpp`、`src/scene/scene_stats.cpp`、`src/ui/profile_card_modal.cpp`。
4. **Subagent D（市场、竞技场、编辑器、道场与设置图标迁移域）**：
   - 独占写入：`src/scene/scene_market.cpp`、`src/scene/scene_arena.cpp`、`src/scene/scene_editor.cpp`、`src/scene/scene_course.cpp`、`src/scene/scene_settings.cpp`。
5. **Subagent E（`v4.2.0` 图标完整性单测域）**：
   - 独占写入：`tests/test_v420_icons_and_ui_atlas.cpp`、`tests/CMakeLists.txt`。

### 4.2 `test_v420_icons_and_ui_atlas.cpp` 必测断言
1. **ICO 二进制多帧结构校验**：直接解析 `resources/images/sakura.ico` 与 `resources/images/sakura_chart.ico` 的 `ICONDIR` / `ICONDIRENTRY` 头部，断言包含 `16, 24, 32, 48, 64, 128, 256` 全部关键分辨率帧且每帧 PNG/DIB 载荷非空有效；
2. **36 枚 `IconCatalog` 资产全覆盖校验**：遍历 `IconId` 全枚举，断言对应 `resources/images/ui/icons/<slug>.png` 文件全部存在、PNG 头尺寸 `>= 128×128` 且中心非全透明；
3. **任意宽高比 1:1 正方形投影数学断言**：在 `1920×1080`、`3840×2160`、`3440×1440 (21:9)`、`1280×1024` 分辨率下验证 `UIIcon::ComputeSquareDestRect` 转换回物理像素后的 `|pixelW - pixelH| < 0.5f`；
4. 全量门禁与 `autopilot_release.py` 发布 `v4.2.0`（校验 Inno Setup 安装包与便携包均含新图标）。
