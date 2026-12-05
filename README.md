# Sakura · 樱

左手节奏，右手旋律。Sakura 是 Windows 上的双操作区音游：左侧 A / S / D / F 四轨下落，右侧鼠标点击与滑动，以夜樱、月光和花瓣为视觉主题。

当前版本：**v5.0.0** · Official 5.0 Release · 月夜流光 4K 终极版 · Windows x64 · C++20 / SDL3 + TypeScript Hono Online Stack

[下载发行版](https://github.com/StevenLee147/Sakura/releases) · [玩家指南](doc/PLAYER_GUIDE.md) · [谱面规范](doc/CHART_FORMAT_SPEC.md) · [反馈问题](https://github.com/StevenLee147/Sakura/issues)

**Sakura-樱 v5.0.0「月夜流光 · 4K 终极版」正式版**全面升级原生 **4K UHD（`3840×2160`）** 渲染管线、Windows Per-Monitor V2 高 DPI 逻辑/物理坐标精确对齐、`21:9` 超宽屏居中安全视口与 `3840×2160` 4K B30 生涯名片导出；焕新流光琉璃 `1024px` 超采样多帧桌面/谱面图标（`sakura.ico` / `sakura_chart.ico`）、44 枚抗锯齿矢量 `UIIcon`、简繁中日韩 + 音乐符号多语种零豆腐块回退字体链、`GBK` / `Shift-JIS` 智能转码与 `VisualQaInspector` 自动化零乱码/零重叠门禁；实装全界面二维键盘焦点导航（`FocusNavigator`）、防穿屏磨砂悬浮提示（`TooltipManager`）、全局 `Ctrl+K` 中英模糊搜索命令面板、`TextFlow` 走马灯排版与双层无重叠工坊工具栏；带来 `StageVfxProfile` 4K 演奏舞台视效进化（高细分丝绸滑条、双区 `Link` 能量弦线、分层判定星芒、月影帷幕转场、内嵌实时动态皮肤预览窗）、HUD `GlyphAtlas` 单次合批文字渲染与 `CoverCache` 异步缩略图缓存；并升级 **樱华制谱工坊 Atelier 5.0**（`TempoDetector` 零依赖智能 BPM/首拍 Offset 侦测、不改变谱面/回放哈希的段落书签旗标 `Bookmarks`、`.sakura` / `.pez` / `.osz` / `.sm` 多包递归批量导入器 Pro 含缺失封面自动生成、6 级 MIP 波形引擎 `WaveformCache` 与 `Playability Doctor`），同时完整提供全息回放剧场 `ReplayTheater`、深度结算遥测 v2、双区模组变奏系统、`48kHz` 双声道物理建模音效 `sfx-v6`（含空间声像定位与 `-14 dBFS` 全曲库响度均衡）、**21 首纯原声 Suno OGG 精选曲库（Vol.02～Vol.05 共 61 张多难度谱面，最高定数 Master 15.0）**、原生 WinHTTP WebSocket 实时竞技场、全域漫游凭据保险箱、流媒体 HTTP `Range` 断点续传市场、樱华道场 6 阶段位认定、游戏内 SHA-256 原子热更新自重启与多端幂等云存档同步（默认接入官方在线服 `https://steven-lee.tech:233`）。详见 [路线图](doc/ROADMAP.md)。

![Sakura 的主菜单、曲库、视觉设置与双区舞台](doc/images/sakura-0.6-overview.jpg)

## 开始游玩

1. 在 [Releases](https://github.com/StevenLee147/Sakura/releases) 下载标准向导安装版 `Sakura-<版本>-win64-setup.exe`（支持桌面/开始菜单快捷方式、`.sakura` / `.pez` / `.osz` / `.sm` 谱面包文件关联及保留存档安全卸载），或下载免安装绿色版 `Sakura-<版本>-win64.zip`（非 GitHub 自动生成的 `Source code`）。已安装旧版的玩家也可直接在游戏内「设置 → 数据 → 检查并热更新」一键静默升级。
2. 使用安装器按向导完成安装即可启动；若使用免安装 ZIP，请完整解压到可写目录并运行 `Sakura.exe`，保留同目录的 DLL、`resources` 和 `config`。
3. 首次启动建议完成六课双域教程，再从曲库选择曲目与难度，点击「开始演奏」。

支持 Windows 10 1903 及以上、Windows 11，原生适配 `1080p` / `2K` / `21:9` 超宽屏、`3840 × 2160`（4K UHD）与多显示器高 DPI 缩放；建议使用耳机、实体键盘和鼠标，窗口最低 960 × 540。

| 操作 | 默认按键 / 方式 |
|---|---|
| 左侧 Tap / Hold + 樱枝横梁 | A / S / D / F 四轨 + Space 大拇指横梁，短按或保持到长条结束 |
| 右侧 Circle / Slider + 樱绽组合技 | 鼠标左键点击/按住滑动；带修饰徽记时按住对应键（或右键）协同触发 |
| 全局命令面板 / 二维键盘导航 | `Ctrl+K`（或 `F1`）中英模糊搜索直达场景、快捷操作与曲目；`Tab` / 方向键全界面焦点流转 |
| 暂停 / 三连防误触重试 / 性能诊断 | Esc / 1.5 秒内连按 3 次 R / F3 |
| 切换全屏 / 结算详细分析 | F11（窗口 / 无边框 4K 全屏切换）/ 结算界面按 Tab |
| 谱面包文件关联与批量导入 | 双击关联打开或拖入多个 `.sakura` / `.pez` / `.osz` / `.sm` 谱面包及多级曲包文件夹 |

五键轨道、暂停与重试均可在设置中修改。正式演奏记录成绩、Sakura Rating 与 Sakura Bloom 满开统计；练习、自动演示和回放均明确标记为辅助模式。

## 5.0 核心特性

- **原生 4K UHD（`3840×2160`）渲染管线、Per-Monitor V2 高 DPI 对齐与 `21:9` 安全视口**：全管线打通 `1280×720` 至 `3840×2160`（4K UHD）分辨率预设、无边框桌面 4K 全屏（`Borderless`）与独占全屏模式，内置 Windows Per-Monitor V2 高 DPI 度量引擎（`DpiMetrics`，兼容 `100%～250%` 系统缩放与多显示器热迁移逻辑/物理坐标对齐）、整像素网格文字吸附（`SnapPixelCoord`）与 `85%～130%` UI 字体清晰缩放；`SafeAspectLayout` 在 `21:9` / `32:9` 超宽屏下将核心交互与双区判定舞台自动居中收敛于黄金安全视口，并支持离线导出 **`3840×2160` 4K UHD B30 生涯战绩名片**。
- **流光琉璃 `1024px` 多帧图标、44 枚矢量 `UIIcon`、多语种零豆腐块字体链与 `VisualQaInspector` 门禁**：配备 `1024px` 超采样渲染的多帧桌面程序图标（`sakura.ico`）与谱面关联图标（`sakura_chart.ico`），内置 44 枚 `1:1` 像素正方对齐抗锯齿语义矢量 `UIIcon`；构建覆盖简繁中文、日文假名/汉字、韩文及常用音乐/几何符号的多级回退字体链，彻底消除「豆腐块（`□`）」；`Encoding` 模块自动识别并无损转码外部谱包中的 `GBK` / `Shift-JIS` 曲名与路径，配合 `VisualQaInspector` 自动化视觉巡检门禁保障全分辨率零乱码、零截断与零控件重叠。
- **全局 `Ctrl+K` 命令面板、全界面二维键盘焦点流（`FocusNavigator`）与防穿屏悬浮提示**：任意非演奏场景按 `Ctrl+K`（或 `F1`）秒开毛玻璃全局命令面板（`CommandPalette`），支持中英文前缀/子串/子序列模糊检索直达 9 大场景、快捷操作与全曲库曲目定位；`FocusNavigator` 提供 `Tab` 顺序遍历与二维锥形最近邻方向键焦点流转（键盘激活时呈现鎏金焦点环，移动鼠标无感切回指针），配合 `0.36s` 防抖且自动边缘翻转防穿屏的 `TooltipManager` 磨砂悬浮提示、长文本 `TextFlow` 平滑走马灯排版及 `SolveHorizontalToolbar` 双层无重叠自适应工坊工具栏。
- **4K 演奏舞台视效进化（`StageVfxProfile`）、HUD `GlyphAtlas` 合批与 `CoverCache` 异步缓存**：`StageVfxProfile` 根据实时物理分辨率动态自适应加密 4K 丝绸滑条与接近圈圆弧细分、双区同拍 `Link` 能量弦线采样与分层判定星芒，搭配斜向鎏金丝绸百叶（`SilkShutter`）/ 月影夜樱光幕（`SakuraCurtain`）转场及「设置 → 视觉」内嵌实时动态皮肤预览窗；底层引入 HUD `GlyphAtlas` 纹理图集单次合批文字渲染与 `CoverCache` 后台异步解码缩略图 LRU 缓存，在 4K 高刷（最高 `480 FPS` / 不限制）下保持极低帧时间抖动。
- **樱华工坊 Atelier 5.0：智能测速 `TempoDetector`、无损哈希书签 `Bookmarks` 与多包批量导入器 Pro**：新增零外部依赖瞬态包络 + 谐波梳状滤波测速引擎 `TempoDetector`，一键侦测音频 Top-3 候选 BPM 与首拍毫秒 `Offset`（支持 `Ctrl+Z` 可逆撤销）；新增时间轴五色段落书签旗标 `Bookmarks`（`M` 键循环标记 `Intro / Verse / Build / Drop / Finale`，`Alt + Left/Right` 跨段秒跳，元数据独立存储**绝不改变谱面内容与 `.skr` 回放校验哈希**）；`ChartConverter::ImportExternalBatch` 支持 `.sakura` / `.pez` / `.osz` / `.sm` 多压缩包与多级文件夹递归一键批量转换导入（含 `OverwriteIfNewer` 去重策略与缺失封面自动生成 `256×256` 月夜墨樱默认 `cover.png`），并完整保留 6 级 MIP 分色波形 `WaveformCache`、双区框选镜像/缩放批处理与 6 规则 `Playability Doctor` 实时体检发谱闭环。
- **全息回放剧场 `ReplayTheater`、深度结算遥测 v2、`48kHz` 物理立体声音效与 WebSocket 全栈在线生态**：`ReplayTheater` 提供 `2000ms` 关键帧秒跳、`16ms` 微步进、`0.25x～2.00x` WSOLA 锁调变速与 `InputOverlay` 遥测浮层；深度结算看板涵盖 `±150ms` 散点漂移曲线、五轨准度柱状图、`8×8` 鼠标空间热力图与 `12s` 最弱段落一键特训；支持 `Mirror / Random / Hidden / FadeIn / SuddenDeath / AllPerfectTrial` 六大双区模组与四大锚点自定义 HUD；内置 `48000 Hz` 双声道物理建模音效 `sfx-v6`、双区立体声像定位与 `-14 dBFS` `LoudnessAnalyzer` 响度均衡；完整收录 **21 首纯 Suno OGG 原创曲目（61 张谱面，Lv.2.5～Master 15.0）**，搭载原生 `WinHttpWebSocketClient` 全双工竞技场、赛季排位赛与宿命劲敌社交、`%APPDATA%` 全域漫游保险箱、`SceneMarket` 流媒体试听与 HTTP `Range` `206` 断点续传、樱华道场 6 阶段位认定、UTC+8 每日挑战、B30 + R10 **Sakura Rating**、游戏内 SHA-256 热更新自重启及多端幂等云存档同步。

完整操作见 [中文玩家指南](doc/PLAYER_GUIDE.md)，正式版质量验收见 [v1.0.0 交付验收报告](doc/RELEASE_REVIEW_1.0.0.md)（历史检查记录见 [0.6.0 记录](doc/RELEASE_REVIEW_0.6.0.md)）。全版本演进记录见 [路线图](doc/ROADMAP.md)。

## 本地数据

默认存档位于 `%APPDATA%\Sakura\Sakura\`，设置中的「数据 → 打开数据目录」可直接定位。游戏内热更新或手动替换程序目录时，个人记录均安全保留在用户目录。

需要便携模式时，在 `Sakura.exe` 同目录创建空文件 `portable.txt`，数据改存该目录下的 `userdata`（热更新脚本同样自动保护 `userdata` 不被覆盖）。切换存储模式前，可用游戏内的备份/恢复迁移记录。

| 用户数据目录 | 内容 |
|---|---|
| `config/settings.json` | 设置、曲库偏好与命名多曲单 |
| `data/sakura.db` | 本地成绩、段位记录、统计与成就 |
| `charts/`、`skins/`、`replays/` | 自制 / 转换导入谱面、自定义皮肤包与演奏回放 |
| `exports/`、`backups/`、`logs/`、`cache/` | 导出的 `3840×2160` (4K UHD) B30 生涯名片、备份、运行日志与缓存 |

便携版升级时请保留整个 `userdata`。开发或测试时可通过环境变量 `SAKURA_USER_DIR` 指定独立数据目录。

## 从源码构建

需要 Visual Studio 2022 / Build Tools 的「使用 C++ 的桌面开发」组件（MSVC v143、Windows SDK）、CMake 3.25+、Git 和已初始化的 vcpkg。打包与版本管理脚本还需要 Python 3.10+。

在 PowerShell 中执行，将 `VCPKG_ROOT` 替换为本机 vcpkg 路径。依赖由 [vcpkg.json](vcpkg.json) 自动安装，版本由仓库 baseline 固定。

```powershell
git clone https://github.com/StevenLee147/Sakura.git
cd Sakura
$env:VCPKG_ROOT = 'C:\dev\vcpkg'

cmake --preset release -DSAKURA_BUILD_TESTS=ON
cmake --build --preset release --parallel
ctest --test-dir build/release -C Release --output-on-failure --no-tests=error
.\build\release\Release\Sakura.exe
```

以上命令构建默认分支；要构建本次标签版本，在配置前执行 `git checkout v5.0.0`。

也可使用 `debug` 或 `relwithdebinfo` preset；测试时分别指定 `-C Debug` 或 `-C RelWithDebInfo`。Windows 使用 Visual Studio 多配置目录，例如 `cmake --build build/debug --config Release` 同样可生成 Release。

### 离线录制（宣传片素材）

`Sakura.exe --record <script.json> [--record-out <dir>]` 按 JSON 脚本以任意分辨率（默认 4K60）逐帧录制主菜单、曲库、自动演示与结算、谱面工房等镜头，并通过 ffmpeg 编码为视频。录制使用虚拟时间，画面与音乐时钟逐帧同步，期间可以正常使用电脑。脚本格式、输出文件与音画对齐方法见 [离线录制说明](doc/RECORDING.md)；用它制作的 4K60 宣传片工程（Remotion）见 [promo/](promo/README.md)。

### Linux 逻辑层测试

Linux 目前不提供桌面发行版。安装 C++20 编译器、CMake、Ninja、pkg-config 及 vcpkg 后，可运行无窗口的逻辑测试：

```bash
export VCPKG_ROOT=/path/to/vcpkg
cmake --preset ci-linux
cmake --build --preset ci-linux --parallel
ctest --preset ci-linux
```

### Windows 打包

完成 Release 构建后执行：

```powershell
python scripts/package_release.py --build-dir build/release
```

打包脚本收集程序、依赖 DLL、MSVC x64 运行库、内置内容、文档和许可证，输出 `build/dist` 中的 ZIP、逐文件清单及 SHA256。可用 `--crt-dir` 指定 `Microsoft.VC143.CRT` 目录，用 `--portable` 生成便携版。

GitHub Actions 会运行 Windows Debug / Release 构建、在线服务端测试及 Linux 逻辑测试；推送 `v*` 标签后，通过检查才会创建 GitHub Release 并附带 Windows 安装器（`-win64-setup.exe`）、便携版 ZIP（`-win64.zip`）与 `SHA256SUMS.txt` 校验清单。Alpha 标签会标记为预发布。

## 项目结构与开发

| 路径 | 用途 |
|---|---|
| `src/core/`、`src/scene/` | 应用基础设施与各游戏场景 |
| `src/game/`、`src/editor/` | 判定、计分、回放、谱面处理与工房 |
| `src/audio/`、`src/ui/`、`src/effects/` | 音频、界面组件与视觉效果 |
| `src/data/`、`src/utils/` | 本地 SQLite 持久化、PKZIP/SHA-256 与通用工具 |
| `src/net/`、`server/` | WinHTTP 跨平台异步网络层与内建 Hono 双模在线服务端 |
| `resources/`、`config/` | 内置曲目、字体、图片与成就配置 |
| `tests/`、`scripts/` | 逻辑测试、内容生成、打包与版本管理 |
| `doc/` | 玩家指南、架构、格式规范与路线图 |
| `promo/` | 宣传片 Remotion 工程：录制脚本、配乐剪辑与渲染流程 |

主要依赖为 SDL3、SDL3_image、SDL3_ttf、miniaudio、stb_vorbis、nlohmann/json、SQLite3 和 spdlog，详情见 [依赖清单](doc/DEPENDENCIES.md)。开发前可参考 [架构说明](doc/ARCHITECTURE.md) 和 [代码规范](doc/CODING_STANDARDS.md)。

可选安装仓库版本钩子：`python scripts/install_version_hooks.py`。钩子管理 `VERSION.json` 和发布通道，并同步 CMake、vcpkg 与路线图；使用方式见 [版本工具说明](tools/git-version-hooks/README.md)。提交前运行相关测试，避免提交构建产物和个人存档。

反馈问题时请附上版本号、Windows 版本、复现步骤与相关日志。第三方依赖和资源许可证见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)；字体许可证随资源及发行包提供。
