// scene_game.cpp — 游戏核心场景实现

#include "scene_game.h"
#include "scene_arena.h"
#include "scene_course.h"
#include "scene_select.h"
#include "scene_pause.h"
#include "scene_result.h"
#include "game/course.h"
#include "game/chart_loader.h"
#include "game/achievement_manager.h"
#include "data/database.h"
#include "net/api_client.h"
#include "core/input.h"
#include "core/config.h"
#include "core/paths.h"
#include "ui/toast.h"
#include "ui/visual_style.h"
#include "game/chart_utils.h"
#include "core/skin_manager.h"
#include "core/theme.h"
#include "audio/audio_visualizer.h"
#include "game/approach_visuals.h"
#include "utils/logger.h"
#include "utils/easing.h"
#include "audio/audio_manager.h"
#include "effects/particle_system.h"
#include "effects/glow.h"
#include "effects/screen_shake.h"
#include "effects/shader_manager.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <iomanip>

namespace sakura::scene
{

namespace
{

sakura::core::Color ToCoreColor(const sakura::game::GuidanceColor& color)
{
    return { color.r, color.g, color.b, color.a };
}

sakura::core::Color ToCoreColor(const sakura::core::SkinColor& color)
{
    return { color.r, color.g, color.b, color.a };
}

sakura::core::Color ToCoreColor(const sakura::core::SkinColor& color, uint8_t alpha)
{
    return { color.r, color.g, color.b, alpha };
}

sakura::core::Color ScaleSkinAlpha(const sakura::core::SkinColor& color, float alphaScale)
{
    return {
        color.r,
        color.g,
        color.b,
        static_cast<uint8_t>(std::clamp(static_cast<float>(color.a) * alphaScale, 0.0f, 255.0f))
    };
}

sakura::core::Color LerpSkinColor(const sakura::core::SkinColor& a,
                                  const sakura::core::SkinColor& b,
                                  float t,
                                  uint8_t alpha)
{
    const float clamped = std::clamp(t, 0.0f, 1.0f);
    const auto lerpCh = [clamped](uint8_t c0, uint8_t c1) -> uint8_t {
        return static_cast<uint8_t>(std::clamp(
            std::round(static_cast<float>(c0) + (static_cast<float>(c1) - static_cast<float>(c0)) * clamped),
            0.0f, 255.0f));
    };
    return { lerpCh(a.r, b.r), lerpCh(a.g, b.g), lerpCh(a.b, b.b), alpha };
}

const char* GradeToArenaString(sakura::game::Grade grade)
{
    switch (grade)
    {
    case sakura::game::Grade::SS: return "SS";
    case sakura::game::Grade::S:  return "S";
    case sakura::game::Grade::A:  return "A";
    case sakura::game::Grade::B:  return "B";
    case sakura::game::Grade::C:  return "C";
    default:                      return "D";
    }
}

bool ContainsNormRect(const sakura::core::NormRect& rect, float x, float y) noexcept
{
    return x >= rect.x && x <= (rect.x + rect.width) &&
           y >= rect.y && y <= (rect.y + rect.height);
}

std::string FormatClockMmSs(int timeMs, bool showTenths)
{
    const int clampedMs = std::max(0, timeMs);
    const int totalSec  = clampedMs / 1000;
    const int mins      = totalSec / 60;
    const int secs      = totalSec % 60;
    char buf[32]{};
    if (showTenths)
    {
        const int centis = (clampedMs % 1000) / 10;
        std::snprintf(buf, sizeof(buf), "%d:%02d.%02d", mins, secs, centis);
    }
    else
    {
        std::snprintf(buf, sizeof(buf), "%d:%02d", mins, secs);
    }
    return std::string(buf);
}

sakura::core::Color LerpCoreColor(const sakura::core::Color& a,
                                  const sakura::core::Color& b,
                                  float t)
{
    const float clamped = std::clamp(t, 0.0f, 1.0f);
    const auto ch = [clamped](uint8_t c0, uint8_t c1) -> uint8_t {
        return static_cast<uint8_t>(std::clamp(
            std::round(static_cast<float>(c0) + (static_cast<float>(c1) - static_cast<float>(c0)) * clamped),
            0.0f, 255.0f));
    };
    return { ch(a.r, b.r), ch(a.g, b.g), ch(a.b, b.b), ch(a.a, b.a) };
}

void SampleCatmullRomPolyline(const sakura::core::NormPoint* ctrlPts,
                              int count,
                              int subdivisionsPerSegment,
                              std::vector<sakura::core::NormPoint>& outSamples)
{
    outSamples.clear();
    if (!ctrlPts || count < 2) return;
    if (count == 2)
    {
        outSamples.push_back(ctrlPts[0]);
        outSamples.push_back(ctrlPts[1]);
        return;
    }
    const int subs = std::clamp(subdivisionsPerSegment, 2, 24);
    outSamples.reserve(static_cast<std::size_t>((count - 1) * subs + 1));
    const auto catmull = [](float p0, float p1, float p2, float p3, float u) noexcept -> float {
        const float u2 = u * u;
        const float u3 = u2 * u;
        return 0.5f * ((2.0f * p1)
                     + (-p0 + p2) * u
                     + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * u2
                     + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * u3);
    };
    for (int seg = 0; seg < count - 1; ++seg)
    {
        const sakura::core::NormPoint p1 = ctrlPts[seg];
        const sakura::core::NormPoint p2 = ctrlPts[seg + 1];
        const sakura::core::NormPoint p0 = (seg > 0)
            ? ctrlPts[seg - 1]
            : sakura::core::NormPoint{ p1.x * 2.0f - p2.x, p1.y * 2.0f - p2.y };
        const sakura::core::NormPoint p3 = (seg + 2 < count)
            ? ctrlPts[seg + 2]
            : sakura::core::NormPoint{ p2.x * 2.0f - p1.x, p2.y * 2.0f - p1.y };
        const int limit = (seg == count - 2) ? subs : (subs - 1);
        for (int s = 0; s <= limit; ++s)
        {
            const float localU = static_cast<float>(s) / static_cast<float>(subs);
            outSamples.push_back({
                catmull(p0.x, p1.x, p2.x, p3.x, localU),
                catmull(p0.y, p1.y, p2.y, p3.y, localU)
            });
        }
    }
}

void DrawWarmSegmentedRing(sakura::core::Renderer& renderer,
                           float cx,
                           float cy,
                           float normRadius,
                           float normThickness,
                           const sakura::game::WarmApproachRingStyle& style,
                           bool drawHalo,
                           float glowScale)
{
    const int sw = renderer.GetScreenWidth();
    const int sh = renderer.GetScreenHeight();
    if (sw <= 0 || sh <= 0 || normRadius <= 0.0005f) return;
    const float fsw = static_cast<float>(sw);
    const float fsh = static_cast<float>(sh);
    const float minDim = static_cast<float>(std::min(sw, sh));
    const float sxAspect = minDim / fsw;
    const float syAspect = minDim / fsh;
    const float pxThick = std::max(1.25f, normThickness * style.thicknessMult * minDim);
    const float halfT = (pxThick * 0.5f) / minDim;
    const float rIn = std::max(0.0f, normRadius - halfT);
    const float rOut = normRadius + halfT;
    const int segs = std::clamp(style.segmentCount, 24, 128);

    if (drawHalo && style.haloColor.a > 2)
    {
        const float haloSpan = (0.0038f + 0.0032f * style.warmth01) * std::max(0.5f, glowScale);
        const sakura::core::Color haloCore = ToCoreColor(style.haloColor);
        renderer.SetBlendMode(sakura::core::BlendMode::Additive);
        renderer.DrawRingGradient(cx, cy, rOut, rOut + haloSpan, haloCore, haloCore.WithAlpha(0), segs);
        if (rIn > haloSpan)
            renderer.DrawRingGradient(cx, cy, rIn - haloSpan * 0.75f, rIn, haloCore.WithAlpha(0), haloCore, segs);
        renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
    }

    constexpr float kTwoPi = 6.2831853071795864769f;
    constexpr float kTopRad = -1.5707963267948966192f;
    for (int seg = 0; seg < segs; ++seg)
    {
        const float u0 = static_cast<float>(seg) / static_cast<float>(segs);
        const float u1 = static_cast<float>(seg + 1) / static_cast<float>(segs);
        const float a0 = kTopRad + u0 * kTwoPi;
        const float a1 = kTopRad + u1 * kTwoPi;
        const float c0 = std::cos(a0), s0 = std::sin(a0);
        const float c1 = std::cos(a1), s1 = std::sin(a1);
        const sakura::core::Color col0 = ToCoreColor(sakura::game::SampleWarmApproachRingColor(style, u0));
        const sakura::core::Color col1 = ToCoreColor(sakura::game::SampleWarmApproachRingColor(style, u1));
        renderer.DrawQuad(
            { cx + c0 * rOut * sxAspect, cy + s0 * rOut * syAspect },
            { cx + c1 * rOut * sxAspect, cy + s1 * rOut * syAspect },
            { cx + c1 * rIn  * sxAspect, cy + s1 * rIn  * syAspect },
            { cx + c0 * rIn  * sxAspect, cy + s0 * rIn  * syAspect },
            col0, col1, col1, col0);
    }
}

}

std::vector<sakura::net::ArenaPlayerState> SceneGame::BuildLiveArenaStandings() const
{
    const auto currentUser = sakura::net::APIClient::GetInstance().GetCurrentUser();
    const auto& sc         = m_session.Score();
    std::vector<sakura::net::ArenaPlayerState> standings = m_arenaPlayers;

    bool foundSelf = false;
    for (auto& p : standings)
    {
        const bool isSelf = (!currentUser.id.empty() && p.userId == currentUser.id) ||
            (currentUser.id.empty() && !currentUser.username.empty() && p.username == currentUser.username);
        if (isSelf)
        {
            foundSelf   = true;
            p.score     = sc.GetScore();
            p.accuracy  = sc.GetAccuracy();
            p.combo     = sc.GetCombo();
            p.maxCombo  = std::max(p.maxCombo, sc.GetMaxCombo());
            p.grade     = GradeToArenaString(sc.GetGrade());
            p.connected = true;
            break;
        }
    }

    if (!foundSelf)
    {
        sakura::net::ArenaPlayerState selfState;
        selfState.userId    = currentUser.id;
        selfState.username  = currentUser.username.empty() ? "Player" : currentUser.username;
        selfState.danBadge  = currentUser.danBadge;
        selfState.score     = sc.GetScore();
        selfState.accuracy  = sc.GetAccuracy();
        selfState.combo     = sc.GetCombo();
        selfState.maxCombo  = sc.GetMaxCombo();
        selfState.grade     = GradeToArenaString(sc.GetGrade());
        selfState.connected = true;
        standings.push_back(std::move(selfState));
    }

    std::stable_sort(standings.begin(), standings.end(),
        [](const sakura::net::ArenaPlayerState& a, const sakura::net::ArenaPlayerState& b)
        {
            if (a.finished && b.finished && a.placement > 0 && b.placement > 0 && a.placement != b.placement)
                return a.placement < b.placement;
            if (a.score != b.score)
                return a.score > b.score;
            if (std::abs(a.accuracy - b.accuracy) > 0.001f)
                return a.accuracy > b.accuracy;
            return a.maxCombo > b.maxCombo;
        });

    return standings;
}
// ── 构造 ──────────────────────────────────────────────────────────────────────

SceneGame::SceneGame(SceneManager& mgr,
                     const sakura::game::ChartInfo& chartInfo,
                     int difficultyIndex, sakura::game::PlayOptions options)
    : m_manager(mgr)
    , m_chartInfo(chartInfo)
    , m_options(std::move(options))
    , m_difficultyIndex(difficultyIndex)
{
}

// ── OnEnter ───────────────────────────────────────────────────────────────────

void SceneGame::OnEnter()
{
    LOG_INFO("[SceneGame] 开始游戏: {} [diff={}]",
             m_chartInfo.title, m_difficultyIndex);

    *m_alive = true;
    m_arenaSyncTimer = 0.0f;
    m_arenaPlayers.clear();
    m_arenaHudAnim.clear();
    m_ghostRunner.Reset();

    auto& rm = sakura::core::ResourceManager::GetInstance();
    m_fontHUD   = rm.GetDefaultFontHandle();
    m_fontSmall = rm.GetDefaultFontHandle();

    sakura::core::SkinManager::GetInstance().ScanSkins();
    sakura::core::SkinManager::GetInstance().LoadActiveFromConfig();
    sakura::audio::AudioManager::GetInstance().LoadHitsoundSet(
        sakura::core::Config::GetInstance().Get<std::string>(
            "audio.hitsound", sakura::core::SkinManager::GetInstance().GetActiveSkin().hitsoundSet));

    // 背景系统初始化（优先谱面背景，其次使用封面高斯模糊背景）
    {
        auto& cfg = sakura::core::Config::GetInstance();
        float bgDim = cfg.Get("gameplay.background_dim", 0.75f);
        m_useDefaultBg = true;
        const std::string artFile = !m_chartInfo.backgroundFile.empty()
            ? m_chartInfo.backgroundFile
            : m_chartInfo.coverFile;
        if (!artFile.empty())
        {
            std::string bgPath = m_chartInfo.folderPath + "/" + artFile;
            if (m_bgRenderer.LoadImage(bgPath))
            {
                const bool fromCover = m_chartInfo.backgroundFile.empty();
                m_bgRenderer.SetDimming(0.0f);
                m_bgRenderer.SetBlurEnabled(cfg.Get<bool>("graphics.background_blur", true));
                m_bgRenderer.SetBlurStrength(fromCover ? 0.80f : -1.0f);
                m_useDefaultBg = false;
            }
        }
        if (m_useDefaultBg)
        {
            m_defaultBg.Initialize(bgDim * 0.5f);
        }
        const bool bgaEnabled = cfg.Get<bool>("visual.bga_enabled", true);
        if (!m_chartInfo.videoFile.empty() && bgaEnabled)
        {
            m_videoRenderer.Open(m_chartInfo.folderPath + "/" + m_chartInfo.videoFile, true);
        }
        else
        {
            m_videoRenderer.Close();
            sakura::effects::VideoDecoder::PublishGlobalStageMode(
                bgaEnabled ? sakura::effects::VideoStageMode::Fallback : sakura::effects::VideoStageMode::Disabled);
        }
    }

    // 从 Config 读取键位绑定（含第 5 键樱枝横梁）
    {
        auto& cfg = sakura::core::Config::GetInstance();
        m_laneKeys[0] = static_cast<SDL_Scancode>(
            cfg.Get<int>("input.key_lane_0", SDL_SCANCODE_A));
        m_laneKeys[1] = static_cast<SDL_Scancode>(
            cfg.Get<int>("input.key_lane_1", SDL_SCANCODE_S));
        m_laneKeys[2] = static_cast<SDL_Scancode>(
            cfg.Get<int>("input.key_lane_2", SDL_SCANCODE_D));
        m_laneKeys[3] = static_cast<SDL_Scancode>(
            cfg.Get<int>("input.key_lane_3", SDL_SCANCODE_F));
        m_laneKeys[4] = static_cast<SDL_Scancode>(
            cfg.Get<int>(std::string(sakura::core::ConfigKeys::kKeyThumb), SDL_SCANCODE_SPACE));
    }

    auto& cfg = sakura::core::Config::GetInstance();
    m_noteSpeed = cfg.Get<float>("gameplay.note_speed", 5.0f);
    m_approachMs = cfg.Get<int>("gameplay.mouse_approach_ms", 1000);
    m_finishing = false;
    m_replayCursor = 0;
    m_replayTheater.reset();
    m_theaterPaused = false;
    m_theaterScrubbing = false;
    m_theaterWasPausedBeforeScrub = false;
    m_theaterSpeed = 1.0f;
    m_showInputOverlay = (m_options.mode == sakura::game::PlayMode::Replay);
    m_prevLiveLanes.fill(false);
    for (auto& pressTimes : m_liveLanePressTimesMs)
        pressTimes.clear();
    m_baseChartHash.clear();
    m_randomSeedAutoGenerated = false;
    m_hasPb = false;
    m_pbAccuracy = 0.0f;
    m_pbScore = 0;
    if (m_options.mode == sakura::game::PlayMode::Replay)
    {
        m_replay = sakura::game::Replay::Load(m_options.replayFile);
        if (m_replay)
        {
            if (!std::is_sorted(m_replay->inputs.begin(), m_replay->inputs.end(),
                    [](const sakura::game::SessionInput& a, const sakura::game::SessionInput& b) { return a.time < b.time; }))
            {
                std::stable_sort(m_replay->inputs.begin(), m_replay->inputs.end(),
                    [](const sakura::game::SessionInput& a, const sakura::game::SessionInput& b) { return a.time < b.time; });
            }
            m_options.rate     = m_replay->rate;
            m_options.startMs  = m_replay->startMs;
            m_options.modFlags = m_replay->modFlags;
            m_options.modSeed  = m_replay->modSeed;
        }
    }
    if (!m_gameState.Start(m_chartInfo, m_difficultyIndex, m_options))
    {
        sakura::ui::ToastManager::Instance().Show(m_gameState.GetError(), sakura::ui::ToastType::Error, 6.0f);
        if(m_options.returnToEditor){m_manager.PopScene();return;}
        m_manager.SwitchScene(std::make_unique<SceneSelect>(m_manager), TransitionType::Fade, 0.2f);
        return;
    }
    m_baseChartHash = sakura::game::Replay::Hash(m_gameState.GetChartData(), m_chartInfo.offset);
    if (m_options.mode == sakura::game::PlayMode::Replay && (!m_replay ||
        m_replay->chartId != m_chartInfo.id || m_replay->difficulty != m_difficultyIndex ||
        m_replay->chartHash != m_baseChartHash))
    {
        sakura::ui::ToastManager::Instance().Show("回放损坏或谱面已变更，无法播放", sakura::ui::ToastType::Error);
        m_manager.SwitchScene(std::make_unique<SceneSelect>(m_manager), TransitionType::Fade, 0.2f);
        return;
    }
    m_options = m_gameState.GetOptions();
    if (m_options.mode == sakura::game::PlayMode::Replay && m_replay)
    {
        m_options.modFlags = m_replay->modFlags;
        m_options.modSeed  = m_replay->modSeed;
    }
    m_options.modFlags = sakura::game::SanitizeModFlags(
        m_options.modFlags, m_options.mode != sakura::game::PlayMode::Replay && m_options.isSeasonMatch);
    if (sakura::game::HasMod(m_options.modFlags, sakura::game::ModFlags::Random) && m_options.modSeed == 0)
    {
        m_randomSeedAutoGenerated = (m_options.mode != sakura::game::PlayMode::Replay);
        m_options.modSeed = sakura::game::EnsureNonZeroModSeed(0u, SDL_GetTicksNS());
    }
    else if (!sakura::game::HasMod(m_options.modFlags, sakura::game::ModFlags::Random) &&
             m_options.mode != sakura::game::PlayMode::Replay)
    {
        m_options.modSeed = 0;
    }

    if (m_difficultyIndex >= 0 && m_difficultyIndex < static_cast<int>(m_chartInfo.difficulties.size()))
    {
        const auto& diffName = m_chartInfo.difficulties[static_cast<std::size_t>(m_difficultyIndex)].name;
        if (const auto pb = sakura::data::Database::GetInstance().GetBestScore(m_chartInfo.id, diffName, m_baseChartHash))
        {
            m_hasPb      = true;
            m_pbAccuracy = pb->accuracy;
            m_pbScore    = pb->score;
        }
    }

    std::optional<sakura::game::ChartData> unmodifiedBaseChart;
    if ((m_options.mode == sakura::game::PlayMode::Replay && m_replay) ||
        (m_options.ghostMode != sakura::game::GhostMode::Off && !m_options.ghostReplayFile.empty() && m_options.modFlags != 0))
    {
        unmodifiedBaseChart = m_gameState.GetChartData();
    }
    if (m_options.modFlags != 0)
    {
        sakura::game::ApplyModsToChart(m_gameState.GetChartData(), m_options.modFlags, m_options.modSeed);
    }
    if (m_options.mode == sakura::game::PlayMode::Replay && m_replay)
    {
        m_theaterSpeed  = m_options.rate;
        m_replayTheater = std::make_unique<sakura::game::ReplayTheater>();
        m_replayTheater->Initialize(
            unmodifiedBaseChart ? *unmodifiedBaseChart : m_gameState.GetChartData(),
            *m_replay,
            m_options.endMs);
    }
    m_session.Initialize(m_gameState.GetChartData(), m_options.mode == sakura::game::PlayMode::AutoPlay,
        m_options.startMs, m_options.endMs);
    m_session.SetMods(m_options.modFlags, m_options.modSeed);
    int viewW=1600, viewH=900; if(auto* window=SDL_GetKeyboardFocus()) SDL_GetWindowSize(window,&viewW,&viewH);
    const float edge=std::min(viewW*MOUSE_W,viewH*MOUSE_H);
    m_pointerScaleX=viewW*MOUSE_W/edge; m_pointerScaleY=viewH*MOUSE_H/edge;
    if(m_replay){m_pointerScaleX=m_replay->pointerScaleX;m_pointerScaleY=m_replay->pointerScaleY;}
    m_session.SetPointerScale(m_pointerScaleX,m_pointerScaleY);
    if(!m_replay)m_session.Submit({-10000,sakura::game::InputKind::PointerScale,0,m_pointerScaleX,m_pointerScaleY});
    if(m_session.Total()==0){sakura::ui::ToastManager::Instance().Show("这个练习区间内没有完整音符",sakura::ui::ToastType::Warning);m_manager.SwitchScene(std::make_unique<SceneSelect>(m_manager));return;}
    if (m_options.ghostMode != sakura::game::GhostMode::Off && !m_options.ghostReplayFile.empty())
    {
        m_ghostRunner.InitializeFromFile(
            unmodifiedBaseChart ? *unmodifiedBaseChart : m_gameState.GetChartData(),
            m_options.ghostReplayFile, m_options.ghostRivalName);
    }
    m_session.SetOnJudge([this](const sakura::game::JudgmentEvent& event)
    {
        if(event.keyboard && event.lane >= 0 && event.lane < KEY_BIND_COUNT) m_lanePulse[event.lane]=1.0f;
        AddJudgeFlash(event.result, event.keyboard, event.lane,
            MOUSE_X + event.x * MOUSE_W, MOUSE_Y + event.y * MOUSE_H, event.error, event.timed, event.synergy, event.noteKind);
    });
    m_judgeFlashes.clear();
    m_cursorTrail.clear();

    // ── 特效初始化 ────────────────────────────────────────────────────────────
    m_particles.Clear();
    m_judgePulsePhase = 0.0f;
    m_chromaTimer     = 0.0f;
    m_comboPopTimer   = 0.0f;
    m_stagePetalAccum = 0.0f;
    m_lastCheckedCombo = 0;
    m_lastFeverCount   = 0;
    m_fcMilestoneTriggered = false;
    m_prevSliderNormX      = 0.5f;
    m_prevSliderNormY      = 0.5f;
    m_wasSliderTracking    = false;
    m_lanePulse.fill(0.0f);
    m_lanePressed.fill(false);
    RefreshStageVfxProfile(viewW, viewH);

    if (m_options.isArenaMatch && !m_options.arenaRoomCode.empty())
    {
        auto& api = sakura::net::APIClient::GetInstance();
        api.EnsureWebSocketConnectedAsync();
        api.SubscribeArenaRoom(
            m_options.arenaRoomCode,
            [this, alive = m_alive](const sakura::net::ArenaRealtimeEvent& ev)
            {
                if (!*alive) return;
                if (!ev.room.players.empty())
                {
                    m_arenaPlayers = ev.room.players;
                }
            });
    }
}

// ── OnExit ─────────────────────────────────────────────────────────────────────

void SceneGame::OnExit()
{
    LOG_INFO("[SceneGame] 退出游戏场景");
    *m_alive = false;
    m_wasSliderTracking = false;
    if (m_options.isArenaMatch && !m_options.arenaRoomCode.empty())
    {
        sakura::net::APIClient::GetInstance().UnsubscribeArenaRoom(m_options.arenaRoomCode);
    }
    sakura::audio::AudioManager::GetInstance().StopSliderLoopImmediate();
    sakura::audio::AudioManager::GetInstance().StopMusic();
    m_theaterScrubbing = false;
    m_theaterPaused = false;
    m_replayTheater.reset();
    m_judgeFlashes.clear();
    m_particles.Clear();
    m_videoRenderer.Close();
    m_bgRenderer.UnloadImage();
    sakura::audio::AudioClockSync::PublishGlobalDiagnostics(0.0, sakura::audio::ClockSyncMode::Idle);
    sakura::audio::AudioManager::GetInstance().SetPlaybackSpeed(1.0f);
}

void SceneGame::RefreshStageVfxProfile(int renderWidth, int renderHeight)
{
    const auto& cfg = sakura::core::Config::GetInstance();
    m_lastRenderWidth  = std::max(1, renderWidth);
    m_lastRenderHeight = std::max(1, renderHeight);

    sakura::effects::StageVfxInputs vfxInputs{};
    vfxInputs.renderWidth    = m_lastRenderWidth;
    vfxInputs.renderHeight   = m_lastRenderHeight;
    vfxInputs.combo          = m_session.Score().GetCombo();
    vfxInputs.feverActive    = m_session.Score().IsFeverActive();
    vfxInputs.reducedMotion  = cfg.Get<bool>("graphics.reduced_motion", false);
    vfxInputs.lowDistraction = cfg.Get<bool>("gameplay.low_distraction", false);
    m_stageVfx               = sakura::effects::ComputeStageVfxProfile(vfxInputs);
}

// ── CalcNoteRenderY ───────────────────────────────────────────────────────────

float SceneGame::CalcNoteRenderY(int noteTimeMs, int currentTimeMs,
                                  float svSpeed) const
{
    (void)svSpeed;
    const float distance = sakura::game::ScrollDistance(m_gameState.GetChartData(), currentTimeMs, noteTimeMs);
    return JUDGE_LINE_Y - distance * m_noteSpeed * JUDGE_LINE_Y / BASE_APPROACH_RANGE;
}

// ── CalcApproachScale ─────────────────────────────────────────────────────────

float SceneGame::CalcApproachScale(int noteTimeMs, int currentTimeMs) const
{
    float dtMs  = static_cast<float>(noteTimeMs - currentTimeMs);
    float t     = std::max(0.0f, std::min(1.0f, dtMs / static_cast<float>(m_approachMs)));
    return 1.0f + 1.5f * t;   // 2.5 → 1.0
}

int SceneGame::GetInputTimeMs() const
{
    auto& audio = sakura::audio::AudioManager::GetInstance();
    if (!m_gameState.IsPlaying() || !audio.IsPlaying())
        return m_gameState.GetCurrentTime();

    const int globalOffset = sakura::core::Config::GetInstance().Get<int>(
        std::string(sakura::core::ConfigKeys::kAudioOffset), 0);
    return static_cast<int>(audio.GetMusicPosition() * 1000.0)
        - m_chartInfo.offset - globalOffset - m_inputLagMs;
}

const char* SceneGame::ModifierBadgeLabel(int requireLane) const
{
    if (requireLane >= 0 && requireLane < KEY_BIND_COUNT)
        return SDL_GetScancodeName(m_laneKeys[requireLane]);
    if (requireLane == sakura::game::kSynergyRightClick)
        return "RMB";
    return "";
}

// ── HandleKeyPress ────────────────────────────────────────────────────────────

void SceneGame::HandleKeyPress(SDL_Scancode key)
{
    if (!m_gameState.IsPlaying() || m_options.mode == sakura::game::PlayMode::AutoPlay ||
        m_options.mode == sakura::game::PlayMode::Replay) return;
    for (int lane = 0; lane < KEY_BIND_COUNT; ++lane)
        if (m_laneKeys[lane] == key)
            m_session.Submit({GetInputTimeMs(), sakura::game::InputKind::LaneDown, lane});
}

void SceneGame::HandleMouseClick(float normX, float normY, bool rightButton)
{
    if (!m_gameState.IsPlaying() || m_options.mode == sakura::game::PlayMode::AutoPlay ||
        m_options.mode == sakura::game::PlayMode::Replay) return;
    const auto kind = rightButton ? sakura::game::InputKind::RightMouseDown : sakura::game::InputKind::MouseDown;
    m_session.Submit({GetInputTimeMs(), kind, 0,
        (normX - MOUSE_X) / MOUSE_W, (normY - MOUSE_Y) / MOUSE_H});
}

// ── AddJudgeFlash ─────────────────────────────────────────────────────────────

void SceneGame::AddJudgeFlash(sakura::game::JudgeResult r, bool isKb,
                               int lane, float px, float py,
                               int hitErrorMs, bool showHitError,
                               bool isSynergy,
                               sakura::game::HitEventKind noteKind)
{
    if (m_options.isCourseMode && sakura::game::CourseSession::GetInstance().IsActive() &&
        r != sakura::game::JudgeResult::None)
    {
        sakura::game::CourseSession::GetInstance().Gauge().OnJudge(r);
    }

    JudgeFlash flash;
    flash.result   = r;
    flash.timer    = JudgeFlash::FLASH_DURATION;
    flash.isKeyboard = isKb;
    flash.lane     = lane;
    flash.posX     = px;
    flash.posY     = py;
    flash.hitErrorMs = hitErrorMs;
    flash.showHitError = showHitError;
    flash.isSynergy  = isSynergy;
    m_judgeFlashes.push_back(flash);

    // ── 粒子特效：根据判定结果发射对应颜色粒子 ────────────────────────────────
    sakura::core::Color judgeColor = JudgeResultColor(r);

    float emitX, emitY;
    if (isKb)
    {
        emitX = (lane == sakura::game::kThumbLaneIndex)
            ? (TRACK_X + TRACK_W * 0.5f)
            : (GetLaneX(lane) + LANE_W * 0.5f);
        emitY = JUDGE_LINE_Y;
    }
    else
    {
        emitX = px;
        emitY = py;
    }

    const int particleBudget = std::max(0, m_stageVfx.maxActiveParticles - m_particles.GetActiveCount());
    const float shakeScale = std::max(0.0f, m_stageVfx.cameraShakeScale);
    if (r == sakura::game::JudgeResult::Miss)
    {
        if (shakeScale > 0.001f)
            sakura::effects::ScreenShake::GetInstance().Trigger(0.003f * shakeScale, 0.15f, 8.0f);
        const int missSparks = std::min(6, particleBudget);
        if (missSparks > 0)
        {
            m_particles.Emit(emitX, emitY, missSparks,
                sakura::effects::ParticlePresets::JudgeSpark({ 229, 115, 115, 200 }));
        }
    }
    else
    {
        if (isKb && lane >= 0 && lane < KEY_BIND_COUNT)
            m_lanePulse[lane] = 1.0f;

        const sakura::core::Color burstCol = isSynergy
            ? sakura::core::Color{ 255, 224, 156, 255 }
            : judgeColor;
        int remaining = particleBudget;
        const int burstCnt = std::min(isSynergy ? 36 : 24, remaining);
        if (burstCnt > 0)
        {
            m_particles.Emit(emitX, emitY, burstCnt,
                sakura::effects::ParticlePresets::HitBurst(burstCol));
            remaining -= burstCnt;
        }
        if (remaining > 0)
        {
            m_particles.Emit(emitX, emitY, 1,
                sakura::effects::ParticlePresets::ShockwaveRipple(
                    burstCol, isKb ? 0.022f : 0.028f, (isSynergy ? 3.8f : 2.9f) * m_stageVfx.glowRadiusScale));
            --remaining;
        }
        if (r == sakura::game::JudgeResult::Perfect || isSynergy)
        {
            const int sparkCnt = std::min(isSynergy ? 10 : 6, remaining);
            if (sparkCnt > 0)
            {
                m_particles.Emit(emitX, emitY, sparkCnt,
                    sakura::effects::ParticlePresets::ClickSpark());
            }
            if (shakeScale > 0.001f &&
                !sakura::core::Config::GetInstance().Get<bool>("graphics.reduced_motion", false))
            {
                sakura::effects::ScreenShake::GetInstance().Trigger(
                    (isSynergy ? 0.0022f : 0.0011f) * shakeScale, 0.055f, 18.0f);
            }
        }
        m_hitShockwaves.push_back({ emitX, emitY, 0.22f, 0.22f, burstCol, isKb, lane, isSynergy });
    }

    // ── 判定音效与断连警示 ────────────────────────────────────────────────────
    if (r == sakura::game::JudgeResult::Miss && m_lastCheckedCombo >= 20)
        sakura::audio::AudioManager::GetInstance().PlayHitsoundSpatial(
            sakura::audio::HitsoundType::ComboBreak, 0.0f);
    else if (r == sakura::game::JudgeResult::Miss || sakura::core::Config::GetInstance().Get<bool>("audio.judgment_sounds", false))
        sakura::audio::AudioManager::GetInstance().PlayJudgeSFX(r);

    // ── 10 类双区分层打击音精准派发 + 双区空间声像定位 (v3.5.0) ──────────────
    if (r != sakura::game::JudgeResult::Miss)
    {
        using sakura::audio::AudioManager;
        using sakura::audio::HitsoundType;
        using sakura::game::HitEventKind;
        HitsoundType hsType = HitsoundType::Tap;
        switch (noteKind)
        {
            case HitEventKind::HoldHead:     hsType = HitsoundType::HoldStart;    break;
            case HitEventKind::HoldTail:     hsType = HitsoundType::HoldEnd;      break;
            case HitEventKind::ThumbTap:     hsType = HitsoundType::ThumbBar;     break;
            case HitEventKind::Circle:       hsType = HitsoundType::Circle;       break;
            case HitEventKind::SliderHead:   hsType = HitsoundType::SliderStart;  break;
            case HitEventKind::SliderTick:   hsType = HitsoundType::SliderTick;   break;
            case HitEventKind::LinkChord:    hsType = HitsoundType::LinkChord;    break;
            case HitEventKind::SynergyBurst: hsType = HitsoundType::SynergyBurst; break;
            case HitEventKind::Tap:
            default:
                hsType = isKb
                    ? (lane == sakura::game::kThumbLaneIndex ? HitsoundType::ThumbBar : HitsoundType::Tap)
                    : HitsoundType::Circle;
                break;
        }

        float pan = 0.0f;
        if (hsType == HitsoundType::ThumbBar ||
            hsType == HitsoundType::LinkChord ||
            hsType == HitsoundType::SynergyBurst ||
            hsType == HitsoundType::FeverTrigger ||
            hsType == HitsoundType::ComboBreak)
        {
            pan = 0.0f;
        }
        else if (isKb && lane >= 0 && lane < 4)
        {
            pan = AudioManager::ComputeKeyboardLanePan(lane);
        }
        else if (!isKb)
        {
            pan = AudioManager::ComputeMouseHitPan(
                std::clamp((px - MOUSE_X) / MOUSE_W, 0.0f, 1.0f));
        }
        AudioManager::GetInstance().PlayHitsoundSpatial(hsType, pan);
    }
}

// ── OnUpdate ──────────────────────────────────────────────────────────────────

void SceneGame::OnUpdate(float dt)
{
    if (m_finishing) return;
    m_retryTracker.Update(dt);
    m_gameState.Update(dt);
    const int now = m_gameState.GetCurrentTime();
    const bool theaterFrozen = m_gameState.IsTheaterPaused();
    if (!theaterFrozen && (m_gameState.IsPlaying() || m_gameState.IsFinished()))
    {
        if (m_gameState.TakeResumed() && m_options.mode != sakura::game::PlayMode::Replay)
            m_session.Submit({now, sakura::game::InputKind::Resume});
        if (m_options.mode == sakura::game::PlayMode::Replay && m_replay)
        {
            while (m_replayCursor < m_replay->inputs.size() && m_replay->inputs[m_replayCursor].time <= now)
                m_session.Submit(m_replay->inputs[m_replayCursor++]);
            if (m_replayTheater && now >= 0)
                m_replayTheater->AdvanceToMs(now);
        }
        else
        {
            const auto mouse = sakura::core::Input::GetMousePosition();
            if(m_options.mode!=sakura::game::PlayMode::AutoPlay) m_session.Submit({now, sakura::game::InputKind::Pointer, 0,
                (mouse.x - MOUSE_X) / MOUSE_W, (mouse.y - MOUSE_Y) / MOUSE_H});
            m_session.Submit({now, sakura::game::InputKind::Tick});

            const auto curLanes = m_session.Lanes();
            for (int lane = 0; lane < KEY_BIND_COUNT; ++lane)
            {
                const auto idx = static_cast<std::size_t>(lane);
                if (curLanes[idx] && !m_prevLiveLanes[idx])
                    m_liveLanePressTimesMs[idx].push_back(std::max(0, now));
                m_prevLiveLanes[idx] = curLanes[idx];
            }
        }
    }
    if (!m_finishing && m_session.IsAborted())
    {
        if (m_session.AbortReason() == sakura::game::SessionAbortReason::AllPerfectTrial &&
            sakura::core::Config::GetInstance().Get<bool>(sakura::core::ConfigKeys::kHudApAutoRetry, false) &&
            m_options.mode == sakura::game::PlayMode::Standard &&
            !m_options.isArenaMatch &&
            !m_options.isCourseMode)
        {
            Retry();
            return;
        }

        m_finishing = true;
        m_wasSliderTracking = false;
        sakura::audio::AudioManager::GetInstance().UpdateSliderLoop(false);
        sakura::audio::AudioManager::GetInstance().StopMusic();

        if (m_options.returnToEditor)
        {
            sakura::ui::ToastManager::Instance().Show("试玩中断 · 严苛模组触发熔断", sakura::ui::ToastType::Warning);
            m_manager.PopScene();
            return;
        }

        const auto& abortDiff = m_chartInfo.difficulties[static_cast<std::size_t>(m_difficultyIndex)];
        auto abortResult = m_session.Score().GetResult(
            m_chartInfo.id, m_chartInfo.title,
            abortDiff.name, m_difficultyIndex, abortDiff.level,
            std::max(0.0, (now - m_options.startMs) / (1000.0 * m_options.rate)));
        abortResult.assisted     = (m_options.mode != sakura::game::PlayMode::Standard);
        abortResult.chartHash    = m_baseChartHash;
        abortResult.playbackRate = m_options.rate;
        abortResult.modFlags     = m_options.modFlags;
        abortResult.modSeed      = m_options.modSeed;
        abortResult.failedByMod  = true;

        if (m_options.isCourseMode && sakura::game::CourseSession::GetInstance().IsActive())
        {
            auto& cs = sakura::game::CourseSession::GetInstance();
            cs.RecordStageResult(abortResult);
            auto rec = cs.BuildFinalRecord();
            sakura::data::Database::GetInstance().SaveCourseRecord(rec);
            cs.Abort();
            sakura::ui::ToastManager::Instance().Show(
                "严苛试炼未完赛 · 段位考核中止", sakura::ui::ToastType::Warning, 3.5f);
            m_manager.SwitchScene(
                std::make_unique<SceneCourse>(m_manager, rec), TransitionType::SilkShutter, 0.42f);
            return;
        }
        if (m_options.isArenaMatch && !m_options.arenaRoomCode.empty())
        {
            const int finalCombo = m_session.Score().GetCombo();
            const std::string finalGrade = GradeToArenaString(abortResult.grade);
            (void)sakura::net::APIClient::GetInstance().PushArenaLiveScoreRealtime(
                m_options.arenaRoomCode, abortResult.score, abortResult.accuracy,
                finalCombo, abortResult.maxCombo, finalGrade, true);
            sakura::net::APIClient::GetInstance().ReportArenaProgressAsync(
                m_options.arenaRoomCode, abortResult.score, abortResult.accuracy,
                finalCombo, abortResult.maxCombo, finalGrade, true, {});
            m_manager.SwitchScene(
                std::make_unique<SceneArena>(m_manager, m_options.arenaRoomCode),
                TransitionType::SilkShutter, 0.42f);
            return;
        }

        auto nextOptions = m_options;
        if (m_randomSeedAutoGenerated && nextOptions.mode != sakura::game::PlayMode::Replay)
            nextOptions.modSeed = 0;
        m_manager.SwitchScene(
            std::make_unique<SceneResult>(m_manager, std::move(abortResult), m_chartInfo, std::move(nextOptions)),
            TransitionType::SilkShutter, 0.38f);
        return;
    }
    if (m_ghostRunner.IsActive() && (m_gameState.IsPlaying() || m_gameState.IsFinished()))
    {
        m_ghostRunner.AdvanceTo(now, m_session.Score().GetScore());
    }
    if (m_options.isArenaMatch)
    {
        auto& api = sakura::net::APIClient::GetInstance();
        if (!m_options.arenaRoomCode.empty() && m_gameState.IsPlaying())
        {
            m_arenaSyncTimer += dt;
            const float syncInterval = api.IsWebSocketConnected() ? 0.25f : 1.0f;
            if (m_arenaSyncTimer >= syncInterval)
            {
                m_arenaSyncTimer = std::fmod(m_arenaSyncTimer, syncInterval);
                const auto& sc = m_session.Score();
                const int scoreVal = sc.GetScore();
                const float accVal = sc.GetAccuracy();
                const int comboVal = sc.GetCombo();
                const int maxComboVal = sc.GetMaxCombo();
                const std::string gradeStr = GradeToArenaString(sc.GetGrade());

                bool sentRealtime = false;
                if (api.IsWebSocketConnected())
                {
                    sentRealtime = api.PushArenaLiveScoreRealtime(
                        m_options.arenaRoomCode,
                        scoreVal,
                        accVal,
                        comboVal,
                        maxComboVal,
                        gradeStr,
                        false);
                }
                if (!sentRealtime)
                {
                    auto alive = m_alive;
                    api.ReportArenaProgressAsync(
                        m_options.arenaRoomCode,
                        scoreVal,
                        accVal,
                        comboVal,
                        maxComboVal,
                        gradeStr,
                        false,
                        [this, alive](sakura::net::ArenaRoomResult res)
                        {
                            if (!*alive || !res.ok) return;
                            if (res.unchanged) return;
                            m_arenaPlayers = std::move(res.room.players);
                        });
                }
            }
        }

        const auto standings = BuildLiveArenaStandings();
        const auto currentUser = api.GetCurrentUser();
        const bool reducedMotion = sakura::core::Config::GetInstance().Get<bool>("graphics.reduced_motion", false);
        const float slotLerp = reducedMotion ? 1.0f : (1.0f - std::exp(-dt * 11.5f));

        int selfIdx = -1;
        for (int i = 0; i < static_cast<int>(standings.size()); ++i)
        {
            const auto& p = standings[static_cast<std::size_t>(i)];
            if ((!currentUser.id.empty() && p.userId == currentUser.id) ||
                (currentUser.id.empty() && !currentUser.username.empty() && p.username == currentUser.username))
            {
                selfIdx = i;
                break;
            }
        }

        std::vector<int> visIndices;
        const int topN = std::min(4, static_cast<int>(standings.size()));
        visIndices.reserve(5);
        for (int i = 0; i < topN; ++i)
            visIndices.push_back(i);
        if (selfIdx >= 4)
            visIndices.push_back(selfIdx);

        for (int slot = 0; slot < static_cast<int>(visIndices.size()); ++slot)
        {
            const int sIdx = visIndices[static_cast<std::size_t>(slot)];
            const auto& p = standings[static_cast<std::size_t>(sIdx)];
            const bool isSelf = (sIdx == selfIdx);
            const std::string key = !p.userId.empty() ? p.userId : ("u:" + p.username);
            const int liveRank = sIdx + 1;
            auto it = std::find_if(m_arenaHudAnim.begin(), m_arenaHudAnim.end(),
                [&](const ArenaHudTrackEntry& e) { return e.key == key; });
            if (it == m_arenaHudAnim.end())
            {
                ArenaHudTrackEntry entry;
                entry.key          = key;
                entry.visualSlot   = static_cast<float>(slot);
                entry.targetSlot   = static_cast<float>(slot);
                entry.displayScore = static_cast<float>(p.score);
                entry.targetScore  = p.score;
                entry.lastRank     = liveRank;
                entry.rankFlash    = 0.0f;
                m_arenaHudAnim.push_back(std::move(entry));
            }
            else
            {
                auto& entry = *it;
                entry.targetSlot  = static_cast<float>(slot);
                entry.targetScore = p.score;
                if (entry.lastRank != liveRank)
                {
                    entry.rankFlash = 1.0f;
                    entry.lastRank  = liveRank;
                }
                else
                {
                    entry.rankFlash = std::max(0.0f, entry.rankFlash - dt * 2.5f);
                }
                entry.visualSlot += (entry.targetSlot - entry.visualSlot) * slotLerp;
                if (isSelf || reducedMotion)
                {
                    entry.displayScore = static_cast<float>(p.score);
                }
                else
                {
                    entry.displayScore = sakura::net::StepInterpolatedScore(
                        entry.displayScore, entry.targetScore, p.finished, dt);
                }
            }
        }
    }
    if (m_options.isCourseMode && sakura::game::CourseSession::GetInstance().IsActive())
    {
        if (sakura::game::CourseSession::GetInstance().Gauge().IsFailed())
        {
            m_finishing = true;
            m_wasSliderTracking = false;
            sakura::audio::AudioManager::GetInstance().UpdateSliderLoop(false);
            sakura::audio::AudioManager::GetInstance().StopMusic();
            auto& cs = sakura::game::CourseSession::GetInstance();
            const auto& diff = m_chartInfo.difficulties[m_difficultyIndex];
            auto partial = m_session.Score().GetResult(
                m_chartInfo.id, m_chartInfo.title, diff.name, m_difficultyIndex, diff.level,
                std::max(0.0, (now - m_options.startMs) / 1000.0));
            cs.RecordStageResult(partial);
            auto rec = cs.BuildFinalRecord();
            sakura::data::Database::GetInstance().SaveCourseRecord(rec);
            cs.Abort();
            sakura::ui::ToastManager::Instance().Show(
                "段位血槽归零 · 考核未通过", sakura::ui::ToastType::Warning, 3.5f);
            m_manager.SwitchScene(
                std::make_unique<SceneCourse>(m_manager, rec), TransitionType::SilkShutter, 0.42f);
            return;
        }
    }
    if (m_gameState.IsFinished())
    {
        m_finishing = true;
        m_wasSliderTracking = false;
        sakura::audio::AudioManager::GetInstance().UpdateSliderLoop(false);
        m_session.Finish();
        const int endCombo = m_session.Score().GetCombo();
        const int prevChecked = std::max(0, m_lastCheckedCombo);
        const bool endCrossedChime =
            (prevChecked < 100 && endCombo >= 100) ||
            (endCombo >= 250 && (endCombo / 250) > (prevChecked / 250));
        const bool endFullCombo = !m_fcMilestoneTriggered && m_session.Total() > 0 &&
            m_session.Complete() && m_session.Score().IsFullCombo();
        if (endFullCombo)
            m_fcMilestoneTriggered = true;
        if (endCrossedChime || endFullCombo)
            sakura::audio::AudioManager::GetInstance().PlayComboMilestone();
        m_lastCheckedCombo = endCombo;
        if(m_options.returnToEditor){
            sakura::ui::ToastManager::Instance().Show("试玩结束 · "+std::to_string(m_session.Score().GetScore())+" 分",sakura::ui::ToastType::Success);
            m_manager.PopScene();return;
        }
        if (m_options.mode == sakura::game::PlayMode::Practice && m_options.loop)
        {
            Retry();
            return;
        }
        const auto& difficulty = m_chartInfo.difficulties[m_difficultyIndex];
        auto result = m_session.Score().GetResult(m_chartInfo.id, m_chartInfo.title,
            difficulty.name, m_difficultyIndex, difficulty.level,
            std::max(0.0, (now - m_options.startMs) / (1000.0 * m_options.rate)));
        result.assisted = m_options.mode != sakura::game::PlayMode::Standard;
        result.chartHash = m_baseChartHash;
        result.playbackRate = m_options.rate;
        result.modFlags = m_options.modFlags;
        result.modSeed = m_options.modSeed;
        result.failedByMod = false;
        const auto modElig = sakura::game::EvaluateModEligibility(
            result.modFlags, result.playbackRate, result.assisted, result.failedByMod);
        const bool canSaveRanked = !result.assisted && !result.failedByMod && modElig.rankedEligible;
        if (!result.assisted && sakura::core::Config::GetInstance().Get<bool>("gameplay.save_replays", true))
        {
            sakura::game::Replay replay;
            replay.chartId = m_chartInfo.id;
            replay.chartHash = m_baseChartHash;
            replay.difficulty = m_difficultyIndex;
            replay.rate = m_options.rate;
            replay.startMs = m_options.startMs;
            replay.modFlags = m_options.modFlags;
            replay.modSeed = m_options.modSeed;
            replay.inputs = m_session.Recording();
            replay.pointerScaleX=m_pointerScaleX;replay.pointerScaleY=m_pointerScaleY;
            const auto path = sakura::core::Paths::User("replays/" + std::to_string(result.playedAt) +
                "-" + std::to_string(SDL_GetTicksNS()) + ".skr");
            if (replay.Save(path))
            {
                result.replayFile = path;
                auto& cfg = sakura::core::Config::GetInstance();
                cfg.Set("library.last_replay", path);
                cfg.Set("library.replay_"+m_chartInfo.id+"_"+std::to_string(m_difficultyIndex), path);
                cfg.Save();
            }
            else sakura::ui::ToastManager::Instance().Show("回放保存失败，请检查存储空间", sakura::ui::ToastType::Error);
        }
        auto nextOptions = m_options;
        if (m_randomSeedAutoGenerated && nextOptions.mode != sakura::game::PlayMode::Replay)
            nextOptions.modSeed = 0;
        if (m_options.isCourseMode && sakura::game::CourseSession::GetInstance().IsActive())
        {
            auto& cs = sakura::game::CourseSession::GetInstance();
            if (cs.Gauge().IsFailed())
            {
                cs.RecordStageResult(result);
                auto rec = cs.BuildFinalRecord();
                sakura::data::Database::GetInstance().SaveCourseRecord(rec);
                cs.Abort();
                sakura::ui::ToastManager::Instance().Show(
                    "段位血槽归零 · 考核未通过", sakura::ui::ToastType::Warning, 3.5f);
                m_manager.SwitchScene(
                    std::make_unique<SceneCourse>(m_manager, rec), TransitionType::SilkShutter, 0.42f);
                return;
            }
            if (canSaveRanked)
            {
                sakura::data::Database::GetInstance().SaveScore(result);
                sakura::game::AchievementManager::GetInstance().CheckAndUnlock(result);
                if (sakura::net::APIClient::GetInstance().IsAuthenticated())
                    sakura::net::APIClient::GetInstance().SubmitScoreAsync(result, {});
            }
            cs.RecordStageResult(result);
            if (cs.HasNextStage() && cs.AdvanceStage())
            {
                sakura::game::ChartInfo nextChart;
                int nextDiff = 0;
                if (cs.GetCurrentStageChart(nextChart, nextDiff))
                {
                    sakura::ui::ToastManager::Instance().Show(
                        "第 " + std::to_string(cs.GetCurrentStageIndex()) + " 曲通过 · 进入下一首",
                        sakura::ui::ToastType::Success, 2.5f);
                    m_manager.SwitchScene(
                        std::make_unique<SceneGame>(m_manager, nextChart, nextDiff, nextOptions),
                        TransitionType::SakuraSweep, 0.38f);
                    return;
                }
            }
            auto rec = cs.BuildFinalRecord();
            sakura::data::Database::GetInstance().SaveCourseRecord(rec);
            if (sakura::core::Config::GetInstance().Get<bool>("online.auto_cloud_sync", true) &&
                sakura::net::APIClient::GetInstance().IsAuthenticated())
            {
                sakura::net::APIClient::GetInstance().SyncCloudSaveAsync();
            }
            cs.Abort();
            sakura::ui::ToastManager::Instance().Show(
                "✦ 樱华道场认定合格：[" + rec.badgeText + "]",
                sakura::ui::ToastType::Achievement, 4.5f);
            m_manager.SwitchScene(
                std::make_unique<SceneCourse>(m_manager, rec), TransitionType::SakuraSweep, 0.44f);
            return;
        }
        if (m_options.isArenaMatch && !m_options.arenaRoomCode.empty())
        {
            if (canSaveRanked)
            {
                sakura::data::Database::GetInstance().SaveScore(result);
                for (const auto& achievement : sakura::game::AchievementManager::GetInstance().CheckAndUnlock(result))
                {
                    sakura::ui::ToastManager::Instance().Show(
                        "成就解锁: " + achievement.definition.title,
                        sakura::ui::ToastType::Achievement,
                        4.0f);
                }
                sakura::net::APIClient::GetInstance().SubmitScoreAsync(result, {});
            }
            const int finalCombo = m_session.Score().GetCombo();
            const std::string finalGrade = GradeToArenaString(result.grade);
            (void)sakura::net::APIClient::GetInstance().PushArenaLiveScoreRealtime(
                m_options.arenaRoomCode,
                result.score,
                result.accuracy,
                finalCombo,
                result.maxCombo,
                finalGrade,
                true);
            sakura::net::APIClient::GetInstance().ReportArenaProgressAsync(
                m_options.arenaRoomCode,
                result.score,
                result.accuracy,
                finalCombo,
                result.maxCombo,
                finalGrade,
                true,
                {});
            m_manager.SwitchScene(
                std::make_unique<SceneArena>(m_manager, m_options.arenaRoomCode),
                TransitionType::SakuraSweep,
                0.44f);
            return;
        }
        m_manager.SwitchScene(std::make_unique<SceneResult>(m_manager, result, m_chartInfo, nextOptions), TransitionType::SakuraSweep, 0.44f);
        return;
    }
    const float stageDt = theaterFrozen ? 0.0f : dt;
    for (auto& note : m_gameState.GetActiveKeyboardNotes())
    {
        if (note.isJudged && note.result != sakura::game::JudgeResult::None)
        {
            const float fadeRate = (note.result == sakura::game::JudgeResult::Miss) ? 5.5f : 14.0f;
            note.alpha = std::max(0.0f, note.alpha - stageDt * fadeRate);
        }
    }
    for (auto& note : m_gameState.GetActiveMouseNotes())
    {
        if (note.isJudged && note.result != sakura::game::JudgeResult::None)
        {
            const float fadeRate = (note.result == sakura::game::JudgeResult::Miss) ? 6.0f : 12.5f;
            note.alpha = std::max(0.0f, note.alpha - stageDt * fadeRate);
        }
    }

    for (auto it = m_hitShockwaves.begin(); it != m_hitShockwaves.end(); )
    {
        it->timer -= stageDt;
        if (it->timer <= 0.0f) it = m_hitShockwaves.erase(it);
        else ++it;
    }

    // ── 更新判定闪现计时器 ────────────────────────────────────────────────────
    for (auto it = m_judgeFlashes.begin(); it != m_judgeFlashes.end(); )
    {
        it->timer -= stageDt;
        if (it->timer <= 0.0f)
            it = m_judgeFlashes.erase(it);
        else
            ++it;
    }

    RefreshStageVfxProfile(m_lastRenderWidth, m_lastRenderHeight);

    // ── 背景视频 + 粒子 + 特效更新 ────────────────────────────────────────────
    if (m_gameState.IsPlaying() && !theaterFrozen)
    {
        const auto stageVis = sakura::game::EvaluateStageVisuals(
            m_gameState.GetChartData(),
            now,
            sakura::core::Config::GetInstance().Get<bool>("graphics.reduced_motion", false));
        if (stageVis.petalRateMult > 1.05f &&
            sakura::core::Config::GetInstance().Get<bool>("graphics.particles", true) &&
            !sakura::core::Config::GetInstance().Get<bool>("gameplay.low_distraction", false))
        {
            m_stagePetalAccum += dt * (stageVis.petalRateMult - 1.0f) * 6.0f;
            int spawned = 0;
            while (m_stagePetalAccum >= 1.0f && spawned < 12 &&
                   m_particles.GetActiveCount() < m_stageVfx.maxActiveParticles)
            {
                m_stagePetalAccum -= 1.0f;
                ++spawned;
                const float emitX = 0.05f + 0.90f * std::fmod(
                    m_judgePulsePhase * 0.618034f + static_cast<float>(spawned) * 0.273f, 1.0f);
                const bool useFg = ((spawned + (now / 97)) % 3 == 0);
                m_particles.Emit(
                    emitX,
                    -0.02f,
                    1,
                    useFg ? sakura::effects::ParticlePresets::SakuraPetalForeground()
                          : sakura::effects::ParticlePresets::SakuraPetalMidground());
            }
            if (m_stagePetalAccum > 4.0f)
                m_stagePetalAccum = 0.0f;
        }
    }

    m_videoRenderer.Update(
        std::max(0.0, static_cast<double>(m_gameState.GetCurrentTime()) / 1000.0),
        sakura::core::Config::GetInstance().Get<bool>("visual.bga_enabled", true));
    if (m_useDefaultBg)
        m_defaultBg.Update(stageDt);
    else
        m_bgRenderer.Update(stageDt);
    m_particles.Update(stageDt);
    m_judgePulsePhase += dt;

    // 色差计时倒计
    if (m_chromaTimer > 0.0f)
    {
        m_chromaTimer -= stageDt;
        if (m_chromaTimer < 0.0f) m_chromaTimer = 0.0f;
    }

    // 实时滑条追踪循环音更新
    UpdateSliderAudioLoop(stageDt, now);

    m_comboPopTimer = std::max(0.0f, m_comboPopTimer - stageDt * 5.5f);
    // 连击里程碑检测（视觉粒子 + v3.5.0 100 / 250 / 500 / +250 / FC 风铃华彩）
    const int currCombo = m_session.Score().GetCombo();
    if (currCombo > m_lastCheckedCombo && currCombo > 1)
        m_comboPopTimer = 1.0f;

    bool emittedMilestoneParticles = false;
    static constexpr int MILESTONES[] = { 50, 100, 200, 250, 500, 750, 1000 };
    for (int ms : MILESTONES)
    {
        if (m_lastCheckedCombo < ms && currCombo >= ms)
        {
            // 触发里程碑特效
            const float cx = TRACK_X + TRACK_W * 0.5f;
            const float cy = JUDGE_LINE_Y;
            const int count = (ms >= 500) ? 50 : 25;
            m_particles.Emit(cx, cy, count,
                sakura::effects::ParticlePresets::ComboMilestone());
            m_chromaTimer = 0.4f;  // 0.4s 色差效果
            emittedMilestoneParticles = true;
            LOG_DEBUG("[SceneGame] 连击里程碑: {}", ms);
        }
    }

    const int prevCombo = std::max(0, m_lastCheckedCombo);
    const bool crossedComboChime =
        (prevCombo < 100 && currCombo >= 100) ||
        (currCombo >= 250 && (currCombo / 250) > (prevCombo / 250));
    bool playedChimeThisFrame = false;
    if (crossedComboChime)
    {
        if (!emittedMilestoneParticles)
        {
            m_particles.Emit(TRACK_X + TRACK_W * 0.5f, JUDGE_LINE_Y, 50,
                sakura::effects::ParticlePresets::ComboMilestone());
            m_chromaTimer = std::max(m_chromaTimer, 0.4f);
            emittedMilestoneParticles = true;
        }
        sakura::audio::AudioManager::GetInstance().PlayComboMilestone();
        playedChimeThisFrame = true;
    }

    if (!m_fcMilestoneTriggered && m_session.Total() > 0 &&
        m_session.Complete() && m_session.Score().IsFullCombo())
    {
        m_fcMilestoneTriggered = true;
        if (!emittedMilestoneParticles)
        {
            m_particles.Emit(0.50f, JUDGE_LINE_Y, 56,
                sakura::effects::ParticlePresets::ComboMilestone());
            m_chromaTimer = std::max(m_chromaTimer, 0.45f);
        }
        if (!playedChimeThisFrame)
        {
            sakura::audio::AudioManager::GetInstance().PlayComboMilestone();
        }
    }
    m_lastCheckedCombo = currCombo;

    const int feverCount = m_session.Score().GetFeverCount();
    if (feverCount > m_lastFeverCount)
    {
        m_particles.Emit(0.50f, JUDGE_LINE_Y, 36,
            sakura::effects::ParticlePresets::ComboMilestone());
        m_chromaTimer = std::max(m_chromaTimer, 0.36f);
        sakura::audio::AudioManager::GetInstance().PlayHitsoundSpatial(
            sakura::audio::HitsoundType::FeverTrigger, 0.0f);
        m_lastFeverCount = feverCount;
    }

    // 更新轨道按键状态（含第 5 键樱枝横梁发光）
    for (int i = 0; i < KEY_BIND_COUNT; ++i)
    {
        m_lanePulse[i]=std::max(0.0f,m_lanePulse[i]-stageDt*6);
        m_lanePressed[i]=m_session.Lanes()[i] || m_lanePulse[i]>0.2f;
    }
    if (!theaterFrozen)
    {
        for(auto& point:m_cursorTrail)point.age+=dt;
        std::erase_if(m_cursorTrail,[](const CursorPoint& p){return p.age>0.14f;});
        m_trailSample+=dt;
        if(m_trailSample>=0.008f){m_trailSample=0; m_cursorTrail.push_back({MOUSE_X+m_session.MouseX()*MOUSE_W,MOUSE_Y+m_session.MouseY()*MOUSE_H,0});}
    }
    else if (m_cursorTrail.empty())
    {
        m_cursorTrail.push_back({MOUSE_X+m_session.MouseX()*MOUSE_W,MOUSE_Y+m_session.MouseY()*MOUSE_H,0.0f});
    }
}

void SceneGame::UpdateSliderAudioLoop(float dt, int currentTimeMs)
{
    if (!m_gameState.IsPlaying() || m_gameState.IsTheaterPaused())
    {
        m_wasSliderTracking = false;
        sakura::audio::AudioManager::GetInstance().UpdateSliderLoop(false);
        return;
    }

    const auto& sliders = m_session.Sliders();
    const auto& msNotes = m_gameState.GetMouseNotes();
    const bool isAuto   = (m_options.mode == sakura::game::PlayMode::AutoPlay);

    bool  anyTracking = false;
    float activeNormX = 0.5f;
    float activeNormY = 0.5f;
    float pathSpeed   = 0.0f;

    for (const auto& s : sliders)
    {
        if (!s.headJudged || s.isMissed || s.finalized ||
            s.headResult == sakura::game::JudgeResult::Miss ||
            s.headResult == sakura::game::JudgeResult::None)
        {
            continue;
        }
        if (s.noteIndex < 0 || static_cast<std::size_t>(s.noteIndex) >= msNotes.size())
        {
            continue;
        }
        const bool isHeld = isAuto ||
            (s.lastDownTimeMs >= 0 &&
             (currentTimeMs - s.lastDownTimeMs) <= sakura::game::SliderState::INPUT_GAP_TOLERANCE_MS);
        if (!isHeld)
        {
            continue;
        }

        const auto& note  = msNotes[static_cast<std::size_t>(s.noteIndex)];
        const float durMs = static_cast<float>(std::max(1, note.sliderDuration));
        const float t0    = std::clamp(static_cast<float>(currentTimeMs - note.time) / durMs, 0.0f, 1.0f);
        const auto [bx, by] = sakura::game::Judge::GetSliderPosition(note, t0);

        const float dtNorm = std::min(1.0f, 16.0f / durMs);
        const float tA     = std::max(0.0f, t0 - dtNorm * 0.5f);
        const float tB     = std::min(1.0f, tA + dtNorm);
        const auto [xA, yA] = sakura::game::Judge::GetSliderPosition(note, tA);
        const auto [xB, yB] = sakura::game::Judge::GetSliderPosition(note, tB);
        const float spanSec = std::max(0.001f, (tB - tA) * (durMs * 0.001f));
        pathSpeed = std::hypot((xB - xA) * m_pointerScaleX, (yB - yA) * m_pointerScaleY) / spanSec;

        if (isAuto)
        {
            activeNormX = std::clamp(bx, 0.0f, 1.0f);
            activeNormY = std::clamp(by, 0.0f, 1.0f);
        }
        else
        {
            const float curX = std::clamp(m_session.MouseX(), 0.0f, 1.0f);
            const float curY = std::clamp(m_session.MouseY(), 0.0f, 1.0f);
            activeNormX = std::clamp(0.5f * bx + 0.5f * curX, 0.0f, 1.0f);
            activeNormY = std::clamp(0.5f * by + 0.5f * curY, 0.0f, 1.0f);
        }

        anyTracking = true;
        break;
    }

    float normSpeed = 0.0f;
    if (anyTracking)
    {
        float combinedSpeed = pathSpeed;
        if (m_wasSliderTracking && dt > 1.0e-4f)
        {
            const float dx = (activeNormX - m_prevSliderNormX) * m_pointerScaleX;
            const float dy = (activeNormY - m_prevSliderNormY) * m_pointerScaleY;
            const float instSpeed = std::hypot(dx, dy) / dt;
            combinedSpeed = 0.65f * pathSpeed + 0.35f * std::min(instSpeed, 4.0f);
        }
        normSpeed = std::clamp(combinedSpeed / 2.2f, 0.0f, 1.0f);
        m_prevSliderNormX = activeNormX;
        m_prevSliderNormY = activeNormY;
        m_wasSliderTracking = true;
    }
    else
    {
        m_wasSliderTracking = false;
    }

    sakura::audio::AudioManager::GetInstance().UpdateSliderLoop(anyTracking, activeNormX, normSpeed);
}

// ── OnEvent ───────────────────────────────────────────────────────────────────

void SceneGame::ToggleTheaterPause()
{
    if (m_options.mode != sakura::game::PlayMode::Replay || !m_replayTheater)
        return;
    m_theaterPaused = !m_theaterPaused;
    m_gameState.SetTheaterPaused(m_theaterPaused);
    if (m_theaterPaused)
    {
        m_wasSliderTracking = false;
        sakura::audio::AudioManager::GetInstance().UpdateSliderLoop(false);
    }
    sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
}

void SceneGame::PerformTheaterSeek(int targetMs)
{
    if (m_options.mode != sakura::game::PlayMode::Replay || !m_replay || !m_replayTheater)
        return;

    const int totalMs   = std::max(0, m_replayTheater->GetTotalDurationMs());
    const int clampedMs = std::clamp(targetMs, 0, totalMs);

    m_replayTheater->SeekToMs(clampedMs);
    m_session.RestoreSnapshot(m_replayTheater->Session().CaptureSnapshot());

    const auto& srcChart = m_replayTheater->WorkingChart();
    auto& dstChart       = m_gameState.GetChartData();
    const std::size_t kbCount = std::min(srcChart.keyboardNotes.size(), dstChart.keyboardNotes.size());
    for (std::size_t i = 0; i < kbCount; ++i)
    {
        dstChart.keyboardNotes[i].isJudged = srcChart.keyboardNotes[i].isJudged;
        dstChart.keyboardNotes[i].result   = srcChart.keyboardNotes[i].result;
        dstChart.keyboardNotes[i].alpha    =
            (!dstChart.keyboardNotes[i].isJudged || dstChart.keyboardNotes[i].result == sakura::game::JudgeResult::None)
                ? 1.0f
                : 0.0f;
    }
    const std::size_t msCount = std::min(srcChart.mouseNotes.size(), dstChart.mouseNotes.size());
    for (std::size_t i = 0; i < msCount; ++i)
    {
        dstChart.mouseNotes[i].isJudged = srcChart.mouseNotes[i].isJudged;
        dstChart.mouseNotes[i].result   = srcChart.mouseNotes[i].result;
        dstChart.mouseNotes[i].alpha    =
            (!dstChart.mouseNotes[i].isJudged || dstChart.mouseNotes[i].result == sakura::game::JudgeResult::None)
                ? 1.0f
                : 0.0f;
    }

    const auto nextIt = std::upper_bound(
        m_replay->inputs.begin(),
        m_replay->inputs.end(),
        clampedMs,
        [](int t, const sakura::game::SessionInput& inp) { return t < inp.time; });
    m_replayCursor = static_cast<std::size_t>(std::distance(m_replay->inputs.begin(), nextIt));

    m_judgeFlashes.clear();
    m_hitShockwaves.clear();
    m_particles.Clear();
    m_cursorTrail.clear();
    m_cursorTrail.push_back({
        MOUSE_X + std::clamp(m_session.MouseX(), 0.0f, 1.0f) * MOUSE_W,
        MOUSE_Y + std::clamp(m_session.MouseY(), 0.0f, 1.0f) * MOUSE_H,
        0.0f });
    m_lanePulse.fill(0.0f);
    m_lanePressed          = m_session.Lanes();
    m_comboPopTimer        = 0.0f;
    m_chromaTimer          = 0.0f;
    m_lastCheckedCombo     = m_session.Score().GetCombo();
    m_lastFeverCount       = m_session.Score().GetFeverCount();
    m_fcMilestoneTriggered = m_session.Total() > 0 && m_session.Complete() && m_session.Score().IsFullCombo();
    m_wasSliderTracking    = false;
    sakura::audio::AudioManager::GetInstance().UpdateSliderLoop(false);

    m_gameState.SeekToTimeMs(clampedMs);
    if (m_ghostRunner.IsActive())
        m_ghostRunner.AdvanceTo(clampedMs, m_session.Score().GetScore());
    m_videoRenderer.Update(
        std::max(0.0, static_cast<double>(clampedMs) / 1000.0),
        sakura::core::Config::GetInstance().Get<bool>("visual.bga_enabled", true));
}

void SceneGame::SetTheaterSpeed(float targetRate)
{
    if (m_options.mode != sakura::game::PlayMode::Replay || !m_replayTheater)
        return;
    const float snapped = sakura::game::ReplayTheater::StepSpeedPreset(targetRate, 0);
    if (std::abs(snapped - m_theaterSpeed) < 1e-4f)
        return;
    m_theaterSpeed = snapped;
    sakura::audio::AudioManager::GetInstance().ChangePlaybackSpeedPreservePosition(snapped);
    m_gameState.SetPlaybackRate(snapped);
    if (m_gameState.IsTheaterPaused())
        sakura::audio::AudioManager::GetInstance().PauseMusic();
    sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
}

void SceneGame::StepTheaterSpeed(int deltaSteps)
{
    if (m_options.mode != sakura::game::PlayMode::Replay || !m_replayTheater)
        return;
    const float nextRate = sakura::game::ReplayTheater::StepSpeedPreset(m_theaterSpeed, deltaSteps);
    SetTheaterSpeed(nextRate);
}

int SceneGame::TheaterScrubXToTimeMs(float normX) const
{
    if (!m_replayTheater)
        return 0;
    const float w = std::max(0.001f, THEATER_SCRUB_TRACK_RECT.width);
    const float t = std::clamp((normX - THEATER_SCRUB_TRACK_RECT.x) / w, 0.0f, 1.0f);
    return static_cast<int>(std::lround(t * static_cast<float>(std::max(0, m_replayTheater->GetTotalDurationMs()))));
}

sakura::game::InputTelemetryState SceneGame::BuildCurrentInputTelemetry(int windowMs) const
{
    if (m_options.mode == sakura::game::PlayMode::Replay && m_replayTheater)
        return m_replayTheater->BuildInputTelemetry(windowMs);

    sakura::game::InputTelemetryState state;
    const int safeWindowMs  = std::max(1, windowMs);
    const int nowMs         = std::max(0, m_gameState.GetCurrentTime());
    const int windowStartMs = nowMs - safeWindowMs;

    state.laneDown       = m_session.Lanes();
    state.cursorX        = std::clamp(m_session.MouseX(), 0.0f, 1.0f);
    state.cursorY        = std::clamp(m_session.MouseY(), 0.0f, 1.0f);
    state.mouseDown      = m_session.MouseDown();
    state.rightMouseDown = m_session.RightMouseDown();

    int recentPresses = 0;
    for (std::size_t lane = 0; lane < static_cast<std::size_t>(KEY_BIND_COUNT); ++lane)
    {
        const auto& times           = m_liveLanePressTimesMs[lane];
        const auto endIt            = std::upper_bound(times.begin(), times.end(), nowMs);
        state.lanePressCounts[lane] = static_cast<int>(std::distance(times.begin(), endIt));
        const auto winIt            = std::lower_bound(times.begin(), endIt, windowStartMs);
        recentPresses += static_cast<int>(std::distance(winIt, endIt));
    }
    state.currentKps = static_cast<float>(recentPresses) * (1000.0f / static_cast<float>(safeWindowMs));

    const auto& clicks = m_session.ClickVectors();
    for (const auto& sample : clicks)
    {
        if (sample.timeMs <= nowMs && (nowMs - sample.timeMs) <= safeWindowMs)
            state.recentClickVectors.push_back(sample);
    }
    if (state.recentClickVectors.size() > 8u)
    {
        state.recentClickVectors.erase(
            state.recentClickVectors.begin(),
            state.recentClickVectors.begin() + static_cast<std::ptrdiff_t>(state.recentClickVectors.size() - 8u));
    }
    return state;
}

void SceneGame::Pause()
{
    m_theaterScrubbing = false;
    m_theaterPaused    = false;
    m_wasSliderTracking = false;
    sakura::audio::AudioManager::GetInstance().UpdateSliderLoop(false);
    if(m_options.returnToEditor){m_gameState.Pause();m_manager.PopScene();return;}
    if (m_gameState.GetPhase() == sakura::game::GamePhase::Idle) return;
    const int now = m_gameState.GetCurrentTime();
    if(m_options.mode!=sakura::game::PlayMode::Replay){
        for (int lane = 0; lane < KEY_BIND_COUNT; ++lane) m_session.Submit({now, sakura::game::InputKind::LaneUp, lane});
        m_session.Submit({now, sakura::game::InputKind::MouseUp});
        m_session.Submit({now, sakura::game::InputKind::RightMouseUp});
    }
    m_gameState.Pause();
    m_manager.PushScene(std::make_unique<ScenePause>(m_manager, m_gameState), TransitionType::Fade, 0.16f);
}

void SceneGame::Retry()
{
    m_wasSliderTracking = false;
    sakura::audio::AudioManager::GetInstance().UpdateSliderLoop(false);
    auto retryOptions = m_options;
    if (m_randomSeedAutoGenerated && retryOptions.mode != sakura::game::PlayMode::Replay)
        retryOptions.modSeed = 0;
    if(m_options.returnToEditor){m_options = retryOptions;OnExit();OnEnter();return;}
    if (m_options.isCourseMode)
    {
        auto& cs = sakura::game::CourseSession::GetInstance();
        if (cs.IsActive())
        {
            const auto courseDef = cs.GetCourse();
            sakura::game::ChartLoader loader;
            auto charts = loader.ScanCharts("resources/charts");
            auto custom = loader.ScanCharts(sakura::core::Paths::User("charts"));
            for (auto& c : custom)
            {
                auto existing = std::find_if(charts.begin(), charts.end(),
                    [&](const sakura::game::ChartInfo& other) { return other.id == c.id; });
                if (existing == charts.end())
                    charts.push_back(std::move(c));
                else
                    *existing = std::move(c);
            }
            if (std::find_if(charts.begin(), charts.end(),
                    [this](const sakura::game::ChartInfo& other) { return other.id == m_chartInfo.id; }) == charts.end())
            {
                charts.push_back(m_chartInfo);
            }
            if (cs.Start(courseDef, charts))
            {
                sakura::game::ChartInfo firstChart;
                int firstDiff = 0;
                if (cs.GetCurrentStageChart(firstChart, firstDiff))
                {
                    sakura::ui::ToastManager::Instance().Show(
                        "段位考核已从第 1 曲重新开始", sakura::ui::ToastType::Info, 2.2f);
                    m_manager.SwitchScene(
                        std::make_unique<SceneGame>(m_manager, firstChart, firstDiff, retryOptions),
                        TransitionType::Fade, 0.18f);
                    return;
                }
            }
        }
        m_manager.SwitchScene(std::make_unique<SceneCourse>(m_manager), TransitionType::SilkShutter, 0.35f);
        return;
    }
    m_manager.SwitchScene(std::make_unique<SceneGame>(m_manager, m_chartInfo, m_difficultyIndex, retryOptions),
        TransitionType::Fade, 0.18f);
}

void SceneGame::OnEvent(const SDL_Event& event)
{
    const Uint64 nowNS = SDL_GetTicksNS();
    m_inputLagMs = event.common.timestamp > 0 && event.common.timestamp <= nowNS
        ? static_cast<int>(std::min<Uint64>((nowNS - event.common.timestamp) / 1000000, 100)) : 0;
    m_inputLagMs = static_cast<int>(m_inputLagMs * m_options.rate);
    if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST || event.type == SDL_EVENT_WINDOW_MINIMIZED)
    {
        Pause();
        return;
    }
    if(event.type==SDL_EVENT_WINDOW_RESIZED && m_options.mode!=sakura::game::PlayMode::Replay) {
        const float edge=std::min(event.window.data1*MOUSE_W,event.window.data2*MOUSE_H);
        if(edge>0){
            m_pointerScaleX=event.window.data1*MOUSE_W/edge;m_pointerScaleY=event.window.data2*MOUSE_H/edge;
            m_session.Submit({m_gameState.GetCurrentTime(),sakura::game::InputKind::PointerScale,0,m_pointerScaleX,m_pointerScaleY});
        }
    }
    if (event.type == SDL_EVENT_KEY_DOWN)
    {
        const auto sc = event.key.scancode;
        if (!event.key.repeat)
        {
            const auto& cfg = sakura::core::Config::GetInstance();
            if (sc == SDL_SCANCODE_ESCAPE ||
                sc == static_cast<SDL_Scancode>(cfg.Get<int>(sakura::core::ConfigKeys::kKeyPause, SDL_SCANCODE_ESCAPE)))
            {
                Pause();
                return;
            }
            if (sc == static_cast<SDL_Scancode>(cfg.Get<int>(sakura::core::ConfigKeys::kKeyRetry, SDL_SCANCODE_R)))
            {
                if (m_retryTracker.OnPress())
                    Retry();
                else
                    sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
                return;
            }

            if (sc == SDL_SCANCODE_I)
            {
                const bool boundToLane = std::find(m_laneKeys.begin(), m_laneKeys.end(), sc) != m_laneKeys.end();
                if (m_options.mode == sakura::game::PlayMode::Replay ||
                    m_options.mode == sakura::game::PlayMode::AutoPlay ||
                    (m_options.mode == sakura::game::PlayMode::Practice && !boundToLane))
                {
                    m_showInputOverlay = !m_showInputOverlay;
                    sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
                    return;
                }
            }
        }

        if (m_options.mode == sakura::game::PlayMode::Replay && m_replay && m_replayTheater)
        {
            if (!event.key.repeat && sc == SDL_SCANCODE_SPACE)
            {
                ToggleTheaterPause();
                return;
            }
            if (sc == SDL_SCANCODE_LEFT || sc == SDL_SCANCODE_RIGHT)
            {
                const bool shiftHeld = (event.key.mod & SDL_KMOD_SHIFT) != 0 ||
                                       (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
                const int baseMs = std::max(0, m_gameState.GetCurrentTime());
                if (shiftHeld)
                {
                    if (!m_theaterPaused)
                    {
                        m_theaterPaused = true;
                        m_gameState.SetTheaterPaused(true);
                    }
                    PerformTheaterSeek(baseMs + (sc == SDL_SCANCODE_RIGHT ? 16 : -16));
                }
                else
                {
                    PerformTheaterSeek(baseMs + (sc == SDL_SCANCODE_RIGHT ? 2000 : -2000));
                }
                return;
            }
            if (!event.key.repeat && sc == SDL_SCANCODE_LEFTBRACKET)
            {
                StepTheaterSpeed(-1);
                return;
            }
            if (!event.key.repeat && sc == SDL_SCANCODE_RIGHTBRACKET)
            {
                StepTheaterSpeed(1);
                return;
            }
            return;
        }

        if (!event.key.repeat)
            HandleKeyPress(sc);
    }
    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
        (event.button.button == SDL_BUTTON_LEFT || event.button.button == SDL_BUTTON_RIGHT))
    {
        const auto mouse = sakura::core::Input::GetMousePosition();
        if (event.button.button == SDL_BUTTON_LEFT && mouse.x >= 0.955f && mouse.y <= 0.06f) { Pause(); return; }
        if (m_options.mode == sakura::game::PlayMode::Replay && m_replay && m_replayTheater &&
            event.button.button == SDL_BUTTON_LEFT)
        {
            if (ContainsNormRect(THEATER_PLAY_PILL_RECT, mouse.x, mouse.y))
            {
                ToggleTheaterPause();
                return;
            }
            if (ContainsNormRect(THEATER_SCRUB_HIT_RECT, mouse.x, mouse.y))
            {
                m_theaterWasPausedBeforeScrub = m_theaterPaused;
                m_theaterScrubbing            = true;
                m_gameState.SetTheaterPaused(true);
                PerformTheaterSeek(TheaterScrubXToTimeMs(mouse.x));
                return;
            }
            if (ContainsNormRect(THEATER_SPEED_DEC_RECT, mouse.x, mouse.y))
            {
                StepTheaterSpeed(-1);
                return;
            }
            if (ContainsNormRect(THEATER_SPEED_INC_RECT, mouse.x, mouse.y))
            {
                StepTheaterSpeed(1);
                return;
            }
            if (ContainsNormRect(THEATER_SPEED_BADGE_RECT, mouse.x, mouse.y))
            {
                SetTheaterSpeed(1.0f);
                return;
            }
            if (ContainsNormRect(THEATER_OVERLAY_BTN_RECT, mouse.x, mouse.y))
            {
                m_showInputOverlay = !m_showInputOverlay;
                sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
                return;
            }
            return;
        }
        HandleMouseClick(mouse.x, mouse.y, event.button.button == SDL_BUTTON_RIGHT);
    }
    if (m_options.mode == sakura::game::PlayMode::Replay)
    {
        if (event.type == SDL_EVENT_MOUSE_MOTION && m_theaterScrubbing)
        {
            const auto mouse = sakura::core::Input::GetMousePosition();
            PerformTheaterSeek(TheaterScrubXToTimeMs(mouse.x));
        }
        else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT && m_theaterScrubbing)
        {
            const auto mouse   = sakura::core::Input::GetMousePosition();
            m_theaterScrubbing = false;
            PerformTheaterSeek(TheaterScrubXToTimeMs(mouse.x));
            m_theaterPaused = m_theaterWasPausedBeforeScrub;
            m_gameState.SetTheaterPaused(m_theaterPaused);
        }
        return;
    }
    if (m_options.mode == sakura::game::PlayMode::AutoPlay) return;
    if (event.type == SDL_EVENT_KEY_UP)
        for (int lane = 0; lane < KEY_BIND_COUNT; ++lane)
            if (event.key.scancode == m_laneKeys[lane])
                m_session.Submit({GetInputTimeMs(), sakura::game::InputKind::LaneUp, lane});
    if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT)
        m_session.Submit({GetInputTimeMs(), sakura::game::InputKind::MouseUp});
    if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_RIGHT)
        m_session.Submit({GetInputTimeMs(), sakura::game::InputKind::RightMouseUp});
    if (event.type == SDL_EVENT_MOUSE_MOTION && m_gameState.IsPlaying())
    {
        const auto mouse = sakura::core::Input::GetMousePosition();
        m_session.Submit({GetInputTimeMs(), sakura::game::InputKind::Pointer, 0,
            (mouse.x - MOUSE_X) / MOUSE_W, (mouse.y - MOUSE_Y) / MOUSE_H});
    }
}

const char* SceneGame::JudgeResultText(sakura::game::JudgeResult r)
{
    switch (r)
    {
    case sakura::game::JudgeResult::Perfect: return "Perfect";
    case sakura::game::JudgeResult::Great:   return "Great";
    case sakura::game::JudgeResult::Good:    return "Good";
    case sakura::game::JudgeResult::Bad:     return "Bad";
    case sakura::game::JudgeResult::Miss:    return "Miss";
    default:                                  return "";
    }
}

sakura::core::Color SceneGame::JudgeResultColor(sakura::game::JudgeResult r)
{
    const auto& skin = sakura::core::SkinManager::GetInstance().GetActiveSkin();
    switch (r)
    {
    case sakura::game::JudgeResult::Perfect: return ToCoreColor(skin.judgeColors[0]);
    case sakura::game::JudgeResult::Great:   return ToCoreColor(skin.judgeColors[1]);
    case sakura::game::JudgeResult::Good:    return ToCoreColor(skin.judgeColors[2]);
    case sakura::game::JudgeResult::Bad:     return ToCoreColor(skin.judgeColors[3]);
    case sakura::game::JudgeResult::Miss:    return ToCoreColor(skin.judgeColors[4]);
    default:                                  return sakura::core::Color::White;
    }
}

// ── RenderBackground ─────────────────────────────────────────────────────────
void SceneGame::RenderBackground(sakura::core::Renderer& renderer)
{
    const auto& cfg = sakura::core::Config::GetInstance();
    const bool reducedMotion = cfg.Get<bool>("graphics.reduced_motion", false);
    const bool lowDistraction = cfg.Get<bool>("gameplay.low_distraction", false);
    const float gameplayDim = std::clamp(cfg.Get<float>("gameplay.background_dim", 0.75f), 0.0f, 1.0f);
    const float visualStageDim = std::clamp(cfg.Get<float>("visual.bg_dim", 0.65f), 0.20f, 0.90f);
    const float dimRatio = std::clamp(
        (gameplayDim + visualStageDim) * 0.5f + (lowDistraction ? 0.12f : 0.0f), 0.20f, 0.94f);

    sakura::ui::VisualStyle::DrawSceneBackground(renderer);
    const bool bgaRendered = m_videoRenderer.Render(renderer, visualStageDim);
    if (!bgaRendered)
    {
        if (!m_useDefaultBg)
        {
            m_bgRenderer.Render(renderer);
            sakura::ui::VisualStyle::DrawSakuraLandscape(renderer, m_judgePulsePhase * 0.42f, 0.22f);
        }
        else
        {
            m_defaultBg.Render(renderer);
            sakura::ui::VisualStyle::DrawSakuraLandscape(renderer, m_judgePulsePhase * 0.42f, 0.34f);
        }

        const uint8_t scrimA = static_cast<uint8_t>(dimRatio * 212.0f);
        const uint8_t scrimBot = static_cast<uint8_t>(std::min(248.0f, dimRatio * 212.0f + 24.0f));
        renderer.DrawGradientRect(
            { 0.0f, 0.0f, 1.0f, 1.0f },
            { 6, 9, 20, scrimA },
            { 10, 14, 28, static_cast<uint8_t>(scrimA * 0.92f) },
            { 5, 7, 16, scrimBot },
            { 8, 11, 24, scrimBot });
    }

    float chartVignetteBoost = 0.0f;
    if (m_gameState.GetPhase() != sakura::game::GamePhase::Idle)
    {
        const auto stageVis = sakura::game::EvaluateStageVisuals(
            m_gameState.GetChartData(), m_gameState.GetCurrentTime(), reducedMotion);
        chartVignetteBoost = std::clamp(stageVis.vignetteBoost, 0.0f, 1.0f);
        if (stageVis.tintStrength > 0.01f && !lowDistraction)
        {
            const uint8_t tr = static_cast<uint8_t>(std::clamp(stageVis.tintR, 0, 255));
            const uint8_t tg = static_cast<uint8_t>(std::clamp(stageVis.tintG, 0, 255));
            const uint8_t tb = static_cast<uint8_t>(std::clamp(stageVis.tintB, 0, 255));
            const float strength = std::clamp(stageVis.tintStrength, 0.0f, 1.0f);
            const uint8_t washA = static_cast<uint8_t>(std::min(54.0f, std::round(40.0f * strength)));
            const uint8_t radialA = static_cast<uint8_t>(std::min(52.0f, std::round(50.0f * strength)));

            renderer.DrawGradientRect(
                { 0.0f, 0.0f, 1.0f, 1.0f },
                { tr, tg, tb, washA },
                { tr, tg, tb, static_cast<uint8_t>(washA * 0.78f) },
                { tr, tg, tb, static_cast<uint8_t>(washA * 0.55f) },
                { tr, tg, tb, washA });
            renderer.SetBlendMode(sakura::core::BlendMode::Additive);
            renderer.DrawRadialGradient(
                0.52f, 0.48f, 0.56f, 0.46f,
                { tr, tg, tb, radialA }, { tr, tg, tb, 0 }, 48);
            renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
        }
    }

    // ── 平滑 BGA 边缘渐晕暗化（保护双区音符对比度）──────────────────────────
    const float baseEdgeVig = std::max(m_stageVfx.edgeVignetteIntensity, (bgaRendered ? 0.34f : 0.20f) * dimRatio);
    const float totalEdgeVig = std::clamp(baseEdgeVig + chartVignetteBoost * 0.52f, 0.0f, 1.0f);
    if (totalEdgeVig > 0.01f)
    {
        renderer.Flush();
        sakura::effects::ShaderManager::GetInstance().DrawVignette(
            std::clamp(totalEdgeVig * (bgaRendered ? 0.72f : 0.48f), 0.0f, 0.85f));

        const uint8_t outerA = static_cast<uint8_t>(std::clamp(std::round(156.0f * totalEdgeVig), 0.0f, 198.0f));
        const uint8_t midA   = static_cast<uint8_t>(std::round(static_cast<float>(outerA) * 0.36f));
        const sakura::core::Color edgeOuter{ 4, 6, 15, outerA };
        const sakura::core::Color edgeMid  { 5, 8, 18, midA };
        const sakura::core::Color edgeZero { 5, 8, 18, 0 };
        renderer.DrawGradientRect({ 0.0f, 0.0f,  1.0f, 0.11f }, edgeOuter, edgeOuter, edgeMid,   edgeMid);
        renderer.DrawGradientRect({ 0.0f, 0.11f, 1.0f, 0.13f }, edgeMid,   edgeMid,   edgeZero,  edgeZero);
        renderer.DrawGradientRect({ 0.0f, 0.76f, 1.0f, 0.13f }, edgeZero,  edgeZero,  edgeMid,   edgeMid);
        renderer.DrawGradientRect({ 0.0f, 0.89f, 1.0f, 0.11f }, edgeMid,   edgeMid,   edgeOuter, edgeOuter);
        renderer.DrawGradientRect({ 0.0f, 0.0f,  0.14f, 1.0f }, edgeOuter, edgeZero,  edgeOuter, edgeZero);
        renderer.DrawGradientRect({ 0.86f, 0.0f, 0.14f, 1.0f }, edgeZero,  edgeOuter, edgeZero,  edgeOuter);
    }

    if (!reducedMotion && !lowDistraction)
    {
        sakura::audio::AudioVisualizer::GetInstance().RenderWave(
            renderer, { 0.0f, 0.805f, 1.0f, 0.105f }, { 246, 178, 206, 38 }, 0.42f);
    }
}

// ── RenderTrack ───────────────────────────────────────────────────────────────
void SceneGame::RenderTrack(sakura::core::Renderer& renderer)
{
    const auto& cfg = sakura::core::Config::GetInstance();
    const auto& skin = sakura::core::SkinManager::GetInstance().GetActiveSkin();
    const float opacity = std::clamp(cfg.Get<float>("gameplay.lane_opacity", 0.9f), 0.1f, 1.0f);
    const bool glowOn = cfg.Get<bool>("graphics.glow", true);
    const bool reducedMotion = cfg.Get<bool>("graphics.reduced_motion", false);
    const bool lowDistraction = cfg.Get<bool>("gameplay.low_distraction", false);
    const float pulse = reducedMotion ? 0.45f : (0.5f + 0.5f * std::sin(m_judgePulsePhase * 5.2f));
    const sakura::game::StageVisualState stageVis =
        (m_gameState.GetPhase() != sakura::game::GamePhase::Idle)
            ? sakura::game::EvaluateStageVisuals(m_gameState.GetChartData(), m_gameState.GetCurrentTime(), reducedMotion)
            : sakura::game::StageVisualState{};

    float bpmPulse = 0.25f;
    if (!reducedMotion)
    {
        if (m_gameState.GetPhase() != sakura::game::GamePhase::Idle)
        {
            const int nowMs = m_gameState.GetCurrentTime();
            const float curBpm = std::clamp(m_gameState.GetCurrentBPM(nowMs), 30.0f, 400.0f);
            const float beatPeriod = 60000.0f / curBpm;
            float beatFrac = std::fmod(static_cast<float>(nowMs - m_chartInfo.offset), beatPeriod) / beatPeriod;
            if (beatFrac < 0.0f) beatFrac += 1.0f;
            const float beatEnv = 1.0f - beatFrac;
            bpmPulse = beatEnv * beatEnv * (lowDistraction ? 0.42f : 1.0f);
        }
        else
        {
            bpmPulse = (0.5f + 0.5f * std::sin(m_judgePulsePhase * 4.0f)) * 0.45f;
        }
    }

    // ── 4K 黑曜石半透琉璃轨道底座与 BPM 微脉冲分轨线 ────────────────────────
    const sakura::core::NormRect trackCard{ TRACK_X - 0.006f, 0.112f, TRACK_W + 0.012f, 0.812f };
    renderer.DrawSoftShadow(trackCard, 0.014f, 0.020f, { 2, 3, 10, static_cast<uint8_t>(192 * opacity) }, 0.006f, 12);
    renderer.DrawRoundedGradientRect(
        trackCard, 0.014f,
        { 11, 14, 28, static_cast<uint8_t>(232 * opacity) },
        { 14, 18, 34, static_cast<uint8_t>(232 * opacity) },
        { 6,  8,  18, static_cast<uint8_t>(248 * opacity) },
        { 8,  11, 22, static_cast<uint8_t>(248 * opacity) }, 12, true);
    renderer.DrawGradientRect(
        { TRACK_X - 0.003f, 0.115f, TRACK_W + 0.006f, 0.055f },
        { 196, 206, 240, static_cast<uint8_t>(26 * opacity) },
        { 250, 220, 176, static_cast<uint8_t>(22 * opacity) },
        { 14, 18, 36, 0 }, { 14, 18, 36, 0 });

    for (int i = 0; i < LANE_COUNT; ++i)
    {
        const float x = GetLaneX(i);
        const bool outerLane = (i == 0 || i == LANE_COUNT - 1);
        const sakura::core::Color topTint = outerLane
            ? sakura::core::Color{ 34, 26, 52, static_cast<uint8_t>(42 * opacity) }
            : sakura::core::Color{ 22, 30, 54, static_cast<uint8_t>(36 * opacity) };
        const sakura::core::Color botTint = outerLane
            ? sakura::core::Color{ 64, 38, 66, static_cast<uint8_t>(82 * opacity) }
            : sakura::core::Color{ 36, 46, 76, static_cast<uint8_t>(72 * opacity) };
        renderer.DrawGradientRect({ x + 0.0012f, 0.118f, LANE_W - 0.0024f, JUDGE_LINE_Y - 0.118f }, topTint, topTint, botTint, botTint);
        if (i > 0)
        {
            const uint8_t divCoreA = static_cast<uint8_t>(std::clamp(
                std::round((38.0f + 46.0f * bpmPulse) * opacity), 0.0f, 255.0f));
            const sakura::core::Color divCol = LerpCoreColor(
                { 176, 184, 222, divCoreA }, ToCoreColor(skin.judgeLine, divCoreA), 0.25f + 0.55f * bpmPulse);
            if (glowOn && bpmPulse > 0.05f)
            {
                const float glowHalfW = 0.0024f * m_stageVfx.glowRadiusScale;
                const uint8_t glowBotA = static_cast<uint8_t>(std::round(34.0f * bpmPulse * opacity));
                renderer.SetBlendMode(sakura::core::BlendMode::Additive);
                renderer.DrawGradientRect(
                    { x - glowHalfW, 0.22f, glowHalfW * 2.0f, JUDGE_LINE_Y - 0.22f },
                    divCol.WithAlpha(0), divCol.WithAlpha(0),
                    divCol.WithAlpha(glowBotA), divCol.WithAlpha(glowBotA));
                renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
            }
            renderer.DrawLine(x, 0.120f, x, 0.916f, divCol, 0.00095f + 0.00030f * bpmPulse);
        }
    }

    // ── 动态节拍 / 小节刻度线 ────────────────────────────────────────────────
    if (m_gameState.GetPhase() != sakura::game::GamePhase::Idle)
    {
        const int now = m_gameState.GetCurrentTime();
        const float bpm = std::clamp(m_gameState.GetCurrentBPM(now), 30.0f, 400.0f);
        const float beatMs = 60000.0f / bpm;
        const int firstBeat = std::max(0, static_cast<int>(std::floor((now - 120.0f - m_chartInfo.offset) / beatMs)));
        const int lastBeat = std::min(firstBeat + 28, static_cast<int>(std::ceil((now + 2050.0f - m_chartInfo.offset) / beatMs)));
        for (int b = firstBeat; b <= lastBeat; ++b)
        {
            const int bt = static_cast<int>(std::round(b * beatMs)) + m_chartInfo.offset;
            const float by = CalcNoteRenderY(bt, now, 1.0f);
            if (by < 0.122f || by > JUDGE_LINE_Y - 0.004f) continue;
            const bool isBar = (b % 4 == 0);
            renderer.DrawLine(
                TRACK_X + 0.003f, by, TRACK_X + TRACK_W - 0.003f, by,
                isBar ? sakura::core::Color{ 250, 216, 157, static_cast<uint8_t>(64 * opacity) }
                      : sakura::core::Color{ 176, 186, 218, static_cast<uint8_t>(22 * opacity) },
                isBar ? 0.0014f : 0.00085f);
        }
    }

    // ── 轨道外框黑曜石鎏金边轨 ───────────────────────────────────────────────
    renderer.DrawRoundedRectOutlineGradient(
        trackCard, 0.014f,
        ToCoreColor(skin.judgeLine, static_cast<uint8_t>(172 * opacity)),
        ToCoreColor(skin.outerGemTop, static_cast<uint8_t>(98 * opacity)), 0.0018f, 12);

    // ── 向上收束柔和按键光柱（Keybeams）与键帽底座 ───────────────────────────
    const float beamH = std::clamp(m_stageVfx.keybeamHeightNorm, 0.06f, 0.52f);
    for (int i = 0; i < LANE_COUNT; ++i)
    {
        const float x = GetLaneX(i);
        const float cx = x + LANE_W * 0.5f;
        const bool outerLane = (i == 0 || i == LANE_COUNT - 1);
        const sakura::core::Color accent = outerLane
            ? ToCoreColor(skin.outerGemTop, 255)
            : ToCoreColor(skin.innerGemTop, 255);
        const bool heldDown = m_session.Lanes()[static_cast<std::size_t>(i)] || m_lanePressed[static_cast<std::size_t>(i)];
        const float energy = std::max(heldDown ? 0.90f : 0.0f, m_lanePulse[static_cast<std::size_t>(i)]);

        if (energy > 0.02f)
        {
            const float topY = std::max(0.122f, JUDGE_LINE_Y - beamH);
            const float coreTopY = std::max(0.126f, JUDGE_LINE_Y - beamH * 0.84f);
            const uint8_t outerA = static_cast<uint8_t>(std::clamp(std::round(energy * 96.0f * opacity), 0.0f, 255.0f));
            const uint8_t coreA  = static_cast<uint8_t>(std::clamp(std::round(energy * 138.0f * opacity), 0.0f, 255.0f));
            renderer.SetBlendMode(sakura::core::BlendMode::Additive);
            renderer.DrawQuad(
                { cx - LANE_W * 0.21f, topY }, { cx + LANE_W * 0.21f, topY },
                { x + LANE_W - 0.002f, JUDGE_LINE_Y }, { x + 0.002f, JUDGE_LINE_Y },
                accent.WithAlpha(0), accent.WithAlpha(0),
                accent.WithAlpha(outerA), accent.WithAlpha(outerA));
            renderer.DrawQuad(
                { cx - LANE_W * 0.065f, coreTopY }, { cx + LANE_W * 0.065f, coreTopY },
                { cx + LANE_W * 0.25f,  JUDGE_LINE_Y }, { cx - LANE_W * 0.25f,  JUDGE_LINE_Y },
                { 255, 248, 234, 0 }, { 255, 248, 234, 0 },
                { 255, 246, 224, coreA }, { 255, 246, 224, coreA });
            if (glowOn)
            {
                renderer.DrawRadialGradient(
                    cx, JUDGE_LINE_Y,
                    LANE_W * 0.62f * m_stageVfx.glowRadiusScale,
                    0.036f * m_stageVfx.glowRadiusScale,
                    ToCoreColor(skin.judgeLine, static_cast<uint8_t>(energy * 142.0f)), accent.WithAlpha(0), 32);
            }
            renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
        }

        // 判定线槽位胶囊与底部键帽
        const sakura::core::NormRect receptorRect{ x + 0.006f, JUDGE_LINE_Y - 0.0065f, LANE_W - 0.012f, 0.013f };
        renderer.DrawRoundedRect(receptorRect, 0.005f,
            m_lanePressed[i] ? accent.WithAlpha(185) : sakura::core::Color{ 42, 48, 76, 150 }, true, 6);
        renderer.DrawRoundedRect(receptorRect, 0.005f,
            m_lanePressed[i] ? ToCoreColor(skin.judgeLine, 240) : sakura::core::Color{ 196, 188, 224, 95 },
            false, 6, 0.0012f);

        const sakura::core::Color keyPressBot{
            static_cast<uint8_t>(accent.r * 0.35f),
            static_cast<uint8_t>(accent.g * 0.32f),
            static_cast<uint8_t>(accent.b * 0.44f),
            210 };
        const sakura::core::NormRect keyCap{ x + 0.012f, 0.864f, LANE_W - 0.024f, 0.032f };
        renderer.DrawRoundedGradientRect(keyCap, 0.007f,
            m_lanePressed[i] ? accent.WithAlpha(165) : sakura::core::Color{ 28, 34, 60, 195 },
            m_lanePressed[i] ? accent.WithAlpha(135) : sakura::core::Color{ 22, 28, 50, 195 },
            m_lanePressed[i] ? keyPressBot : sakura::core::Color{ 18, 22, 42, 215 },
            m_lanePressed[i] ? keyPressBot : sakura::core::Color{ 18, 22, 42, 215 }, 6, true);
        renderer.DrawRoundedRectOutlineGradient(keyCap, 0.007f,
            m_lanePressed[i] ? ToCoreColor(skin.judgeLine, 235) : sakura::core::Color{ 176, 184, 218, 82 },
            { 120, 130, 174, 42 }, 0.0012f, 6);
        renderer.DrawText(m_fontSmall, SDL_GetScancodeName(m_laneKeys[i]),
            cx, 0.869f, 0.0195f,
            m_lanePressed[i] ? sakura::core::Color{ 255, 248, 236, 255 } : sakura::core::Color{ 182, 190, 218, 225 },
            sakura::core::TextAlign::Center);
    }

    // ── 第 5 键：底部全宽鎏金樱枝横梁底座与上束柔光柱 ────────────────────────
    {
        const bool thumbDown = m_session.Lanes()[sakura::game::kThumbLaneIndex] || m_lanePressed[sakura::game::kThumbLaneIndex];
        const float thumbEnergy = std::max(thumbDown ? 0.90f : 0.0f, m_lanePulse[sakura::game::kThumbLaneIndex]);
        const sakura::core::Color thumbTop = ToCoreColor(skin.thumbGemTop, 255);
        const sakura::core::Color thumbBot = ToCoreColor(skin.thumbGemBot, 255);
        if (thumbEnergy > 0.02f)
        {
            const float thumbBeamTopY = std::max(0.14f, JUDGE_LINE_Y - beamH * 0.78f);
            const uint8_t thumbOuterA = static_cast<uint8_t>(std::clamp(std::round(thumbEnergy * 76.0f * opacity), 0.0f, 255.0f));
            const uint8_t thumbCoreA  = static_cast<uint8_t>(std::clamp(std::round(thumbEnergy * 104.0f * opacity), 0.0f, 255.0f));
            renderer.SetBlendMode(sakura::core::BlendMode::Additive);
            renderer.DrawQuad(
                { TRACK_X + TRACK_W * 0.16f, thumbBeamTopY }, { TRACK_X + TRACK_W * 0.84f, thumbBeamTopY },
                { TRACK_X + TRACK_W - 0.002f, JUDGE_LINE_Y }, { TRACK_X + 0.002f, JUDGE_LINE_Y },
                thumbTop.WithAlpha(0), thumbTop.WithAlpha(0),
                thumbTop.WithAlpha(thumbOuterA), thumbBot.WithAlpha(thumbOuterA));
            renderer.DrawQuad(
                { TRACK_X + TRACK_W * 0.30f, std::min(JUDGE_LINE_Y, thumbBeamTopY + beamH * 0.16f) },
                { TRACK_X + TRACK_W * 0.70f, std::min(JUDGE_LINE_Y, thumbBeamTopY + beamH * 0.16f) },
                { TRACK_X + TRACK_W * 0.88f, JUDGE_LINE_Y },
                { TRACK_X + TRACK_W * 0.12f, JUDGE_LINE_Y },
                { 255, 248, 232, 0 }, { 255, 248, 232, 0 },
                { 255, 242, 210, thumbCoreA }, { 255, 242, 210, thumbCoreA });
            renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
        }
        const sakura::core::Color thumbPressDark{
            static_cast<uint8_t>(thumbBot.r * 0.62f),
            static_cast<uint8_t>(thumbBot.g * 0.56f),
            static_cast<uint8_t>(thumbBot.b * 0.60f),
            215 };
        const sakura::core::NormRect thumbBar{ TRACK_X + 0.012f, 0.901f, TRACK_W - 0.024f, 0.018f };
        renderer.DrawRoundedGradientRect(thumbBar, 0.005f,
            thumbDown ? thumbTop.WithAlpha(195) : sakura::core::Color{ 36, 30, 56, 205 },
            thumbDown ? thumbBot.WithAlpha(185) : sakura::core::Color{ 28, 24, 48, 205 },
            thumbDown ? thumbPressDark : sakura::core::Color{ 20, 18, 36, 220 },
            thumbDown ? thumbPressDark : sakura::core::Color{ 20, 18, 36, 220 }, 6, true);
        renderer.DrawRoundedRectOutlineGradient(thumbBar, 0.005f,
            thumbDown ? sakura::core::Color{ 255, 244, 210, 245 } : thumbTop.WithAlpha(110),
            thumbBot.WithAlpha(55), 0.0011f, 6);
        renderer.DrawText(m_fontSmall, std::string("SPACE · ") + SDL_GetScancodeName(m_laneKeys[4]),
            TRACK_X + TRACK_W * 0.5f, 0.902f, 0.013f,
            thumbDown ? sakura::core::Color{ 32, 20, 38, 255 } : sakura::core::Color{ 238, 214, 176, 215 },
            sakura::core::TextAlign::Center);
    }

    // ── 双层鎏金棱镜判定光梁（外层棱镜玻璃光带 + 内层高光金核）─────────────
    const bool feverOn = m_session.Score().IsFeverActive();
    const sakura::core::Color judgeLineCol = ToCoreColor(skin.judgeLine);
    const float waveBoost = std::clamp(m_stageVfx.comboMilestoneWaveAlpha, 0.0f, 1.0f);
    if (glowOn)
    {
        const uint8_t glowBarA = static_cast<uint8_t>(std::clamp(
            std::round((feverOn ? 182.0f : 140.0f) + pulse * 52.0f + waveBoost * 45.0f), 0.0f, 255.0f));
        sakura::effects::GlowEffect::DrawGlowBar(
            renderer, TRACK_X, JUDGE_LINE_Y - 0.0032f, TRACK_W, 0.0064f,
            feverOn ? sakura::core::Color{ 255, 228, 156, glowBarA }
                    : judgeLineCol.WithAlpha(glowBarA),
            0.010f * m_stageVfx.glowRadiusScale, 4);
    }
    const float beamL = TRACK_X - 0.005f;
    const float beamR = TRACK_X + TRACK_W + 0.005f;
    const uint8_t prismEdgeA = static_cast<uint8_t>(std::clamp(std::round((118.0f + 40.0f * bpmPulse) * opacity), 0.0f, 255.0f));
    const uint8_t prismMidA  = static_cast<uint8_t>(std::clamp(std::round((208.0f + 32.0f * pulse) * opacity), 0.0f, 255.0f));
    const sakura::core::Color prismPink = ToCoreColor(skin.outerGemTop, prismEdgeA);
    const sakura::core::Color prismCyan = ToCoreColor(skin.innerGemTop, prismEdgeA);
    const sakura::core::Color prismGold = feverOn
        ? sakura::core::Color{ 255, 236, 168, prismMidA }
        : judgeLineCol.WithAlpha(prismMidA);
    // 第一层：上下斜切折射棱镜玻璃带
    renderer.DrawQuad(
        { beamL + 0.003f, JUDGE_LINE_Y - 0.0046f }, { beamR - 0.003f, JUDGE_LINE_Y - 0.0046f },
        { beamR,          JUDGE_LINE_Y           }, { beamL,          JUDGE_LINE_Y           },
        prismPink.WithAlpha(static_cast<uint8_t>(prismEdgeA * 0.35f)),
        prismCyan.WithAlpha(static_cast<uint8_t>(prismEdgeA * 0.35f)),
        prismGold, prismGold);
    renderer.DrawQuad(
        { beamL,          JUDGE_LINE_Y           }, { beamR,          JUDGE_LINE_Y           },
        { beamR - 0.003f, JUDGE_LINE_Y + 0.0046f }, { beamL + 0.003f, JUDGE_LINE_Y + 0.0046f },
        prismGold, prismGold,
        prismPink.WithAlpha(static_cast<uint8_t>(prismEdgeA * 0.42f)),
        prismCyan.WithAlpha(static_cast<uint8_t>(prismEdgeA * 0.42f)));
    // 第二层：锐利象牙鎏金高光核与双层菱形端饰
    renderer.DrawLine(beamL, JUDGE_LINE_Y, beamR, JUDGE_LINE_Y,
                      { 255, 250, 236, static_cast<uint8_t>(248 * opacity) }, 0.0021f);
    const float dHalf = 0.0072f;
    for (float endX : { TRACK_X - 0.0065f, TRACK_X + TRACK_W + 0.0065f })
    {
        renderer.DrawQuad(
            { endX, JUDGE_LINE_Y - dHalf }, { endX + dHalf * 0.68f, JUDGE_LINE_Y },
            { endX, JUDGE_LINE_Y + dHalf }, { endX - dHalf * 0.68f, JUDGE_LINE_Y },
            prismGold, ToCoreColor(skin.outerGemTop, 235),
            prismGold, ToCoreColor(skin.innerGemTop, 235));
        const float dInner = dHalf * 0.46f;
        renderer.DrawQuad(
            { endX, JUDGE_LINE_Y - dInner }, { endX + dInner * 0.68f, JUDGE_LINE_Y },
            { endX, JUDGE_LINE_Y + dInner }, { endX - dInner * 0.68f, JUDGE_LINE_Y },
            { 255, 252, 242, 250 }, { 255, 244, 212, 245 },
            { 255, 252, 242, 250 }, { 255, 244, 212, 245 });
    }

    // ── 右侧鼠标旋律琉璃舞台框 ───────────────────────────────────────────────
    const sakura::core::NormRect mouseStage{ MOUSE_X - 0.015f, MOUSE_Y - 0.025f, MOUSE_W + 0.030f, MOUSE_H + 0.055f };
    renderer.DrawRoundedGradientRect(
        mouseStage, 0.018f,
        { 18, 24, 46, static_cast<uint8_t>(68 * opacity) },
        { 22, 26, 52, static_cast<uint8_t>(58 * opacity) },
        { 12, 16, 34, static_cast<uint8_t>(86 * opacity) },
        { 16, 20, 40, static_cast<uint8_t>(78 * opacity) }, 12, true);
    renderer.DrawRoundedRectOutlineGradient(
        mouseStage, 0.018f,
        feverOn ? sakura::core::Color{ 255, 228, 158, 185 } : ToCoreColor(skin.judgeLine, 92),
        feverOn ? sakura::core::Color{ 252, 188, 216, 135 } : ToCoreColor(skin.circleColor, 54), 0.0016f, 12);

    if (stageVis.pulseZoom > 0.01f)
    {
        const float pz = std::clamp(stageVis.pulseZoom, 0.0f, 1.0f);
        const float expand = 0.003f + 0.0085f * pz;
        const uint8_t auraA = static_cast<uint8_t>(std::clamp(std::round(158.0f * pz * opacity), 0.0f, 220.0f));
        const uint8_t softA = static_cast<uint8_t>(std::clamp(std::round(78.0f * pz * opacity), 0.0f, 140.0f));
        const sakura::core::Color pulseTop{
            static_cast<uint8_t>(std::clamp(stageVis.tintR, 0, 255)),
            static_cast<uint8_t>(std::clamp(stageVis.tintG, 0, 255)),
            static_cast<uint8_t>(std::clamp(stageVis.tintB, 0, 255)),
            auraA };
        const sakura::core::Color pulseBot = ToCoreColor(skin.judgeLine, static_cast<uint8_t>(auraA * 0.82f));
        const sakura::core::NormRect trackPulseRect{
            trackCard.x - expand, trackCard.y - expand,
            trackCard.width + expand * 2.0f, trackCard.height + expand * 2.0f };
        const sakura::core::NormRect mousePulseRect{
            mouseStage.x - expand, mouseStage.y - expand,
            mouseStage.width + expand * 2.0f, mouseStage.height + expand * 2.0f };

        renderer.SetBlendMode(sakura::core::BlendMode::Additive);
        renderer.DrawSoftShadow(trackCard, 0.015f, 0.011f + 0.010f * pz, pulseTop.WithAlpha(softA), 0.0f, 10);
        renderer.DrawRoundedRectOutlineGradient(
            trackPulseRect, 0.014f + expand, pulseTop, pulseBot, 0.0020f, 10);
        renderer.DrawSoftShadow(mouseStage, 0.019f, 0.011f + 0.010f * pz, pulseTop.WithAlpha(softA), 0.0f, 12);
        renderer.DrawRoundedRectOutlineGradient(
            mousePulseRect, 0.018f + expand, pulseTop, pulseBot, 0.0020f, 12);
        renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
    }

    const float mcx = MOUSE_X + MOUSE_W * 0.5f;
    const float mcy = MOUSE_Y + MOUSE_H * 0.5f;
    renderer.DrawCircleOutline(mcx, mcy, 0.115f, { 250, 216, 157, 24 }, 0.0010f, 64);
    if (!reducedMotion)
    {
        sakura::audio::AudioVisualizer::GetInstance().RenderCircle(
            renderer, mcx, mcy, 0.118f, { 246, 178, 206, 38 }, 0.42f);
    }

    sakura::ui::VisualStyle::DrawBadgePill(
        renderer, { TRACK_X - 0.004f, 0.092f, 0.140f, 0.022f },
        "KEYS · 4K + SPACE", m_fontSmall, 0.0125f,
        { 36, 30, 58, 185 }, { 250, 216, 157, 125 }, { 250, 220, 168, 235 });
    const float mouseBadgeX = (m_options.isCourseMode && sakura::game::CourseSession::GetInstance().IsActive())
        ? (MOUSE_X + MOUSE_W - 0.133f)
        : (MOUSE_X - 0.012f);
    sakura::ui::VisualStyle::DrawBadgePill(
        renderer, { mouseBadgeX, 0.092f, 0.145f, 0.022f },
        "MOUSE · 丝滑旋律", m_fontSmall, 0.013f,
        { 30, 36, 62, 185 }, { 246, 178, 206, 125 }, { 246, 184, 212, 235 });
}

// ── RenderKeyboardNotes ───────────────────────────────────────────────────────
void SceneGame::RenderKeyboardNotes(sakura::core::Renderer& renderer)
{
    if (m_gameState.GetPhase() == sakura::game::GamePhase::Idle) return;

    const auto& skin = sakura::core::SkinManager::GetInstance().GetActiveSkin();
    const sakura::core::Color chordTop = ToCoreColor(skin.chordColor);
    const sakura::core::Color chordBot{
        static_cast<uint8_t>(std::max(0, static_cast<int>(chordTop.r) - 10)),
        static_cast<uint8_t>(std::max(0, static_cast<int>(chordTop.g) - 30)),
        static_cast<uint8_t>(std::max(0, static_cast<int>(chordTop.b) - 38)),
        chordTop.a };

    const bool glowOn = sakura::core::Config::GetInstance().Get<bool>("graphics.glow", true);
    const int now = m_gameState.GetCurrentTime();
    const float curSv = m_gameState.GetCurrentSVSpeed(now);
    auto activeNotes = m_gameState.GetActiveKeyboardNotes();
    const bool hasVisualMod =
        (m_options.modFlags & (sakura::game::ModBit(sakura::game::ModFlags::Hidden) |
                               sakura::game::ModBit(sakura::game::ModFlags::FadeIn))) != 0;
    constexpr float kTrackSpawnTopY = 0.118f;
    const auto calcKbModAlpha = [&](float yPos) -> float
    {
        if (!hasVisualMod) return 1.0f;
        const float normalizedProgress = std::clamp(
            (yPos - kTrackSpawnTopY) / (JUDGE_LINE_Y - kTrackSpawnTopY), 0.0f, 1.0f);
        return std::clamp(sakura::game::ComputeModNoteAlpha(m_options.modFlags, normalizedProgress), 0.0f, 1.0f);
    };

    const auto chordGroups = sakura::game::FindKeyboardChordGroups(activeNotes, 6);
    for (const auto& group : chordGroups)
    {
        if (group.noteCount < 2) continue;
        const float chordY = CalcNoteRenderY(group.timeMs, now, curSv);
        if (chordY < 0.12f || chordY > JUDGE_LINE_Y) continue;

        const float tieX0 = (group.includesThumb || !group.hasStandard)
            ? (TRACK_X + 0.008f)
            : (GetLaneX(group.minLane) + LANE_W * 0.18f);
        const float tieX1 = (group.includesThumb || !group.hasStandard)
            ? (TRACK_X + TRACK_W - 0.008f)
            : (GetLaneX(group.maxLane) + LANE_W * 0.82f);
        const float tieW = std::max(0.010f, tieX1 - tieX0);
        const float vis = std::clamp((chordY - 0.12f) / 0.08f, 0.30f, 1.0f) * calcKbModAlpha(chordY);
        if (vis <= 0.005f) continue;

        if (glowOn)
        {
            renderer.SetBlendMode(sakura::core::BlendMode::Additive);
            renderer.DrawRoundedGradientRect(
                { tieX0 - 0.003f, chordY - 0.0060f, tieW + 0.006f, 0.0120f }, 0.005f,
                chordTop.WithAlpha(static_cast<uint8_t>(92 * vis)),
                chordTop.WithAlpha(static_cast<uint8_t>(92 * vis)),
                chordBot.WithAlpha(static_cast<uint8_t>(64 * vis)),
                chordBot.WithAlpha(static_cast<uint8_t>(64 * vis)), 6, true);
            renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
        }

        renderer.DrawRoundedGradientRect(
            { tieX0, chordY - 0.0026f, tieW, 0.0052f }, 0.0026f,
            chordTop.WithAlpha(static_cast<uint8_t>(228 * vis)),
            chordTop.WithAlpha(static_cast<uint8_t>(228 * vis)),
            chordBot.WithAlpha(static_cast<uint8_t>(216 * vis)),
            chordBot.WithAlpha(static_cast<uint8_t>(216 * vis)), 6, true);
        renderer.DrawLine(
            tieX0 + 0.003f, chordY, tieX1 - 0.003f, chordY,
            { 255, 252, 238, static_cast<uint8_t>(240 * vis) }, 0.0016f);
    }

    for (const auto& note : activeNotes)
    {
        if (note.isJudged && note.alpha <= 0.01f) continue;

        const bool isThumb = (note.lane == sakura::game::kThumbLaneIndex);
        const bool judgedHit = note.isJudged && (note.result != sakura::game::JudgeResult::Miss);
        const bool judgedMiss = note.isJudged && (note.result == sakura::game::JudgeResult::Miss);

        float ry    = CalcNoteRenderY(note.time, now, curSv);
        float lx    = isThumb ? (TRACK_X + 0.006f) : GetLaneX(note.lane);
        float nw    = isThumb ? (TRACK_W - 0.012f) : LANE_W;
        float alpha = note.alpha;

        float tailY = -999.0f;
        if (note.type == sakura::game::NoteType::Hold)
            tailY = CalcNoteRenderY(note.time + note.duration, now, curSv);

        if (note.type == sakura::game::NoteType::Tap)
        {
            if (judgedHit)
                ry = JUDGE_LINE_Y;
            if (ry < -0.05f || ry > 1.05f) continue;
            if (hasVisualMod && !judgedMiss)
                alpha *= calcKbModAlpha(ry);
            if (alpha <= 0.004f) continue;
        }
        else if (note.type == sakura::game::NoteType::Hold)
        {
            if (judgedHit)
            {
                ry    = std::min(ry, JUDGE_LINE_Y);
                tailY = std::min(tailY, JUDGE_LINE_Y);
            }
            if (tailY > 1.05f) continue;
            if (ry < -0.05f && tailY < -0.05f) continue;
        }
        else
        {
            if (ry < -0.05f || ry > 1.05f) continue;
            if (hasVisualMod && !judgedMiss)
                alpha *= calcKbModAlpha(ry);
            if (alpha <= 0.004f) continue;
        }

        bool isChordNote = false;
        if (!note.isJudged)
        {
            for (const auto& group : chordGroups)
            {
                if (group.noteCount >= 2 && note.time >= group.timeMs && note.time - group.timeMs <= 6)
                {
                    isChordNote = true;
                    break;
                }
            }
        }

        const bool outerLane = (note.lane == 0 || note.lane == LANE_COUNT - 1);
        sakura::core::Color gemTop = isThumb
            ? ScaleSkinAlpha(skin.thumbGemTop, alpha)
            : (outerLane
                ? ScaleSkinAlpha(skin.outerGemTop, alpha)
                : ScaleSkinAlpha(skin.innerGemTop, alpha));
        sakura::core::Color gemBot = isThumb
            ? ScaleSkinAlpha(skin.thumbGemBot, alpha)
            : (outerLane
                ? ScaleSkinAlpha(skin.outerGemBot, alpha)
                : ScaleSkinAlpha(skin.innerGemBot, alpha));
        sakura::core::Color rimGold = ScaleSkinAlpha(skin.chordColor, alpha);

        if (judgedMiss)
        {
            gemTop  = { 138, 76, 86, static_cast<uint8_t>(188 * alpha) };
            gemBot  = { 76, 44, 54, static_cast<uint8_t>(176 * alpha) };
            rimGold = { 156, 92, 102, static_cast<uint8_t>(168 * alpha) };
        }

        const float kbSw = std::max(1.0f, static_cast<float>(renderer.GetScreenWidth()));
        const float kbSh = std::max(1.0f, static_cast<float>(renderer.GetScreenHeight()));
        const float kbShort = std::min(kbSw, kbSh);
        const float kbSxAspect = kbShort / kbSw;
        const float kbSyAspect = kbShort / kbSh;
        const float kbGlowScale = m_stageVfx.glowRadiusScale;

        switch (note.type)
        {
        case sakura::game::NoteType::Tap:
        {
            const float centerX = lx + nw * 0.5f;
            const float widthScale = judgedHit ? (1.0f + 0.38f * (1.0f - alpha)) : 1.0f;
            const float tapW = (nw - 0.008f) * widthScale;
            const float tapH = judgedHit
                ? (NOTE_H * (0.22f + 0.78f * alpha))
                : (NOTE_H * (isThumb ? 0.88f : 1.08f));
            const sakura::core::NormRect gemRect{ centerX - tapW * 0.5f, ry - tapH * 0.5f, tapW, tapH };

            if (judgedHit)
            {
                const float flareGrow = 1.0f + (1.0f - alpha) * 1.45f;
                const float dR = (isThumb ? 0.026f : 0.021f) * flareGrow;
                const sakura::core::Color flareCore{ 255, 252, 238, static_cast<uint8_t>(242 * alpha) };
                const sakura::core::Color flareRim  = rimGold.WithAlpha(static_cast<uint8_t>(205 * alpha));
                renderer.SetBlendMode(sakura::core::BlendMode::Additive);
                renderer.DrawRadialGradient(centerX, JUDGE_LINE_Y,
                    tapW * 0.76f * kbGlowScale, NOTE_H * 2.25f * kbGlowScale,
                    { 255, 250, 228, static_cast<uint8_t>(215 * alpha) }, { 252, 214, 144, 0 }, 28);
                renderer.DrawQuad(
                    { centerX, JUDGE_LINE_Y - dR * kbSyAspect },
                    { centerX + dR * kbSxAspect, JUDGE_LINE_Y },
                    { centerX, JUDGE_LINE_Y + dR * kbSyAspect },
                    { centerX - dR * kbSxAspect, JUDGE_LINE_Y },
                    flareCore, flareRim, flareCore, flareRim);
                renderer.DrawLine(centerX - tapW * 0.66f, JUDGE_LINE_Y, centerX + tapW * 0.66f, JUDGE_LINE_Y,
                    { 255, 252, 240, static_cast<uint8_t>(232 * alpha) }, 0.0026f);
                renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
            }
            else if (glowOn && !judgedMiss)
            {
                renderer.SetBlendMode(sakura::core::BlendMode::Additive);
                renderer.DrawRadialGradient(centerX, ry, nw * 0.55f * kbGlowScale, NOTE_H * 1.45f * kbGlowScale,
                    gemTop.WithAlpha(static_cast<uint8_t>(82 * alpha)), gemTop.WithAlpha(0), 24);
                renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
            }

            const sakura::core::Color drawTop = judgedHit
                ? sakura::core::Color{ 255, 250, 234, static_cast<uint8_t>(248 * alpha) }
                : gemTop;
            const sakura::core::Color drawBot = judgedHit
                ? sakura::core::Color{ 252, 222, 162, static_cast<uint8_t>(225 * alpha) }
                : gemBot;
            renderer.DrawRoundedGradientRect(gemRect, 0.006f, drawTop, drawTop, drawBot, drawBot, 8, true);
            if (!judgedMiss)
            {
                renderer.DrawRoundedRect(
                    { gemRect.x + 0.005f, gemRect.y + tapH * 0.12f, std::max(0.004f, gemRect.width - 0.010f), tapH * 0.34f },
                    0.003f, { 255, 252, 250, static_cast<uint8_t>(145 * alpha) }, true, 6);
            }
            renderer.DrawRoundedRectOutlineGradient(gemRect, 0.006f, rimGold, drawTop, 0.0016f, 8);

            if (isChordNote)
            {
                const sakura::core::NormRect chordFrame{
                    gemRect.x - 0.0022f, gemRect.y - 0.0022f,
                    gemRect.width + 0.0044f, gemRect.height + 0.0044f
                };
                renderer.DrawRoundedRectOutlineGradient(
                    chordFrame, 0.0075f,
                    chordTop.WithAlpha(static_cast<uint8_t>(250 * alpha)),
                    chordBot.WithAlpha(static_cast<uint8_t>(235 * alpha)),
                    0.0022f, 8);
            }
            break;
        }
        case sakura::game::NoteType::Hold:
        {
            const bool isHolding = note.isJudged && (note.result == sakura::game::JudgeResult::None);
            const float headY = judgedHit ? std::min(ry, JUDGE_LINE_Y) : ry;
            const float topY = std::min(headY, tailY);
            const float botY = std::max(headY, tailY);
            const float bodyH = std::max(0.004f, botY - topY);

            const float headModA = (hasVisualMod && !judgedMiss) ? calcKbModAlpha(headY) : 1.0f;
            const float tailModA = (hasVisualMod && !judgedMiss) ? calcKbModAlpha(tailY) : 1.0f;
            const float bodyModA = (hasVisualMod && !judgedMiss)
                ? calcKbModAlpha((std::max(kTrackSpawnTopY, topY) + std::min(JUDGE_LINE_Y, botY)) * 0.5f)
                : 1.0f;
            const float headAlpha = alpha * headModA;
            const float tailAlpha = alpha * tailModA;
            const float bodyAlpha = alpha * bodyModA;

            // ── 3 层 Hold 长条：1. 半透琉璃护套 + 2. 高亮内芯 + 3. 尾端封帽 ─────
            const uint8_t sheathA = static_cast<uint8_t>((isHolding ? 156.0f : 118.0f) * bodyAlpha);
            const uint8_t coreA   = static_cast<uint8_t>((isHolding ? 242.0f : 204.0f) * bodyAlpha);
            const float padSheath = isThumb ? 0.020f : 0.0095f;
            const float padCore   = isThumb ? 0.056f : 0.0245f;
            const sakura::core::NormRect sheathRect{ lx + padSheath, topY, nw - padSheath * 2.0f, bodyH };
            const sakura::core::NormRect coreRect  { lx + padCore,   topY, nw - padCore   * 2.0f, bodyH };

            if (sheathA > 1)
            {
                const sakura::core::Color sheathTop = LerpCoreColor({ 18, 24, 46, sheathA }, gemBot.WithAlpha(sheathA), 0.45f);
                const sakura::core::Color sheathBot = LerpCoreColor({ 24, 30, 56, sheathA }, gemTop.WithAlpha(sheathA), 0.62f);
                renderer.DrawRoundedGradientRect(sheathRect, 0.0065f, sheathTop, sheathTop, sheathBot, sheathBot, 6, true);
                renderer.DrawRoundedRectOutlineGradient(
                    sheathRect, 0.0065f,
                    rimGold.WithAlpha(static_cast<uint8_t>(178 * bodyAlpha)),
                    gemTop.WithAlpha(static_cast<uint8_t>(132 * bodyAlpha)), 0.0012f, 6);
                renderer.DrawRoundedGradientRect(
                    coreRect, 0.0040f,
                    { 255, 250, 238, static_cast<uint8_t>(coreA * 0.86f) },
                    { 255, 250, 238, static_cast<uint8_t>(coreA * 0.86f) },
                    rimGold.WithAlpha(coreA),
                    rimGold.WithAlpha(coreA), 6, true);
                renderer.DrawLine(
                    lx + nw * 0.5f, topY + 0.002f, lx + nw * 0.5f, botY - 0.002f,
                    { 255, 253, 246, static_cast<uint8_t>(coreA * 0.92f) }, 0.0013f);
            }

            // 第三层：棱镜封口尾帽
            if (tailAlpha > 0.005f)
            {
                const float capX = lx + (isThumb ? 0.016f : 0.0075f);
                const float capW = nw - (isThumb ? 0.032f : 0.0150f);
                const sakura::core::NormRect tailCap{ capX, tailY - NOTE_H * 0.36f, capW, NOTE_H * 0.72f };
                renderer.DrawRoundedGradientRect(
                    tailCap, 0.005f,
                    { 255, 248, 232, static_cast<uint8_t>(228 * tailAlpha) },
                    { 255, 248, 232, static_cast<uint8_t>(228 * tailAlpha) },
                    rimGold.WithAlpha(static_cast<uint8_t>(212 * tailAlpha)),
                    gemTop.WithAlpha(static_cast<uint8_t>(205 * tailAlpha)), 6, true);
                renderer.DrawRoundedRectOutlineGradient(
                    tailCap, 0.005f,
                    { 255, 252, 244, static_cast<uint8_t>(242 * tailAlpha) },
                    rimGold.WithAlpha(static_cast<uint8_t>(185 * tailAlpha)), 0.0013f, 6);
            }

            // 头部琉璃晶石
            if (headAlpha > 0.005f)
            {
                const sakura::core::Color headRim = rimGold.WithAlpha(static_cast<uint8_t>(rimGold.a * headModA));
                const sakura::core::Color headGem = gemTop.WithAlpha(static_cast<uint8_t>(gemTop.a * headModA));
                const sakura::core::NormRect headRect{ lx + 0.004f, headY - NOTE_H * 0.54f, nw - 0.008f, NOTE_H * 1.08f };
                renderer.DrawRoundedGradientRect(headRect, 0.006f, headRim, headRim, headGem, headGem, 8, true);
                renderer.DrawRoundedRectOutlineGradient(headRect, 0.006f, { 255, 252, 244, static_cast<uint8_t>(245 * headAlpha) }, headRim, 0.0016f, 8);
                if (isChordNote)
                {
                    const sakura::core::NormRect chordFrame{
                        headRect.x - 0.0022f, headRect.y - 0.0022f,
                        headRect.width + 0.0044f, headRect.height + 0.0044f
                    };
                    renderer.DrawRoundedRectOutlineGradient(
                        chordFrame, 0.0075f,
                        chordTop.WithAlpha(static_cast<uint8_t>(250 * headAlpha)),
                        chordBot.WithAlpha(static_cast<uint8_t>(235 * headAlpha)),
                        0.0022f, 8);
                }
            }

            if (isHolding)
            {
                const float cx = lx + nw * 0.5f;
                const float spin = m_judgePulsePhase * 220.0f;
                const float holdDiamondR = 0.014f * (0.90f + 0.15f * std::sin(m_judgePulsePhase * 12.0f));
                renderer.SetBlendMode(sakura::core::BlendMode::Additive);
                renderer.DrawRadialGradient(cx, JUDGE_LINE_Y, nw * 0.56f * kbGlowScale, 0.045f * kbGlowScale,
                    { 252, 224, 166, 132 }, { 246, 178, 206, 0 }, 32);
                renderer.DrawQuad(
                    { cx, JUDGE_LINE_Y - holdDiamondR * kbSyAspect },
                    { cx + holdDiamondR * kbSxAspect, JUDGE_LINE_Y },
                    { cx, JUDGE_LINE_Y + holdDiamondR * kbSyAspect },
                    { cx - holdDiamondR * kbSxAspect, JUDGE_LINE_Y },
                    { 255, 252, 238, 215 }, { 252, 220, 158, 185 },
                    { 255, 252, 238, 215 }, { 246, 178, 206, 185 });
                renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
                renderer.DrawArc(cx, JUDGE_LINE_Y, 0.024f, spin, spin + 140.0f, { 252, 228, 172, 230 }, 0.0020f, 24);
                renderer.DrawArc(cx, JUDGE_LINE_Y, 0.024f, spin + 180.0f, spin + 320.0f, { 246, 178, 206, 220 }, 0.0020f, 24);
            }
            break;
        }
        default:
            break;
        }
    }
}

// ── RenderSynergyLinkArcs ─────────────────────────────────────────────────────
void SceneGame::RenderSynergyLinkArcs(sakura::core::Renderer& renderer)
{
    if (m_gameState.GetPhase() == sakura::game::GamePhase::Idle) return;

    const auto& cfg = sakura::core::Config::GetInstance();
    const bool glowOn = cfg.Get<bool>("graphics.glow", true);
    const bool reducedMotion = cfg.Get<bool>("graphics.reduced_motion", false);
    const bool lowDistraction = cfg.Get<bool>("gameplay.low_distraction", false);
    const int now = m_gameState.GetCurrentTime();
    const float curSv = m_gameState.GetCurrentSVSpeed(now);
    const auto activeKb = m_gameState.GetActiveKeyboardNotes();
    const auto activeMs = m_gameState.GetActiveMouseNotes();
    if (activeKb.empty() || activeMs.empty()) return;

    const bool hasVisualMod =
        (m_options.modFlags & (sakura::game::ModBit(sakura::game::ModFlags::Hidden) |
                               sakura::game::ModBit(sakura::game::ModFlags::FadeIn))) != 0;
    const float sw = std::max(1.0f, static_cast<float>(renderer.GetScreenWidth()));
    const float sh = std::max(1.0f, static_cast<float>(renderer.GetScreenHeight()));
    const float minDim = std::min(sw, sh);
    const float sxAspect = minDim / sw;
    const float syAspect = minDim / sh;
    const float edge = std::min(sw * MOUSE_W, sh * MOUSE_H);

    std::vector<sakura::core::RibbonNode> auraNodes;
    std::vector<sakura::core::RibbonNode> coreNodes;

    for (const auto& mn : activeMs)
    {
        if (mn.isJudged || mn.linkId <= 0) continue;
        if (mn.time - now > m_approachMs) continue;
        float msAlpha = mn.alpha;
        if (hasVisualMod)
        {
            const float msProg = std::clamp(
                1.0f - static_cast<float>(mn.time - now) / static_cast<float>(std::max(1, m_approachMs)), 0.0f, 1.0f);
            msAlpha *= std::clamp(sakura::game::ComputeModNoteAlpha(m_options.modFlags, msProg), 0.0f, 1.0f);
        }
        if (msAlpha <= 0.02f) continue;

        const float mx = MOUSE_X + mn.x * MOUSE_W;
        const float my = MOUSE_Y + mn.y * MOUSE_H;
        const float msRadius = sakura::game::Judge::GetMouseHitTolerance(mn) * edge / minDim;

        for (const auto& kb : activeKb)
        {
            if (kb.isJudged || kb.linkId != mn.linkId) continue;
            const float ky = CalcNoteRenderY(kb.time, now, curSv);
            if (ky < 0.115f || ky > JUDGE_LINE_Y + 0.020f) continue;
            float kbAlpha = kb.alpha;
            if (hasVisualMod)
            {
                const float kbProg = std::clamp((ky - 0.118f) / (JUDGE_LINE_Y - 0.118f), 0.0f, 1.0f);
                kbAlpha *= std::clamp(sakura::game::ComputeModNoteAlpha(m_options.modFlags, kbProg), 0.0f, 1.0f);
            }
            const float pairVis = std::clamp(std::min(msAlpha, kbAlpha), 0.0f, 1.0f);
            if (pairVis <= 0.02f) continue;

            const float kx = (kb.lane == sakura::game::kThumbLaneIndex)
                ? (TRACK_X + TRACK_W * 0.5f)
                : (GetLaneX(kb.lane) + LANE_W * 0.5f);
            const float arcPhase = reducedMotion ? 0.0f : (m_judgePulsePhase * 2.8f);
            const auto sampled = sakura::effects::SampleSynergyLinkArc(
                sakura::effects::StagePoint{ kx, ky },
                sakura::effects::StagePoint{ mx, my },
                std::max(4, m_stageVfx.linkArcSamples),
                m_stageVfx.linkArcSagNorm,
                arcPhase);
            if (sampled.size() < 2) continue;

            const int nPts = static_cast<int>(sampled.size());
            auraNodes.clear();
            coreNodes.clear();
            auraNodes.reserve(sampled.size());
            coreNodes.reserve(sampled.size());
            constexpr float kPiVal = 3.14159265358979323846f;
            const float pulsePos = reducedMotion ? 0.5f : std::fmod(m_judgePulsePhase * 1.45f, 1.0f);

            for (int i = 0; i < nPts; ++i)
            {
                const float u = static_cast<float>(i) / static_cast<float>(std::max(1, nPts - 1));
                const float midBell = std::sin(u * kPiVal);
                const float pulseBoost = (!reducedMotion && !lowDistraction)
                    ? std::exp(-18.0f * (u - pulsePos) * (u - pulsePos))
                    : 0.0f;
                const sakura::core::Color goldGlow  { 255, 224, 144, static_cast<uint8_t>(std::round(138.0f * pairVis)) };
                const sakura::core::Color pinkGlow  { 248, 168, 210, static_cast<uint8_t>(std::round(138.0f * pairVis)) };
                const sakura::core::Color auraCol   = LerpCoreColor(goldGlow, pinkGlow, u);
                const sakura::core::Color goldCore  { 255, 244, 192, static_cast<uint8_t>(std::round(236.0f * pairVis)) };
                const sakura::core::Color pinkCore  { 252, 188, 218, static_cast<uint8_t>(std::round(236.0f * pairVis)) };
                const sakura::core::Color strCore   = LerpCoreColor(
                    LerpCoreColor(goldCore, pinkCore, u),
                    { 255, 252, 244, static_cast<uint8_t>(std::round(252.0f * pairVis)) },
                    0.35f * pulseBoost);
                const sakura::core::Color strEdge   = auraCol.WithAlpha(static_cast<uint8_t>(std::round(108.0f * pairVis)));

                auraNodes.push_back({
                    sampled[static_cast<std::size_t>(i)].x,
                    sampled[static_cast<std::size_t>(i)].y,
                    (0.0082f + 0.0046f * midBell) * m_stageVfx.glowRadiusScale,
                    auraCol,
                    auraCol.WithAlpha(0)
                });
                coreNodes.push_back({
                    sampled[static_cast<std::size_t>(i)].x,
                    sampled[static_cast<std::size_t>(i)].y,
                    0.0028f + 0.0012f * midBell + 0.0010f * pulseBoost,
                    strCore,
                    strEdge
                });
            }

            if (glowOn)
            {
                renderer.SetBlendMode(sakura::core::BlendMode::Additive);
                renderer.DrawRibbonStrip(auraNodes.data(), nPts, true);
                renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
            }
            renderer.DrawRibbonStrip(coreNodes.data(), nPts, true);

            const float anchorD = 0.0085f;
            const uint8_t anchorA = static_cast<uint8_t>(std::round(220.0f * pairVis));
            renderer.DrawQuad(
                { kx, ky - anchorD * syAspect }, { kx + anchorD * sxAspect, ky },
                { kx, ky + anchorD * syAspect }, { kx - anchorD * sxAspect, ky },
                { 255, 248, 224, anchorA }, { 255, 222, 152, anchorA },
                { 255, 248, 224, anchorA }, { 248, 176, 210, anchorA });
            renderer.DrawCircleOutline(mx, my, msRadius * 1.15f,
                { 255, 232, 168, static_cast<uint8_t>(std::round(218.0f * pairVis)) }, 0.0019f, 52);
            renderer.DrawCircleOutline(mx, my, msRadius * 1.25f,
                { 250, 182, 214, static_cast<uint8_t>(std::round(162.0f * pairVis)) }, 0.0013f, 52);
        }
    }
}

// ── RenderMouseNotes ──────────────────────────────────────────────────────────
void SceneGame::RenderMouseNotes(sakura::core::Renderer& renderer)
{
    if (m_gameState.GetPhase() == sakura::game::GamePhase::Idle) return;

    const auto& cfg = sakura::core::Config::GetInstance();
    const auto& skin = sakura::core::SkinManager::GetInstance().GetActiveSkin();
    const bool glowOn = cfg.Get<bool>("graphics.glow", true);
    const bool msReducedMotion = cfg.Get<bool>("graphics.reduced_motion", false);
    const bool msLowDistraction = cfg.Get<bool>("gameplay.low_distraction", false);
    const bool feverActive = m_session.Score().IsFeverActive();
    int now = m_gameState.GetCurrentTime();
    auto activeNotes = m_gameState.GetActiveMouseNotes();
    const bool hasVisualMod =
        (m_options.modFlags & (sakura::game::ModBit(sakura::game::ModFlags::Hidden) |
                               sakura::game::ModBit(sakura::game::ModFlags::FadeIn))) != 0;
    const auto calcMsModAlpha = [&](int noteTimeMs) -> float
    {
        if (!hasVisualMod) return 1.0f;
        const float normalizedProgress = std::clamp(
            1.0f - static_cast<float>(noteTimeMs - now) / static_cast<float>(std::max(1, m_approachMs)),
            0.0f, 1.0f);
        return std::clamp(sakura::game::ComputeModNoteAlpha(m_options.modFlags, normalizedProgress), 0.0f, 1.0f);
    };

    const float msSw = std::max(1.0f, static_cast<float>(renderer.GetScreenWidth()));
    const float msSh = std::max(1.0f, static_cast<float>(renderer.GetScreenHeight()));
    const float msMinDim = std::min(msSw, msSh);
    const float msSxAspect = msMinDim / msSw;
    const float msSyAspect = msMinDim / msSh;
    const float msGlowScale = m_stageVfx.glowRadiusScale;
    const int   ringSegs = std::clamp(m_stageVfx.approachRingSegments, 28, 128);
    const float baseApproachStroke = std::clamp(m_stageVfx.approachStrokeNorm, 0.0012f, 0.0060f);
    std::vector<sakura::core::NormPoint> sliderCurveSamples;
    std::vector<float> sliderCumLengths;

    auto drawGradientApproachRing = [&](float sx,
                                        float sy,
                                        float ringRadius,
                                        const sakura::core::Color& noteColor,
                                        const sakura::game::GuidanceColor& startAccent,
                                        const sakura::game::GuidanceColor& endAccent,
                                        uint8_t ringAlpha,
                                        int noteTimeMs)
    {
        const auto warmStyle = sakura::game::BuildWarmApproachRingStyle(
            noteTimeMs,
            now,
            m_approachMs,
            { noteColor.r, noteColor.g, noteColor.b, ringAlpha },
            startAccent,
            endAccent,
            ringSegs,
            feverActive,
            msLowDistraction);
        DrawWarmSegmentedRing(renderer, sx, sy, ringRadius, baseApproachStroke, warmStyle, glowOn, msGlowScale);
    };

    const auto activeKbNotes = m_gameState.GetActiveKeyboardNotes();
    const float curSv = m_gameState.GetCurrentSVSpeed(now);
    const auto syncPairs = sakura::game::FindCrossZoneSyncPairs(activeKbNotes, activeNotes, 8);

    const sakura::game::MouseNote* prevUnjudged = nullptr;
    for (const auto& nextNote : activeNotes)
    {
        if (nextNote.isJudged) continue;
        if (prevUnjudged != nullptr)
        {
            const int deltaMs = nextNote.time - prevUnjudged->time;
            if (deltaMs > 0 && deltaMs <= 900 &&
                prevUnjudged->time - now <= m_approachMs &&
                nextNote.time - now <= std::max(m_approachMs, 900))
            {
                const float fromNormX = (prevUnjudged->type == sakura::game::NoteType::Slider && !prevUnjudged->sliderPath.empty())
                    ? prevUnjudged->sliderPath.back().first
                    : prevUnjudged->x;
                const float fromNormY = (prevUnjudged->type == sakura::game::NoteType::Slider && !prevUnjudged->sliderPath.empty())
                    ? prevUnjudged->sliderPath.back().second
                    : prevUnjudged->y;
                const float x0 = MOUSE_X + fromNormX * MOUSE_W;
                const float y0 = MOUSE_Y + fromNormY * MOUSE_H;
                const float x1 = MOUSE_X + nextNote.x * MOUSE_W;
                const float y1 = MOUSE_Y + nextNote.y * MOUSE_H;
                const float dx = x1 - x0;
                const float dy = y1 - y0;
                const float dist = std::sqrt(dx * dx + dy * dy);
                if (dist > 0.012f)
                {
                    const float trim = std::min(0.028f, dist * 0.28f);
                    const float ux = dx / dist;
                    const float uy = dy / dist;
                    const sakura::core::NormPoint p0{ x0 + ux * trim, y0 + uy * trim };
                    const sakura::core::NormPoint p1{ x1 - ux * trim, y1 - uy * trim };
                    const sakura::core::NormPoint pm{ (p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f };
                    const float timeFade = 1.0f - 0.52f * (static_cast<float>(deltaMs) / 900.0f);
                    const float appearFade = std::clamp(
                        1.0f - static_cast<float>(std::max(0, nextNote.time - now)) /
                            static_cast<float>(std::max(1, std::max(m_approachMs, 900))),
                        0.18f, 1.0f);
                    const float visAlpha = timeFade * appearFade *
                        std::min(prevUnjudged->alpha * calcMsModAlpha(prevUnjudged->time),
                                 nextNote.alpha * calcMsModAlpha(nextNote.time));
                    const uint8_t startA = static_cast<uint8_t>(96.0f * visAlpha);
                    const uint8_t endA   = static_cast<uint8_t>(42.0f * visAlpha);
                    if (startA > 1 || endA > 1)
                    {
                        const std::array<sakura::core::NormPoint, 3> guidePts = { p0, pm, p1 };
                        renderer.DrawCatmullRomRibbon(
                            guidePts.data(), 3, 0.0024f, 0.0015f,
                            { 252, 224, 170, startA },
                            { 246, 182, 210, endA },
                            { 252, 224, 170, static_cast<uint8_t>(startA * 0.30f) },
                            { 246, 182, 210, 0 }, 4, true);
                    }
                }
            }
        }
        prevUnjudged = &nextNote;
    }

    for (size_t mi = 0; mi < activeNotes.size(); ++mi)
    {
        const auto& note = activeNotes[mi];
        if (note.isJudged && note.alpha <= 0.01f) continue;
        if (note.time - now > m_approachMs) continue;

        const bool judgedMiss = note.isJudged && (note.result == sakura::game::JudgeResult::Miss);
        const float modNoteA  = judgedMiss ? 1.0f : calcMsModAlpha(note.time);
        const float effAlpha  = std::clamp(note.alpha * modNoteA, 0.0f, 1.0f);
        if (effAlpha <= 0.004f && note.type != sakura::game::NoteType::Slider) continue;

        float scale = CalcApproachScale(note.time, now);
        uint8_t alpha = static_cast<uint8_t>(effAlpha * 235.0f);
        if (alpha == 0 && note.type == sakura::game::NoteType::Slider) continue;
        const float edge = std::min(msSw * MOUSE_W, msSh * MOUSE_H);
        const float radius = sakura::game::Judge::GetMouseHitTolerance(note) * edge / msMinDim;
        const float noteSX = MOUSE_X + note.x * MOUSE_W;
        const float noteSY = MOUSE_Y + note.y * MOUSE_H;

        if (!note.isJudged && note.linkId <= 0 && !msLowDistraction)
        {
            for (const auto& sp : syncPairs)
            {
                if (sp.msIndex != mi || sp.kbIndex >= activeKbNotes.size()) continue;
                const auto& kb = activeKbNotes[sp.kbIndex];
                if (kb.isJudged || kb.linkId > 0) continue;
                const float kx = (kb.lane == sakura::game::kThumbLaneIndex)
                    ? (TRACK_X + TRACK_W * 0.5f)
                    : (GetLaneX(kb.lane) + LANE_W * 0.5f);
                const float ky = std::clamp(CalcNoteRenderY(kb.time, now, curSv), 0.12f, JUDGE_LINE_Y);
                const std::array<sakura::core::NormPoint, 3> tether = {
                    sakura::core::NormPoint{ kx, ky },
                    sakura::core::NormPoint{ (kx + noteSX) * 0.5f, std::min(ky, noteSY) - 0.028f },
                    sakura::core::NormPoint{ noteSX, noteSY }
                };
                renderer.DrawCatmullRomRibbon(tether.data(), 3, 0.0026f, 0.0026f,
                    { 255, 232, 168, static_cast<uint8_t>(alpha * 0.52f) },
                    { 250, 206, 148, static_cast<uint8_t>(alpha * 0.48f) },
                    { 255, 224, 152, static_cast<uint8_t>(alpha * 0.16f) },
                    { 246, 178, 206, 0 }, 5, true);
                break;
            }
        }

        if (note.requireLane >= 0 && !note.isJudged)
        {
            renderer.DrawCircleOutline(noteSX, noteSY, radius * 1.18f,
                { 255, 228, 158, static_cast<uint8_t>(alpha * 0.90f) }, 0.0018f, 48);
            const std::string badgeText = std::string(ModifierBadgeLabel(note.requireLane)) + " + HIT";
            sakura::ui::VisualStyle::DrawBadgePill(renderer,
                { noteSX - 0.045f, noteSY - radius - 0.030f, 0.090f, 0.020f },
                badgeText, m_fontSmall, 0.012f,
                { 46, 32, 66, static_cast<uint8_t>(alpha * 0.92f) },
                { 255, 226, 158, alpha },
                { 255, 236, 184, alpha });
        }

        switch (note.type)
        {
        case sakura::game::NoteType::Circle:
        {
            const float sx = noteSX;
            const float sy = noteSY;
            const sakura::core::Color noteColor = judgedMiss
                ? sakura::core::Color{ 148, 82, 96, alpha }
                : ToCoreColor(skin.circleColor, alpha);
            const sakura::core::Color outerRingCol = judgedMiss
                ? sakura::core::Color{ 176, 102, 114, alpha }
                : ToCoreColor(skin.chordColor, alpha);
            const sakura::core::Color circleBright{
                static_cast<uint8_t>(std::min(255, static_cast<int>(noteColor.r) + 22)),
                static_cast<uint8_t>(std::min(255, static_cast<int>(noteColor.g) + 32)),
                static_cast<uint8_t>(std::min(255, static_cast<int>(noteColor.b) + 26)),
                alpha };

            if (glowOn && !judgedMiss)
            {
                renderer.SetBlendMode(sakura::core::BlendMode::Additive);
                renderer.DrawRadialGradient(sx, sy, radius * 1.48f * msGlowScale, radius * 1.48f * msGlowScale,
                    noteColor.WithAlpha(static_cast<uint8_t>(alpha * 0.36f)), noteColor.WithAlpha(0), ringSegs);
                renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
            }

            // 同心双环琉璃圆圈：烟熏琉璃底盘 + 外层鎏金环 + 内层晶石同心环 + 中心星芒核
            renderer.DrawRadialGradient(sx, sy, radius, radius,
                { 28, 24, 48, static_cast<uint8_t>(alpha * 0.56f) },
                noteColor.WithAlpha(static_cast<uint8_t>(alpha * 0.34f)), ringSegs);
            renderer.DrawRingGradient(sx, sy, radius * 0.80f, radius,
                outerRingCol.WithAlpha(static_cast<uint8_t>(alpha * 0.18f)),
                noteColor.WithAlpha(static_cast<uint8_t>(alpha * 0.56f)), ringSegs);
            renderer.DrawRingGradient(sx, sy, radius * 0.46f, radius * 0.58f,
                circleBright.WithAlpha(static_cast<uint8_t>(alpha * 0.14f)),
                circleBright.WithAlpha(static_cast<uint8_t>(alpha * 0.44f)), ringSegs);
            if (!judgedMiss)
            {
                renderer.DrawArc(sx, sy, radius * 0.86f, 205.0f, 325.0f,
                    { 255, 252, 246, static_cast<uint8_t>(alpha * 0.52f) }, 0.0014f, ringSegs);
            }
            renderer.DrawCircleOutline(sx, sy, radius, outerRingCol, 0.0024f, ringSegs);
            renderer.DrawCircleOutline(sx, sy, radius * 0.58f,
                circleBright.WithAlpha(static_cast<uint8_t>(alpha * 0.86f)), 0.0015f, ringSegs);

            const float d = radius * 0.20f;
            renderer.DrawQuad(
                { sx, sy - d * msSyAspect }, { sx + d * msSxAspect, sy },
                { sx, sy + d * msSyAspect }, { sx - d * msSxAspect, sy },
                { 255, 248, 232, alpha }, circleBright,
                { 255, 248, 232, alpha }, circleBright);

            if (!note.isJudged)
            {
                drawGradientApproachRing(
                    sx, sy, radius * scale, noteColor,
                    { skin.approachStart.r, skin.approachStart.g, skin.approachStart.b, static_cast<uint8_t>(alpha * 0.86f) },
                    { skin.approachEnd.r, skin.approachEnd.g, skin.approachEnd.b, static_cast<uint8_t>(alpha * 0.92f) },
                    static_cast<uint8_t>(alpha * 0.88f), note.time);
            }
            break;
        }
        case sakura::game::NoteType::Slider:
        {
            const float sx = MOUSE_X + note.x * MOUSE_W;
            const float sy = MOUSE_Y + note.y * MOUSE_H;

            auto& msNotes = m_gameState.GetMouseNotes();
            const int noteIndex = static_cast<int>(&note - msNotes.data());
            const sakura::game::SliderState* ssPtr = nullptr;
            for (const auto& s : m_session.Sliders())
            {
                if (s.noteIndex == noteIndex) { ssPtr = &s; break; }
            }
            const bool isActive = (ssPtr != nullptr && ssPtr->headJudged);
            const float sliderProgT = isActive
                ? std::clamp(static_cast<float>(now - note.time) / static_cast<float>(std::max(1, note.sliderDuration)), 0.0f, 1.0f)
                : 0.0f;
            const int sliderSubs = std::clamp(m_stageVfx.sliderSubdivisions, 2, 24);

            std::vector<sakura::core::NormPoint> pts;
            pts.reserve(note.sliderPath.size() + 1);
            pts.push_back({ sx, sy });
            for (const auto& [wpx, wpy] : note.sliderPath)
                pts.push_back({ MOUSE_X + wpx * MOUSE_W, MOUSE_Y + wpy * MOUSE_H });

            if (pts.size() >= 2)
            {
                const int nPts = static_cast<int>(pts.size());
                // 第 1 层：外层丝绸柔光晕（Additive Catmull-Rom）
                if (glowOn)
                {
                    const uint8_t outerGlowA = static_cast<uint8_t>(alpha * (isActive ? 0.44f : 0.28f));
                    const sakura::core::Color glowStart = ToCoreColor(skin.sliderCore, outerGlowA);
                    const sakura::core::Color glowEnd   = ToCoreColor(skin.sliderEdge, static_cast<uint8_t>(outerGlowA * 0.82f));
                    renderer.SetBlendMode(sakura::core::BlendMode::Additive);
                    renderer.DrawCatmullRomRibbon(
                        pts.data(), nPts,
                        radius * (isActive ? 1.46f : 1.24f) * msGlowScale,
                        radius * (isActive ? 1.24f : 1.04f) * msGlowScale,
                        glowStart, glowEnd, glowStart.WithAlpha(0), glowEnd.WithAlpha(0),
                        sliderSubs, true);
                    renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
                }
                // 第 2 层：黑曜石深色轨道槽与金青琉璃边沿
                const uint8_t borderA = static_cast<uint8_t>(alpha * (isActive ? 0.78f : 0.62f));
                renderer.DrawCatmullRomRibbon(
                    pts.data(), nPts, radius * 0.90f, radius * 0.78f,
                    ToCoreColor(skin.sliderCore, borderA), ToCoreColor(skin.sliderEdge, static_cast<uint8_t>(borderA * 0.85f)),
                    ToCoreColor(skin.sliderCore, static_cast<uint8_t>(borderA * 0.45f)), ToCoreColor(skin.sliderEdge, 0),
                    sliderSubs, true);
                const uint8_t darkTrackA = static_cast<uint8_t>(alpha * (isActive ? 0.86f : 0.76f));
                renderer.DrawCatmullRomRibbon(
                    pts.data(), nPts, radius * 0.76f, radius * 0.64f,
                    { 12, 16, 34, darkTrackA }, { 16, 20, 40, darkTrackA },
                    { 22, 28, 52, static_cast<uint8_t>(darkTrackA * 0.90f) },
                    { 24, 32, 56, static_cast<uint8_t>(darkTrackA * 0.86f) },
                    sliderSubs, true);
                // 第 3 层：高亮丝绸流光中芯
                const uint8_t silkCoreA = static_cast<uint8_t>(alpha * (isActive ? 0.96f : 0.80f));
                const uint8_t silkAuraA = static_cast<uint8_t>(alpha * (isActive ? 0.56f : 0.38f));
                const sakura::core::Color silkStart = LerpCoreColor(ToCoreColor(skin.sliderCore, silkCoreA), { 255, 250, 236, silkCoreA }, 0.45f);
                const sakura::core::Color silkEnd   = LerpCoreColor(ToCoreColor(skin.sliderEdge, silkCoreA), { 248, 186, 216, silkCoreA }, 0.35f);
                renderer.DrawCatmullRomRibbon(
                    pts.data(), nPts,
                    radius * (isActive ? 0.34f : 0.25f),
                    radius * (isActive ? 0.22f : 0.16f),
                    silkStart, silkEnd,
                    ToCoreColor(skin.sliderCore, silkAuraA), ToCoreColor(skin.sliderEdge, static_cast<uint8_t>(silkAuraA * 0.75f)),
                    sliderSubs, true);

                // 第 4 层：沿路径流动的导向折纹箭头（Chevrons）
                SampleCatmullRomPolyline(pts.data(), nPts, sliderSubs, sliderCurveSamples);
                if (sliderCurveSamples.size() >= 2)
                {
                    sliderCumLengths.assign(sliderCurveSamples.size(), 0.0f);
                    float totalArc = 0.0f;
                    for (std::size_t si = 1; si < sliderCurveSamples.size(); ++si)
                    {
                        const float sdx = (sliderCurveSamples[si].x - sliderCurveSamples[si - 1].x) / msSxAspect;
                        const float sdy = (sliderCurveSamples[si].y - sliderCurveSamples[si - 1].y) / msSyAspect;
                        totalArc += std::hypot(sdx, sdy);
                        sliderCumLengths[si] = totalArc;
                    }
                    const float chevSpacing = std::max(0.036f, radius * 1.05f);
                    const float flowShift = msReducedMotion ? 0.35f : std::fmod(m_judgePulsePhase * (isActive ? 1.65f : 0.95f), 1.0f);
                    const int maxChevrons = std::min(28, static_cast<int>(totalArc / chevSpacing) + 1);
                    for (int ci = 0; ci < maxChevrons; ++ci)
                    {
                        const float targetDist = (static_cast<float>(ci) + flowShift) * chevSpacing;
                        if (targetDist <= radius * 0.42f || targetDist >= totalArc - radius * 0.32f) continue;
                        const float chevU = targetDist / std::max(0.0001f, totalArc);
                        if (isActive && chevU < sliderProgT - 0.02f) continue;
                        const auto upperIt = std::lower_bound(sliderCumLengths.begin(), sliderCumLengths.end(), targetDist);
                        const std::size_t idx1 = std::min<std::size_t>(
                            sliderCurveSamples.size() - 1,
                            std::max<std::size_t>(1, static_cast<std::size_t>(std::distance(sliderCumLengths.begin(), upperIt))));
                        const std::size_t idx0 = idx1 - 1;
                        const float segSpan = std::max(1.0e-5f, sliderCumLengths[idx1] - sliderCumLengths[idx0]);
                        const float localF = std::clamp((targetDist - sliderCumLengths[idx0]) / segSpan, 0.0f, 1.0f);
                        const float cxPt = sliderCurveSamples[idx0].x + (sliderCurveSamples[idx1].x - sliderCurveSamples[idx0].x) * localF;
                        const float cyPt = sliderCurveSamples[idx0].y + (sliderCurveSamples[idx1].y - sliderCurveSamples[idx0].y) * localF;
                        const float tx = (sliderCurveSamples[idx1].x - sliderCurveSamples[idx0].x) / msSxAspect;
                        const float ty = (sliderCurveSamples[idx1].y - sliderCurveSamples[idx0].y) / msSyAspect;
                        const float tLen = std::hypot(tx, ty);
                        if (tLen <= 1.0e-5f) continue;
                        const float dirX = tx / tLen, dirY = ty / tLen;
                        const float nrmX = -dirY,     nrmY = dirX;
                        const float chevLen  = radius * 0.24f;
                        const float chevWing = radius * 0.26f;
                        const uint8_t chevA = static_cast<uint8_t>(std::clamp(std::round(
                            static_cast<float>(alpha) * (isActive ? 0.86f : 0.66f)), 0.0f, 255.0f));
                        const sakura::core::Color chevCol = LerpCoreColor(
                            { 255, 248, 224, chevA }, ToCoreColor(skin.sliderEdge, chevA), chevU * 0.65f);
                        const float tipX = cxPt + dirX * chevLen * msSxAspect;
                        const float tipY = cyPt + dirY * chevLen * msSyAspect;
                        const float armBaseX = cxPt - dirX * chevLen * 0.55f * msSxAspect;
                        const float armBaseY = cyPt - dirY * chevLen * 0.55f * msSyAspect;
                        renderer.DrawLine(armBaseX + nrmX * chevWing * msSxAspect, armBaseY + nrmY * chevWing * msSyAspect,
                                          tipX, tipY, chevCol, 0.0017f);
                        renderer.DrawLine(armBaseX - nrmX * chevWing * msSxAspect, armBaseY - nrmY * chevWing * msSyAspect,
                                          tipX, tipY, chevCol, 0.0017f);
                    }
                }
            }

            // 拐点与终点星芒锚点
            for (int wi = 0; wi < static_cast<int>(note.sliderPath.size()); ++wi)
            {
                auto [wpx, wpy] = note.sliderPath[wi];
                float spx = MOUSE_X + wpx * MOUSE_W;
                float spy = MOUSE_Y + wpy * MOUSE_H;
                bool passed = isActive && (wi < ssPtr->nextWaypointIndex);
                bool isNext = isActive && (wi == ssPtr->nextWaypointIndex);
                bool isTail = (wi + 1 == static_cast<int>(note.sliderPath.size()));
                uint8_t wpAlpha = passed ? static_cast<uint8_t>(alpha * 0.28f) : static_cast<uint8_t>(alpha * 0.78f);

                renderer.DrawCircleOutline(spx, spy, isTail ? radius * 0.62f : 0.016f,
                    ToCoreColor(skin.sliderCore, wpAlpha), 0.0018f, 32);
                if (isNext)
                {
                    renderer.DrawRingGradient(spx, spy, 0.018f, 0.028f,
                        ToCoreColor(skin.sliderEdge, static_cast<uint8_t>(alpha * 0.85f)),
                        ToCoreColor(skin.sliderEdge, 0), 32);
                }
            }

            if (!isActive)
            {
                const sakura::core::Color noteColor = ToCoreColor(skin.sliderCore, alpha);
                renderer.DrawRadialGradient(sx, sy, radius, radius,
                    { 24, 30, 52, static_cast<uint8_t>(alpha * 0.56f) },
                    ToCoreColor(skin.sliderCore, static_cast<uint8_t>(alpha * 0.42f)), ringSegs);
                renderer.DrawCircleOutline(sx, sy, radius, noteColor, 0.0024f, ringSegs);
                renderer.DrawCircleOutline(sx, sy, radius * 0.58f,
                    ToCoreColor(skin.sliderEdge, static_cast<uint8_t>(alpha * 0.84f)), 0.0014f, ringSegs);
                if (!note.isJudged)
                {
                    drawGradientApproachRing(
                        sx, sy, radius * scale, ToCoreColor(skin.circleColor, alpha),
                        { skin.approachStart.r, skin.approachStart.g, skin.approachStart.b, static_cast<uint8_t>(alpha * 0.84f) },
                        { skin.approachEnd.r, skin.approachEnd.g, skin.approachEnd.b, static_cast<uint8_t>(alpha * 0.90f) },
                        static_cast<uint8_t>(alpha * 0.86f), note.time);
                }
            }
            else
            {
                auto [hx, hy] = sakura::game::Judge::GetSliderPosition(note, sliderProgT);
                const float shx = MOUSE_X + hx * MOUSE_W;
                const float shy = MOUSE_Y + hy * MOUSE_H;

                const float cmx = MOUSE_X + m_session.MouseX() * MOUSE_W;
                const float cmy = MOUSE_Y + m_session.MouseY() * MOUSE_H;
                const float cursorSX = std::clamp(cmx, MOUSE_X, MOUSE_X + MOUSE_W);
                const float cursorSY = std::clamp(cmy, MOUSE_Y, MOUSE_Y + MOUSE_H);

                // 跟随球张力环（Follow-ball Tension Ring）：随偏移距离收紧并升温预警
                const bool isAutoPlay = (m_options.mode == sakura::game::PlayMode::AutoPlay);
                const bool isHeldNow = isAutoPlay ||
                    (ssPtr->lastDownTimeMs >= 0 &&
                     (now - ssPtr->lastDownTimeMs) <= sakura::game::SliderState::INPUT_GAP_TOLERANCE_MS);
                const float distNorm = isAutoPlay
                    ? 0.0f
                    : std::hypot((cursorSX - shx) / msSxAspect, (cursorSY - shy) / msSyAspect);
                const float maxTensionRange = std::max(0.012f, radius * 1.55f);
                const float tension01 = std::clamp(distNorm / maxTensionRange, 0.0f, 1.0f);
                const float tensionRingR = radius * ((isHeldNow ? 1.48f : 1.18f) - 0.16f * tension01);
                const sakura::core::Color calmRingCol{ 152, 238, 228, static_cast<uint8_t>(alpha * 0.88f) };
                const sakura::core::Color tautRingCol{ 255, 172, 146, static_cast<uint8_t>(alpha * 0.96f) };
                const sakura::core::Color tensionCol = LerpCoreColor(calmRingCol, tautRingCol, tension01);

                if (glowOn)
                {
                    renderer.SetBlendMode(sakura::core::BlendMode::Additive);
                    renderer.DrawRadialGradient(shx, shy, radius * 1.48f * msGlowScale, radius * 1.48f * msGlowScale,
                        { 252, 226, 170, static_cast<uint8_t>(alpha * 0.58f) }, { 138, 228, 236, 0 }, 36);
                    renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
                }
                renderer.DrawRingGradient(shx, shy, tensionRingR * 0.84f, tensionRingR,
                    tensionCol.WithAlpha(static_cast<uint8_t>(alpha * 0.12f)),
                    tensionCol.WithAlpha(static_cast<uint8_t>(alpha * 0.52f)), ringSegs);
                renderer.DrawCircleOutline(shx, shy, tensionRingR,
                    tensionCol, 0.0018f + 0.0010f * tension01, ringSegs);
                if (!msReducedMotion)
                {
                    const float spinDeg = m_judgePulsePhase * (180.0f + 140.0f * tension01);
                    renderer.DrawArc(shx, shy, tensionRingR * 1.06f, spinDeg, spinDeg + 108.0f,
                        { 255, 240, 192, static_cast<uint8_t>(alpha * 0.82f) }, 0.0016f, 24);
                    renderer.DrawArc(shx, shy, tensionRingR * 1.06f, spinDeg + 180.0f, spinDeg + 288.0f,
                        tensionCol, 0.0016f, 24);
                }
                if (!isAutoPlay && distNorm > 0.004f)
                {
                    renderer.DrawLine(shx, shy, cursorSX, cursorSY,
                        tensionCol.WithAlpha(static_cast<uint8_t>(alpha * (0.35f + 0.45f * tension01))), 0.0015f);
                }

                renderer.DrawRadialGradient(shx, shy, radius * 0.52f, radius * 0.52f,
                    { 255, 250, 236, alpha }, { 250, 214, 154, static_cast<uint8_t>(alpha * 0.76f) }, 32);
                renderer.DrawCircleOutline(shx, shy, radius * 0.88f,
                    { 252, 226, 172, static_cast<uint8_t>(alpha * 0.88f) }, 0.0020f, 44);

                renderer.DrawRingGradient(cursorSX, cursorSY, 0.015f, 0.025f,
                    tensionCol.WithAlpha(static_cast<uint8_t>(alpha * 0.74f)), { 246, 178, 206, 0 }, 36);
                renderer.DrawCircleOutline(cursorSX, cursorSY, 0.021f,
                    { 255, 250, 244, alpha }, 0.0019f, 36);
            }
            break;
        }
        default:
            break;
        }
    }

    if (m_ghostRunner.IsActive() && m_gameState.IsPlaying())
    {
        const bool reducedMotion = sakura::core::Config::GetInstance().Get<bool>("graphics.reduced_motion", false);
        const auto& trail = m_ghostRunner.GetRecentTrail();
        if (trail.size() >= 2)
        {
            std::vector<sakura::core::NormPoint> ghostPts;
            ghostPts.reserve(trail.size());
            for (const auto& pt : trail)
            {
                const float tx = std::clamp(MOUSE_X + pt.x * MOUSE_W, MOUSE_X, MOUSE_X + MOUSE_W);
                const float ty = std::clamp(MOUSE_Y + pt.y * MOUSE_H, MOUSE_Y, MOUSE_Y + MOUSE_H);
                ghostPts.push_back({ tx, ty });
            }
            const uint8_t headCoreA = reducedMotion ? 68 : 108;
            const uint8_t headAuraA = reducedMotion ? 28 : 48;
            renderer.DrawCatmullRomRibbon(
                ghostPts.data(), static_cast<int>(ghostPts.size()),
                0.0016f, 0.0082f,
                { 186, 162, 248, 0 },
                { 126, 228, 246, headCoreA },
                { 186, 162, 248, 0 },
                { 182, 158, 246, headAuraA },
                4, true);
        }

        const auto& snap = m_ghostRunner.GetSnapshot();
        const float gx = std::clamp(MOUSE_X + snap.cursorX * MOUSE_W, MOUSE_X, MOUSE_X + MOUSE_W);
        const float gy = std::clamp(MOUSE_Y + snap.cursorY * MOUSE_H, MOUSE_Y, MOUSE_Y + MOUSE_H);

        const float sw = std::max(1.0f, static_cast<float>(renderer.GetScreenWidth()));
        const float sh = std::max(1.0f, static_cast<float>(renderer.GetScreenHeight()));
        const float shortEdge = std::min(sw, sh);
        const float sxAspect = shortEdge / sw;
        const float syAspect = shortEdge / sh;

        renderer.DrawRingGradient(
            gx, gy, 0.0082f, 0.0152f,
            { 130, 228, 246, 92 },
            { 186, 162, 248, 0 },
            32);
        renderer.DrawCircleOutline(
            gx, gy, 0.0112f,
            { 148, 234, 248, 134 },
            0.0015f, 32);

        const float dR = 0.0046f;
        renderer.DrawQuad(
            { gx, gy - dR * syAspect },
            { gx + dR * sxAspect, gy },
            { gx, gy + dR * syAspect },
            { gx - dR * sxAspect, gy },
            { 222, 250, 255, 164 },
            { 188, 164, 248, 148 },
            { 132, 228, 246, 164 },
            { 188, 164, 248, 148 });

        if (m_fontSmall != sakura::core::INVALID_HANDLE)
        {
            const float labelY = (gy < MOUSE_Y + 0.028f) ? (gy + 0.0135f) : (gy - 0.0235f);
            renderer.DrawText(
                m_fontSmall, "GHOST",
                gx, labelY, 0.0105f,
                { 178, 232, 248, 146 },
                sakura::core::TextAlign::Center);
        }
    }
}

// ── RenderHUD ─────────────────────────────────────────────────────────────────
void SceneGame::RenderHUD(sakura::core::Renderer& renderer)
{
    using namespace sakura::core;
    if (m_fontHUD == INVALID_HANDLE) return;
    const auto& cfg = Config::GetInstance();
    const bool isReplayTheater = (m_options.mode == sakura::game::PlayMode::Replay && m_replayTheater != nullptr);
    const Color pink{ 246, 178, 206, 255 }, gold{ 250, 216, 157, 255 }, dim{ 168, 178, 206, 255 }, white{ 248, 242, 248, 255 };

    // 顶部与底部磨砂琉璃通栏
    renderer.DrawGradientRect({ 0.0f, 0.0f, 1.0f, 0.084f }, { 14, 18, 36, 232 }, { 18, 22, 44, 232 }, { 10, 14, 28, 212 }, { 12, 16, 32, 212 });
    sakura::ui::VisualStyle::DrawGildedDivider(renderer, 0.02f, 0.98f, 0.084f, 0.58f);
    if (!isReplayTheater)
    {
        renderer.DrawGradientRect({ 0.0f, 0.930f, 1.0f, 0.070f }, { 10, 14, 28, 216 }, { 12, 16, 32, 216 }, { 14, 18, 36, 238 }, { 16, 20, 40, 238 });
        sakura::ui::VisualStyle::DrawGildedDivider(renderer, 0.02f, 0.98f, 0.930f, 0.52f);
    }

    sakura::ui::VisualStyle::DrawTextFit(renderer, m_fontHUD, m_chartInfo.title, 0.036f, 0.011f, 0.027f, 0.36f, white);
    const std::string diffBadge = (m_difficultyIndex >= 0 && m_difficultyIndex < static_cast<int>(m_chartInfo.difficulties.size()))
        ? sakura::game::FormatDifficultyBadge(
            m_chartInfo.difficulties[m_difficultyIndex].name,
            m_chartInfo.difficulties[m_difficultyIndex].level)
        : std::string{};
    renderer.DrawText(m_fontSmall, diffBadge, 0.036f, 0.050f, 0.016f, gold);

    const bool courseActive = m_options.isCourseMode && sakura::game::CourseSession::GetInstance().IsActive();
    std::string modeLabel;
    NormRect modePillRect{ 0.435f, 0.014f, 0.19f, 0.029f };
    Color modeFill{ 44, 34, 68, 205 };
    Color modeBorder{ 250, 216, 157, 150 };
    Color modeTextCol = pink;

    if (m_options.returnToEditor)
    {
        modeLabel = "EDITOR · 试玩  (Esc 返回工房)";
    }
    else if (courseActive)
    {
        const auto& cs = sakura::game::CourseSession::GetInstance();
        modeLabel = "COURSE " + std::to_string(cs.GetCurrentStageIndex() + 1) + "/" +
                    std::to_string(cs.GetTotalStages()) + " · " + cs.GetCourse().badgeText;
        modePillRect = { 0.415f, 0.014f, 0.23f, 0.029f };
        modeFill = { 52, 36, 74, 220 };
        modeBorder = { 250, 216, 157, 205 };
        modeTextCol = gold;
    }
    else if (m_options.isArenaMatch)
    {
        modeLabel = "ARENA · ROOM " + m_options.arenaRoomCode;
        modePillRect = { 0.420f, 0.014f, 0.22f, 0.029f };
        modeFill = { 38, 34, 72, 220 };
        modeBorder = { 138, 228, 246, 195 };
        modeTextCol = gold;
    }
    else if (m_options.isDailyChallenge)
    {
        modeLabel = "DAILY · 今日挑战";
        modeFill = { 38, 46, 76, 215 };
        modeBorder = { 250, 216, 157, 190 };
        modeTextCol = gold;
    }
    else
    {
        const char* modes[] = { "LIVE · 正式演奏", "PRACTICE · 自由练习", "AUTO · 自动演示", "REPLAY · 回放" };
        modeLabel = modes[static_cast<int>(m_options.mode)];
    }
    sakura::ui::VisualStyle::DrawBadgePill(
        renderer, modePillRect, modeLabel, m_fontSmall, 0.014f,
        modeFill, modeBorder, modeTextCol);

    const float feverEnergy = std::clamp(m_session.Score().GetFeverEnergy(), 0.0f, 1.0f);
    const bool feverActive = m_session.Score().IsFeverActive();
    renderer.DrawRoundedRect({ 0.435f, 0.050f, 0.19f, 0.008f }, 0.004f, { 28, 34, 58, 210 }, true, 6);
    if (feverEnergy > 0.005f)
    {
        const float fw = std::max(0.008f, 0.19f * feverEnergy);
        renderer.DrawRoundedGradientRect({ 0.435f, 0.050f, fw, 0.008f }, 0.004f,
            feverActive ? Color{ 255, 232, 162, 255 } : pink,
            feverActive ? Color{ 252, 184, 214, 255 } : gold,
            feverActive ? Color{ 255, 232, 162, 255 } : pink,
            feverActive ? Color{ 252, 184, 214, 255 } : gold, 6, true);
    }
    renderer.DrawText(m_fontSmall, feverActive ? "✦ SAKURA BLOOM · 满开" : "BLOOM",
        0.530f, 0.060f, 0.0115f, feverActive ? gold : dim, TextAlign::Center);

    if (courseActive)
    {
        const auto& cs = sakura::game::CourseSession::GetInstance();
        const float lifePct = std::clamp(cs.Gauge().GetLife(), 0.0f, 100.0f);
        const float lifeRatio = lifePct / 100.0f;
        const NormRect gaugeRect{ 0.415f, 0.088f, 0.23f, 0.012f };

        Color barLeft, barRight, barTextCol;
        if (lifePct > 50.0f)
        {
            barLeft    = { 86, 224, 172, 255 };
            barRight   = { 250, 216, 152, 255 };
            barTextCol = { 162, 238, 198, 255 };
        }
        else if (lifePct >= 25.0f)
        {
            barLeft    = { 242, 168, 76, 255 };
            barRight   = { 252, 208, 118, 255 };
            barTextCol = { 252, 198, 112, 255 };
        }
        else
        {
            barLeft    = { 224, 64, 92, 255 };
            barRight   = { 248, 112, 134, 255 };
            barTextCol = { 248, 116, 138, 255 };
        }

        renderer.DrawSoftShadow(gaugeRect, 0.006f, 0.008f, { 4, 6, 16, 175 }, 0.002f, 6);
        renderer.DrawRoundedRect(gaugeRect, 0.006f, { 18, 22, 42, 228 }, true, 6);
        if (lifeRatio > 0.002f)
        {
            const float fillW = std::min(gaugeRect.width, std::max(0.008f, gaugeRect.width * lifeRatio));
            renderer.DrawRoundedGradientRect(
                { gaugeRect.x, gaugeRect.y, fillW, gaugeRect.height }, 0.006f,
                barLeft, barRight, barLeft, barRight, 6, true);
        }
        renderer.DrawRoundedRect(gaugeRect, 0.006f, barTextCol.WithAlpha(185), false, 6, 0.0012f);

        std::ostringstream lifeStr;
        lifeStr << std::fixed << std::setprecision(0) << lifePct << "%";
        renderer.DrawAtlasText(m_fontSmall, "LIFE", gaugeRect.x - 0.008f, 0.0865f, 0.0125f, dim, TextAlign::Right);
        renderer.DrawAtlasText(m_fontSmall, lifeStr.str(), gaugeRect.x + gaugeRect.width + 0.008f, 0.0865f, 0.0135f, barTextCol, TextAlign::Left);
    }

    if (m_retryTracker.GetCount() > 0)
    {
        const NormRect retryRect{ 0.37f, courseActive ? 0.112f : 0.095f, 0.26f, 0.032f };
        const std::string retryText = "再按 " + std::to_string(m_retryTracker.GetRemaining()) +
            " 次 R 确认重开 (" + std::to_string(m_retryTracker.GetCount()) + "/3)";
        renderer.DrawSoftShadow(retryRect, 0.016f, 0.010f, { 250, 216, 157, 82 }, 0.0f, 8);
        sakura::ui::VisualStyle::DrawBadgePill(
            renderer, retryRect, retryText, m_fontSmall, 0.015f,
            { 54, 36, 70, 236 }, { 255, 228, 164, 240 }, { 255, 242, 198, 255 });
    }

    if (m_options.modFlags != 0)
    {
        const std::string shortMods = sakura::game::FormatModBadge(m_options.modFlags);
        const std::string modLabel  = shortMods.empty() ? std::string("MODS") : ("MODS · " + shortMods);
        const bool strictTrial =
            sakura::game::HasMod(m_options.modFlags, sakura::game::ModFlags::SuddenDeath) ||
            sakura::game::HasMod(m_options.modFlags, sakura::game::ModFlags::AllPerfectTrial);
        const bool randomLane = sakura::game::HasMod(m_options.modFlags, sakura::game::ModFlags::Random);
        const Color modFill   = strictTrial ? Color{ 62, 30, 52, 224 } : (randomLane ? Color{ 30, 42, 72, 222 } : Color{ 42, 34, 68, 218 });
        const Color modBorder = strictTrial ? Color{ 255, 186, 134, 232 } : (randomLane ? Color{ 138, 224, 252, 222 } : Color{ 250, 216, 157, 205 });
        const Color modText   = strictTrial ? Color{ 255, 226, 168, 255 } : (randomLane ? Color{ 190, 240, 255, 255 } : gold);
        sakura::ui::VisualStyle::DrawBadgePill(
            renderer, { 0.648f, 0.011f, 0.142f, 0.025f }, modLabel, m_fontSmall, 0.0122f,
            modFill, modBorder, modText);
    }

    {
        const std::string paceModeStr = cfg.Get<std::string>(
            sakura::core::ConfigKeys::kHudTargetPaceMode, std::string("off"));
        const auto paceMode = sakura::game::ParsePaceTargetMode(paceModeStr);
        const auto& sc = m_session.Score();
        const auto paceRes = sakura::game::ComputeTargetPaceDelta(
            paceMode, sc.GetAccuracy(), sc.GetScore(),
            sc.GetJudgedCount(), m_session.Total(),
            m_hasPb, m_pbAccuracy, m_pbScore);
        if (paceRes.visible)
        {
            const bool paceAhead    = (paceRes.deltaAccuracy >= -1.0e-4f);
            const float fillRatio   = std::clamp(std::abs(paceRes.deltaAccuracy) / 3.0f, 0.0f, 1.0f);
            const Color aheadMint   { 110, 242, 197, 255 }; // #6EF2C5
            const Color behindCoral { 255, 110, 156, 255 }; // #FF6E9C
            const Color paceAccent  = paceAhead ? aheadMint : behindCoral;

            const NormRect paceBarRect{ 0.648f, 0.060f, 0.18f, 0.010f };
            const float midX  = paceBarRect.x + paceBarRect.width * 0.5f;
            const float halfW = paceBarRect.width * 0.5f;

            renderer.DrawRoundedRect(paceBarRect, 0.005f, { 22, 28, 52, 224 }, true, 6);
            if (fillRatio > 0.003f)
            {
                const float fillW = std::min(halfW, std::max(0.0025f, halfW * fillRatio));
                const NormRect fillRect = paceAhead
                    ? NormRect{ midX, paceBarRect.y, fillW, paceBarRect.height }
                    : NormRect{ midX - fillW, paceBarRect.y, fillW, paceBarRect.height };
                renderer.DrawRoundedGradientRect(
                    fillRect, 0.0045f,
                    paceAccent, paceAccent.WithAlpha(228),
                    paceAccent, paceAccent.WithAlpha(228), 5, true);
            }
            renderer.DrawRoundedRect(paceBarRect, 0.005f, paceAccent.WithAlpha(148), false, 6, 0.0010f);
            renderer.DrawLine(
                midX, paceBarRect.y - 0.0020f, midX, paceBarRect.y + paceBarRect.height + 0.0020f,
                { 250, 246, 252, 232 }, 0.0014f);

            float paceFont = 0.0120f;
            const float measuredW = renderer.MeasureTextWidth(m_fontSmall, paceRes.label, paceFont);
            if (measuredW > paceBarRect.width && measuredW > 0.001f)
                paceFont *= (paceBarRect.width / measuredW);
            renderer.DrawAtlasText(
                m_fontSmall, paceRes.label, midX, 0.041f, paceFont, paceAccent, TextAlign::Center);
        }
    }

    std::ostringstream score, accuracy;
    score << std::setw(7) << std::setfill('0') << m_session.Score().GetScore();
    accuracy << std::fixed << std::setprecision(2) << m_session.Score().GetAccuracy() << "%";
    renderer.DrawAtlasText(m_fontHUD, score.str(), 0.938f, 0.008f, 0.034f, white, TextAlign::Right);
    renderer.DrawAtlasText(m_fontSmall, accuracy.str(), 0.938f, 0.049f, 0.020f, gold, TextAlign::Right);

    // 右上角琉璃暂停按钮（保留 0.955f..1.0f, 0..0.06f 命中区域）
    const NormRect pauseRect{ 0.955f, 0.018f, 0.032f, 0.046f };
    renderer.DrawRoundedGradientRect(pauseRect, 0.008f, { 54, 42, 76, 195 }, { 38, 32, 60, 195 }, { 32, 26, 52, 215 }, { 26, 22, 44, 215 }, 6, true);
    renderer.DrawRoundedRectOutlineGradient(pauseRect, 0.008f, { 250, 216, 157, 165 }, { 246, 178, 206, 85 }, 0.0013f, 6);
    renderer.DrawRoundedRect({ 0.965f, 0.029f, 0.0032f, 0.024f }, 0.001f, white, true, 4);
    renderer.DrawRoundedRect({ 0.9745f, 0.029f, 0.0032f, 0.024f }, 0.001f, white, true, 4);

    if (m_ghostRunner.IsActive())
    {
        const auto& gs = m_ghostRunner.GetSnapshot();
        const int delta = gs.deltaScore;
        const bool ahead = (delta >= 0);
        const NormRect paceRect = m_options.isArenaMatch
            ? NormRect{ 0.408f, 0.088f, 0.220f, 0.026f }
            : NormRect{ 0.73f, 0.088f, 0.23f, 0.026f };

        const Color edgeTop = ahead ? Color{ 108, 236, 188, 185 } : Color{ 236, 86, 122, 185 };
        const Color edgeBot = ahead ? Color{ 250, 216, 157, 120 } : Color{ 246, 162, 196, 120 };
        const Color textCol = ahead ? Color{ 204, 244, 184, 255 } : Color{ 252, 148, 178, 255 };

        renderer.DrawSoftShadow(paceRect, 0.011f, 0.007f, { 4, 6, 16, 155 }, 0.002f, 8);
        renderer.DrawRoundedGradientRect(
            paceRect, 0.011f,
            { 18, 22, 42, 220 }, { 24, 28, 50, 220 },
            { 12, 16, 32, 232 }, { 16, 20, 38, 232 },
            8, true);
        renderer.DrawRoundedRectOutlineGradient(paceRect, 0.011f, edgeTop, edgeBot, 0.0012f, 8);

        const std::string rivalLabel = !gs.rivalLabel.empty()
            ? gs.rivalLabel
            : (!m_ghostRunner.GetRivalLabel().empty() ? m_ghostRunner.GetRivalLabel() : std::string("PB"));
        std::ostringstream deltaOss;
        if (ahead)
            deltaOss << "+" << std::setw(4) << std::setfill('0') << delta;
        else
            deltaOss << "-" << std::setw(4) << std::setfill('0') << std::abs(static_cast<long long>(delta));

        const std::string paceText = "vs " + rivalLabel + "  " + deltaOss.str();
        float paceFont = 0.0125f;
        const float maxPaceW = paceRect.width - 0.020f;
        const float measuredPace = renderer.MeasureTextWidth(m_fontSmall, paceText, paceFont);
        if (measuredPace > maxPaceW && measuredPace > 0.001f)
            paceFont *= (maxPaceW / measuredPace);
        renderer.DrawAtlasText(
            m_fontSmall, paceText,
            paceRect.x + paceRect.width * 0.5f, paceRect.y + 0.0022f,
            paceFont, textCol, TextAlign::Center);

        const float barX = paceRect.x + 0.012f;
        const float barY = paceRect.y + 0.0192f;
        const float barW = paceRect.width - 0.024f;
        const float barH = 0.0040f;
        const float midX = barX + barW * 0.5f;
        renderer.DrawRoundedRect({ barX, barY, barW, barH }, 0.002f, { 28, 34, 58, 215 }, true, 4);

        const float mag = std::clamp(std::abs(static_cast<float>(delta)) / 50000.0f, 0.0f, 1.0f);
        if (mag > 0.004f)
        {
            const float fillW = std::max(0.003f, (barW * 0.5f) * mag);
            if (ahead)
            {
                renderer.DrawRoundedGradientRect(
                    { midX, barY, fillW, barH }, 0.002f,
                    { 96, 236, 186, 248 }, { 250, 220, 152, 255 },
                    { 96, 236, 186, 248 }, { 250, 220, 152, 255 },
                    4, true);
            }
            else
            {
                renderer.DrawRoundedGradientRect(
                    { midX - fillW, barY, fillW, barH }, 0.002f,
                    { 226, 66, 102, 255 }, { 248, 148, 186, 248 },
                    { 226, 66, 102, 255 }, { 248, 148, 186, 248 },
                    4, true);
            }
        }
        renderer.DrawLine(midX, barY - 0.0012f, midX, barY + barH + 0.0012f, { 248, 242, 248, 195 }, 0.0012f);
    }

    if (m_options.isArenaMatch)
    {
        // 紧凑实时对战名次浮层（严格位于右上安全条 X=0.635..0.985, Y=0.086..0.156，
        // 零遮挡 4K 轨道 X=0.05..0.40 与右侧鼠标判定区 X=0.45..0.95, Y=0.16..0.82）
        const auto currentUser = sakura::net::APIClient::GetInstance().GetCurrentUser();
        const auto standings   = BuildLiveArenaStandings();

        int selfIdx = 0;
        for (int i = 0; i < static_cast<int>(standings.size()); ++i)
        {
            const auto& p = standings[static_cast<std::size_t>(i)];
            if ((!currentUser.id.empty() && p.userId == currentUser.id) ||
                (currentUser.id.empty() && !currentUser.username.empty() && p.username == currentUser.username))
            {
                selfIdx = i;
                break;
            }
        }

        std::vector<int> visIndices;
        const int topN = std::min(4, static_cast<int>(standings.size()));
        visIndices.reserve(5);
        for (int i = 0; i < topN; ++i)
            visIndices.push_back(i);
        if (selfIdx >= 4)
            visIndices.push_back(selfIdx);

        const NormRect arenaDock{ 0.635f, 0.086f, 0.350f, 0.070f };
        sakura::ui::VisualStyle::DrawGlassCard(
            renderer, arenaDock,
            { 20, 26, 52, 224 }, { 12, 16, 34, 236 },
            { 250, 216, 157, 178 }, { 138, 228, 246, 88 },
            0.010f, 0.38f);

        // 左侧本机实时名次摘要栏
        const int selfRank = selfIdx + 1;
        const Color selfRankCol = (selfRank == 1) ? gold : Color{ 138, 228, 246, 255 };
        renderer.DrawText(m_fontSmall, "ARENA", 0.662f, 0.091f, 0.0098f, dim, TextAlign::Center);
        renderer.DrawText(m_fontHUD,
            (selfRank == 1) ? "♛#1" : ("#" + std::to_string(selfRank)),
            0.662f, 0.107f, 0.0172f, selfRankCol, TextAlign::Center);
        renderer.DrawText(m_fontSmall,
            std::to_string(standings.size()) + "P",
            0.662f, 0.134f, 0.0102f, pink, TextAlign::Center);
        renderer.DrawLine(0.689f, 0.092f, 0.689f, 0.150f, { 250, 216, 157, 86 }, 0.0010f);

        const int visCount  = static_cast<int>(visIndices.size());
        const bool fiveRows = (visCount >= 5);
        const float baseY   = fiveRows ? 0.0885f : 0.0892f;
        const float rowStep = fiveRows ? 0.0128f : 0.0158f;
        const float rowH    = fiveRows ? 0.0116f : 0.0142f;
        const float rowFont = fiveRows ? 0.0098f : 0.0110f;
        const int leaderScore = standings.empty() ? 0 : standings.front().score;

        for (int slot = 0; slot < visCount; ++slot)
        {
            const int sIdx      = visIndices[static_cast<std::size_t>(slot)];
            const auto& p       = standings[static_cast<std::size_t>(sIdx)];
            const int placement = sIdx + 1;
            const bool isSelf   = (sIdx == selfIdx);
            const bool isFirst  = (placement == 1);
            const std::string key = !p.userId.empty() ? p.userId : ("u:" + p.username);

            float animSlot  = static_cast<float>(slot);
            int dispScore   = p.score;
            float rankFlash = 0.0f;
            auto animIt = std::find_if(m_arenaHudAnim.begin(), m_arenaHudAnim.end(),
                [&](const ArenaHudTrackEntry& e) { return e.key == key; });
            if (animIt != m_arenaHudAnim.end())
            {
                animSlot  = animIt->visualSlot;
                dispScore = static_cast<int>(std::lround(animIt->displayScore));
                rankFlash = animIt->rankFlash;
            }

            const float rowY = std::clamp(
                baseY + animSlot * rowStep,
                arenaDock.y + 0.0020f,
                arenaDock.y + arenaDock.height - rowH - 0.0020f);
            const NormRect standRect{ 0.694f, rowY, 0.286f, rowH };

            Color bgLeft  = isSelf ? Color{ 34, 46, 82, 224 } : Color{ 16, 22, 42, 198 };
            Color bgRight = isSelf ? Color{ 46, 36, 72, 224 } : Color{ 22, 26, 50, 198 };
            Color brdTop  = isSelf ? Color{ 138, 228, 246, 195 } : Color{ 170, 180, 214, 76 };
            Color brdBot  = isSelf ? Color{ 246, 178, 206, 132 } : Color{ 116, 126, 164, 42 };
            if (isFirst)
            {
                bgLeft  = { 86, 62, 32, 232 };
                bgRight = { 48, 34, 24, 236 };
                brdTop  = { 255, 226, 138, 242 };
                brdBot  = { 246, 178, 104, 156 };
            }

            renderer.DrawRoundedGradientRect(
                standRect, 0.005f, bgLeft, bgRight, bgLeft, bgRight, 6, true);
            renderer.DrawRoundedRectOutlineGradient(
                standRect, 0.005f, brdTop, brdBot, rankFlash > 0.05f ? 0.0015f : 0.0010f, 6);

            const float textY = standRect.y + (rowH - rowFont) * 0.42f;
            const std::string rankStr = isFirst ? "♛#1" : ("#" + std::to_string(placement));
            const Color rankCol = isFirst ? gold : (isSelf ? Color{ 168, 236, 250, 255 } : white);
            renderer.DrawText(m_fontSmall, rankStr, standRect.x + 0.005f, textY, rowFont, rankCol);

            // 在线 / 断线重连状态点
            const Color connCol = p.connected ? Color{ 142, 238, 194, 255 } : Color{ 255, 124, 144, 255 };
            renderer.DrawCircleFilled(
                standRect.x + 0.032f, standRect.y + rowH * 0.5f, 0.0024f, connCol, 12);

            const std::string rawName = p.username.empty() ? std::string("Player") : p.username;
            const std::string dispName = (!p.connected ? "[离线]" : "") + rawName + (isSelf ? "★" : "");
            const Color nameCol = !p.connected
                ? Color{ 255, 138, 156, 255 }
                : (isFirst ? gold : (isSelf ? Color{ 168, 236, 250, 255 } : white));
            sakura::ui::VisualStyle::DrawTextFit(
                renderer, m_fontSmall, dispName,
                standRect.x + 0.037f, textY, rowFont, 0.078f, nameCol);

            // 连击徽章 / 断线标记
            const NormRect comboPill{
                standRect.x + 0.118f, standRect.y + 0.0012f, 0.042f, std::max(0.008f, rowH - 0.0024f)
            };
            const std::string comboLabel = !p.connected
                ? std::string("重连")
                : (std::to_string(std::max(0, p.combo)) + "x");
            const Color comboBorder = !p.connected
                ? Color{ 255, 134, 150, 195 }
                : (p.combo >= 100 ? Color{ 250, 216, 157, 185 } : Color{ 246, 178, 206, 145 });
            const Color comboTextCol = !p.connected
                ? Color{ 255, 150, 166, 255 }
                : (p.combo >= 100 ? gold : pink);
            sakura::ui::VisualStyle::DrawBadgePill(
                renderer, comboPill, comboLabel, m_fontSmall, rowFont * 0.88f,
                { 26, 30, 54, 216 }, comboBorder, comboTextCol);

            // 与榜首/第二名分差 (+/-)
            int deltaVal = 0;
            if (isFirst)
                deltaVal = (standings.size() >= 2) ? (p.score - standings[1].score) : 0;
            else
                deltaVal = p.score - leaderScore;

            const std::string deltaStr = (deltaVal >= 0)
                ? ("+" + std::to_string(deltaVal))
                : std::to_string(deltaVal);
            const Color deltaCol = (deltaVal >= 0)
                ? Color{ 168, 242, 198, 255 }
                : Color{ 252, 152, 178, 255 };
            renderer.DrawAtlasText(
                m_fontSmall, deltaStr,
                standRect.x + 0.222f, textY, rowFont * 0.94f, deltaCol, TextAlign::Right);

            // 实时滚动总分
            std::ostringstream scoreStr;
            scoreStr << std::setw(7) << std::setfill('0') << std::max(0, dispScore);
            renderer.DrawAtlasText(
                m_fontSmall, scoreStr.str(),
                standRect.x + standRect.width - 0.005f, textY,
                rowFont, isFirst ? gold : white, TextAlign::Right);
        }
    }

    // 连击弹性跳动展示（遵循 HUD 四大锚点预设，全归一化坐标）
    const int combo = m_session.Score().GetCombo();
    if (cfg.Get<bool>("gameplay.show_combo", true) && combo > 1)
    {
        const bool reduced = cfg.Get<bool>("graphics.reduced_motion", false);
        const auto anchorPreset = sakura::game::ParseHudAnchorPreset(
            cfg.Get<std::string>(sakura::core::ConfigKeys::kHudAnchorPreset, std::string("center_stage")));
        const auto anchorLayout = sakura::game::ComputeHudAnchorLayout(anchorPreset);
        const float hudScale = std::clamp(anchorLayout.fontScale, 0.50f, 1.50f);
        const float hudAlpha = std::clamp(anchorLayout.alpha, 0.10f, 1.00f);
        const bool allowBounce = !reduced && anchorLayout.allowPopBounce;
        const float pop = allowBounce ? (1.0f + 0.16f * sakura::utils::EaseOutCubic(m_comboPopTimer)) : 1.0f;
        const uint8_t mainA = static_cast<uint8_t>(std::round(255.0f * hudAlpha));
        const Color baseComboCol = combo >= 100 ? gold : (combo >= 50 ? Color{ 252, 198, 220, 255 } : pink);
        const Color comboCol = baseComboCol.WithAlpha(mainA);
        const float cx = std::clamp(anchorLayout.comboX, 0.04f, 0.96f);
        const float cy = std::clamp(anchorLayout.comboY, 0.04f, 0.92f);
        if (allowBounce && combo >= 50)
        {
            renderer.SetBlendMode(BlendMode::Additive);
            renderer.DrawRadialGradient(
                cx, cy + 0.024f * hudScale, 0.085f * hudScale, 0.055f * hudScale,
                baseComboCol.WithAlpha(static_cast<uint8_t>(44.0f * hudAlpha)), baseComboCol.WithAlpha(0), 28);
            renderer.SetBlendMode(BlendMode::Alpha);
        }
        const float numFont = 0.048f * hudScale * pop;
        renderer.DrawAtlasText(
            m_fontHUD, std::to_string(combo),
            cx, cy - (pop - 1.0f) * 0.016f, numFont, comboCol, TextAlign::Center);
        renderer.DrawAtlasText(
            m_fontSmall, "C O M B O",
            cx, cy + 0.049f * hudScale, 0.0135f * hudScale, dim.WithAlpha(mainA), TextAlign::Center);
    }

    // Chart v4 双语时间轴同步歌词
    if (cfg.Get<bool>("gameplay.show_lyrics", true))
    {
        const auto lyric = sakura::game::EvaluateActiveLyric(
            m_gameState.GetChartData(), m_gameState.GetCurrentTime());
        if (lyric.active && lyric.opacity > 0.01f && !lyric.text.empty())
        {
            const float lyrOp = std::clamp(lyric.opacity, 0.0f, 1.0f);
            const bool hasSub = !lyric.subText.empty();
            const float pillH = hasSub ? 0.048f : 0.034f;
            const float pillY = isReplayTheater ? 0.832f : 0.876f;
            const NormRect pillRect{ 0.44f, pillY, 0.48f, pillH };
            const float pillCx = pillRect.x + pillRect.width * 0.5f;
            const float maxTextW = pillRect.width - 0.032f;

            renderer.DrawSoftShadow(
                pillRect, pillH * 0.5f, 0.008f,
                { 4, 6, 16, static_cast<uint8_t>(108.0f * lyrOp) }, 0.002f, 10);
            renderer.DrawRoundedGradientRect(
                pillRect, pillH * 0.5f,
                { 20, 22, 44, static_cast<uint8_t>(158.0f * lyrOp) },
                { 28, 24, 52, static_cast<uint8_t>(148.0f * lyrOp) },
                { 14, 16, 34, static_cast<uint8_t>(172.0f * lyrOp) },
                { 18, 20, 40, static_cast<uint8_t>(164.0f * lyrOp) },
                10, true);
            renderer.DrawRoundedRectOutlineGradient(
                pillRect, pillH * 0.5f,
                { 250, 216, 157, static_cast<uint8_t>(128.0f * lyrOp) },
                { 246, 178, 206, static_cast<uint8_t>(78.0f * lyrOp) },
                0.0011f, 10);

            float mainSize = 0.021f;
            const float measuredMain = renderer.MeasureTextWidth(m_fontHUD, lyric.text, mainSize);
            if (measuredMain > maxTextW && measuredMain > 0.001f)
                mainSize *= (maxTextW / measuredMain);

            const Color pearlWhite{ 252, 248, 252, static_cast<uint8_t>(252.0f * lyrOp) };
            if (hasSub)
            {
                float subSize = 0.0145f;
                const float measuredSub = renderer.MeasureTextWidth(m_fontSmall, lyric.subText, subSize);
                if (measuredSub > maxTextW && measuredSub > 0.001f)
                    subSize *= (maxTextW / measuredSub);

                const Color champagnePink{ 250, 206, 184, static_cast<uint8_t>(232.0f * lyrOp) };
                renderer.DrawText(
                    m_fontHUD, lyric.text, pillCx, pillRect.y + 0.0045f,
                    mainSize, pearlWhite, TextAlign::Center);
                renderer.DrawText(
                    m_fontSmall, lyric.subText, pillCx, pillRect.y + 0.0275f,
                    subSize, champagnePink, TextAlign::Center);
            }
            else
            {
                renderer.DrawText(
                    m_fontHUD, lyric.text, pillCx, pillRect.y + (pillH - mainSize) * 0.44f,
                    mainSize, pearlWhite, TextAlign::Center);
            }
        }
    }

    if (!isReplayTheater)
    {
        // 底部歌曲进度丝带
        const int sec = std::max(0, m_gameState.GetCurrentTime()) / 1000;
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%d:%02d", sec / 60, sec % 60);
        renderer.DrawAtlasText(m_fontSmall, buffer, 0.036f, 0.950f, 0.019f, dim);

        const float prog = std::clamp(m_gameState.GetProgress(), 0.0f, 1.0f);
        renderer.DrawRoundedRect({ 0.105f, 0.960f, 0.295f, 0.008f }, 0.004f, { 36, 42, 68, 210 }, true, 6);
        if (prog > 0.002f)
        {
            const float pw = std::max(0.008f, 0.295f * prog);
            renderer.DrawRoundedGradientRect({ 0.105f, 0.960f, pw, 0.008f }, 0.004f, pink, gold, pink, gold, 6, true);
            renderer.DrawCircleFilled(0.105f + pw, 0.964f, 0.0065f, gold, 20);
        }
    }

    // 实时击打误差尺（含滑动均值游标）
    if (cfg.Get<bool>("gameplay.show_hit_error", true))
    {
        const float center = isReplayTheater ? 0.70f : 0.69f;
        const float width  = isReplayTheater ? 0.24f : 0.25f;
        const float y      = isReplayTheater ? 0.888f : 0.954f;
        renderer.DrawRoundedRect({ center - width * 0.5f, y, width, 0.011f }, 0.0055f, { 88, 44, 58, 155 }, true, 6);
        renderer.DrawRoundedRect({ center - width * 80.0f / 300.0f, y, width * 160.0f / 300.0f, 0.011f }, 0.0055f, { 68, 126, 166, 175 }, true, 6);
        renderer.DrawRoundedRect({ center - width * 25.0f / 300.0f, y, width * 50.0f / 300.0f, 0.011f }, 0.0055f, { 236, 198, 134, 225 }, true, 6);
        renderer.DrawLine(center, y - 0.006f, center, y + 0.017f, white, 0.0014f);

        const auto& errors = m_session.Score().GetHitErrors();
        const int begin = std::max(0, static_cast<int>(errors.size()) - 20);
        float sumErr = 0.0f;
        int countErr = 0;
        for (int i = begin; i < static_cast<int>(errors.size()); ++i)
        {
            const float clamped = static_cast<float>(std::clamp(errors[i], -150, 150));
            sumErr += clamped;
            ++countErr;
            const float x = center - clamped / 300.0f * width;
            const uint8_t tickA = static_cast<uint8_t>(60 + 185.0f * (i - begin + 1) / std::max(1, static_cast<int>(errors.size()) - begin));
            const Color tickCol = std::abs(clamped) <= 25.0f ? gold.WithAlpha(tickA)
                : (std::abs(clamped) <= 80.0f ? Color{ 148, 220, 250, tickA } : Color{ 244, 146, 166, tickA });
            renderer.DrawLine(x, y - 0.004f, x, y + 0.015f, tickCol, 0.0015f);
        }
        if (countErr > 0)
        {
            const float meanX = center - (sumErr / countErr) / 300.0f * width;
            renderer.DrawQuad(
                { meanX - 0.004f, y - 0.009f }, { meanX + 0.004f, y - 0.009f },
                { meanX, y - 0.002f }, { meanX, y - 0.002f },
                gold, gold, white, white);
        }
        renderer.DrawAtlasText(m_fontSmall, "EARLY", center - width * 0.5f - 0.009f, y - 0.005f, 0.013f, dim, TextAlign::Right);
        renderer.DrawAtlasText(m_fontSmall, "LATE", center + width * 0.5f + 0.009f, y - 0.005f, 0.013f, dim);
    }
    if (!isReplayTheater)
    {
        renderer.DrawText(m_fontSmall, "Esc 暂停  ·  连按3次 R 重开", 0.966f, 0.950f, 0.015f, dim, TextAlign::Right);
    }
}

// ── RenderInputOverlay (v3.7.0 双区输入遥测 HUD + 鼠标落点误差微矢) ──────────
void SceneGame::RenderInputOverlay(sakura::core::Renderer& renderer)
{
    if (!m_showInputOverlay || m_fontSmall == sakura::core::INVALID_HANDLE)
        return;

    using namespace sakura::core;
    const auto& skin     = SkinManager::GetInstance().GetActiveSkin();
    const auto telemetry = BuildCurrentInputTelemetry(1200);

    // ── 1. 左翼 5 键实时状态、触发计数与瞬时 KPS (0.008, 0.56, 0.036, 0.28) ───
    sakura::ui::VisualStyle::DrawGlassCard(
        renderer,
        INPUT_OVERLAY_RECT,
        { 18, 22, 46, 224 },
        { 11, 14, 30, 238 },
        { 250, 216, 157, 168 },
        { 246, 178, 206, 96 },
        0.009f,
        0.38f);

    const float dockCx = INPUT_OVERLAY_RECT.x + INPUT_OVERLAY_RECT.width * 0.5f;
    renderer.DrawText(
        m_fontSmall, "KPS",
        dockCx, INPUT_OVERLAY_RECT.y + 0.0045f, 0.0092f,
        { 172, 182, 212, 225 }, TextAlign::Center);

    char kpsBuf[24]{};
    std::snprintf(kpsBuf, sizeof(kpsBuf), "%.1f", static_cast<double>(telemetry.currentKps));
    const Color kpsCol = (telemetry.currentKps >= 12.0f)
        ? Color{ 255, 226, 148, 255 }
        : ((telemetry.currentKps >= 5.0f) ? Color{ 246, 178, 206, 255 } : Color{ 238, 242, 252, 245 });
    sakura::ui::VisualStyle::DrawTextFit(
        renderer, m_fontHUD, kpsBuf,
        INPUT_OVERLAY_RECT.x + 0.003f, INPUT_OVERLAY_RECT.y + 0.0175f,
        0.0128f, INPUT_OVERLAY_RECT.width - 0.006f, kpsCol);

    sakura::ui::VisualStyle::DrawGildedDivider(
        renderer,
        INPUT_OVERLAY_RECT.x + 0.004f,
        INPUT_OVERLAY_RECT.x + INPUT_OVERLAY_RECT.width - 0.004f,
        INPUT_OVERLAY_RECT.y + 0.0365f,
        0.52f);

    static constexpr std::array<const char*, KEY_BIND_COUNT> kDefaultLabels = {
        "L1", "L2", "L3", "L4", "SP"
    };
    const float startY = INPUT_OVERLAY_RECT.y + 0.0415f;
    const float tileH  = 0.0430f;
    const float tileGap = 0.0046f;

    for (int i = 0; i < KEY_BIND_COUNT; ++i)
    {
        const auto idx      = static_cast<std::size_t>(i);
        const bool isDown   = telemetry.laneDown[idx];
        const int pressCnt  = telemetry.lanePressCounts[idx];
        const bool isThumb  = (i == sakura::game::kThumbLaneIndex);
        const bool isOuter  = (i == 0 || i == 3);
        const Color accent  = isThumb
            ? ToCoreColor(skin.thumbGemTop, 255)
            : (isOuter ? ToCoreColor(skin.outerGemTop, 255) : ToCoreColor(skin.innerGemTop, 255));

        const NormRect keyTile{
            INPUT_OVERLAY_RECT.x + 0.0028f,
            startY + static_cast<float>(i) * (tileH + tileGap),
            INPUT_OVERLAY_RECT.width - 0.0056f,
            tileH
        };

        const Color topFill = isDown ? accent.WithAlpha(188) : Color{ 26, 32, 58, 205 };
        const Color botFill = isDown
            ? Color{ static_cast<uint8_t>(accent.r / 2), static_cast<uint8_t>(accent.g / 2), static_cast<uint8_t>(accent.b / 2), 220 }
            : Color{ 16, 20, 38, 218 };
        renderer.DrawRoundedGradientRect(keyTile, 0.0055f, topFill, topFill, botFill, botFill, 6, true);
        renderer.DrawRoundedRectOutlineGradient(
            keyTile, 0.0055f,
            isDown ? Color{ 255, 246, 218, 245 } : accent.WithAlpha(112),
            isDown ? accent.WithAlpha(210) : Color{ 118, 128, 168, 54 },
            isDown ? 0.0014f : 0.0010f, 6);

        if (isDown)
        {
            renderer.SetBlendMode(BlendMode::Additive);
            renderer.DrawRadialGradient(
                dockCx, keyTile.y + keyTile.height * 0.5f,
                keyTile.width * 0.65f, keyTile.height * 0.65f,
                accent.WithAlpha(92), accent.WithAlpha(0), 20);
            renderer.SetBlendMode(BlendMode::Alpha);
        }

        renderer.DrawAtlasText(
            m_fontSmall, kDefaultLabels[idx],
            dockCx, keyTile.y + 0.0035f, 0.0102f,
            isDown ? Color{ 255, 250, 240, 255 } : accent.WithAlpha(228),
            TextAlign::Center);

        const std::string cntStr = std::to_string(pressCnt);
        float cntFont = 0.0102f;
        const float maxCntW = keyTile.width - 0.004f;
        const float measuredCnt = renderer.MeasureTextWidth(m_fontSmall, cntStr, cntFont);
        if (measuredCnt > maxCntW && measuredCnt > 0.0005f)
            cntFont *= (maxCntW / measuredCnt);
        renderer.DrawAtlasText(
            m_fontSmall, cntStr,
            dockCx, keyTile.y + 0.0225f, cntFont,
            isDown ? Color{ 255, 246, 224, 255 } : Color{ 196, 204, 232, 225 },
            TextAlign::Center);
    }

    // ── 2. 鼠标区点击落点 -> 音符圆心微矢箭头与十字准星 (1.2s 平滑淡出) ─────
    if (telemetry.recentClickVectors.empty())
        return;

    const int nowMs = (m_options.mode == sakura::game::PlayMode::Replay && m_replayTheater)
        ? m_replayTheater->GetCurrentTimeMs()
        : std::max(0, m_gameState.GetCurrentTime());
    const float sw = std::max(1.0f, static_cast<float>(renderer.GetScreenWidth()));
    const float sh = std::max(1.0f, static_cast<float>(renderer.GetScreenHeight()));
    const float shortEdge = std::min(sw, sh);
    const float pxScaleX  = shortEdge / sw;
    const float pxScaleY  = shortEdge / sh;

    for (const auto& vec : telemetry.recentClickVectors)
    {
        const float ageMs = static_cast<float>(std::clamp(nowMs - vec.timeMs, 0, 1200));
        const float life  = 1.0f - (ageMs / 1200.0f);
        const float fade  = life * life * (3.0f - 2.0f * life);
        if (fade <= 0.01f)
            continue;

        const float cx = std::clamp(MOUSE_X + vec.clickX * MOUSE_W, MOUSE_X, MOUSE_X + MOUSE_W);
        const float cy = std::clamp(MOUSE_Y + vec.clickY * MOUSE_H, MOUSE_Y, MOUSE_Y + MOUSE_H);
        const float tx = std::clamp(MOUSE_X + vec.targetX * MOUSE_W, MOUSE_X, MOUSE_X + MOUSE_W);
        const float ty = std::clamp(MOUSE_Y + vec.targetY * MOUSE_H, MOUSE_Y, MOUSE_Y + MOUSE_H);

        Color baseCol = JudgeResultColor(vec.result);
        if (vec.hitErrorMs > 12)
        {
            baseCol.r = static_cast<uint8_t>((static_cast<int>(baseCol.r) + 255) / 2);
            baseCol.g = static_cast<uint8_t>((static_cast<int>(baseCol.g) + 179) / 2);
            baseCol.b = static_cast<uint8_t>((static_cast<int>(baseCol.b) + 107) / 2);
        }
        else if (vec.hitErrorMs < -12)
        {
            baseCol.r = static_cast<uint8_t>((static_cast<int>(baseCol.r) + 122) / 2);
            baseCol.g = static_cast<uint8_t>((static_cast<int>(baseCol.g) + 215) / 2);
            baseCol.b = static_cast<uint8_t>((static_cast<int>(baseCol.b) + 255) / 2);
        }

        const uint8_t mainA = static_cast<uint8_t>(std::clamp(std::round(232.0f * fade), 0.0f, 255.0f));
        const uint8_t softA = static_cast<uint8_t>(std::clamp(std::round(135.0f * fade), 0.0f, 255.0f));
        const Color vecCol  = baseCol.WithAlpha(mainA);
        const Color tipCol  = Color{ 255, 248, 236, mainA };

        // 落点十字星准星
        const float crossArm = 0.0072f;
        renderer.DrawLine(
            cx - crossArm * pxScaleX, cy,
            cx + crossArm * pxScaleX, cy,
            vecCol, 0.0015f);
        renderer.DrawLine(
            cx, cy - crossArm * pxScaleY,
            cx, cy + crossArm * pxScaleY,
            vecCol, 0.0015f);
        renderer.DrawCircleOutline(cx, cy, 0.0046f, tipCol.WithAlpha(softA), 0.0011f, 20);

        // 音符圆心微锚环 + 有向微矢箭头 (click -> target)
        renderer.DrawCircleFilled(tx, ty, 0.0026f, baseCol.WithAlpha(softA), 14);
        const float dxPx = (tx - cx) * sw;
        const float dyPx = (ty - cy) * sh;
        const float distPx = std::hypot(dxPx, dyPx);
        if (distPx >= 3.5f)
        {
            renderer.DrawLine(cx, cy, tx, ty, vecCol, 0.0016f);
            const float ux = dxPx / distPx;
            const float uy = dyPx / distPx;
            const float px = -uy;
            const float py = ux;
            const float headLenPx  = std::min(distPx * 0.45f, shortEdge * 0.0095f);
            const float headHalfPx = headLenPx * 0.56f;
            const float wx1 = tx - (ux * headLenPx - px * headHalfPx) / sw;
            const float wy1 = ty - (uy * headLenPx - py * headHalfPx) / sh;
            const float wx2 = tx - (ux * headLenPx + px * headHalfPx) / sw;
            const float wy2 = ty - (uy * headLenPx + py * headHalfPx) / sh;
            renderer.DrawLine(tx, ty, wx1, wy1, tipCol, 0.0015f);
            renderer.DrawLine(tx, ty, wx2, wy2, tipCol, 0.0015f);
        }
    }
}

// ── RenderTheaterControlBar (v3.7.0 底部毛玻璃回放剧场控制栏) ─────────────────
void SceneGame::RenderTheaterControlBar(sakura::core::Renderer& renderer)
{
    if (m_options.mode != sakura::game::PlayMode::Replay || !m_replayTheater || m_fontSmall == sakura::core::INVALID_HANDLE)
        return;

    using namespace sakura::core;
    const auto mouse = Input::GetMousePosition();
    const Color pink{ 246, 178, 206, 255 };
    const Color gold{ 250, 216, 157, 255 };
    const Color white{ 248, 242, 248, 255 };
    const Color dim{ 168, 178, 206, 235 };

    // 1. 月光毛玻璃主底栏 NormRect{ 0.10f, 0.91f, 0.80f, 0.07f }
    sakura::ui::VisualStyle::DrawGlassCard(
        renderer,
        THEATER_BAR_RECT,
        { 18, 22, 46, 232 },
        { 10, 14, 30, 244 },
        { 250, 216, 157, 182 },
        { 246, 178, 206, 108 },
        0.014f,
        0.48f);

    // 2. 播放 / 暂停琉璃胶囊按钮
    const bool pausedEffective = m_theaterPaused || m_gameState.IsTheaterPaused();
    const bool hoverPlay       = ContainsNormRect(THEATER_PLAY_PILL_RECT, mouse.x, mouse.y);
    const Color playFillTop    = pausedEffective
        ? (hoverPlay ? Color{ 76, 52, 88, 240 } : Color{ 58, 38, 72, 232 })
        : (hoverPlay ? Color{ 44, 54, 88, 238 } : Color{ 32, 40, 68, 228 });
    const Color playBorder     = pausedEffective ? gold : Color{ 246, 178, 206, 196 };
    renderer.DrawRoundedGradientRect(
        THEATER_PLAY_PILL_RECT, 0.011f,
        playFillTop, playFillTop,
        { 20, 24, 46, 238 }, { 20, 24, 46, 238 }, 8, true);
    renderer.DrawRoundedRectOutlineGradient(
        THEATER_PLAY_PILL_RECT, 0.011f,
        playBorder, playBorder.WithAlpha(115), 0.0013f, 8);

    const float iconCx = THEATER_PLAY_PILL_RECT.x + 0.017f;
    const float iconCy = THEATER_PLAY_PILL_RECT.y + THEATER_PLAY_PILL_RECT.height * 0.5f;
    if (pausedEffective)
    {
        renderer.DrawQuad(
            { iconCx - 0.0045f, iconCy - 0.0085f },
            { iconCx + 0.0065f, iconCy },
            { iconCx + 0.0065f, iconCy },
            { iconCx - 0.0045f, iconCy + 0.0085f },
            gold, white, white, gold);
        renderer.DrawText(
            m_fontSmall, "播放",
            THEATER_PLAY_PILL_RECT.x + 0.047f, THEATER_PLAY_PILL_RECT.y + 0.0125f,
            0.0142f, gold, TextAlign::Center);
    }
    else
    {
        renderer.DrawRoundedRect({ iconCx - 0.0052f, iconCy - 0.0082f, 0.0032f, 0.0164f }, 0.001f, white, true, 4);
        renderer.DrawRoundedRect({ iconCx + 0.0018f, iconCy - 0.0082f, 0.0032f, 0.0164f }, 0.001f, white, true, 4);
        renderer.DrawText(
            m_fontSmall, "暂停",
            THEATER_PLAY_PILL_RECT.x + 0.047f, THEATER_PLAY_PILL_RECT.y + 0.0125f,
            0.0142f, white, TextAlign::Center);
    }

    // 3. 当前 / 总时长与单步提示
    const int totalMs   = std::max(1, m_replayTheater->GetTotalDurationMs());
    const int currentMs = std::clamp(std::max(0, m_gameState.GetCurrentTime()), 0, totalMs);
    const std::string timeStr =
        FormatClockMmSs(currentMs, true) + " / " + FormatClockMmSs(totalMs, false);
    sakura::ui::VisualStyle::DrawTextFit(
        renderer, m_fontSmall, timeStr,
        0.194f, 0.923f, 0.0138f, 0.106f, white);
    renderer.DrawText(
        m_fontSmall,
        pausedEffective ? "Shift+←/→ 16ms" : "Space · ←/→ 2s",
        0.247f, 0.949f, 0.0108f,
        pausedEffective ? gold : dim, TextAlign::Center);

    // 4. 可点击/拖拽全息进度滑轨 + Miss(绯红) / Bad(暗紫) / Fever(鎏金) 刻度锚点
    const float railX = THEATER_SCRUB_TRACK_RECT.x;
    const float railY = THEATER_SCRUB_TRACK_RECT.y;
    const float railW = THEATER_SCRUB_TRACK_RECT.width;
    const float railH = THEATER_SCRUB_TRACK_RECT.height;
    const float ratio = std::clamp(static_cast<float>(currentMs) / static_cast<float>(totalMs), 0.0f, 1.0f);

    // 关键帧微刻度 (每 2000ms)
    for (int kfMs = sakura::game::kReplayKeyframeIntervalMs; kfMs < totalMs; kfMs += sakura::game::kReplayKeyframeIntervalMs)
    {
        const float kx = railX + railW * (static_cast<float>(kfMs) / static_cast<float>(totalMs));
        renderer.DrawLine(kx, railY + railH + 0.0015f, kx, railY + railH + 0.0048f, { 156, 168, 206, 62 }, 0.0008f);
    }

    // 分层绘制 Fever -> Bad -> Miss 标记，确保 Miss 绯红锚点最高优先级可见
    const auto& markers = m_replayTheater->GetMarkers();
    auto drawMarkersOfKind = [&](sakura::game::TimelineMarkerKind targetKind, Color col, float topOffset, float thickness)
    {
        for (const auto& mk : markers)
        {
            if (mk.kind != targetKind)
                continue;
            const float mr = std::clamp(static_cast<float>(mk.timeMs) / static_cast<float>(totalMs), 0.0f, 1.0f);
            const float mx = railX + railW * mr;
            renderer.DrawLine(mx, railY - topOffset, mx, railY - 0.0015f, col, thickness);
            if (targetKind == sakura::game::TimelineMarkerKind::Miss)
            {
                const float d = 0.0024f;
                const float cy = railY - topOffset - 0.0018f;
                renderer.DrawQuad(
                    { mx, cy - d }, { mx + d, cy }, { mx, cy + d }, { mx - d, cy },
                    { 255, 198, 208, 245 }, col, { 255, 198, 208, 245 }, col);
            }
        }
    };
    drawMarkersOfKind(sakura::game::TimelineMarkerKind::Fever, { 255, 218, 122, 215 }, 0.0110f, 0.0013f);
    drawMarkersOfKind(sakura::game::TimelineMarkerKind::Bad,   { 184, 118, 250, 232 }, 0.0135f, 0.0015f);
    drawMarkersOfKind(sakura::game::TimelineMarkerKind::Miss,  { 248, 76,  104, 248 }, 0.0165f, 0.0018f);

    // 顶部微型图例标签
    renderer.DrawText(m_fontSmall, "●MISS", railX + 0.002f, 0.9165f, 0.0096f, { 248, 92, 116, 220 });
    renderer.DrawText(m_fontSmall, "●BAD",  railX + 0.042f, 0.9165f, 0.0096f, { 192, 134, 252, 220 });
    renderer.DrawText(m_fontSmall, "●FEVER", railX + 0.078f, 0.9165f, 0.0096f, { 255, 220, 132, 220 });

    // 滑轨底槽与已播放丝带
    renderer.DrawRoundedRect(THEATER_SCRUB_TRACK_RECT, 0.005f, { 28, 34, 60, 228 }, true, 6);
    renderer.DrawRoundedRect(THEATER_SCRUB_TRACK_RECT, 0.005f, { 176, 186, 224, 88 }, false, 6, 0.0010f);
    const float thumbX = railX + railW * ratio;
    const float thumbY = railY + railH * 0.5f;
    if (ratio > 0.002f)
    {
        const float fillW = std::max(0.006f, railW * ratio);
        renderer.DrawRoundedGradientRect(
            { railX, railY, fillW, railH }, 0.005f,
            pink, gold, pink, gold, 6, true);
    }

    const bool hoverScrub = m_theaterScrubbing || ContainsNormRect(THEATER_SCRUB_HIT_RECT, mouse.x, mouse.y);
    if (hoverScrub)
    {
        const int previewMs = TheaterScrubXToTimeMs(mouse.x);
        const float px      = std::clamp(mouse.x, railX, railX + railW);
        renderer.DrawLine(px, railY - 0.004f, px, railY + railH + 0.004f, { 255, 248, 232, 175 }, 0.0011f);
        sakura::ui::VisualStyle::DrawBadgePill(
            renderer,
            { std::clamp(px - 0.028f, railX, railX + railW - 0.056f), 0.914f, 0.056f, 0.018f },
            FormatClockMmSs(previewMs, true),
            m_fontSmall, 0.0102f,
            { 38, 30, 64, 236 }, gold, white);
    }

    renderer.SetBlendMode(BlendMode::Additive);
    renderer.DrawRadialGradient(
        thumbX, thumbY, hoverScrub ? 0.018f : 0.013f, hoverScrub ? 0.018f : 0.013f,
        gold.WithAlpha(hoverScrub ? 168 : 118), pink.WithAlpha(0), 24);
    renderer.SetBlendMode(BlendMode::Alpha);
    renderer.DrawCircleFilled(thumbX, thumbY, hoverScrub ? 0.0082f : 0.0068f, { 255, 248, 234, 255 }, 24);
    renderer.DrawCircleOutline(thumbX, thumbY, hoverScrub ? 0.0082f : 0.0068f, gold, 0.0016f, 24);

    // 5. WSOLA 倍速步进器 ([ / 0.25x~2.00x / ]) 与 InputOverlay 开关胶囊 (I)
    const bool hoverDec = ContainsNormRect(THEATER_SPEED_DEC_RECT, mouse.x, mouse.y);
    const bool hoverInc = ContainsNormRect(THEATER_SPEED_INC_RECT, mouse.x, mouse.y);
    const bool hoverSpd = ContainsNormRect(THEATER_SPEED_BADGE_RECT, mouse.x, mouse.y);
    const bool hoverHud = ContainsNormRect(THEATER_OVERLAY_BTN_RECT, mouse.x, mouse.y);

    sakura::ui::VisualStyle::DrawBadgePill(
        renderer, THEATER_SPEED_DEC_RECT, "[", m_fontSmall, 0.0135f,
        hoverDec ? Color{ 56, 42, 82, 236 } : Color{ 30, 36, 64, 220 },
        { 246, 178, 206, 155 }, white);

    char speedBuf[24]{};
    std::snprintf(speedBuf, sizeof(speedBuf), "%.2fx", static_cast<double>(m_theaterSpeed));
    const bool nonUnitSpeed = std::abs(m_theaterSpeed - 1.0f) > 0.01f;
    sakura::ui::VisualStyle::DrawBadgePill(
        renderer, THEATER_SPEED_BADGE_RECT, speedBuf, m_fontSmall, 0.0132f,
        nonUnitSpeed ? Color{ 58, 40, 74, 236 } : (hoverSpd ? Color{ 42, 48, 78, 232 } : Color{ 28, 34, 60, 224 }),
        nonUnitSpeed ? gold : Color{ 196, 204, 236, 156 },
        nonUnitSpeed ? gold : white);

    sakura::ui::VisualStyle::DrawBadgePill(
        renderer, THEATER_SPEED_INC_RECT, "]", m_fontSmall, 0.0135f,
        hoverInc ? Color{ 56, 42, 82, 236 } : Color{ 30, 36, 64, 220 },
        { 246, 178, 206, 155 }, white);

    sakura::ui::VisualStyle::DrawBadgePill(
        renderer, THEATER_OVERLAY_BTN_RECT, "I", m_fontSmall, 0.0130f,
        m_showInputOverlay ? Color{ 62, 42, 82, 238 } : (hoverHud ? Color{ 40, 46, 74, 228 } : Color{ 24, 30, 52, 215 }),
        m_showInputOverlay ? gold : Color{ 156, 166, 202, 128 },
        m_showInputOverlay ? gold : dim);

    renderer.DrawText(m_fontSmall, "Esc 菜单", 0.986f, 0.940f, 0.0128f, dim, TextAlign::Right);
}

// ── RenderCountdown ───────────────────────────────────────────────────────────
void SceneGame::RenderCountdown(sakura::core::Renderer& renderer)
{
    if (!m_gameState.IsInCountdown()) return;
    if (m_fontHUD == sakura::core::INVALID_HANDLE) return;

    int num = m_gameState.GetCountdownNumber();
    if (num <= 0) return;

    float remaining = m_gameState.GetCountdownRemaining();
    float phase     = std::fmod(remaining, 1.0f);
    float t         = 1.0f - phase;
    float scale     = 1.0f + 0.45f * (1.0f - sakura::utils::EaseOutBack(t));
    uint8_t alpha   = static_cast<uint8_t>((1.0f - sakura::utils::EaseInCubic(t)) * 255.0f);

    const float cx = 0.50f, cy = 0.46f;
    renderer.SetBlendMode(sakura::core::BlendMode::Additive);
    renderer.DrawRadialGradient(cx, cy, 0.14f * scale, 0.14f * scale,
        { 246, 178, 206, static_cast<uint8_t>(alpha * 0.34f) }, { 246, 178, 206, 0 }, 40);
    renderer.SetBlendMode(sakura::core::BlendMode::Alpha);

    renderer.DrawCircleOutline(cx, cy, 0.095f * scale, { 250, 216, 157, static_cast<uint8_t>(alpha * 0.65f) }, 0.0018f, 56);
    renderer.DrawArc(cx, cy, 0.108f, -90.0f, -90.0f + (1.0f - t) * 360.0f,
        { 246, 178, 206, static_cast<uint8_t>(alpha * 0.85f) }, 0.0026f, 48);

    std::string numStr = std::to_string(num);
    float fontSize = 0.125f * scale;
    renderer.DrawText(m_fontHUD, numStr, cx, cy - fontSize * 0.56f, fontSize,
        { 252, 240, 246, alpha }, sakura::core::TextAlign::Center);
}

// ── RenderJudgeFlashes ────────────────────────────────────────────────────────
void SceneGame::RenderJudgeFlashes(sakura::core::Renderer& renderer)
{
    const bool reduced = sakura::core::Config::GetInstance().Get<bool>("graphics.reduced_motion", false);

    if (!m_hitShockwaves.empty())
    {
        const float sw = std::max(1.0f, static_cast<float>(renderer.GetScreenWidth()));
        const float sh = std::max(1.0f, static_cast<float>(renderer.GetScreenHeight()));
        const float shortEdge = std::min(sw, sh);
        const float sxAspect = shortEdge / sw;
        const float syAspect = shortEdge / sh;

        renderer.SetBlendMode(sakura::core::BlendMode::Additive);
        for (const auto& w : m_hitShockwaves)
        {
            const float maxT = std::max(0.001f, w.maxTime);
            const float p = std::clamp(1.0f - w.timer / maxT, 0.0f, 1.0f);
            const float easeOut3 = sakura::utils::EaseOutCubic(p);
            const float easeOut2 = 1.0f - (1.0f - p) * (1.0f - p);
            const float fade = std::clamp(1.0f - p, 0.0f, 1.0f);
            const float fadeSq = fade * fade;
            const float synScale = w.isSynergy ? 1.25f : 1.0f;

            if (w.isKeyboard)
            {
                const float rOuter = (0.016f + 0.048f * easeOut3) * synScale;
                renderer.DrawRingGradient(w.x, JUDGE_LINE_Y, rOuter * 0.72f, rOuter,
                    w.color.WithAlpha(static_cast<uint8_t>(175.0f * fade)),
                    w.color.WithAlpha(0), 40);

                // 4K 轨道菱形命中闪耀（Diamond Hit Flare）+ 十字棱镜流光
                const float dOuter = (0.014f + 0.036f * easeOut3) * synScale;
                const float dInner = (0.007f + 0.016f * easeOut2) * fade * synScale;
                const float rayLen = (0.030f + 0.034f * easeOut3) * (0.45f + 0.55f * fade) * synScale;
                const float rayWaist = 0.0046f * fade * synScale;
                const sakura::core::Color dCore{ 255, 252, 240, static_cast<uint8_t>(240.0f * fadeSq) };
                const sakura::core::Color dMid  = w.color.WithAlpha(static_cast<uint8_t>(198.0f * fade));
                const sakura::core::Color dTip  = w.color.WithAlpha(0);

                renderer.DrawQuad(
                    { w.x - rayLen * sxAspect, JUDGE_LINE_Y },
                    { w.x, JUDGE_LINE_Y - rayWaist * syAspect },
                    { w.x + rayLen * sxAspect, JUDGE_LINE_Y },
                    { w.x, JUDGE_LINE_Y + rayWaist * syAspect },
                    dTip, dCore, dTip, dCore);
                renderer.DrawQuad(
                    { w.x, JUDGE_LINE_Y - dOuter * syAspect },
                    { w.x + dOuter * sxAspect, JUDGE_LINE_Y },
                    { w.x, JUDGE_LINE_Y + dOuter * syAspect },
                    { w.x - dOuter * sxAspect, JUDGE_LINE_Y },
                    dMid, dTip, dMid, dTip);
                renderer.DrawQuad(
                    { w.x, JUDGE_LINE_Y - dInner * syAspect },
                    { w.x + dInner * sxAspect, JUDGE_LINE_Y },
                    { w.x, JUDGE_LINE_Y + dInner * syAspect },
                    { w.x - dInner * sxAspect, JUDGE_LINE_Y },
                    dCore, dMid, dCore, dMid);

                const float baseHalfW = ((w.lane == sakura::game::kThumbLaneIndex)
                    ? (TRACK_W * 0.42f)
                    : (LANE_W * 0.36f)) * (0.55f + 0.45f * fade);
                const float pillarH = std::clamp(m_stageVfx.keybeamHeightNorm, 0.08f, 0.42f) * (0.72f + 0.28f * easeOut3);
                const float topY = std::max(0.0f, JUDGE_LINE_Y - pillarH);
                const sakura::core::Color baseAura = w.color.WithAlpha(static_cast<uint8_t>(152.0f * fadeSq));
                const sakura::core::Color topZero  = w.color.WithAlpha(0);
                renderer.DrawQuad(
                    { w.x - baseHalfW * 0.34f, topY },
                    { w.x + baseHalfW * 0.34f, topY },
                    { w.x + baseHalfW, JUDGE_LINE_Y },
                    { w.x - baseHalfW, JUDGE_LINE_Y },
                    topZero, topZero, baseAura, baseAura);

                const float coreHalfW = std::max(0.0035f, baseHalfW * 0.26f);
                const float coreTopY = std::max(0.0f, JUDGE_LINE_Y - pillarH * 0.88f);
                const sakura::core::Color coreBase{ 255, 250, 236, static_cast<uint8_t>(212.0f * fadeSq) };
                const sakura::core::Color coreZero{ 255, 250, 236, 0 };
                renderer.DrawQuad(
                    { w.x - coreHalfW * 0.30f, coreTopY },
                    { w.x + coreHalfW * 0.30f, coreTopY },
                    { w.x + coreHalfW, JUDGE_LINE_Y },
                    { w.x - coreHalfW, JUDGE_LINE_Y },
                    coreZero, coreZero, coreBase, coreBase);
            }
            else
            {
                const float rOuter = (0.020f + 0.066f * easeOut3) * synScale;
                const float rInner = (0.011f + 0.040f * easeOut2) * synScale;
                renderer.DrawRingGradient(w.x, w.y, rOuter * 0.76f, rOuter,
                    w.color.WithAlpha(static_cast<uint8_t>(190.0f * fade)),
                    w.color.WithAlpha(0), 48);
                renderer.DrawCircleOutline(w.x, w.y, rOuter,
                    { 255, 248, 230, static_cast<uint8_t>(225.0f * fade) }, 0.0022f, 48);
                renderer.DrawCircleOutline(w.x, w.y, rInner,
                    w.color.WithAlpha(static_cast<uint8_t>(205.0f * fadeSq)), 0.0016f, 44);

                const float starLen = (0.038f + 0.028f * easeOut3) * (0.45f + 0.55f * fade) * synScale;
                const float starWaist = 0.0056f * fade * synScale;
                const sakura::core::Color starCore{ 255, 250, 236, static_cast<uint8_t>(235.0f * fadeSq) };
                const sakura::core::Color starTip = w.color.WithAlpha(0);

                renderer.DrawQuad(
                    { w.x - starLen * sxAspect, w.y },
                    { w.x, w.y - starWaist * syAspect },
                    { w.x + starLen * sxAspect, w.y },
                    { w.x, w.y + starWaist * syAspect },
                    starTip, starCore, starTip, starCore);
                renderer.DrawQuad(
                    { w.x, w.y - starLen * syAspect },
                    { w.x + starWaist * sxAspect, w.y },
                    { w.x, w.y + starLen * syAspect },
                    { w.x - starWaist * sxAspect, w.y },
                    starTip, starCore, starTip, starCore);

                const float diamondR = 0.013f * fade * synScale;
                const sakura::core::Color dMid = w.color.WithAlpha(static_cast<uint8_t>(185.0f * fadeSq));
                renderer.DrawQuad(
                    { w.x, w.y - diamondR * syAspect },
                    { w.x + diamondR * sxAspect, w.y },
                    { w.x, w.y + diamondR * syAspect },
                    { w.x - diamondR * sxAspect, w.y },
                    starCore, dMid, starCore, dMid);
            }
        }
        renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
    }

    if (m_fontSmall == sakura::core::INVALID_HANDLE) return;

    const auto& cfg = sakura::core::Config::GetInstance();
    const auto anchorPreset = sakura::game::ParseHudAnchorPreset(
        cfg.Get<std::string>(sakura::core::ConfigKeys::kHudAnchorPreset, std::string("center_stage")));
    const auto anchorLayout = sakura::game::ComputeHudAnchorLayout(anchorPreset);
    const float hudScale = std::clamp(anchorLayout.fontScale, 0.50f, 1.50f);
    const float hudAlpha = std::clamp(anchorLayout.alpha, 0.10f, 1.00f);
    const bool allowBounce = !reduced && anchorLayout.allowPopBounce;
    const bool showMsDelta = cfg.Get<bool>(sakura::core::ConfigKeys::kHudShowMsDelta, true);

    for (const auto& flash : m_judgeFlashes)
    {
        if (!flash.isKeyboard && flash.result != sakura::game::JudgeResult::Miss)
        {
            const float progress = 1.0f - flash.timer / JudgeFlash::FLASH_DURATION;
            const uint8_t ringAlpha = static_cast<uint8_t>((1.0f - sakura::utils::EaseInQuad(progress)) * 255.0f);
            const auto ringColor = JudgeResultColor(flash.result);
            const float waveR = 0.024f + sakura::utils::EaseOutCubic(progress) * 0.068f;
            renderer.DrawRingGradient(flash.posX, flash.posY, waveR * 0.76f, waveR,
                ringColor.WithAlpha(static_cast<uint8_t>(ringAlpha * 0.62f)), ringColor.WithAlpha(0), 44);
        }
    }

    if (!m_judgeFlashes.empty())
    {
        const auto& primary = m_judgeFlashes.back();
        const float progress = std::clamp(1.0f - primary.timer / JudgeFlash::FLASH_DURATION, 0.0f, 1.0f);
        const float fadeAlpha = (1.0f - sakura::utils::EaseInQuad(progress)) * hudAlpha;
        const uint8_t alpha = static_cast<uint8_t>(std::clamp(std::round(fadeAlpha * 255.0f), 0.0f, 255.0f));
        const float pop = (allowBounce && progress < 0.22f)
            ? (1.0f + 0.22f * (1.0f - progress / 0.22f))
            : 1.0f;

        const float judgeX = std::clamp(anchorLayout.judgeX, 0.04f, 0.96f);
        const float liftY  = allowBounce ? (progress * 0.018f * hudScale) : 0.0f;
        const float judgeY = std::clamp(anchorLayout.judgeY - liftY, 0.04f, 0.92f);

        auto judgeCol = JudgeResultColor(primary.result);
        judgeCol.a = alpha;

        const float judgeFont = 0.028f * hudScale * pop;
        renderer.DrawAtlasText(
            m_fontSmall, JudgeResultText(primary.result),
            judgeX, judgeY, judgeFont, judgeCol, sakura::core::TextAlign::Center);

        if (primary.isSynergy)
        {
            renderer.DrawText(
                m_fontSmall, "✦ SYNERGY",
                judgeX, std::max(0.01f, judgeY - 0.019f * hudScale), 0.014f * hudScale,
                sakura::core::Color{ 255, 228, 162, alpha }, sakura::core::TextAlign::Center);
        }

        if (showMsDelta && primary.showHitError && primary.result != sakura::game::JudgeResult::Miss)
        {
            std::string deltaText;
            sakura::core::Color deltaColor;
            const uint8_t deltaA = static_cast<uint8_t>(std::round(static_cast<float>(alpha) * 0.95f));
            if (primary.hitErrorMs > 0)
            {
                deltaText  = "+" + std::to_string(primary.hitErrorMs) + " ms";
                deltaColor = { 255, 179, 107, deltaA }; // #FFB36B
            }
            else if (primary.hitErrorMs < 0)
            {
                deltaText  = "-" + std::to_string(-primary.hitErrorMs) + " ms";
                deltaColor = { 122, 215, 255, deltaA }; // #7AD7FF
            }
            else
            {
                deltaText  = "0 ms";
                deltaColor = { 255, 226, 138, deltaA }; // #FFE28A
            }

            renderer.DrawAtlasText(
                m_fontSmall, deltaText,
                judgeX, judgeY + 0.029f * hudScale, 0.0155f * hudScale,
                deltaColor, sakura::core::TextAlign::Center);
        }
    }
}

// ── OnRender ─────────────────────────────────────────────────────────────────
void SceneGame::OnRender(sakura::core::Renderer& renderer)
{
    RefreshStageVfxProfile(renderer.GetScreenWidth(), renderer.GetScreenHeight());

    const auto& cfg = sakura::core::Config::GetInstance();
    auto& shader = sakura::effects::ShaderManager::GetInstance();
    const bool glowOn = cfg.Get<bool>("graphics.glow", true);
    const bool reduced = cfg.Get<bool>("graphics.reduced_motion", false);
    const float effectIntensity = std::clamp(cfg.Get<float>("graphics.effect_intensity", 0.7f), 0.0f, 1.0f);

    renderer.Flush();
    const bool capture = m_chromaTimer > 0.0f && glowOn && !reduced && shader.BeginCapture();

    RenderBackground(renderer);
    RenderTrack(renderer);
    if (m_gameState.GetPhase() != sakura::game::GamePhase::Idle)
    {
        RenderKeyboardNotes(renderer);
        RenderSynergyLinkArcs(renderer);
        RenderMouseNotes(renderer);
    }
    if (glowOn && !reduced && m_stageVfx.comboMilestoneWaveAlpha > 0.01f)
    {
        const uint8_t waveA = static_cast<uint8_t>(std::clamp(
            std::round(96.0f * m_stageVfx.comboMilestoneWaveAlpha * effectIntensity), 0.0f, 180.0f));
        renderer.SetBlendMode(sakura::core::BlendMode::Additive);
        renderer.DrawRadialGradient(
            TRACK_X + TRACK_W * 0.5f, JUDGE_LINE_Y,
            TRACK_W * 0.72f * m_stageVfx.glowRadiusScale, 0.068f * m_stageVfx.glowRadiusScale,
            { 255, 228, 162, waveA }, { 246, 178, 206, 0 }, 36);
        renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
    }
    RenderJudgeFlashes(renderer);
    m_particles.Render(renderer);

    // 丝绸光标拖尾与晶石准星
    if (cfg.Get<bool>("gameplay.cursor_trail", true) && !reduced && m_cursorTrail.size() >= 2)
    {
        std::vector<sakura::core::NormPoint> trailPts;
        trailPts.reserve(m_cursorTrail.size());
        for (const auto& pt : m_cursorTrail)
            trailPts.push_back({ pt.x, pt.y });
        const uint8_t headA = static_cast<uint8_t>(185.0f * effectIntensity);
        renderer.DrawCatmullRomRibbon(
            trailPts.data(), static_cast<int>(trailPts.size()),
            0.002f, 0.011f,
            { 246, 178, 206, 0 }, { 252, 224, 168, headA },
            { 246, 178, 206, 0 }, { 246, 178, 206, static_cast<uint8_t>(headA * 0.48f) },
            4, true);
    }
    if (!m_cursorTrail.empty())
    {
        const auto& p = m_cursorTrail.back();
        renderer.DrawRingGradient(p.x, p.y, 0.009f, 0.015f, { 252, 226, 172, 210 }, { 246, 178, 206, 0 }, 32);
        renderer.DrawCircleOutline(p.x, p.y, 0.0115f, { 255, 244, 236, 225 }, 0.0018f, 32);
        renderer.DrawCircleFilled(p.x, p.y, 0.0032f, { 255, 248, 242, 245 }, 16);
    }

    if (capture)
    {
        renderer.Flush();
        auto* texture = shader.EndCapture();
        SDL_RenderTexture(renderer.GetSDLRenderer(), texture, nullptr, nullptr);
        const float strength = (m_chromaTimer / 0.4f) * effectIntensity;
        shader.DrawBloom(texture, 0.28f * strength);
        shader.DrawChromaticAberration(texture, strength);
    }
    if (cfg.Get<bool>("graphics.vignette", true))
    {
        renderer.Flush();
        shader.DrawVignette(std::clamp(0.24f + m_stageVfx.edgeVignetteIntensity * 0.30f, 0.16f, 0.65f));
    }

    RenderInputOverlay(renderer);
    RenderHUD(renderer);
    RenderTheaterControlBar(renderer);
    RenderCountdown(renderer);
}

} // namespace sakura::scene
