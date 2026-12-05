# Sakura-樱 架构设计文档 (v5.0 · 月夜流光 4K 终极版)

> C++20 / SDL3 / 原生 4K UHD (`3840×2160`) + Per-Monitor V2 高 DPI 管线 / `GlyphAtlas` 单次合批 HUD + `CoverCache` `.skthumb` 异步缩略图 / 全链路 UTF-8 + 多语种回退字体栈 + 44 枚抗锯齿 `UIIcon` / `FocusNavigator` 二维空间焦点环 + `TooltipManager` + 全局 `Ctrl+K` `CommandPalette` / 48kHz 立体声物理合成音频 + WSOLA (`0.25x~2.0x`) + `LoudnessAnalyzer` + `TempoDetector` 智能测速 / 全域漫游 DPAPI `AuthStore` / SQLite3 / WinHTTP + 原生 WebSocket + Range 断点续传 + Atelier 5.0 制谱工坊 + `VisualQaInspector` (`--verify-4k`) 自动化视觉门禁 + TypeScript Hono Online Stack

---

## 1. 整体架构

```
┌────────────────────────────────────────────────────────────────────────┐
│                                main.cpp                                │
│      Application Entry / CLI Smoke (--verify-4k), Online & Recorder    │
└───────────────────────────────────┬────────────────────────────────────┘
                                    │
┌───────────────────────────────────▼────────────────────────────────────┐
│                              App (core/)                               │
│  ┌──────────────┐ ┌───────────────┐ ┌───────────┐ ┌──────────────────┐ │
│  │Window(PMv2)  │ │Renderer(4K)   │ │GlyphAtlas │ │CoverCache.skthumb│ │
│  └──────────────┘ └───────────────┘ └───────────┘ └──────────────────┘ │
│  ┌──────────────┐ ┌───────────────┐ ┌───────────┐ ┌──────────────────┐ │
│  │DpiScale/Safe │ │RoamingAuth    │ │SkinManager│ │Updater v2 + Range│ │
│  └──────────────┘ └───────────────┘ └───────────┘ └──────────────────┘ │
└───────────────────────────────────┬────────────────────────────────────┘
                                    │
┌───────────────────────────────────▼────────────────────────────────────┐
│            SceneManager (scene/) + Global Ctrl+K Overlays              │
│  Menu(LiveHub) / Select(2-Row+Hero) / Game(4K HUD+Theater) /           │
│  Result(Analytics v2) / Course / Arena(WS) / Market(Range) /           │
│  Stats(4K B30 Card) / Editor(Atelier 5.0) / Settings / CommandPalette  │
└───────────────────────────────────┬────────────────────────────────────┘
                                    │
           ┌────────────────────────┼────────────────────────┐
           ▼                        ▼                        ▼
┌─────────────────────┐  ┌─────────────────────┐  ┌──────────────────────┐
│   Game & Atelier    │  │    UI & QA (ui/)    │  │  Effects (effects/)  │
│ • PlaySession/Mods  │  │ • SafeAspectViewport│  │ • StageVfxProfile 4K │
│ • ReplayTheater v3  │  │ • TextFlow + Toolbar│  │ • SilkSlider+LinkArc │
│ • Analytics v2      │  │ • FocusNavigator 2D │  │ • CurtainWipe+SkinPV │
│ • WaveformCache 6M  │  │ • Tooltip+CmdPalette│  │ • Particles/VideoBGA │
│ • Editor+Bookmarks  │  │ • UIIcon (44) + Top │  │ • Stage v4 Events    │
│ • ImportExternalBat │  │ • VisualQaInspector │  │ • Shader/Glow/Shake  │
└──────────┬──────────┘  └─────────────────────┘  └──────────────────────┘
           │
           ▼
┌─────────────────────┐  ┌─────────────────────┐  ┌──────────────────────┐
│    Audio (audio/)   │  │ Data/UTF-8 (utils/) │  │    Net & Server      │
│ • 48kHz Stereo SFX6 │  │ • SQLite3 Database  │  │ • Range HTTP (.part) │
│ • Spatial Pan +Loop │  │ • Utf8Path Bridge   │  │ • WinHTTP WS + RTT   │
│ • WSOLA 0.25x~2.0x  │  │ • Encoding Transcode│  │ • APIClient / Queue  │
│ • LoudnessAnalyzer  │  │ • PKZIP+Deflate+SHA │  │ • Hono + ArenaWsHub  │
│ • TempoDetector BPM │  │ • AtomicWrite       │  │ • Cloud Save Sync    │
└─────────────────────┘  └─────────────────────┘  └──────────────────────┘
```

---

## 2. 核心模块详细设计

### 2.1 App (core/app.h)

应用程序的最顶层类，负责初始化和主循环。

```cpp
namespace sakura::core
{
    class App
    {
    public:
        bool Initialize();
        void Run();          // 主循环
        void Shutdown();

    private:
        void ProcessEvents();
        void Update(float deltaTime);
        void Render();

        Window m_window;
        Renderer m_renderer;
        Input m_input;
        Timer m_timer;
        SceneManager m_sceneManager;
        ResourceManager m_resourceManager;
        AudioManager m_audioManager;

        bool m_running = false;
    };
}
```

**主循环设计：** 固定时间步长更新 + 可变帧率渲染

```
while (running)
{
    ProcessEvents();
    
    // 固定时间步长更新（游戏逻辑 60Hz）
    accumulator += deltaTime;
    while (accumulator >= FIXED_TIMESTEP)
    {
        Update(FIXED_TIMESTEP);
        accumulator -= FIXED_TIMESTEP;
    }
    
    // 可变帧率渲染
    Render();
}
```

### 2.2 Renderer (core/renderer.h)

封装 SDL3 GPU API，提供 2D 渲染接口。

```cpp
namespace sakura::core
{
    class Renderer
    {
    public:
        bool Initialize(SDL_Window* window);
        void Shutdown();

        // 帧管理
        void BeginFrame();
        void EndFrame();

        // 2D 渲染接口
        void DrawSprite(const Texture& texture, const Rect& dest, 
                       float rotation = 0.0f, Color tint = Color::White);
        void DrawRect(const Rect& rect, Color color, bool filled = true);
        void DrawCircle(float cx, float cy, float radius, Color color);
        void DrawLine(float x1, float y1, float x2, float y2, Color color);
        void DrawText(const Font& font, std::string_view text, 
                     float x, float y, Color color);

        // 坐标转换（归一化 → 像素）
        float ToPixelX(float normalizedX) const;
        float ToPixelY(float normalizedY) const;
        float ToPixelW(float normalizedW) const;
        float ToPixelH(float normalizedH) const;

        // 屏幕尺寸
        int GetScreenWidth() const;
        int GetScreenHeight() const;

    private:
        SDL_GPUDevice* m_device = nullptr;
        SDL_Window* m_window = nullptr;
        // Shader 管线、批量渲染器等
    };
}
```

### 2.3 Scene (scene/scene.h)

场景基类与场景管理器。

```cpp
namespace sakura::scene
{
    class Scene
    {
    public:
        virtual ~Scene() = default;

        virtual void OnEnter() {}       // 进入场景时调用
        virtual void OnExit() {}        // 离开场景时调用
        virtual void OnUpdate(float dt) = 0;
        virtual void OnRender(Renderer& renderer) = 0;
        virtual void OnEvent(const SDL_Event& event) = 0;

    protected:
        SceneManager* m_manager = nullptr;
        friend class SceneManager;
    };

    enum class TransitionType
    {
        None,
        Fade,
        SlideLeft,
        SlideRight,
        SlideUp,
        SlideDown,
        Scale,
        CircleWipe
    };

    class SceneManager
    {
    public:
        void PushScene(std::unique_ptr<Scene> scene, 
                      TransitionType transition = TransitionType::Fade);
        void PopScene(TransitionType transition = TransitionType::Fade);
        void SwitchScene(std::unique_ptr<Scene> scene, 
                        TransitionType transition = TransitionType::Fade);

        void Update(float dt);
        void Render(Renderer& renderer);
        void HandleEvent(const SDL_Event& event);

    private:
        std::vector<std::unique_ptr<Scene>> m_sceneStack;
        // 过渡动画状态
        TransitionState m_transition;
    };
}
```

### 2.4 Note, Chart v4/v5, Judge & Rating (game/)

双区音符、Chart Format v4 舞台事件、Atelier 段落书签（`ChartBookmark`，不介入 `ComputeChartHash`）与潜力值系统设计（跨平台纯逻辑层 `sakura-game-logic`）。

```cpp
namespace sakura::game
{
    // --- 音符类型（Chart v1~v4 向后兼容） ---
    struct KeyboardNote
    {
        int time;            // 触发时间 (ms)
        int lane;            // 轨道 (0-3 为 A/S/D/F，4 为 Space 樱枝横梁)
        NoteType type;       // Tap / Hold
        int duration = 0;    // Hold 持续时间
        int linkId = 0;      // 跨区同押连携 ID

        // 运行时状态
        bool isJudged = false;
        JudgeResult result = JudgeResult::Miss;
    };

    struct MouseNote
    {
        int time;
        float x, y;          // 归一化坐标 (0.0~1.0)
        NoteType type;       // Circle / Slider
        int sliderDuration = 0;
        int linkId = 0;      // 跨区连携 ID
        int modifierKey = -1;// 樱绽组合技协同修饰键
        std::vector<std::pair<float, float>> sliderPath;

        bool isJudged = false;
        JudgeResult result = JudgeResult::Miss;
    };

    // --- 判定系统 ---
    class Judge
    {
    public:
        struct JudgeWindows
        {
            int perfect = 25;   // ±25ms
            int great = 50;     // ±50ms
            int good = 80;      // ±80ms
            int bad = 120;      // ±120ms
            int miss = 150;     // >150ms
        };

        JudgeResult Evaluate(int noteTime, int hitTime) const;
        void SetWindows(const JudgeWindows& windows);

    private:
        JudgeWindows m_windows;
    };

    // --- 计分系统 ---
    class ScoreCalculator
    {
    public:
        void OnJudge(JudgeResult result);
        
        int GetScore() const;           // 当前分数 (0~1,000,000)
        float GetAccuracy() const;       // 准确率 (0.0~100.0)
        int GetCombo() const;
        int GetMaxCombo() const;
        Grade GetGrade() const;          // SS/S/A/B/C/D
        bool IsFullCombo() const;
        bool IsAllPerfect() const;

    private:
        int m_totalNotes = 0;
        int m_judgedNotes = 0;
        int m_combo = 0;
        int m_maxCombo = 0;
        int m_perfectCount = 0;
        int m_greatCount = 0;
        int m_goodCount = 0;
        int m_badCount = 0;
        int m_missCount = 0;
    };
}
```

---

## 3. 坐标系统、Per-Monitor V2 高 DPI 与原生 4K UHD 视口管线

**核心原则：所有布局、位置、尺寸都使用 `0.0~1.0` 归一化坐标，并在逻辑输入层与物理像素层严格解耦**

- **Per-Monitor V2 高 DPI 逻辑/物理坐标对齐 (`src/core/dpi_scale.h`)**：Windows 清单声明 `PerMonitorV2` 感知；`BuildDpiMetrics` 统一维护窗口逻辑尺寸（`logicalWidth × logicalHeight`）、物理渲染像素（`pixelWidth × pixelHeight`，最高原生 `3840×2160` 4K UHD）、`pixelDensity` 与 `userUiScale`（`[0.85, 1.30]`）。鼠标事件统一经 `LogicalEventToNorm` / `LogicalDeltaToNorm` 映射至 `[0, 1]` 归一化空间，彻底消除 `125% / 150% / 200% / 250%` 系统缩放下的点击偏移；文字基线通过 `SnapPixelCoord` 吸附物理整像素网格，圆环与圆角通过 `ComputeAdaptiveArcSegments`（`12 ~ 160` 段）与 `ClampMinStrokePixels` 实现 4K 锐利抗锯齿几何细分。
- **超宽屏与多纵横比安全视口 (`ComputeSafeAspectViewport` / `SafeAspectLayout`)**：针对 `21:9`（`3440×1440`）与 `32:9` 超宽显示器，`sakura::ui::ComputeSafeAspectViewport(screenW, screenH, 18.5f / 9.0f)` 与 `sakura::core::SafeAspectLayout` 在全屏流光背景上自动计算水平对称居中的安全交互视口，确保 `1280×720`、`1600×900`、`1920×1080`、`2560×1440`、`2560×1600`、`3440×1440` 与 `3840×2160` 全矩阵零拉伸、零碰撞。

```cpp
namespace sakura::core
{
    // 归一化矩形（所有 UI 元素使用此类型定位）
    struct NormRect
    {
        float x, y;          // 左上角（0.0~1.0）
        float width, height; // 宽高比例（0.0~1.0）

        SDL_FRect ToPixelRect(int screenW, int screenH) const
        {
            return { x * screenW, y * screenH, width * screenW, height * screenH };
        }
    };

    // 游戏双区划分
    struct GameLayout
    {
        static constexpr NormRect KEYBOARD_AREA = {0.0f, 0.0f, 0.45f, 1.0f};
        static constexpr NormRect MOUSE_AREA    = {0.45f, 0.0f, 0.55f, 1.0f};
        static constexpr float    JUDGE_LINE_Y  = 0.85f;
        static constexpr float    LANE_WIDTH    = 0.08f;
    };
}
```

---

## 4. 资源管理、HUD 字形图集合批与异步封面缓存

- **统一资源与多语种回退字体栈 (`src/core/resource_manager.h/.cpp`)**：管理纹理、音效、音乐以及 `NotoSansSC` 主字体 + `SakuraFallback` 符号/日韩繁回退字体链，根除 `□` 缺字豆腐块。
- **ASCII HUD 单次 Draw Call 字形图集 (`src/core/glyph_atlas.h/.cpp`)**：`PackGlyphRects` 预排布 95 个可打印 ASCII 码点（`0x20..0x7E`，含 `2px` 防渗色边距）；当 `IsAsciiAtlasTextCandidate` 命中舞台高频刷新的分数、连击、准确率、`±ms` 误差与帧率文本时，`GlyphAtlas` 直接通过单张 GPU 图集纹理合批提交全部字形四边形，消除 4K 分辨率下逐帧 `TTF_RenderText` 表面分配开销。
- **异步 `.skthumb` 缩略图缓存与帧预算上传 (`src/core/cover_cache.h/.cpp`)**：后台工作线程负责解码曲库原图，经 `DownsampleRgbaCoverSquare` 高质量盒式积分居中裁剪下采样为 `256×256` RGBA，并以 `ComputeCoverCacheKey`（路径 + 字节数 + 修改时间戳 + 目标尺寸）落盘持久化 `.skthumb` 二进制缓存；主线程每帧通过 `CoverCache::PumpUploads(renderer, 2)` 严格按帧预算上传最多 2 张 GPU 纹理，结合 `SelectCoverCacheEvictions` 条目数与总字节上限双阈值 LRU 淘汰，彻底消除百曲选歌滚动卡顿。

```cpp
namespace sakura::core
{
    class ResourceManager
    {
    public:
        std::optional<TextureHandle> LoadTexture(std::string_view path);
        std::optional<FontHandle> LoadFont(std::string_view path, int size);
        std::optional<SoundHandle> LoadSound(std::string_view path);
        std::optional<MusicHandle> LoadMusic(std::string_view path);

        Texture* GetTexture(TextureHandle handle);
        Font* GetFont(FontHandle handle);

        void ReleaseTexture(TextureHandle handle);
        void ReleaseAll();

    private:
        std::unordered_map<std::string, TextureEntry> m_textures;
        std::unordered_map<std::string, FontEntry> m_fonts;
    };
}
```

---

## 5. 数据存储设计 (SQLite)

### 数据库表结构

```sql
-- 玩家成绩
CREATE TABLE scores (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    chart_id TEXT NOT NULL,
    difficulty TEXT NOT NULL,
    score INTEGER NOT NULL,
    accuracy REAL NOT NULL,
    max_combo INTEGER NOT NULL,
    grade TEXT NOT NULL,
    perfect_count INTEGER,
    great_count INTEGER,
    good_count INTEGER,
    bad_count INTEGER,
    miss_count INTEGER,
    is_full_combo BOOLEAN DEFAULT FALSE,
    is_all_perfect BOOLEAN DEFAULT FALSE,
    played_at DATETIME DEFAULT CURRENT_TIMESTAMP
);

-- 玩家设置
CREATE TABLE settings (
    key TEXT PRIMARY KEY,
    value TEXT NOT NULL
);

-- 成就
CREATE TABLE achievements (
    id TEXT PRIMARY KEY,
    unlocked_at DATETIME,
    progress REAL DEFAULT 0.0
);

-- 樱华道场段位认定通关记录（幂等迁移）
CREATE TABLE course_records (
    course_id TEXT PRIMARY KEY,
    badge_text TEXT NOT NULL,
    dan_rank INTEGER NOT NULL,
    total_score INTEGER NOT NULL,
    avg_accuracy REAL NOT NULL,
    remaining_life REAL NOT NULL,
    cleared BOOLEAN DEFAULT FALSE,
    cleared_at INTEGER DEFAULT 0
);

-- 玩家统计
CREATE TABLE statistics (
    key TEXT PRIMARY KEY,
    value_int INTEGER DEFAULT 0,
    value_real REAL DEFAULT 0.0
);
```

---

## 6. 在线生态、实时 WebSocket、断点续传与原子热更新架构 (`src/net/` + `src/core/auth_store.*` + `src/core/updater.*` + `server/`)

- **全域漫游认证与启动串行自愈 (`src/core/auth_store.h/.cpp`、`src/net/api_client.h/.cpp`)**：`AuthStore` 支持主存档路径与 `%APPDATA%/Sakura/Sakura/config/auth_session.json` 全域漫游保险箱双路原子写入（单测传入自定义路径时自动物理隔离不触碰宿主机 `%APPDATA%`），使新解压便携版自动无损继承已登录账号与 MRU 槽位；支持 DPAPI/`obf:` 加密记住密码（零明文落盘），配合 `BootstrapSessionAsync` 严格按「单飞 Refresh / 401 静默重登 → 档案刷新 → 离线队列冲刷 → 云存档双向同步」串行自愈，服务端同步提供 `60s` Refresh Token 轮换宽限窗与持久化 `SAKURA_JWT_SECRET`。
- **流式 HTTP 传输与 `.part + .part.meta` 断点续传器 (`src/net/http_client.h/.cpp`)**：纯 C++20 `IHttpTransport`（编入 `sakura-game-logic`）支持 `onHeaders` / `onChunk` 64 KB 流式分块落盘；`DownloadFileResumable` 维护 `<dest>.part` 与 `<dest>.part.meta` 侧车元数据，断流重连时自动发送 `Range: bytes=N-` 与 `If-Range: <etag>` 拼接 `206 Partial Content`，远端 `ETag` 变更时自动归零防错位重下，并在收尾阶段强制核验 FIPS 180-4 SHA-256 摘要。
- **原生 WinHTTP WebSocket 全双工实时通道 (`src/net/ws_client.h/.cpp` + `server/src/ws_hub.ts`)**：抽象跨平台 `IWebSocketClient`（Windows 原生 `WinHttpWebSocketClient` 101 升级、UTF-8 分片重组、15s EWMA Ping/Pong `rttMs` 探针与指数退避重连；Linux CI 与单测使用确定性 `MockWebSocketClient`）。服务端在同一 `:233` 端口挂载 `/api/v1/ws` `ArenaWsHub`，实现房间准备/切歌/快捷聊天零延迟广播与赛中 `250ms` 节流实时比分推送，并在 WS 不可用时零中断自动降级回 `sinceRevision` HTTP 轮询；全局 `TopBar` 实时展示 `WS/HTTP · XXms` 网络延迟胶囊。
- **异步 API 客户端与流媒体谱面市场 (`src/net/api_client.h/.cpp`、`src/scene/scene_market.h/.cpp`)**：支持市场谱面封面磁盘 LRU 缓存（`If-None-Match` -> `304`）、云端 `280ms` 双碟交叉淡入试听流、「一键更新已装谱面」串行续传队列，以及 `SceneEditor` 体检门禁通过后一键打包 `.sakura` 直传或原位覆盖更新工坊谱面。
- **Updater v2 断点续传与原子热替换自更新 (`src/core/updater.h/.cpp`)**：自动识别安装版（`-win64-setup.exe`）与便携版（`-win64.zip`），复用 `DownloadFileResumable` 断点续传发行包并核验 `SHA256SUMS.txt`，生成带当前进程 PID 等待锁、异常回滚与 `%APPDATA%` / `userdata/` 存档保护的 PowerShell 原子热替换自重启脚本（或拉起 Inno Setup 静默升级）。
- **仓库内建双模服务端 (`server/`)**：基于 Node.js 22 + TypeScript + Hono 构建，内置 `SqliteStorageAdapter`、PKZIP 安全解包与封面/试听派生提取（含历史包懒加载回填）、HTTP `Range` `206/416` 分片响应、同端口 RFC 6455 WebSocket Hub、60s 令牌轮换宽限期、权威 PP / Sakura Rating 复算、赛季排位、排行榜、每日挑战、多人房间、谱面市场与幂等云同步。

---

## 7. v4.1 ～ v5.0「月夜流光 · 4K 终极版」新增核心子系统详解

- **全链路 UTF-8 路径、智能编码转码与矢量图标体系 (`src/utils/utf8_path.*`、`src/utils/encoding.*`、`src/ui/ui_icon.*`)**：`Utf8ToPath` / `PathToUtf8` 彻底取代易受 Windows 本地 ACP 污染的裸 `.string()`；`Encoding::DetectTextEncoding`、`NormalizeToUtf8` 与 `NormalizeZipEntryName` 支持 UTF-8/UTF-16/GB18030/Shift-JIS/Big5/CP1252 无损归一化；`UIIcon` + `IconCatalog` 提供 44 枚 1:1 像素对齐的「高分辩率 SDF 贴图 + 抗锯齿程序化矢量回退」双模语义图标，配合 1024 超采样多尺寸 `sakura.ico` 与 `.sakura` 专属关联图标 `sakura_chart.ico`。
- **智能文本排版与防碰撞工具栏求解器 (`src/ui/text_flow.h/.cpp`、`src/ui/scroll_layout_math.h/.cpp`)**：`FitOrEllipsizeUtf8` 与 `EllipsizeUtf8` 先在 `[minScale, 1.0]` 弹性缩字，超限时严格按 UTF-8 码点边界截断追加省略号（绝不劈裂多字节 CJK 字符）；`ComputeMarqueeOffset` 提供首尾驻留停顿的丝滑水平走马灯；`SolveHorizontalToolbar` 与 `ComputeEditorToolbarLayout` 将工具栏按 Left / Center / Right 锚点与弹性收缩权重严格求解为双层零重叠矩形。
- **二维空间焦点导航、防穿屏 Tooltip 与全局命令面板 (`src/ui/focus_navigator.*`、`src/ui/tooltip.*`、`src/ui/command_palette.*`)**：`FocusNavigator` 同时支持按 `(groupOrder, y, x)` 排序的确定性 `StepTab` 循环与 `d_primary + 2.4f * d_ortho` 锥形最近邻 `StepDirection` 四向导航；`TooltipManager` 基于 `0.36s` 悬停防抖与 `ComputeTooltipPlacement` 右/下边缘自动翻转渲染磨砂快捷键提示；`CommandPalette` 支持任意非演奏时刻按 `Ctrl+K` 呼出，通过 `ScoreCommandMatch`（前缀 > 连续子串 > 子序列）中英模糊检索秒跳目标场景、曲目或常用动作。
- **4K 演奏舞台视效配置与月影转场 (`src/effects/stage_vfx_profile.h/.cpp`)**：`ComputeStageVfxProfile` 根据实时渲染分辨率（如 `3840×2160`）、连击数、Fever 状态以及 `reducedMotion` / `lowDistraction` 开关动态计算高细分丝绸滑条段数、缩圈圆环段数、最大粒子预算与暗角强度；`SampleSynergyLinkArc` 生成跨区同押动态能量弦线，`ComputeCurtainBladeAlpha` 驱动 `SceneManager` 月影百叶帷幕转场，并在选歌/设置场景内嵌实时动态皮肤预览窗。
- **Atelier 5.0 智能音频测速与批量导谱 Pro (`src/audio/tempo_detector.*`、`src/game/chart_converter.*`)**：零外部依赖 `TempoDetector` 将 PCM 混音为 `10ms` 步长低频加重半波整流起振包络（Onset Envelope），经 `[60, 240]` BPM 谐波梳状滤波自相关（Harmonic Comb-Filter）与 `0.5x/2.0x` 倍频消歧输出 Top-3 `TempoCandidate { bpm, offsetMs, confidence }`，接入新建向导与编辑器可撤销智能测速；`ChartBookmark` 提供不改变 `ComputeChartHash` 与 `.skr` 回放哈希的五色段落旗标轴；`ChartConverter::ImportExternalBatch` 支持多包/多层目录递归导入 `.sakura` / `.pez` / `.osz` / `.sm`，内置 `DuplicatePolicy` 冲突策略与 `GenerateDefaultCoverPng` 缺失封面程序化补齐。
- **自动化视觉/UTF-8 质量门禁与 4K 实机冒烟 (`src/ui/visual_qa_inspector.*`、`--verify-4k`)**：`VisualQaInspector` 提供 `AuditGlyphAndUtf8Corpus`、`AuditChartsDirectory` 与 `AuditInteractiveRects` 三大静态/动态审计器，自动拦截非法 UTF-8、`U+FFFD` 替换符、控制字符乱码、字体缺字（`MissingGlyph`）、越界矩形与同层可交互控件重叠（`WidgetOverlap`）；配合 `Sakura.exe --smoke-test <dir> --verify-4k` 在原生 `3840×2160` 视口下执行端到端实机渲染、截图与视觉 QA 门禁核验。

---

## 8. 场景流程图

```
                             ┌──────────────┐
                             │   启动画面   │
                             │   (Splash)   │
                             └──────┬───────┘
                                    │        ╔════════════════════════════╗
                             ┌──────▼───────┐║ 全局 Ctrl+K CommandPalette ║
     ┌───────────┬───────────│   主菜单     │║ 秒跳任意场景 / 曲目 / 动作 ║
     │           │           │   (Menu)     │╚════════════════════════════╝
┌────▼─────┐┌────▼─────┐     └──┬───────┬───┘     ┌─────▼────┐┌─────▼────┐
│ 个人统计 ││ 樱华道场 │        │       │         │ 多人对战 ││ 谱面市场 │
│ (Stats)  ││ (Course) │  ┌─────▼────┐┌─▼────────┐│ (Arena)  ││ (Market) │
│4K B30名片│└────┬─────┘  │   选歌   ││Atelier5.0│└─────┬────┘└─────┬────┘
└──────────┘     │        │ (Select) ││ 设置/教程│      │           │
                 │        └─────┬────┘└──────────┘      │      一键安装跳选歌
                 └──────────────┼───────────────────────┘
                                │  (月影帷幕转场 CurtainBlade)
                         ┌──────▼───────┐
                         │ 4K 演奏舞台  │ (支持 GhostRunner 伴跑 /
                         │   (Game)     │  CourseGauge / Arena 同步)
                         └──────┬───────┘
                                │
                         ┌──────▼───────┐
                         │ 结算 / 领奖台│
                         │   (Result)   │
                         └──────────────┘
```

---

## 9. 关键设计模式

| 模式 | 应用位置 | 说明 |
|------|----------|------|
| 状态机 | SceneManager / CourseSession | 场景栈月影过渡管理与多曲连奏段位状态流转 |
| 观察者 | 事件系统 / APIClient 回调泵 | 输入事件分发与主线程无锁异步通知 |
| 单例 | ResourceManager, AudioManager, SkinManager, CoverCache, TooltipManager, CommandPalette, Updater | 全局核心服务与跨场景浮层访问 |
| 命令 | 编辑器撤销/重做 (`EditorCommand`) | 含音符批处理、智能测速与段落书签的可逆编辑历史栈 |
| 对象池 / 图集合批 | `ParticleSystem` / `GlyphAtlas` / `CoverCache` | 固定容量零 GC 粒子池、HUD 单次合批字形图集与帧预算异步纹理上传 |
| 策略 / 适配器 | `IHttpTransport` / `IStorageAdapter` / `Easing` | 跨平台网络 Mock 注入、双模存储与缓动曲线 |

---

## 10. 核心扩展、竞技遥测、4K 引擎与制谱工坊架构模块表 (v1.1 ~ v5.0)

| 模块 | 位置 | 职责说明 |
|------|------|----------|
| 主题皮肤与打击音管理 (`SkinManager`) | `src/core/skin_manager.h/.cpp` | 纯 C++20 零 SDL 头文件设计；内置 4 套主题色板与 6 套打击音映射，支持扫描用户 `skins/<id>/skin.json` 与 `hitsounds/*.wav` 热切换覆盖 |
| 樱华道场、日榜与曲单 (`CourseSession` / `SceneCourse`) | `src/game/course.h/.cpp`、`src/scene/scene_course.h/.cpp` | 管理 6 阶段位认定多曲连奏、继承制生命槽（`CourseGauge`）与段位徽章，内置 UTC+8 FNV-1a 确定性每日挑战算法与 `CollectionManager` 命名多曲单并集同步 |
| 幽灵伴跑与实时多人竞技 (`GhostRunner` / `SceneArena` / `IWebSocketClient`) | `src/game/ghost_runner.*`、`src/scene/scene_arena.*`、`src/net/ws_client.*` | `GhostRunner` 基于 `.skr` 回放提供实时分差与幽灵光标伴跑；`SceneArena` 结合 `WinHttpWebSocketClient`（及 `MockWebSocketClient`）与 `/api/v1/ws` 实现全双工房间同步、250ms 比分节流广播、对手分数指数平滑插值与零中断 HTTP 自动回退 |
| 跨生态谱面转换与原生 Deflate (`ChartConverter` / `InflateRawDeflate`) | `src/game/chart_converter.h/.cpp`、`src/utils/archive.h/.cpp` | 自研零外部依赖 PKZIP Store + RFC 1951 `InflateRawDeflate` 解压与 SHA-256 校验；原生解析 Phira `.pez`（Official / RPE JSON）、osu! `.osz`（Mode 0/3）与 StepMania `.sm`，执行 $\Delta t$ 自适应防重叠布局并转换为双区 Chart v4 |
| B30/R10 Sakura Rating 与生涯名片 (`PPCalculator` / `SceneStats`) | `src/game/pp_calculator.h/.cpp`、`src/scene/scene_stats.h/.cpp` | 结合小数定数与准度曲线计算 `0.75 * B30 + 0.25 * R10` 综合潜力值（含防退化保护）与五阶星徽；`SceneStats` 提供 5×6 B30 矩阵视图并支持离线渲染导出 `1920×1080` 月夜墨樱生涯名片 PNG |
| 断点续传传输与原子热更新 (`DownloadFileResumable` / `Updater` v2 / `SceneMarket`) | `src/net/http_client.*`、`src/core/updater.*`、`src/scene/scene_market.*` | `.part + .part.meta` HTTP `Range` `206` 断点续传与 ETag 失配重下保护；`SceneMarket` 支持封面/试听磁盘 LRU 缓存、`280ms` 云端交叉淡入预听与已装谱面一键批量更新；`Updater` v2 支持便携版/安装版 SHA-256 校验原子热替换自重启 |
| 全域漫游认证、串行自愈与全局顶栏 (`AuthStore` / `TopBar` / `AccountDrawer`) | `src/core/auth_store.*`、`src/ui/top_bar.*`、`src/ui/account_drawer.*` | `%APPDATA%` 全域漫游保险箱双路原子写入与便携版自动导入、加密记住登录、`BootstrapSessionAsync` 串行会话自愈与服务端 60s 刷新宽限窗；`TopBar` 常驻渲染 `WS/HTTP · RTT` 网络延迟探针胶囊 |
| 归一化裁剪栈、平滑滚动与大厅三栏布局 (`ScrollPanel` / `Live Hub` / `SceneSelect`) | `src/core/renderer.*`、`src/ui/scroll_panel.*`、`src/scene/scene_menu.*`、`src/scene/scene_select.*`、`src/scene/scene_settings.*` | `Renderer` 嵌套归一化裁剪栈配合 `ScrollPanel` 弹簧阻尼滚轮、视口裁剪命中与 `RenderOverlays` 下拉浮层无截断通道；驱动设置页跨 6 页实时搜索、主菜单微视差「樱华实时看板」与 `16:9 / 16:10 / 21:9` 零重叠三标签选歌台 |
| 48kHz 立体声物理音效、空间声像与响度均衡 (`SfxGenerator` v6 / `LoudnessAnalyzer`) | `src/audio/sfx_generator.*`、`src/audio/loudness_analyzer.*`、`src/audio/audio_manager.*` | `48000 Hz` 双声道四级物理/谐波合成（6 套打击音包、连续滤波滑条循环音、连击里程碑华彩与 12 类和风 UI 音效）、双区自然立体声像映射（左手 `[-0.22,+0.08]` / 横梁 `0.0` / 右手 `[+0.02,+0.28]`）及 `-14 dBFS` 防削波响度自动归一化 |
| 劲敌社交与樱华赛季排位 (`ProfileCardModal` / `SeasonEngine`) | `src/ui/profile_card_modal.*`、`src/game/season.*` | 跨场景玩家 B15 生涯名片弹窗、宿命劲敌互关与 `VS Rival +/-` 分差胶囊；跨平台确定性月度三课题轮换、SP 积分曲线与五阶樱华段位（青铜樱 ～ 极星神乐） |
| 双区玩法模组与自定义舞台 HUD (`GameplayMods` / `.skr` Replay v3) | `src/game/gameplay_mods.*`、`src/game/play_session.*`、`src/game/replay.*` | 纯 C++20 跨平台模组引擎（`Mirror` 对合镜像、SplitMix32 确定性非恒等 `Random`、`Hidden`/`FadeIn` 遮蔽曲线、`SuddenDeath`/`AllPerfectTrial` 即时熔断）、向下兼容 v1/v2 的 `.skr` Replay v3、四大归一化 HUD 锚点预设与 `S/SS/PB` 实时目标配速条 |
| 全息回放剧场与深度结算遥测 v2 (`ReplayTheater` / `PerformanceAnalytics`) | `src/game/replay_theater.*`、`src/game/analytics.*`、`src/audio/time_stretcher.*` | `PlaySessionSnapshot` 每 `2000ms` 预索引关键帧实现 $O(1)$ 前后秒跳与 `16ms` 单帧步进，配合 `0.25x～2.0x` WSOLA 锁调变速与 `InputOverlay` 遥测；结算层提供 `±150ms` 散点漂移曲线、五轨准度柱状图、`8×8` 鼠标空间热力图与 `12s` 滑动窗口最弱段落特训定位 |
| 樱华制谱工坊 Atelier 4.0 波形、批处理与诊断医官 (`WaveformCache` / `EditorCore` / `PlayabilityDoctor`) | `src/editor/waveform_cache.*`、`src/editor/editor_core.*`、`src/editor/editor_command.*`、`src/editor/editor_timeline.*`、`src/editor/editor_mouse_area.*`、`src/scene/scene_editor.*` | 零 SDL 依赖 6 级 MIP（`2ms～64ms`）峰值/RMS 与高低频瞬态分色缓存、首拍 `Offset` 可视化拖拽校准、双区矩形框选与可逆批处理命令链（复制粘贴自动重映射 `linkId`、水平/垂直镜像、时间缩放、同押绑定）、6 规则静态可玩性巡检医官与一键 `.sakura` 工坊发谱/增量覆盖更新 |
| 全链路 UTF-8、智能转码与流光矢量图标 (`Utf8Path` / `Encoding` / `UIIcon`) | `src/utils/utf8_path.*`、`src/utils/encoding.*`、`src/ui/icon_catalog.*`、`src/ui/ui_icon.*` | 跨平台 `Utf8ToPath/PathToUtf8` 零 ACP 损坏桥接、UTF-8/UTF-16/GB18030/Shift-JIS/Big5 智能编码识别与 ZIP 条目名修复、`SakuraFallback` 多语种回退字体栈，以及 44 枚 SDF + 抗锯齿矢量双模 `UIIcon` 与 1024 超采样多帧 `.ico` 资产 |
| 原生 4K UHD 与 Per-Monitor V2 高 DPI 管线 (`DpiScale` / `ComputeSafeAspectViewport`) | `src/core/dpi_scale.*`、`src/core/safe_layout.h`、`src/ui/scroll_layout_math.*`、`src/scene/scene_stats.*` | `PerMonitorV2` 逻辑/物理坐标精确映射（`LogicalEventToNorm`）、`3840×2160` 整像素文字吸附（`SnapPixelCoord`）与自适应圆弧细分（`ComputeAdaptiveArcSegments`）、`21:9/32:9` 超宽屏安全视口（`ComputeSafeAspectViewport`）及 `3840×2160` 4K 生涯名片导出 |
| 智能文本流与防碰撞工具栏求解器 (`TextFlow` / `SolveHorizontalToolbar`) | `src/ui/text_flow.*`、`src/scene/scene_editor.*`、`src/scene/scene_select.*`、`src/scene/scene_settings.*` | UTF-8 码点级弹性缩字与安全省略（`FitOrEllipsizeUtf8`）、带首尾停顿的平滑走马灯（`ComputeMarqueeOffset`）、三锚点零碰撞工具栏布局器（`SolveHorizontalToolbar`）及双层工坊顶栏/双行减负选歌台 |
| 二维空间焦点环、防穿屏提示与命令面板 (`FocusNavigator` / `TooltipManager` / `CommandPalette`) | `src/ui/focus_navigator.*`、`src/ui/tooltip.*`、`src/ui/command_palette.*` | 零 SDL 纯算法二维锥形最近邻焦点图与 Tab 循环（`FocusNavigator`）、`0.36s` 防抖且自动边缘翻转的磨砂悬浮提示（`TooltipManager`），以及基于 `ScoreCommandMatch` 的全局 `Ctrl+K` 模糊搜索命令面板 |
| 4K 舞台视效配置与月影转场演出 (`StageVfxProfile`) | `src/effects/stage_vfx_profile.*`、`src/scene/scene_game.*`、`src/scene/scene_manager.*` | 分辨率自适应 4K 丝绸滑条细分与粒子预算（`ComputeStageVfxProfile`）、跨区同押动态能量弦采样（`SampleSynergyLinkArc`）、分层判定星芒、月影百叶转场帷幕（`ComputeCurtainBladeAlpha`）与内嵌实时皮肤预览窗 |
| 智能音频测速、段落书签与批量导谱 Pro (`TempoDetector` / `ChartBookmark` / `ImportExternalBatch`) | `src/audio/tempo_detector.*`、`src/game/chart.h`、`src/game/chart_loader.cpp`、`src/game/chart_converter.*` | 10ms 起振包络 + 谐波梳状滤波自相关 BPM 与首拍 `Offset` 侦测器（`TempoDetector`）、零哈希副作用的工坊段落书签轴（`bookmarks`），以及支持 `.sakura/.pez/.osz/.sm` 递归目录扫描与自动生成默认封面的 `ChartConverter::ImportExternalBatch` |
| 自动化视觉/UTF-8 门禁与 4K 合批加速 (`VisualQaInspector` / `GlyphAtlas` / `CoverCache`) | `src/ui/visual_qa_inspector.*`、`src/core/glyph_atlas.*`、`src/core/cover_cache.*`、`src/main.cpp` | 自动巡检非法 UTF-8、`U+FFFD`、缺字与同层控件重叠的 `VisualQaInspector`、`--smoke-test --verify-4k` 原生 `3840×2160` 实机门禁、单次 Draw Call ASCII HUD 字形图集（`GlyphAtlas`）及 `.skthumb` 落盘与每帧预算上传的异步封面缓存（`CoverCache`） |
