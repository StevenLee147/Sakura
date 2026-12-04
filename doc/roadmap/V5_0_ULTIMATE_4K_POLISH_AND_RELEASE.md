# Phase v5.0 详细规格：Sakura-樱 5.0「月夜流光 · 4K 终极版」全链路压测、安装热更终验与正式版盛大收官

覆盖版本：`v5.0.0`（通道：`stable`，版本钩子升级：`major`）。

---

## 1. 全分辨率矩阵、全内置曲库与全皮肤 5.0 终极品质审计

### 1.1 多分辨率与高 DPI 全矩阵一致性巡检
- 对全部核心场景（启动闪屏、主菜单 Live Hub、选歌大厅、演奏舞台、暂停浮层、深度结算、回放剧场、樱华道场、在线市场、多人竞技场、制谱工坊、延迟校准、生涯统计、系统设置、账号抽屉、玩家档案弹窗、命令面板）完成六大代表视口终审：
  - `1280×720`（16:9 紧凑基准）
  - `1600×900`（16:9 桌面窗口）
  - `1920×1080`（FHD 主流全屏）
  - `2560×1440` & `2560×1600`（2K QHD / 16:10 创作本）
  - `3440×1440`（21:9 带鱼超宽屏 `SafeAspectLayout` 居中保护）
  - **`3840×2160`（4K UHD 原生超高清 + 150%/200% 系统高 DPI 缩放）**
- 确保主菜单左下品牌版本铭牌、设置中心关于栏、生涯统计页脚与 `3840×2160` 导出生涯名片印记统一呈现 `Sakura v5.0.0 · LUMINOUS 4K EDITION` 精致鎏金视觉。

### 1.2 全内置曲库、皮肤与编码零瑕疵回归
- 自动化遍历 `resources/charts/` 全部官方内置曲目与难度谱面：
  - 100% 通过 `ChartLoader`、`ValidateChartData`、`DiagnoseChartPlayability`（零 `Error`）与 `VisualQaInspector` UTF-8 字形完整度校验；
- 自动化遍历 `resources/skins/` 全部内置皮肤包，确保在 4K 舞台与实时皮肤预览窗中零缺图、零警告加载。

---

## 2. 双产物发行包、Inno Setup 图标关联与游戏内 `Updater` 5.0 终验 (`installer/sakura.iss`, `scripts/package_release.py`, `src/core/updater.*`)

### 2.1 安装包与便携包完整性审计
- 核验 `scripts/package_release.py` 与 `installer/sakura.iss` 产出的 `v5.0.0` 正式发行双产物：
  1. `Sakura-v5.0.0-win64.zip`（便携压缩包）：内含 `Sakura.exe`（嵌入多尺寸流光琉璃主图标 `101` 与 `.sakura` 谱面图标 `102`）、完整 `SDL3 / SDL3_image / SDL3_ttf` 与 MSVC CRT 运行库、`NotoSansSC` + `SakuraFallback` 双字体及完整 `OFL.txt` 授权、4K 视觉资产、`release-manifest.json` 逐文件 SHA-256 清单；
  2. `Sakura-v5.0.0-win64-setup.exe`（Inno Setup 6 官方安装器）：验证双语向导无乱码、桌面/开始菜单快捷方式高清琉璃图标正常、`.sakura / .pez / .osz` 文件关联与专属谱面图标注册正确、卸载时保留玩家存档保护逻辑完好。

### 2.2 游戏内 SHA-256 热更新平滑演进校验
- 在单测与本地在线联调（`--verify-online`）中模拟客户端从 `v4.x` 检测远端 `v5.0.0` 元数据，验证 `Updater` 流式下载、SHA-256 摘要比对、原子替换脚本生成及 `%APPDATA%` / `userdata/` 玩家成绩、回放、登录会话与自定义设置 **100% 零丢失无损继承**。

---

## 3. 全仓库五大核心文档同步升级至 `v5.0.0` 终态

1. **`README.md`**：全面刷新 `v5.0.0` 项目总览与特性矩阵，重点呈现：全链路 UTF-8 零乱码与多语种符号回退字体栈 + 智能外部谱面转码、全新「月夜墨樱·流光琉璃」多尺寸桌面/谱面图标与 36 枚高清 UI 图标系统、原生 4K UHD (`3840×2160`) + Per-Monitor V2 高 DPI 锐利渲染与 4K 生涯名片导出、全场景零重叠 UI 焕新（双层工坊工具栏、精简选歌台、渐隐滚动面板、走马灯排版）、`Ctrl+K` 全局命令面板与全界面键盘导航/悬浮 Tooltip、Atelier 智能 BPM/Offset 侦测与批量导谱 Pro、以及自动化视觉/乱码 QA 门禁与字形合批加速；
2. **`doc/ARCHITECTURE.md`**：补充 `v4.1 → v5.0` 新增核心模块架构图与职责说明（`utf8_path`、`encoding`、`icon_catalog / ui_icon`、`dpi_scale`、`text_flow`、`focus_navigator / tooltip / command_palette`、`stage_vfx_profile`、`tempo_detector`、`visual_qa_inspector`、`glyph_atlas`、`cover_cache`）；
3. **`doc/PLAYER_GUIDE.md`**：更新 4K 与高 DPI 显示设置指南、`Ctrl+K` 快捷命令表、全键盘无障碍操作键位表、多编码外部谱面批量导入说明及工坊智能测速/段落书签教程；
4. **`doc/CODING_STANDARDS.md`**：正式写入「跨平台 UTF-8 路径铁律（严禁裸 `.string()`）」、「禁止文本伪字符充当 UI 图标（统一走 `UIIcon`）」与「高 DPI 逻辑/物理坐标分离规范」；
5. **`doc/ROADMAP.md` & `doc/roadmap/AUTOPILOT_PLAYBOOK.md`**：完整标记 `v0.1 → v5.0.0` 全部 **37 个里程碑版本** 收官状态。

---

## 4. 互斥子智能体文件白名单与 5.0 终极门禁验收标准

### 4.1 互斥子智能体文件白名单（Disjoint Subagent Scopes）
1. **Subagent A（5.0 品牌版本印记与安装/打包元数据终审域）**：
   - 独占写入：`src/scene/scene_menu.cpp`、`src/scene/scene_stats.cpp`、`src/scene/scene_settings.cpp`、`scripts/package_release.py`、`installer/sakura.iss`。
2. **Subagent B（全链路综合回归单测 `test_v500_ultimate_release_audit.cpp` 域）**：
   - 独占写入：`tests/test_v500_ultimate_release_audit.cpp`、`tests/CMakeLists.txt`。
3. **Subagent C（对外门户与架构规范文档升级域）**：
   - 独占写入：`README.md`、`doc/ARCHITECTURE.md`、`doc/CODING_STANDARDS.md`。
4. **Subagent D（玩家手册与路线图收官归档域）**：
   - 独占写入：`doc/PLAYER_GUIDE.md`、`doc/ROADMAP.md`、`doc/roadmap/AUTOPILOT_PLAYBOOK.md`。

### 4.2 `test_v500_ultimate_release_audit.cpp` 与终极发布门禁
1. **全仓库资产、图标、字体、内置曲库与编码端到端综合审计单测**：一次性扫描校验全部内置谱面 JSON 合法性与可玩性零 Error、全部 36 枚 UI 图标与多帧 `.ico` 资产齐全、多编码转码与 4K 高 DPI 布局零碰撞不变量全部成立；
2. `cmake --preset release -DSAKURA_BUILD_TESTS=ON` 编译零错误，`ctest` 全量历史 + `v4.1~v5.0` 单测 100% 全绿（同步兼容 Linux `ci-linux` Ninja 构建）；
3. `Sakura.exe --smoke-test`（含 `1600×900`、原生 `3840×2160` 4K 验证与 `--verify-play`）及 `npm --prefix server test` + `Sakura.exe --verify-online` 全链路通过；
4. 运行 `python scripts/autopilot_release.py --release --target-tag v5.0.0 --channel stable --bump major` 完成 `v5.0.0` 双产物（`.zip` + `-setup.exe` + `SHA256SUMS.txt`）正式发布，并自动同步线上生产服验证 `https://steven-lee.tech:233/api/v1/health` 返回 `v5.0.0` 健康运行终态。
