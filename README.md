# Sakura · 樱

左手节奏，右手旋律。Sakura 是 Windows 上的双操作区音游：左侧 A / S / D / F 四轨下落，右侧鼠标点击与滑动，以夜樱、月光和花瓣为视觉主题。

当前版本：**v4.0.0** · Official 4.0 Release · Windows x64 · C++20 / SDL3 + TypeScript Hono Online Stack

[下载发行版](https://github.com/StevenLee147/Sakura/releases) · [玩家指南](doc/PLAYER_GUIDE.md) · [谱面规范](doc/CHART_FORMAT_SPEC.md) · [反馈问题](https://github.com/StevenLee147/Sakura/issues)

**Sakura-樱 v4.0.0 正式版**完整提供双域协同演奏与舞台演出（Chart Format v4）、**樱华制谱工坊 Atelier 4.0**（6 级 MIP 高低频分色波形引擎 `WaveformCache`、首拍 `Offset` 可视化拖拽、双区框选全可逆批处理、6 规则实时可玩性诊断医官 `Playability Doctor` 与一键发谱工坊）、**全息回放剧场 `ReplayTheater`**（`2000ms` 关键帧秒跳、`0.25x～2.0x` WSOLA 锁调变速、`InputOverlay` 输入遥测）与**深度结算遥测 v2**（全曲散点漂移曲线、五轨准度柱状图、`8×8` 鼠标空间热力图、`12s` 滑动窗口最弱段落一键特训）、**双区模组变奏系统**（`Mirror / Random / Hidden / FadeIn / SuddenDeath / AllPerfectTrial`）与自定义舞台 HUD / 目标配速条、**48kHz 双声道物理建模音效 `sfx-v6`**（含双区立体声像定位与 `-14 dBFS` 全曲库响度自动均衡）、`ScrollPanel` 裁剪平滑滚动 UI 与「樱华实时看板 (Live Hub)」/ 三标签选歌台、**21 首纯原声 Suno OGG 精选曲库（Vol.02～Vol.05 共 61 张多难度谱面，最高定数 Master 15.0）**、樱华赛季排位赛与宿命劲敌社交、**原生 WinHTTP WebSocket 全双工竞技场**（含顶栏实时 RTT 延迟徽章与 HTTP 无感降级）、**全域漫游凭据保险箱**（`%APPDATA%` 双写与 60s 令牌轮换宽限期）、**谱面市场封面/试听流媒体与 HTTP `Range` 断点续传**、樱华道场 6 阶段位认定、每日挑战日榜、Phira / osu! / StepMania 双区谱面转换器、B30 + R10 **Sakura Rating** 与 1080p 生涯名片导出、游戏内 SHA-256 断点续传热更新自重启，以及多端幂等云存档同步（默认接入官方在线服 `https://steven-lee.tech:233`）。详见 [路线图](doc/ROADMAP.md)。

![Sakura 的主菜单、曲库、视觉设置与双区舞台](doc/images/sakura-0.6-overview.jpg)

## 开始游玩

1. 在 [Releases](https://github.com/StevenLee147/Sakura/releases) 下载标准向导安装版 `Sakura-<版本>-win64-setup.exe`（支持桌面/开始菜单快捷方式、`.sakura` / `.pez` / `.osz` 谱面包文件关联及保留存档安全卸载），或下载免安装绿色版 `Sakura-<版本>-win64.zip`（非 GitHub 自动生成的 `Source code`）。已安装旧版的玩家也可直接在游戏内「设置 → 数据 → 检查并热更新」一键静默升级。
2. 使用安装器按向导完成安装即可启动；若使用免安装 ZIP，请完整解压到可写目录并运行 `Sakura.exe`，保留同目录的 DLL、`resources` 和 `config`。
3. 首次启动建议完成六课双域教程，再从曲库选择曲目与难度，点击「开始演奏」。

支持 Windows 10 1903 及以上、Windows 11；建议使用耳机、实体键盘和鼠标，窗口最低 960 × 540。

| 操作 | 默认按键 / 方式 |
|---|---|
| 左侧 Tap / Hold + 樱枝横梁 | A / S / D / F 四轨 + Space 大拇指横梁，短按或保持到长条结束 |
| 右侧 Circle / Slider + 樱绽组合技 | 鼠标左键点击/按住滑动；带修饰徽记时按住对应键（或右键）协同触发 |
| 暂停 / 三连防误触重试 / 性能诊断 | Esc / 1.5 秒内连按 3 次 R / F3 |
| 切换全屏 / 结算详细分析 | F11 / 结算界面按 Tab |

五键轨道、暂停与重试均可在设置中修改。正式演奏记录成绩、Sakura Rating 与 Sakura Bloom 满开统计；练习、自动演示和回放均明确标记为辅助模式。

## 4.0 核心特性

- **樱华制谱工坊 Atelier 4.0 与实时可玩性诊断医官（Playability Doctor）**：内置跨平台 6 级 MIP 金字塔（`2ms～64ms`）高低频瞬态分色波形缓存引擎 `WaveformCache`（低频底鼓绯樱琥珀色、高频踩镲霜月青紫色，显微/宏观缩放恒定 $O(\text{pixelRows})$ 查询）与首拍 `Offset` 旗标可视化拖拽校准；支持键盘时间轴与鼠标画布双区 `Shift + 左键` 矩形框选、小节/节拍吸附复制粘贴（跨区 `linkId` 自动无冲突重映射）、水平/垂直镜像、`0.5x / 2.0x` 选区时间缩放与 `L` 键一键跨区同押绑定（全批处理经 `CommandHistory` 支持 `Ctrl+Z / Ctrl+Y` 逐字段无损可逆）；常驻 6 规则 `Playability Doctor` 健康巡检面板（叠音、极限纵连、鼠标圆重叠、超速跳点、越界坐标、孤立连携），通过体检门禁后一键打包 `.sakura` 并直传或覆盖更新在线工坊。
- **全息回放剧场（Replay Theater）与深度结算遥测 v2（Performance Analytics）**：`ReplayTheater` 每 `2000ms` 预构建确定性关键帧快照索引，支持时间轴任意前后拖拽秒跳、`Shift + 方向键` `16ms` 单帧微步进、`0.25x～2.00x` 7 档自研 WSOLA 锁调变速回放及实时 `InputOverlay` 遥测浮层（左手五轨按键瀑布灯条、瞬时 KPS 与右手最近 8 次点击误差有向微矢）；深度结算看板提供全曲 `±150ms` 散点与早晚漂移曲线、五轨准确率与均值偏移柱状图、`8×8` 鼠标空间准确率热力矩阵，以及连续 `12s` 滑动窗口最弱段落定位与一键循环特训直通车。
- **双区模组变奏矩阵（Gameplay Mods）与舞台自定义 HUD**：提供 `Mirror`（4K 轨道 + 鼠标横坐标 + `requireLane` 对合镜像）、`Random`（SplitMix32 确定性非恒等 4K 置换，严格保护 `Space` 横梁并支持 `.skr` Replay v3 无损重现）、`Hidden`（下隐）、`FadeIn`（上隐及 `HD+FI` 中段窄窗读谱）、`SuddenDeath`（暴死熔断）与 `AllPerfectTrial`（全完美试炼，支持失误无感秒重开）；配备舞台中轴、键盘上方、鼠标中心、极简顶栏四大归一化 HUD 锚点预设、早晚色标 `±ms` 偏差数字与 `S / SS / PB` 实时双向目标配速条。
- **48kHz 双声道物理建模音效（sfx-v6）、双区空间声像与全曲库响度均衡**：升级 `48000 Hz` 双声道 16-bit PCM 四级物理/谐波母带合成链（瞬态激励器 + 模态共鸣振子组 + 哈斯立体声早期反射 + 软磁带防削波饱和），重构 6 套主题打击音包、连续动态滤波滑条跟随循环音（`35ms` 零爆音淡出）、`100/250/500/FC` 连击里程碑风铃华彩与 12 类和风琉璃界面音（校准音严格保持 `L == R` 零相位差）；内置左手轨道 `[-0.22, +0.08]`、拇指居中 `0.0`、右手光标 `[+0.02, +0.28]` 空间声像定位，以及基于 `-14.0 dBFS` 参考响度与 `-0.5 dBFS` 峰值防爆顶棚的 `LoudnessAnalyzer` 全曲库自动增益归一化。
- **原生 WinHTTP WebSocket 实时竞技场、全域漫游保险箱与流媒体断点续传市场**：基于原生 `WinHttpWebSocketClient` 与同端口 `/api/v1/ws` 实现全双工房间状态秒级同步、`250ms` 节流实时比分广播、对手分数指数平滑插值、零中断 HTTP 自动降级及全局 `TopBar` 实时 `WS/HTTP · RTT` 延迟探针胶囊；`AuthStore` 支持 `%APPDATA%` 全域漫游凭据双路原子落盘、便携版新目录自动继承登录态、DPAPI 加密记住登录静默自愈与服务端 `60s` Refresh Token 轮换宽限窗；`SceneMarket` 支持封面磁盘 LRU 缓存、云端 `280ms` 双碟交叉淡入试听、「一键更新已装谱面」队列及 `.part + .part.meta` HTTP `Range` `206` 断点续传引擎（与 `Updater` v2 游戏内 SHA-256 原子热更新自重启共享同一断点续传内核）。
- **`ScrollPanel` 裁剪滚动 UI、樱华实时看板与 21 首纯 Suno OGG 精选曲库**：自研全归一化弹簧阻尼裁剪滚动容器 `ScrollPanel`（含展开态下拉框延迟浮层无截断渲染）、6 页跨标签实时检索设置面板（`搜索设置项...` + 视听微缩预览舱）、主菜单微视差「樱华实时看板 (Live Hub)」与 `16:9 / 16:10 / 21:9` 零重叠三标签选歌台；完整收录 Vol.02～Vol.05「镜花里章」**21 首纯 Suno OGG 原创曲目、61 张多难度谱面（Lv.2.5～Master 15.0）**、樱华赛季排位赛（五阶 SP 段位与全球赛季天梯）、宿命劲敌社交与 `ProfileCardModal`、樱华道场 6 阶段位认定、UTC+8 每日挑战日榜、Phira `.pez` / osu! `.osz` / StepMania `.sm` 智能双区转换器及 B30 + R10 **Sakura Rating** `1920×1080` 生涯名片导出。

完整操作见 [中文玩家指南](doc/PLAYER_GUIDE.md)，正式版质量验收见 [v1.0.0 交付验收报告](doc/RELEASE_REVIEW_1.0.0.md)（历史检查记录见 [0.6.0 记录](doc/RELEASE_REVIEW_0.6.0.md)）。全版本演进记录见 [路线图](doc/ROADMAP.md)。

## 本地数据

默认存档位于 `%APPDATA%\Sakura\Sakura\`，设置中的「数据 → 打开数据目录」可直接定位。游戏内热更新或手动替换程序目录时，个人记录均安全保留在用户目录。

需要便携模式时，在 `Sakura.exe` 同目录创建空文件 `portable.txt`，数据改存该目录下的 `userdata`（热更新脚本同样自动保护 `userdata` 不被覆盖）。切换存储模式前，可用游戏内的备份/恢复迁移记录。

| 用户数据目录 | 内容 |
|---|---|
| `config/settings.json` | 设置、曲库偏好与命名多曲单 |
| `data/sakura.db` | 本地成绩、段位记录、统计与成就 |
| `charts/`、`skins/`、`replays/` | 自制 / 转换导入谱面、自定义皮肤包与演奏回放 |
| `exports/`、`backups/`、`logs/`、`cache/` | 导出的 1080p B30 生涯名片、备份、运行日志与缓存 |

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

以上命令构建默认分支；要构建本次标签版本，在配置前执行 `git checkout v4.0.0`。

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
