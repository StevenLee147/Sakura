#pragma once

// scene_game.h — 游戏核心场景

#include "scene.h"
#include "scene_manager.h"
#include "core/renderer.h"
#include "core/resource_manager.h"
#include "game/game_state.h"
#include "game/judge.h"
#include "game/score.h"
#include "game/play_session.h"
#include "game/replay.h"
#include "game/ghost_runner.h"
#include "net/api_client.h"
#include "net/ws_client.h"
#include "effects/particle_system.h"
#include "effects/glow.h"
#include "effects/screen_shake.h"
#include "effects/shader_manager.h"
#include "effects/background.h"
#include "effects/video_renderer.h"

#include <array>
#include <memory>
#include <vector>

namespace sakura::scene
{

// 判定闪现（每次判定在屏幕上短暂显示）
struct JudgeFlash
{
    sakura::game::JudgeResult result = sakura::game::JudgeResult::None;
    float timer       = 0.0f;   // 0.5s 倒计时
    bool  isKeyboard  = true;   // true=键盘区, false=鼠标区
    int   lane        = 0;      // 键盘轨道（isKeyboard=true 时有效）
    float posX        = 0.0f;   // 鼠标区显示位置
    float posY        = 0.0f;
    int   hitErrorMs  = 0;      // 正数=偏早，负数=偏晚
    bool  showHitError = false;
    bool  isSynergy    = false; // 跨区连携 / 樱绽组合技触发
    static constexpr float FLASH_DURATION = 0.5f;
};

// SceneGame — 游戏进行中场景
// 构造时接收 ChartInfo + 难度索引。
// 流程：加载资源 → 倒计时 3-2-1 → 播放音乐 → 音符下落判定 → 结算
class SceneGame final : public Scene
{
public:
    SceneGame(SceneManager& mgr,
              const sakura::game::ChartInfo& chartInfo,
              int difficultyIndex = 0, sakura::game::PlayOptions options = {});

    void OnEnter() override;
    void OnExit()  override;
    void OnUpdate(float dt) override;
    void OnRender(sakura::core::Renderer& renderer) override;
    void OnEvent(const SDL_Event& event) override;
    const sakura::game::PlaySession& Session() const { return m_session; }
    const sakura::game::GameState& State() const { return m_gameState; }

private:
    SceneManager& m_manager;

    // 游戏核心系统
    sakura::game::GameState        m_gameState;
    sakura::game::PlaySession m_session;
    sakura::game::PlayOptions m_options;
    sakura::game::GhostRunner m_ghostRunner;
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
    float m_arenaSyncTimer = 0.0f;
    std::vector<sakura::net::ArenaPlayerState> m_arenaPlayers;
    struct ArenaHudTrackEntry
    {
        std::string key;
        float       visualSlot   = 0.0f;
        float       targetSlot   = 0.0f;
        float       displayScore = 0.0f;
        int         targetScore  = 0;
        int         lastRank     = 0;
        float       rankFlash    = 0.0f;
    };
    std::vector<ArenaHudTrackEntry> m_arenaHudAnim;
    std::vector<sakura::net::ArenaPlayerState> BuildLiveArenaStandings() const;
    std::optional<sakura::game::Replay> m_replay;
    size_t m_replayCursor = 0;
    int m_inputLagMs = 0;
    bool m_finishing = false;
    float m_pointerScaleX = 1, m_pointerScaleY = 1;
    struct CursorPoint { float x, y, age; };
    std::vector<CursorPoint> m_cursorTrail;
    float m_trailSample = 0;
    std::array<float, sakura::game::kTotalKeyboardLanes> m_lanePulse{};
    float m_noteSpeed = 5.0f;
    int m_approachMs = 1000;
    void Pause();
    void Retry();

    // 初始化参数（OnEnter 时传给 GameState::Start）
    sakura::game::ChartInfo m_chartInfo;
    int                     m_difficultyIndex;

    // Hold/Slider 活跃状态

    // 判定闪现与命中瞬态冲击波
    std::vector<JudgeFlash> m_judgeFlashes;
    struct HitShockwave
    {
        float x          = 0.0f;
        float y          = 0.0f;
        float timer      = 0.0f;
        float maxTime    = 0.24f;
        sakura::core::Color color{};
        bool  isKeyboard = true;
        int   lane       = 0;
        bool  isSynergy  = false;
    };
    std::vector<HitShockwave> m_hitShockwaves;
    sakura::game::RetryTapTracker m_retryTracker{ 3, 1.5f };

    // 字体
    sakura::core::FontHandle m_fontHUD   = sakura::core::INVALID_HANDLE;
    sakura::core::FontHandle m_fontSmall = sakura::core::INVALID_HANDLE;

    // 按键 → 轨道 映射（默认 A/S/D/F + Space 樱枝横梁）
    static constexpr int LANE_COUNT = 4;
    static constexpr int KEY_BIND_COUNT = sakura::game::kTotalKeyboardLanes;
    std::array<SDL_Scancode, KEY_BIND_COUNT> m_laneKeys = {
        SDL_SCANCODE_A, SDL_SCANCODE_S,
        SDL_SCANCODE_D, SDL_SCANCODE_F,
        SDL_SCANCODE_SPACE
    };

    // ── 布局常量（归一化） ────────────────────────────────────────────────────
    static constexpr float TRACK_X      = 0.05f;
    static constexpr float TRACK_W      = 0.35f;
    static constexpr float LANE_W       = TRACK_W / LANE_COUNT;   // 0.0875
    static constexpr float JUDGE_LINE_Y = 0.85f;
    static constexpr float MOUSE_X      = 0.45f;
    static constexpr float MOUSE_Y      = 0.16f;
    static constexpr float MOUSE_W      = 0.50f;
    static constexpr float MOUSE_H      = 0.66f;

    // 音符渲染参数
    static constexpr float NOTE_H        = 0.022f;  // Tap 音符高度
    static constexpr float BASE_APPROACH_RANGE = 2000.0f;  // ms, 屏幕高度跨度

    // ── 视觉特效 ─────────────────────────────────────────────────────────────
    sakura::effects::ParticleSystem m_particles;  // 判定爆发 + 里程碑粒子
    float m_judgePulsePhase = 0.0f;               // 判定线脉冲相位
    float m_chromaTimer     = 0.0f;               // 色差计时（>0=激活）
    float m_comboPopTimer   = 0.0f;               // 连击数字弹跳计时
    float m_stagePetalAccum = 0.0f;               // 舞台花瓣爆发累积器 (Chart v4)
    int   m_lastCheckedCombo = 0;                 // 上帧连击数（用于里程碑检测）
    int   m_lastFeverCount   = 0;
    bool  m_fcMilestoneTriggered = false;         // 本局 Full Combo 里程碑音是否已触发
    float m_prevSliderNormX      = 0.5f;          // 上帧滑条追踪归一化 X
    float m_prevSliderNormY      = 0.5f;          // 上帧滑条追踪归一化 Y
    bool  m_wasSliderTracking    = false;         // 上帧是否处于滑条追踪状态

    // 轨道按键状态（用于轨道按下发光效果）
    std::array<bool, KEY_BIND_COUNT> m_lanePressed = {};

    // ── 背景渲染 ─────────────────────────────────────────────────────────────
    sakura::effects::VideoRenderer      m_videoRenderer; // 原生硬件解码动态视频舞台
    sakura::effects::BackgroundRenderer m_bgRenderer;   // 图片背景
    sakura::effects::DefaultBackground  m_defaultBg;    // 默认渐变背景
    bool m_useDefaultBg = true;                         // 是否使用默认背景

    // ── 内部方法 ──────────────────────────────────────────────────────────────

    // 计算键盘音符的渲染 Y（判定线=0.85，向上为正方向）
    float CalcNoteRenderY(int noteTimeMs, int currentTimeMs, float svSpeed) const;

    // 计算鼠标音符的接近圈缩放倍率（2.5~1.0）
    float CalcApproachScale(int noteTimeMs, int currentTimeMs) const;

    // 获取轨道 X 坐标（左边缘）
    float GetLaneX(int lane) const { return lane == sakura::game::kThumbLaneIndex ? TRACK_X : (TRACK_X + lane * LANE_W); }
    const char* ModifierBadgeLabel(int requireLane) const;

    // 响应按键判定
    void HandleKeyPress(SDL_Scancode key);

    // 响应鼠标点击判定
    void HandleMouseClick(float normX, float normY, bool rightButton = false);

    // 事件阶段直接采样音频播放头，避免使用上一帧的游戏时钟
    int GetInputTimeMs() const;

    // 更新滑条连续跟随循环音
    void UpdateSliderAudioLoop(float dt, int currentTimeMs);

    // 添加判定闪现
    void AddJudgeFlash(sakura::game::JudgeResult r, bool isKb, int lane = 0,
                       float px = 0.f, float py = 0.f,
                       int hitErrorMs = 0, bool showHitError = false,
                       bool isSynergy = false,
                       sakura::game::HitEventKind noteKind = sakura::game::HitEventKind::Tap);

    // 渲染各部分
    void RenderBackground(sakura::core::Renderer& renderer);
    void RenderTrack(sakura::core::Renderer& renderer);
    void RenderKeyboardNotes(sakura::core::Renderer& renderer);
    void RenderMouseNotes(sakura::core::Renderer& renderer);
    void RenderHUD(sakura::core::Renderer& renderer);
    void RenderCountdown(sakura::core::Renderer& renderer);
    void RenderJudgeFlashes(sakura::core::Renderer& renderer);

    // 判定结果文字和颜色
    static const char*              JudgeResultText(sakura::game::JudgeResult r);
    static sakura::core::Color      JudgeResultColor(sakura::game::JudgeResult r);
};

} // namespace sakura::scene
