# Phase v3.5 详细规格：48kHz 双声道物理建模音效合成（sfx-v6）、双区空间声像定位与全曲库响度归一化

覆盖版本：`v3.5.0`（通道：`stable`，版本钩子升级：`minor`）。

---

## 1. `SfxGenerator` 48kHz 立体声多层物理/谐波合成与 12 类和风 UI 音效 (`src/audio/sfx_generator.h/.cpp`, `src/audio/audio_manager.h`, `cache/sfx-v6`)

### 1.1 采样规格跃迁与四级物理/谐波母带合成链 (`src/audio/sfx_generator.*`)
- **底层输出格式全面升级（`44100 Hz` 单声道正弦波 → `48000 Hz` 双声道立体声）**：
  - 将默认合成音效缓存目录由 `cache/sfx-v5` 升级至 **`cache/sfx-v6`**（即 `Paths::User("cache/sfx-v6")`）；
  - 所有生成的 `.wav` 资产统一升级为 **`48000 Hz` 采样率、`2` 声道交错 16-bit PCM 立体声（`nChannels = 2`、`nSamplesPerSec = 48000`、`nBlockAlign = 4`）**，原生对齐现代 Windows WASAPI 低延迟 `48000 Hz` 硬件混音管线，消除实时采样率转换开销。
- **四级物理/谐波合成 DSP 架构**：
  1. **瞬态激励器（Transient Exciter）**：按音色材质合成 `0.8 ~ 4.5 ms` 带通成形敲击脉冲、木槌触击瞬态或高速 FM 频率冲击包络，赋予高密度谱面毫不含糊的起音清晰度；
  2. **模态共鸣振子组（Modal Resonator Bank）**：并联 4～8 路具有独立指数衰减常数与泛音频率比的模态振子（覆盖整数谐波与钟磬/木竹特征非谐波泛音），塑造层次丰满的真实器乐质感；
  3. **哈斯立体声早期反射（Haas Stereo Early Reflections）**：对中高频分量施加左右声道 `0.35 ms ~ 1.60 ms` 微延迟错相早期反射与全通去相关（`180 Hz` 以下低频严格保持单声道中置同相），使音色兼具宽阔通透的空间呼吸感与犀利的中心瞬态结像；
  4. **软磁带饱和与峰值余量保护（Soft Tape Saturation）**：输出级经温和 `tanh` 软磁带奇次谐波饱和润色并锁死 `-1.0 dBFS` 真峰值上限，首尾强制施加零交叉微淡入与归零尾包络，确保零削波失真与零尾帧爆音。

### 1.2 六套打击音包全量升级与滑条持续音 / 连击里程碑灵音
- **6 套预设音包全量重构**：
  - `default`（墨樱晶石）、`cyber`（霓虹 FM 电音）、`pure`（竞技极简紫檀木鱼）、`ukiyo`（浮世竹韵太鼓）、`soft`（柔光绒毡）、`drum`（录音室重鼓）全部迁移至 `48000 Hz` 双声道四级物理合成管线；
  - 每套音包同步生成无缝相位闭合循环音源 `slider_loop.wav`（供曲线滑条持续跟随滤波调制）与和风五声琶音 `combo_milestone.wav`（供 `100 / 250 / 500 / FC` 连击里程碑触发），并保持 `SkinManager` 自定义皮肤音效覆盖完全兼容。

### 1.3 `UISFXType` 扩展至 12 类精细和风琉璃/风铃/木质界面音效
- **枚举体系升级 (`src/audio/audio_manager.h`)**：
  - 在保留并立体声重制既有 8 类界面音效（`ButtonHover`、`ButtonClick`、`Transition`、`ResultScore`、`ResultGrade`、`Toast`、`CalibrationBeat`、`CalibrationHit`，其中两枚校准音严格保持零哈斯延迟 `L == R` 双声道完全同相以确保毫秒级校准精度）的基础上，扩展至 **12 类精致和风界面音**：
    ```cpp
    enum class UISFXType
    {
        ButtonHover,
        ButtonClick,
        Transition,
        ResultScore,
        ResultGrade,
        Toast,
        CalibrationBeat,
        CalibrationHit,
        DrawerSlide,    // 账号抽屉与名片浮层开合：柔和障子纸门与琉璃气韵滑音
        TabSwitch,      // 设置页/选歌三标签/竞技场切页：清脆青竹/琉璃扣击音
        RouletteTick,   // 选歌 F2 随机轮盘跳格：温润桧木棘轮滴答音
        RankPromote,    // 赛季排位晋升与段位通关：神乐铃与上扬风铃庆典和弦
        Count
    };
    ```

---

## 2. 双区空间声像定位、滑条连续滤波跟随音与连击里程碑华彩 (`src/audio/audio_manager.*`, `src/scene/scene_game.*`, `src/scene/scene_settings.*`)

### 2.1 `PlayHitsoundSpatial(HitsoundType, float pan)` 与双区声像映射 (`audio.spatial_hitsounds`)
- **设置开关与持久化键**：
  - 新增配置项 `audio.spatial_hitsounds`（`bool`，默认 `true`），在 `SceneSettings`「声音」页提供「双区立体声像定位」开关及即时左/中/右空间试听反馈。
- **空间声像播放接口与精确坐标映射**：
  ```cpp
  void PlayHitsoundSpatial(HitsoundType type, float pan);
  static float ComputeKeyboardLanePan(int lane);
  static float ComputeMouseHitPan(float normX);
  ```
  - 当 `audio.spatial_hitsounds == false` 时统一以 `pan = 0.0f` 居中播放；开启时通过 `ma_sound_set_pan` 施加自然舒适的微宽舞台声像（绝不过度硬极化）：
    1. **左手 4K 键盘轨道（`lane 0..3`）**：线性映射至 **`[-0.22, +0.08]`**（`lane 0 = -0.22f`、`lane 1 = -0.12f`、`lane 2 = -0.02f`、`lane 3 = +0.08f`）；
    2. **大拇指樱枝横梁（`lane 4` / `ThumbBar`）与跨区合击/爆发音（`LinkChord`、`SynergyBurst`、`FeverTrigger`）**：稳固锚定于中心 **`0.0`**；
    3. **右手鼠标击打区（`Circle`、`SliderStart`、`SliderTick`）**：按鼠标舞台归一化横坐标线性映射至 **`[+0.02, +0.28]`**，构建左手偏左、拇指居中、右手随光标灵动偏右的沉浸式立体声演奏声场。

### 2.2 连续动态滤波 `Slider` 跟随循环音与 `35 ms` 零爆音释放
- **实时滑条追踪声部**：
  - `AudioManager` 维护专属循环跟随通道，当 `SceneGame` 中存在正在按住追踪的 `Slider` 时平滑淡入循环播放 `slider_loop.wav`，随滑条球当前归一化 X 实时更新声像 `[+0.02, +0.28]`，并随滑条移动速率动态调制音高/滤波明亮度（营造顺滑丝绸擦弦听感）；
  - **`35 ms` 无点击释放包络**：当滑条正常走完、提前松开断连、暂停或退出场景时，施加精确 **`35 ms`** 平滑淡出包络后再停止底层 `ma_sound`，彻底杜绝循环波形硬切断造成的咔哒爆音。

### 2.3 `100 / 250 / 500 / FC` 连击里程碑风铃华彩
- 在 `SceneGame` 连击推进逻辑中，当连击数跨越 **`100`、`250`、`500`**（及后续每 `250` 阶梯）或在谱面末尾达成 **`Full Combo`** 时，同步触发中置清透 `combo_milestone.wav` 风铃和弦，与舞台樱花粒子爆发精准呼应。

---

## 3. 跨平台全曲库响度扫描与自动增益均衡器 `LoudnessAnalyzer` (`src/audio/loudness_analyzer.h/.cpp` 纳入 `sakura-game-logic`)

### 3.1 跨平台积分 RMS / 峰值扫描与安全防削波归一化算法
- **编入 `sakura-game-logic` 无头可测静态库**：
  - 新建 `src/audio/loudness_analyzer.h` 与 `src/audio/loudness_analyzer.cpp` 并加入根 `CMakeLists.txt` 的 `sakura-game-logic` 目标，纯软件解码 `.ogg` / `.mp3` / `.wav` / `.flac` 浮点样本流，零声卡与窗口依赖。
- **核心接口定义**：
  ```cpp
  struct LoudnessMetrics
  {
      bool  valid              = false;
      float integratedDbFs     = -14.0f;
      float samplePeakLinear   = 0.0f;
      float samplePeakDbFs     = -96.0f;
      float recommendedGainDb  = 0.0f;
      float recommendedGainLin = 1.0f;
  };

  class LoudnessAnalyzer
  {
  public:
      static constexpr float kTargetLoudnessDb = -14.0f;
      static constexpr float kMinGainDb        = -6.0f;
      static constexpr float kMaxGainDb        = +6.0f;
      static constexpr float kPeakCeilingDbFs  = -0.5f;

      static LoudnessMetrics AnalyzePcmFloat(const float* interleavedSamples,
                                             std::size_t frameCount,
                                             int channels,
                                             int sampleRate);
      static LoudnessMetrics AnalyzeAudioFile(const std::filesystem::path& audioPath);
      static float ComputeNormalizedGainDb(float integratedDbFs, float samplePeakDbFs);
  };
  ```
- **门限积分响度与峰值顶棚保护（Clamped `[-6dB, +6dB]` + Peak Ceiling Protection）**：
  1. 对音频流施加轻量感知预滤波（高通滤除超低频轰鸣 + 中高频听感加权），以 `400 ms` 分块结合 `-70 dBFS` 绝对静音门限与 `-10 dB` 相对门限剔除首尾静音段，求得有效演奏段积分响度 `integratedDbFs` 及全曲真采样峰值 `samplePeakDbFs`；
  2. 以 `-14.0 dBFS` 为全游标准参考响度，将原始增益差钳制在 **`[-6.0 dB, +6.0 dB]`** 区间；
  3. **峰值防爆顶棚保护**：当计算出的补偿增益为正值时，额外受限于 `maxSafeBoostDb = -0.5f - samplePeakDbFs`（即放大后峰值绝不超过 `-0.5 dBFS`），杜绝高峰值曲目正向提亮后削波失真；同时对重度母带压缩的外部导入 `.pez` / `.osz` 高响度曲目平稳衰减最高 `-6.0 dB`，确保所有曲目与双区打击音始终保持清晰均衡的主次层次。

### 3.2 缓存持久化与 `AudioManager` 双碟无缝应用 (`audio.auto_loudness_norm`)
- 新增配置键 `audio.auto_loudness_norm`（`bool`，默认 `true`），在 `SceneSettings`「声音」页提供「全曲库响度自动均衡」实时开关；
- 扫描结果按 `(canonical_path, file_size, mtime)` 持久化缓存于 `Paths::User("cache/loudness_cache.json")`，每首官方曲目或新导入的 `.pez` / `.osz` / `.sakura` 谱面仅需后台扫描一次；`AudioManager` 在双碟 `PlayMusic` 与 `CrossfadeMusic` 混音时自动叠加对应碟片的线性响度补偿系数。

---

## 4. 并行子智能体切分与 `v3.5.0` 验收清单

### 4.1 互斥文件域并行建议
1. **`sfx-v6` 立体声物理合成与 `LoudnessAnalyzer` 算法域**：独占 `src/audio/sfx_generator.*`、`src/audio/loudness_analyzer.*`、根 `CMakeLists.txt`。
2. **`AudioManager` 空间声像、滑条跟随环与响度归一化域**：独占 `src/audio/audio_manager.*`、`src/audio/audio_backend.cpp`、`src/core/config.*`。
3. **局内双区声像派发、滑条实时调制与连击里程碑域**：独占 `src/scene/scene_game.h`、`src/scene/scene_game.cpp`。
4. **设置页音频开关与全局 12 类 UI 音效接线域**：独占 `src/scene/scene_settings.*`、`src/scene/scene_select.*`、`src/scene/scene_arena.*`、`src/scene/scene_result.*`、`src/ui/account_drawer.*`、`src/ui/profile_card_modal.*`。
5. **立体声音频与响度单测及文档域**：独占 `tests/test_v350_stereo_sfx_and_loudness.cpp`、`tests/CMakeLists.txt`、`doc/*`。

### 4.2 门禁验收标准
- `tests/test_v350_stereo_sfx_and_loudness.cpp`（编入 `SakuraTests`）验证：
  1. `cache/sfx-v6` 全部 6 套主题打击音包与 12 类 `UISFXType` WAV 文件生成齐全，RIFF 头严格满足 `48000 Hz`、`2` 声道、`16-bit PCM`，波形峰值不削波且尾端平滑归零；
  2. 常规打击音具备预期的 L/R 哈斯立体声早期反射差异，而 `CalibrationBeat` / `CalibrationHit` 严格保持 `L == R` 零相位差；
  3. 双区声像映射纯函数严格满足左手 4K `[-0.22, +0.08]`、拇指横梁 `0.0`、右手鼠标区 `[+0.02, +0.28]` 及开关关闭归零语义；
  4. `LoudnessAnalyzer` 对弱音轨正向补偿（上限 `+6 dB`）、过响音轨负向衰减（下限 `-6 dB`）以及高尖峰音轨峰值顶棚防削波保护计算精确。
- 本地 Release 构建、全量 `ctest`、`Sakura.exe --smoke-test` 与 `Sakura.exe --verify-online` 全绿。
- 通过 `autopilot_release.py --release --target-tag v3.5.0 --channel stable --bump minor` 完成双产物打包发布与在线服同步。
