# Phase v4.1 详细规格：全链路 UTF-8 乱码根治、多语种符号回退字体栈与外部谱面智能转码引擎

覆盖版本：`v4.1.0`（通道：`stable`，版本钩子升级：`minor`）。

---

## 1. 跨平台 UTF-8 路径与文件系统桥接层 `sakura::utils` (`src/utils/utf8_path.h/.cpp`)

### 1.1 根因与架构统一（纳入 `sakura-game-logic`）
- **问题根因**：在 Windows 默认本地代码页（如 CP936 GBK / CP932 Shift-JIS）或含非 ASCII 路径环境下，`std::filesystem::path::string()` 会将宽字符路径按系统 ANSI 代码页编码而非 UTF-8，直接传入 `TTF_RenderText_Blended`、`ToastManager`、`nlohmann::json`、`IMG_Load`、`sqlite3_open` 时会产生严重中文/日文乱码或文件打开失败；反之将 UTF-8 `std::string` 直接构造 `std::filesystem::path(str)` 也会按本地代码页误解析。
- **新建零 SDL 依赖桥接模块** `src/utils/utf8_path.h` 与 `src/utils/utf8_path.cpp`（注册至根 `CMakeLists.txt` 的 `sakura-game-logic`）：
  - `std::filesystem::path Utf8ToPath(std::string_view utf8)`：通过 `std::u8string_view(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size())` 安全构造 `std::filesystem::path`，规避本地 ACP 污染；
  - `std::string PathToUtf8(const std::filesystem::path& path)`：调用 `path.u8string()` 并无损转换为 `std::string`；
  - `std::string PathToGenericUtf8(const std::filesystem::path& path)`：调用 `path.lexically_normal().generic_u8string()` 输出统一 `/` 分隔的 UTF-8 路径字符串；
  - `bool ReadFileBytesUtf8Path(std::string_view utf8Path, std::string& outBytes)`：基于 `Utf8ToPath` + 二进制 `std::ifstream` 读取任意含中日韩/特殊符号路径的文件字节流。

### 1.2 全仓库 `.string()` 隐患清零
- 全面巡检并替换以下模块中的裸 `.string()` 与裸 `fs::path(std::string)` 调用：
  - `src/core/resource_manager.cpp`：纹理、字体、音效、音乐存在性检查改为 `Utf8ToPath(path)`；Windows 下 `miniaudio` 解码优先使用宽字符路径 `ma_decoder_init_file_w(u8Path.wstring().c_str(), ...)`（非 Windows 走 `path.c_str()`）；
  - `src/game/chart_loader.cpp`、`src/game/chart_converter.cpp`、`src/editor/editor_core.cpp`：目录扫描 `entry.path()`、文件名提取 `filename()`、`stem()`、`parent_path()` 一律改用 `PathToUtf8` / `PathToGenericUtf8`；
  - `src/scene/scene_chart_wizard.cpp`、`src/scene/scene_editor.cpp`、`src/scene/scene_select.cpp`、`src/scene/scene_settings.cpp`、`src/audio/audio_manager.cpp`、`src/data/database.cpp`：导出提示 Toast、封面转换、音频加载与备份恢复路径统一走 `Utf8ToPath` / `PathToUtf8`，彻底杜绝中文用户名与中文目录乱码。

---

## 2. 多语种 CJK 与几何符号回退字体栈 (`src/core/resource_manager.*`, `src/core/renderer.*`, `resources/fonts/`)

### 2.1 彻底消灭全界面 `□`（`.notdef` 豆腐块）
- **问题根因**：当前仅加载 `NotoSansSC-Regular.ttf` 与 `NotoSansSC-Bold.ttf`，缺少大量 UI 几何/媒体/星标符号（如 `▶ U+25B6`、`⏸ U+23F8`、`■ U+25A0`、`★ U+2605`、`☆ U+2606`、`♪ U+266A`、`✓ U+2713`、`✕ U+2715`、`◌ U+25CC`、`✦ U+2726`、`◎ U+25CE`）以及部分日文假名/日韩汉字变体，导致主菜单、选歌、市场、竞技场、编辑器、设置全屏出现 `□` 方块。
- **内置开源回退字体资产与生成脚本**：
  - 新增确定性字体构建/校验脚本 `scripts/build_fallback_font.py`（或随仓内置符合 OFL 协议的精简多符号+日韩繁补充字体 `resources/fonts/SakuraFallback-Regular.ttf` 并在 `resources/fonts/OFL.txt` 与 `scripts/package_release.py` 完整保留许可证声明），确保 100% 覆盖：
    - 常用几何与音游 UI 符号集（`U+2190..U+21FF` 箭头、`U+2300..U+23FF` 媒体控制 `⏸/⏵/⏹`、`U+25A0..U+25FF` 几何图形 `▶/◀/▲/▼/■/●/○/◌/◎/◆/◇`、`U+2600..U+26FF` 星标音符 `★/☆/♪/♫/⚠`、`U+2700..U+27BF` 勾叉星芒 `✓/✔/✕/✖/✦/✧`）；
    - 日文平假名（`U+3040..U+309F`）、片假名（`U+30A0..U+30FF`）、半角片假名（`U+FF65..U+FF9F`）及常见日文新字体（如 `桜/儚/凛/遥/響/恋`）与繁体核心字形。
- **SDL3_ttf 回退链绑定（含动态字号副本同步）**：
  - 在 `ResourceManager` 中维护 `std::vector<FontHandle> m_fallbackFontHandles`，初始化默认字体与粗体字体后自动加载回退字体并调用 `TTF_AddFallbackFont(baseFont, fallbackFont)`；
  - 新增 `void ResourceManager::AttachFallbacksToFont(TTF_Font* targetFont, int pixelSize)`（或为每个 `pixelFontSize` 维护对应的缩放后回退 `TTF_Font*` 实例并调用 `TTF_AddFallbackFont`）：**关键修复**——在 `Renderer::GetOrCreateTextCacheEntry` 调用 `TTF_CopyFont(base)` + `TTF_SetFontSize` 生成具体像素字号字体时，同步挂载同像素字号的回退字体实例，确保任意缩放字号下回退字形均正常生效且比例一致；
  - 新增 `bool ResourceManager::HasGlyphInChain(FontHandle fontHandle, uint32_t codepoint) const`，遍历主字体与全部回退字体调用 `TTF_FontHasGlyph`，供启动自检与自动化测试断言。

---

## 3. 外部谱面与压缩包智能字符集嗅探转码器 `sakura::utils::Encoding` (`src/utils/encoding.h/.cpp`)

### 3.1 零外部动态库依赖的多编码转 UTF-8 引擎（纳入 `sakura-game-logic`）
- 新建 `src/utils/encoding.h` 与 `src/utils/encoding.cpp`（Linux `ci-linux` 与 Windows MSVC 双端一致可测）：
  - 定义 `enum class DetectedEncoding { Utf8, Utf8Bom, Utf16Le, Utf16Be, ShiftJis, Gb18030, Big5, Windows1252 }`；
  - 实现 `DetectedEncoding DetectTextEncoding(std::string_view rawBytes)`：
    1. 优先识别 BOM（`EF BB BF` -> `Utf8Bom`，`FF FE` -> `Utf16Le`，`FE FF` -> `Utf16Be`）；
    2. 执行严格 RFC 3629 UTF-8 合法性机校验（纯 ASCII 或零非法序列的合法多字节直接判定为 `Utf8`）；
    3. 对非 UTF-8 字节流基于双字节分布区间与高频音游元数据词频（日文假名 `82 A0..83 96` Shift-JIS 特征、简体 GBK/GB18030 高频区、繁体 Big5 特征）计算置信度得分，精准区分 `ShiftJis`（osu!/BMS 日文旧谱常见）、`Gb18030`（中文社区旧谱/Windows 压缩包常见）与 `Big5`；
  - 实现 `std::string NormalizeToUtf8(std::string_view rawBytes, DetectedEncoding* outDetected = nullptr)`：
    - 自动剥离 UTF-8 BOM，转换 UTF-16LE/BE 代理对，并将 Shift-JIS / GBK / Big5 字节流无损转码为标准 UTF-8（Windows 下可结合内核表或内置紧凑映射表，Linux 下提供一致的内置紧凑 CJK 映射/UTF-16/Latin 回退，确保跨平台核心用例 100% 确定性通过），同时过滤非法控制字符（保留 `\r\n\t`）并确保输出字符串 `IsValidUtf8(result) == true`。

### 3.2 压缩包 `.osz / .pez / .sakura` 与谱面解析接入
- **`src/utils/archive.cpp`**：在 `ExtractZipToDirectory` 解析 ZIP Central Directory 条目文件名时，检查通用位标志 `cdFlags & 0x0800U`（UTF-8 文件名位）；若未置位或 `!IsValidUtf8(rawName)`，自动调用 `NormalizeToUtf8(rawName)` 转码后再验证 `IsSafeRelativePath` 并构造 `Utf8ToPath`，解决旧版 Windows 资源管理器或日文压缩工具打包 `.osz/.pez` 解压后音频/背景文件名乱码导致找不到音乐的顽疾。
- **`src/game/chart_converter.cpp` & `src/game/chart_loader.cpp`**：读取 `.osu`、`.sm`、`info.txt`、`info.json` 与谱面 JSON 文本时先经 `NormalizeToUtf8` 归一化（自动剥离 UTF-8 BOM、转码 Shift-JIS/GBK 元数据标题/曲师/来源字段）。
- **`installer/sakura.iss`**：确保脚本文件保持标准 UTF-8 BOM 编码，补充英文与简体中文双语 Messages 配置，杜绝非 UTF-8 系统下安装向导中的 `Sakura-樱` 标题乱码。

---

## 4. 互斥子智能体文件白名单与门禁验收标准

### 4.1 互斥子智能体文件白名单（Disjoint Subagent Scopes）
1. **Subagent A（UTF-8 路径桥接与编码嗅探核心域）**：
   - 独占写入：`src/utils/utf8_path.h`、`src/utils/utf8_path.cpp`、`src/utils/encoding.h`、`src/utils/encoding.cpp`、根 `CMakeLists.txt`。
2. **Subagent B（回退字体资产与渲染器字体链域）**：
   - 独占写入：`scripts/build_fallback_font.py`、`resources/fonts/SakuraFallback-Regular.ttf`、`resources/fonts/OFL.txt`、`src/core/resource_manager.h`、`src/core/resource_manager.cpp`、`src/core/renderer.h`、`src/core/renderer.cpp`。
3. **Subagent C（归档解压与外部谱面转码接入域）**：
   - 独占写入：`src/utils/archive.cpp`、`src/game/chart_loader.cpp`、`src/game/chart_converter.cpp`、`installer/sakura.iss`。
4. **Subagent D（全场景与音频/数据库 UTF-8 路径清零域）**：
   - 独占写入：`src/scene/scene_chart_wizard.cpp`、`src/scene/scene_editor.cpp`、`src/scene/scene_select.cpp`、`src/scene/scene_settings.cpp`、`src/editor/editor_core.cpp`、`src/audio/audio_manager.cpp`、`src/audio/sfx_generator.cpp`、`src/data/database.cpp`。
5. **Subagent E（`v4.1.0` 自动化单测与冒烟校验域）**：
   - 独占写入：`tests/test_v410_encoding_and_font_fallback.cpp`、`tests/CMakeLists.txt`、`src/main.cpp`（在 `--smoke-test` 中增加核心符号字形覆盖断言）。

### 4.2 `test_v410_encoding_and_font_fallback.cpp` 必测断言
1. **多编码自动检测与转码往返断言**：构造含 UTF-8 BOM、UTF-16LE、GBK（如 `残樱狂想曲 - 樱华工坊`）、Shift-JIS（如日文假名与汉字曲名 `桜ノ詩 - 初音`）的原始字节流，断言 `DetectTextEncoding` 准确命中且 `NormalizeToUtf8` 输出精确匹配目标 UTF-8 字面量，`IsValidUtf8` 为真；
2. **非 UTF-8 标志位 ZIP 解压往返断言**：构造未置 `0x0800` 标志且含 GBK/Shift-JIS 文件名的内存 ZIP 包，调用 `Archive::ExtractZipToDirectory` 解压至含中文+日文目录名的临时路径，断言解压后音频与 `.osu` 文件通过 `ChartConverter` 零乱码完整识别；
3. **UTF-8 路径读写断言**：在含简体中文、日文假名与空格符号的嵌套子目录下执行 `ChartLoader::ScanCharts`、`Database::Initialize` 与 `EditorCore::SaveChartTo`，断言标题与路径零损坏；
4. **实机冒烟字形完整性门禁**：`Sakura.exe --smoke-test` 启动时遍历全游戏 UI 必用符号表（`★☆▶⏸■♪✓✕⚠●○◌◎✦◆←→↑↓`）与中日韩样本字符，断言 `HasGlyphInChain == true`（零豆腐块），并通过 `autopilot_release.py` 发布 `v4.1.0`。
