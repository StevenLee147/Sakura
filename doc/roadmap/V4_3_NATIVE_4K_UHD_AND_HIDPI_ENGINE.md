# Phase v4.3 详细规格：原生 4K 超高清（3840×2160）渲染管线、Per-Monitor V2 高 DPI 引擎与 4K 视觉资产升级

覆盖版本：`v4.3.0`（通道：`stable`，版本钩子升级：`minor`）。

---

## 1. Windows Per-Monitor V2 高 DPI 感知与键鼠坐标精准对齐 (`resources/windows/sakura.manifest`, `src/core/dpi_scale.h/.cpp`, `src/core/window.*`, `src/core/input.*`, `src/core/app.*`)

### 1.1 高 DPI 根因修复与 `DpiMetrics` 模型（纳入 `sakura-game-logic`）
- **问题根因**：
  1. `Window::Create` 启用了 `SDL_WINDOW_HIGH_PIXEL_DENSITY` 并用 `SDL_GetWindowSizeInPixels` 更新窗口尺寸，但在 4K 显示器开启 Windows 125% / 150% / 175% / 200% 缩放时，SDL3 的 `SDL_EVENT_MOUSE_MOTION` 与 `SDL_EVENT_MOUSE_BUTTON_DOWN` 携带的是**逻辑窗口坐标**（如 `0..1920`），而 `Input::s_screenWidth` 若传入物理像素（`3840`），会导致归一化鼠标坐标 `normX / normY` 缩水一半，造成 4K 高分屏下 UI 点击与右侧鼠标音符判定严重偏移！
  2. `resources/windows/sakura.manifest` 尚未显式声明 `PerMonitorV2` DPI 感知，跨不同缩放倍率的多显示器拖拽窗口时缺乏动态重采样通知。
- **清单与跨平台 `DpiMetrics` 数学层** (`src/core/dpi_scale.h/.cpp`，注册至 `sakura-game-logic`)：
  - 在 `resources/windows/sakura.manifest` 的 `<windowsSettings>` 中显式加入 `<dpiAware xmlns="http://schemas.microsoft.com/SMI/2005/WindowsSettings">true/pm</dpiAware>` 与 `<dpiAwareness xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">PerMonitorV2, PerMonitor</dpiAwareness>`；
  - 定义纯结构体与纯函数 `sakura::core::DpiMetrics`：
    - 字段：`int logicalWidth`、`int logicalHeight`、`int pixelWidth`、`int pixelHeight`、`float pixelDensity`（`pixelWidth / max(1, logicalWidth)`）、`float displayScale`（系统推荐 UI 缩放倍率，如 `1.0f ~ 2.5f`）、`float userUiScale`（玩家自定义 UI 字号缩放 `0.85f ~ 1.30f`）；
    - `NormPoint LogicalEventToNorm(float eventX, float eventY, const DpiMetrics& m)`：严格按 `logicalWidth / logicalHeight` 归一化鼠标事件坐标与相对位移增量，保证在 `100% / 125% / 150% / 175% / 200% / 250%` 任意系统缩放比下，窗口右下角恒精确映射至 `(1.0f, 1.0f)`；
    - `int ComputeAdaptiveArcSegments(float pixelRadius, int minSeg = 12, int maxSeg = 160)`：按物理像素半径动态解算几何圆弧分段数（例如 4K 下大光环自动提升至 `128~160` 段消除多边形折角，微小圆角自动降至 `12` 段节省顶点）。

### 1.2 `Window` / `Input` / `App` 多显示器热切换同步
- `Window` 同时维护 `GetWidth() / GetHeight()`（物理渲染像素，供 `Renderer` 使用）与 `GetLogicalWidth() / GetLogicalHeight()`（逻辑窗口坐标，供 `Input` 归一化使用）及 `GetDpiMetrics()`；
- 监听 `SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED`、`SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED` 与 `SDL_EVENT_WINDOW_RESIZED`：当窗口从 1080p 副屏拖入 4K 主屏时，立即同步更新 `Input::SetLogicalWindowSize`、清空旧像素尺寸字号缓存并以新物理像素分辨率重栅格化矢量般锐利的文字。

---

## 2. 原生 4K 渲染管线锐度优化与显示设置升级 (`src/core/renderer.*`, `src/core/config.*`, `src/scene/scene_settings.*`)

### 2.1 4K 像素级锐利文字栅格化与大容量缓存
- **整像素网格吸附（Pixel-Grid Snapping）**：在 `Renderer::DrawText` 中将最终计算出的物理像素 `dstRect.x` 与 `dstRect.y` 执行 `std::round` 对齐到整数物理像素边界，彻底消除 1440p / 4K 下半像素双线性插值导致的笔画发虚与边缘彩边。
- **4K 字体渲染微调与缓存扩容**：
  - 在 `Renderer::GetOrCreateTextCacheEntry` 复制并设置像素字号后，启用轻量级高分屏 Hinting（`TTF_SetFontHinting(font, pixelFontSize >= 28 ? TTF_HINTING_LIGHT_SUBPIXEL : TTF_HINTING_NORMAL)`）；
  - 将 `MAX_TEXT_CACHE_ENTRIES` 从 `256` 提升至 `768`，`m_sizedFonts` 上限从 `96` 提升至 `160`，同时跟踪缓存纹理估算显存字节数（上限保护 `96 MiB`），避免选歌列表与统计页在 4K 大字号高密度同屏文字下频繁逐帧抖动重建纹理；
  - 预留顶点缓冲容量升级至 `m_vertices.reserve(32768)` / `m_indices.reserve(65536)`，支撑 4K 高分段圆弧与密集粒子零扩容重分配。

### 2.2 自适应几何细分与 4K 分辨率/无边框全屏设置
- 升级 `Renderer::DrawCircleFilled`、`DrawCircleOutline`、`DrawArc`、`DrawRoundedRect`、`DrawRoundedGradientRect`、`DrawRoundedRectOutlineGradient`、`DrawRingGradient`：将传入的 `segments` 作为基准下限，结合当前物理像素半径通过 `ComputeAdaptiveArcSegments` 自动放大 4K 下的圆弧平滑度，同时保证极细描边在物理像素层至少保持 `>= 1.0f` 像素可见度（防止 `0.0005f` 细线在低分屏消失或在 4K 下锯齿闪烁）。
- 升级 `SceneSettings`「显示与画面」分页与 `Config`：
  - 分辨率预设完整覆盖：`1280×720 (HD)`、`1600×900 (HD+)`、`1920×1080 (FHD)`、`2560×1440 (2K QHD)`、`2560×1600 (16:10 WQXGA)`、`3440×1440 (21:9 UWQHD)`、**`3840×2160 (4K UHD)`**；
  - 新增窗口模式三态选择：`窗口化 (Windowed)`、`无边框桌面 4K 全屏 (Borderless Desktop)`（调用 `SDL_SetWindowFullscreenMode(win, nullptr)` 原生点对点跑满显示器最高物理分辨率且秒切 Alt+Tab）、`独占全屏`；
  - 新增 `UI 字体清晰缩放 (85% ~ 130%)` 滑块（配置键 `graphics.ui_scale`，默认 `1.0f`），联动 `Layout::FontSizeFromShortSide` 让 27 寸 4K 桌面玩家可随心放大阅读字号而不破坏归一化容器边界。

---

## 3. 4K 超高清视觉资产与 4K UHD 生涯名片导出 (`scripts/build_visual_assets.py`, `src/scene/scene_stats.*`)

### 3.1 4K 母版视觉资产升级
- 升级 `scripts/build_visual_assets.py`：
  - 将核心主视觉背景 `resources/images/backgrounds/moonlit_sakura_bg.png` 升级为原生 **`3840×2160` (4K UHD)** 高精渲染（采用分块/向量化 NumPy 合成控制内存峰值，优化 PNG 体积）；
  - 将 `resources/images/ui/sakura_crest.png` 与 `rank_ss.png ~ rank_d.png` 升级至 **`512×512`** 超清分辨率；
  - 将发光/花瓣粒子贴图（`petal_primary.png`、`petal_slender.png`、`glow_radial.png`、`starburst.png`、`ring_ripple.png`）升级至 **`256×256`**（光束条 `768×192`），确保 4K 全屏特写零马赛克放大。

### 3.2 `SceneStats` 原生 4K (`3840×2160`) 生涯名片导出
- 升级 `SceneStats` 中的生涯名片离屏渲染导出功能：默认导出 **`3840×2160` (4K UHD)** 超高清 PNG 名片（同时在设置或回退路径支持 GPU 最大纹理尺寸检测，若老旧核显纹理上限 `< 4096` 则自动优雅回退至 `1920×1080`），在 4K 名片上呈现刀锋般锐利的 B30/R10 曲封阵列、Sakura Rating 鎏金铭牌与二维码/水印。

---

## 4. 互斥子智能体文件白名单与门禁验收标准

### 4.1 互斥子智能体文件白名单（Disjoint Subagent Scopes）
1. **Subagent A（Per-Monitor V2 清单、`DpiMetrics` 与窗口/输入坐标修复域）**：
   - 独占写入：`resources/windows/sakura.manifest`、`src/core/dpi_scale.h`、`src/core/dpi_scale.cpp`、`src/core/window.h`、`src/core/window.cpp`、`src/core/input.h`、`src/core/input.cpp`、`src/core/app.cpp`、根 `CMakeLists.txt`。
2. **Subagent B（4K 渲染器像素对齐、自适应圆弧细分与文本缓存扩容域）**：
   - 独占写入：`src/core/renderer.h`、`src/core/renderer.cpp`、`src/core/layout.h`、`src/core/config.h`、`src/core/config.cpp`。
3. **Subagent C（显示设置 4K 档位、无边框模式与 4K 生涯名片导出域）**：
   - 独占写入：`src/scene/scene_settings.h`、`src/scene/scene_settings.cpp`、`src/scene/scene_stats.h`、`src/scene/scene_stats.cpp`。
4. **Subagent D（`3840×2160` 4K 背景与 `512px` 徽章资产生成域）**：
   - 独占写入：`scripts/build_visual_assets.py`、`resources/images/backgrounds/*`、`resources/images/ui/sakura_crest.png`、`resources/images/ui/rank_*.png`、`resources/images/particles/*`。
5. **Subagent E（`v4.3.0` 4K 与高 DPI 单测及 4K 冒烟验证域）**：
   - 独占写入：`tests/test_v430_native_4k_and_hidpi.cpp`、`tests/CMakeLists.txt`、`src/main.cpp`（支持 `--smoke-test` 在 `3840×2160` 分辨率窗口/离屏下验证渲染与截图无裁剪）。

### 4.2 `test_v430_native_4k_and_hidpi.cpp` 必测断言
1. **多档位 DPI 缩放坐标零偏差断言**：遍历 `100% (1920×1080 -> 1920×1080)`、`150% (2560×1440 -> 3840×2160)`、`200% (1920×1080 -> 3840×2160)`、`250%` 组合，验证 `LogicalEventToNorm` 在四角、中心及鼠标区音符靶心上的归一化误差 `< 1e-6f`；
2. **自适应几何细分单调有界断言**：验证 `ComputeAdaptiveArcSegments` 从 `720p` 到 `4K (3840×2160)` 随像素半径单调递增且严格收敛在 `[minSeg, maxSeg]` 内；
3. **4K 资产真实尺寸校验**：解析 `resources/images/backgrounds/moonlit_sakura_bg.png` PNG IHDR 头，断言宽高精确为 `3840 × 2160`，`rank_ss.png` 为 `512 × 512`；
4. 实机执行 `--smoke-test`（含 `1600×900` 与 `3840×2160` 校验）并通过 `autopilot_release.py` 发布 `v4.3.0`。
