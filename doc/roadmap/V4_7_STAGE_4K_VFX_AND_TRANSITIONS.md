# Phase v4.7 详细规格：4K 演奏舞台高清视效进化、双区滑条/连携光效重塑与月影转场演出

覆盖版本：`v4.7.0`（通道：`stable`，版本钩子升级：`minor`）。

---

## 1. 4K 超高清双区演奏舞台材质与几何升级 (`src/effects/stage_vfx_profile.h/.cpp`, `src/scene/scene_game.*`, `src/game/approach_visuals.*`)

### 1.1 跨平台舞台视效参数化模型 `StageVfxProfile`（纳入 `sakura-game-logic`）
- 新建零 SDL 依赖模块 `src/effects/stage_vfx_profile.h` 与 `src/effects/stage_vfx_profile.cpp`（注册至 `sakura-game-logic`）：
  - 根据当前渲染分辨率短边像素（`720p / 1080p / 1440p / 4K 2160p`）、连击段位（`<50 / 50+ / 100+ / Fever`）以及无障碍开关（`reduced_motion` / `low_distraction`），纯函数解算：滑条样条每段细分数 `sliderSubdivisions`（4K 下自动提升至 `14~18` 段消除折线感）、接近圈描边厚度与光晕扩散半径、跨区同押连携弧（Link Arc）振幅与节点数、粒子并发预算上限。

### 1.2 左手 4K+横梁轨道与右手鼠标舞台高清重绘
- **左手下落式晶透轨道（`SceneGame`）**：
  - 升级轨道底板为渐变半透黑曜琉璃，分轨细线支持随 BPM 小节脉动微光；判定线升级为双层鎏金棱镜横梁，按键按下时投射柔和向上衰减的锥形按键光束（Keybeam）并在 `Tap / Hold / ThumbBar` 命中瞬间绽放分层菱形星芒；
  - `Hold` 长条采用「亮核内芯 + 半透明琉璃护套 + 尾部收口微徽」三层归一化绘制，按住期间判定口持续喷涌细微樱粉星尘。
- **右手鼠标区高精度音符与丝绸滑条**：
  - `Circle` 音符采用同心双环玻璃晶球 + 4K 自适应高分段渐进缩圈（Approach Ring 距离判定时刻越近色温越亮）；
  - `Slider` 滑条利用升级后的 `Renderer::DrawCatmullRomRibbon` 绘制「外层柔雾光晕 + 暗底滑道 + 高亮丝绸内芯 + 沿路径流动的导向微箭头」，跟随球（Follow Ball）实时渲染吸附张力光环；
  - **双区连携同押（`Link / Synergy`）视觉电弧**：当左区键盘音符与右区鼠标音符共享 `linkId` 进入可视窗口时，在两枚音符之间实时绘制柔和弯曲的鎏金-樱粉双色能量弦线，让玩家余光即可秒读双区协同拍点。

---

## 2. 判定爆发反馈、Fever 满开演出与丝滑场景转场 (`src/effects/particle_system.*`, `src/scene/scene_manager.*`)

### 2.1 分级判定光效与 Fever 满开舞台氛围
- 细化 `Perfect / Great / Good / Miss` 视觉辨识度：`Perfect` 触发金色十字星芒 (`starburst.png`) + 涟漪扩散环 (`ring_ripple.png`)；达成 `50 / 100 / 200` 整百连击里程碑时从舞台中心掠过一缕轻盈极光波纹（`low_distraction` 开启时自动静默关闭边缘氛围光效，绝不遮挡读谱）；
- BGA 背景视频/插画层升级暗角呼吸压暗遮罩（Background Dim 平滑过渡），确保高亮度 MV 背景下双区音符依然拥有极高对比度。

### 2.2 `SceneManager` 月影琉璃帷幕转场与实时皮肤预览窗
- 升级 `SceneManager` 场景切换动画：在默认淡入淡出基础上支持 `0.26s` 丝滑非阻塞「斜向流光百叶 / 夜樱光幕」过渡曲线（遵循 `graphics.reduced_motion` 自动退化为瞬切/轻淡入）；
- 在 `SceneSettings`「视觉与皮肤」分页及 `SceneSelect` 舞台抽屉内嵌 **实时动态双区迷你预览台**：无需进歌即可在 4K 锐度下实时预览当前所选皮肤的 4K 下落音符、鼠标缩圈、滑条丝带与判定跳字动画。

---

## 3. 互斥子智能体文件白名单与门禁验收标准

### 3.1 互斥子智能体文件白名单（Disjoint Subagent Scopes）
1. **Subagent A（`StageVfxProfile` 4K 参数模型与粒子/转场引擎域）**：
   - 独占写入：`src/effects/stage_vfx_profile.h`、`src/effects/stage_vfx_profile.cpp`、`src/effects/particle_system.h`、`src/effects/particle_system.cpp`、`src/scene/scene_manager.h`、`src/scene/scene_manager.cpp`、根 `CMakeLists.txt`。
2. **Subagent B（`SceneGame` 双区 4K 音符、滑条导向与连携弦线渲染域）**：
   - 独占写入：`src/scene/scene_game.h`、`src/scene/scene_game.cpp`、`src/game/approach_visuals.h`、`src/game/approach_visuals.cpp`。
3. **Subagent C（设置中心与选歌抽屉实时动态皮肤预览窗域）**：
   - 独占写入：`src/scene/scene_settings.cpp`、`src/scene/scene_select.cpp`。
4. **Subagent D（`v4.7.0` 舞台视效参数与转场状态机单测域）**：
   - 独占写入：`tests/test_v470_stage_4k_vfx_and_transitions.cpp`、`tests/CMakeLists.txt`。

### 3.2 `test_v470_stage_4k_vfx_and_transitions.cpp` 必测断言
1. **4K 细分与低干扰约束断言**：验证 `StageVfxProfile` 在 `3840×2160` 下的滑条细分数显著高于 `1280×720` 且有严格上限；当 `lowDistraction == true` 或 `reducedMotion == true` 时屏幕边缘晕影强度与相机震动倍率精确归零；
2. **连携弦线贝塞尔采样边界断言**：对任意归一化左轨坐标与右区鼠标坐标生成的连携弧节点，断言全部控制点严格落在 `[0.0f, 1.0f]` 屏幕内；
3. 全量编译单测、`--smoke-test --verify-play` 实机演奏截图核验通过并由 `autopilot_release.py` 发布 `v4.7.0`。
