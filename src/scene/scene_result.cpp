// scene_result.cpp — 结算场景

#include "scene_result.h"
#include "scene_select.h"
#include "scene_game.h"
#include "core/resource_manager.h"
#include "core/config.h"
#include "core/input.h"
#include "audio/audio_manager.h"
#include "utils/logger.h"
#include "utils/easing.h"
#include "data/database.h"
#include "game/achievement_manager.h"
#include "effects/particle_system.h"
#include "effects/glow.h"
#include "ui/scroll_layout_math.h"
#include "ui/ui_icon.h"
#include "ui/visual_style.h"

#include <sstream>
#include <iomanip>
#include <cmath>
#include <algorithm>
#include <memory>

namespace sakura::scene
{

namespace
{

sakura::core::Color LerpAnalyticsColor(sakura::core::Color a, sakura::core::Color b, float t)
{
    const float clamped = std::clamp(t, 0.0f, 1.0f);
    return {
        static_cast<uint8_t>(std::round(static_cast<float>(a.r) + (static_cast<float>(b.r) - static_cast<float>(a.r)) * clamped)),
        static_cast<uint8_t>(std::round(static_cast<float>(a.g) + (static_cast<float>(b.g) - static_cast<float>(a.g)) * clamped)),
        static_cast<uint8_t>(std::round(static_cast<float>(a.b) + (static_cast<float>(b.b) - static_cast<float>(a.b)) * clamped)),
        static_cast<uint8_t>(std::round(static_cast<float>(a.a) + (static_cast<float>(b.a) - static_cast<float>(a.a)) * clamped))
    };
}

// 100% cyan-gold -> 92% sakura pink-gold -> 80% amber -> <70% crimson
sakura::core::Color HeatmapAccuracyColor(float accuracy)
{
    constexpr sakura::core::Color kCyanGold{ 126, 236, 228, 228 };
    constexpr sakura::core::Color kSakuraPinkGold{ 246, 182, 202, 224 };
    constexpr sakura::core::Color kAmber{ 246, 168, 88, 228 };
    constexpr sakura::core::Color kCrimson{ 232, 74, 106, 236 };

    const float acc = std::clamp(accuracy, 0.0f, 100.0f);
    if (acc >= 92.0f)
        return LerpAnalyticsColor(kSakuraPinkGold, kCyanGold, (acc - 92.0f) / 8.0f);
    if (acc >= 80.0f)
        return LerpAnalyticsColor(kAmber, kSakuraPinkGold, (acc - 80.0f) / 12.0f);
    if (acc > 70.0f)
        return LerpAnalyticsColor(kCrimson, kAmber, (acc - 70.0f) / 10.0f);
    return kCrimson;
}

void DrawDashedHorizontalLine(sakura::core::Renderer& renderer,
                              float x0,
                              float x1,
                              float y,
                              sakura::core::Color color,
                              float thickness = 0.0011f,
                              int dashCount = 44)
{
    if (dashCount <= 0 || x1 <= x0)
        return;
    const float span = x1 - x0;
    const float step = span / static_cast<float>(dashCount);
    const float dashW = step * 0.56f;
    for (int i = 0; i < dashCount; ++i)
    {
        const float sx = x0 + static_cast<float>(i) * step;
        renderer.DrawLine(sx, y, std::min(x1, sx + dashW), y, color, thickness);
    }
}

std::string FormatTimeSec(int timeMs)
{
    const int clamped = std::max(0, timeMs);
    const int totalSec = clamped / 1000;
    const int mins = totalSec / 60;
    const int secs = totalSec % 60;
    std::ostringstream oss;
    oss << mins << ':' << std::setw(2) << std::setfill('0') << secs;
    return oss.str();
}

int g_resultScreenW = 1600;
int g_resultScreenH = 900;

struct ResultSafeBand
{
    sakura::ui::LayoutRect vp{ 0.0f, 0.0f, 1.0f, 1.0f };

    constexpr float X(float lx) const noexcept { return vp.x + lx * vp.width; }
    constexpr float W(float lw) const noexcept { return lw * vp.width; }
    constexpr sakura::core::NormRect Rect(float x, float y, float w, float h) const noexcept
    {
        return { X(x), y, W(w), h };
    }
};

void RefreshResultWindowSize() noexcept
{
    if (SDL_Window* win = SDL_GetKeyboardFocus())
    {
        int ww = 0;
        int wh = 0;
        SDL_GetWindowSize(win, &ww, &wh);
        if (ww > 0 && wh > 0)
        {
            g_resultScreenW = ww;
            g_resultScreenH = wh;
            return;
        }
    }
    auto& cfg = sakura::core::Config::GetInstance();
    g_resultScreenW = std::max(1, cfg.Get<int>(sakura::core::ConfigKeys::kWindowWidth, 1600));
    g_resultScreenH = std::max(1, cfg.Get<int>(sakura::core::ConfigKeys::kWindowHeight, 900));
}

ResultSafeBand MakeResultSafeBand(int screenW, int screenH) noexcept
{
    sakura::ui::LayoutRect vp = sakura::ui::ComputeSafeAspectViewport(screenW, screenH);
    if (vp.IsEmpty())
        vp = sakura::ui::LayoutRect{ 0.0f, 0.0f, 1.0f, 1.0f };
    return ResultSafeBand{ vp };
}

void SyncResultMainButtons(const ResultSafeBand& band,
                           sakura::ui::Button* btnBack,
                           sakura::ui::Button* btnDetail,
                           sakura::ui::Button* btnQuickPractice,
                           sakura::ui::Button* btnReplay,
                           sakura::ui::Button* btnRetry)
{
    if (btnBack)          btnBack->SetBounds(band.Rect(0.040f, 0.913f, 0.165f, 0.054f));
    if (btnDetail)        btnDetail->SetBounds(band.Rect(0.220f, 0.913f, 0.170f, 0.054f));
    if (btnQuickPractice) btnQuickPractice->SetBounds(band.Rect(0.405f, 0.913f, 0.175f, 0.054f));
    if (btnReplay)        btnReplay->SetBounds(band.Rect(0.595f, 0.913f, 0.170f, 0.054f));
    if (btnRetry)         btnRetry->SetBounds(band.Rect(0.780f, 0.913f, 0.180f, 0.054f));
}

} // namespace

// ── 构造 ──────────────────────────────────────────────────────────────────────

SceneResult::SceneResult(SceneManager& mgr,
                         sakura::game::GameResult result,
                         sakura::game::ChartInfo  chartInfo, sakura::game::PlayOptions options)
    : m_manager(mgr)
    , m_result(std::move(result))
    , m_chartInfo(std::move(chartInfo))
    , m_options(std::move(options))
{
}

// ── OnEnter ───────────────────────────────────────────────────────────────────

void SceneResult::OnEnter()
{
    LOG_INFO("[SceneResult] 进入结算场景，分数={}, 评级={}",
             m_result.score,
             static_cast<int>(m_result.grade));

    auto& rm      = sakura::core::ResourceManager::GetInstance();
    m_fontUI      = rm.GetDefaultFontHandle();
    m_fontScore   = rm.GetDefaultFontHandle();
    m_fontGrade   = rm.GetDefaultFontHandle();

    const auto modElig = sakura::game::EvaluateModEligibility(
        m_result.modFlags, m_result.playbackRate, m_result.assisted, m_result.failedByMod);
    m_rankedEligible = !m_result.failedByMod && !m_result.assisted && modElig.rankedEligible;
    m_seasonEligible = m_rankedEligible && modElig.seasonEligible;

    m_modBadgeText.clear();
    const std::string shortModBadge = !modElig.modBadge.empty()
        ? modElig.modBadge
        : (m_result.modFlags != 0 ? sakura::game::FormatModBadge(m_result.modFlags) : std::string{});
    if (m_result.failedByMod)
    {
        std::string trialTag = "SD/AP";
        if (sakura::game::HasMod(m_result.modFlags, sakura::game::ModFlags::AllPerfectTrial))
            trialTag = "AP";
        else if (sakura::game::HasMod(m_result.modFlags, sakura::game::ModFlags::SuddenDeath))
            trialTag = "SD";
        m_modBadgeText = "[试炼未完赛 · " + trialTag + "]";
        if (!shortModBadge.empty())
            m_modBadgeText += "  MODS: " + shortModBadge;
    }
    else if (!shortModBadge.empty())
    {
        m_modBadgeText = "MODS: " + shortModBadge;
    }

    m_scoreTimer   = 0.0f;
    m_displayScore = 0;
    m_resultPP     = m_rankedEligible
        ? sakura::game::PPCalculator::CalculatePP(m_result, m_result.difficultyLevel)
        : 0.0;
    m_elemTimer    = 0.0f;
    m_newBest      = false;
    m_savedScore   = false;
    m_scoreDelta   = 0;

    // 评级弹入动画复位
    m_gradeScale      = 0.0f;
    m_gradeScaleTimer = 0.0f;
    m_particlesBurst  = false;

    // ── 计算并缓存 PerformanceAnalytics v2 报告与 12s 最弱窗口 ───────────────
    int songDurationMs = static_cast<int>(std::round(std::max(1.0, m_result.playTimeSeconds) * 1000.0));
    for (const auto& sample : m_result.samples)
    {
        songDurationMs = std::max(songDurationMs, sample.timeMs);
    }
    m_songDurationMs = std::max(1000, songDurationMs);

    m_scatterReport = sakura::game::PerformanceAnalytics::BuildScatterTimeline(
        m_result.samples, m_songDurationMs);
    m_laneReport = sakura::game::PerformanceAnalytics::BuildLaneAnalytics(m_result.samples);
    m_heatmapReport = sakura::game::PerformanceAnalytics::BuildMouseSpatialHeatmap(m_result.samples);
    m_weakWindow = sakura::game::PerformanceAnalytics::FindWeakestWindow(
        m_result.samples, m_songDurationMs, 12000);
    if (!m_weakWindow.valid || m_weakWindow.practiceEndMs <= m_weakWindow.practiceStartMs)
    {
        m_weakWindow.practiceStartMs = 0;
        m_weakWindow.practiceEndMs   = std::min(m_songDurationMs, 12000);
        if (m_weakWindow.windowEndMs <= m_weakWindow.windowStartMs)
        {
            m_weakWindow.windowStartMs = 0;
            m_weakWindow.windowEndMs   = m_weakWindow.practiceEndMs;
        }
    }

    // ── 按钮 ──────────────────────────────────────────────────────────────────
    m_btnBack = std::make_unique<sakura::ui::Button>(
        sakura::core::NormRect{ 0.040f, 0.913f, 0.165f, 0.054f },
        "返回曲库 / Enter", m_fontUI, 0.0195f);
    sakura::ui::VisualStyle::ApplyButton(m_btnBack.get(), sakura::ui::ButtonVariant::Secondary);
    m_btnBack->SetIcon(sakura::ui::IconId::Back, 0.44f);
    m_btnBack->SetTextAlign(sakura::core::TextAlign::Center);
    m_btnBack->SetOnClick([this]()
    {
        m_manager.SwitchScene(
            std::make_unique<SceneSelect>(m_manager),
            sakura::scene::TransitionType::SilkShutter, 0.40f);
    });

    m_showDetail = false;
    m_btnDetail = std::make_unique<sakura::ui::Button>(
        sakura::core::NormRect{ 0.220f, 0.913f, 0.170f, 0.054f },
        "深度分析 / Tab", m_fontUI, 0.0195f);
    sakura::ui::VisualStyle::ApplyButton(m_btnDetail.get(), sakura::ui::ButtonVariant::Secondary);
    m_btnDetail->SetIcon(sakura::ui::IconId::Data, 0.44f);
    m_btnDetail->SetTextAlign(sakura::core::TextAlign::Center);
    m_btnDetail->SetOnClick([this]() { m_showDetail = true; });

    m_btnQuickPractice = std::make_unique<sakura::ui::Button>(
        sakura::core::NormRect{ 0.405f, 0.913f, 0.175f, 0.054f },
        "特训最弱段落", m_fontUI, 0.0195f);
    sakura::ui::VisualStyle::ApplyButton(m_btnQuickPractice.get(), sakura::ui::ButtonVariant::Accent);
    m_btnQuickPractice->SetIcon(sakura::ui::IconId::Sparkle, 0.44f);
    m_btnQuickPractice->SetTextAlign(sakura::core::TextAlign::Center);
    m_btnQuickPractice->SetOnClick([this]() { LaunchWeakPractice(); });

    const bool canReplay = !m_result.replayFile.empty() ||
                           !m_options.replayFile.empty() ||
                           m_options.mode == sakura::game::PlayMode::Replay;

    m_btnReplay = std::make_unique<sakura::ui::Button>(
        sakura::core::NormRect{ 0.595f, 0.913f, 0.170f, 0.054f },
        "回放剧场", m_fontUI, 0.020f);
    sakura::ui::VisualStyle::ApplyButton(m_btnReplay.get(), sakura::ui::ButtonVariant::Accent);
    m_btnReplay->SetIcon(sakura::ui::IconId::Replay, 0.44f);
    m_btnReplay->SetTextAlign(sakura::core::TextAlign::Center);
    m_btnReplay->SetEnabled(canReplay);
    m_btnReplay->SetOnClick([this]() { LaunchReplayTheater(); });

    m_btnRetry = std::make_unique<sakura::ui::Button>(
        sakura::core::NormRect{ 0.780f, 0.913f, 0.180f, 0.054f },
        "再次演奏 / R", m_fontUI, 0.020f);
    sakura::ui::VisualStyle::ApplyButton(m_btnRetry.get(), sakura::ui::ButtonVariant::Primary);
    m_btnRetry->SetIcon(sakura::ui::IconId::Play, 0.44f);
    m_btnRetry->SetTextAlign(sakura::core::TextAlign::Center);
    m_btnRetry->SetOnClick([this]()
    {
        auto retryOptions = m_options;
        if (!sakura::game::HasMod(retryOptions.modFlags, sakura::game::ModFlags::Random) &&
            retryOptions.mode != sakura::game::PlayMode::Replay)
        {
            retryOptions.modSeed = 0;
        }
        m_manager.SwitchScene(
            std::make_unique<SceneGame>(m_manager, m_chartInfo,
                                        m_result.difficultyIndex, retryOptions),
            sakura::scene::TransitionType::SakuraSweep, 0.40f);
    });

    RefreshResultWindowSize();
    SyncResultMainButtons(
        MakeResultSafeBand(g_resultScreenW, g_resultScreenH),
        m_btnBack.get(), m_btnDetail.get(), m_btnQuickPractice.get(), m_btnReplay.get(), m_btnRetry.get());

    // 深度看板顶栏按钮（严格处于 NormRect{0.06f, 0.07f, 0.88f, 0.84f} 内）
    m_btnOverlayReplay = std::make_unique<sakura::ui::Button>(
        sakura::core::NormRect{ 0.505f, 0.082f, 0.130f, 0.040f },
        "回放剧场", m_fontUI, 0.0150f);
    sakura::ui::VisualStyle::ApplyButton(m_btnOverlayReplay.get(), sakura::ui::ButtonVariant::Secondary);
    m_btnOverlayReplay->SetIcon(sakura::ui::IconId::Replay, 0.44f);
    m_btnOverlayReplay->SetTextAlign(sakura::core::TextAlign::Center);
    m_btnOverlayReplay->SetEnabled(canReplay);
    m_btnOverlayReplay->SetOnClick([this]() { LaunchReplayTheater(); });

    m_btnPracticeWeak = std::make_unique<sakura::ui::Button>(
        sakura::core::NormRect{ 0.645f, 0.082f, 0.150f, 0.040f },
        "特训最弱段落", m_fontUI, 0.0150f);
    sakura::ui::VisualStyle::ApplyButton(m_btnPracticeWeak.get(), sakura::ui::ButtonVariant::Accent);
    m_btnPracticeWeak->SetIcon(sakura::ui::IconId::Sparkle, 0.44f);
    m_btnPracticeWeak->SetTextAlign(sakura::core::TextAlign::Center);
    m_btnPracticeWeak->SetOnClick([this]() { LaunchWeakPractice(); });

    m_btnCloseDetail = std::make_unique<sakura::ui::Button>(
        sakura::core::NormRect{ 0.805f, 0.082f, 0.115f, 0.040f },
        "关闭 / Tab", m_fontUI, 0.0150f);
    sakura::ui::VisualStyle::ApplyButton(m_btnCloseDetail.get(), sakura::ui::ButtonVariant::Secondary);
    m_btnCloseDetail->SetIcon(sakura::ui::IconId::Close, 0.44f);
    m_btnCloseDetail->SetTextAlign(sakura::core::TextAlign::Center);
    m_btnCloseDetail->SetOnClick([this]() { m_showDetail = false; });

    m_bgCover.UnloadImage();
    const std::string artRel = !m_chartInfo.coverFile.empty() ? m_chartInfo.coverFile : m_chartInfo.backgroundFile;
    if (!artRel.empty() && m_bgCover.LoadImage(m_chartInfo.folderPath + "/" + artRel))
    {
        m_bgCover.SetDimming(0.70f);
        m_bgCover.SetBlurEnabled(sakura::core::Config::GetInstance().Get<bool>("graphics.background_blur", true));
        m_bgCover.SetBlurStrength(0.88f);
    }
    for(int error:m_result.hitErrors){++m_histogram[std::clamp((150-error)*41/301,0,40)];m_meanError+=error;}
    if(!m_result.hitErrors.empty()){
        m_meanError/=m_result.hitErrors.size();for(int error:m_result.hitErrors)m_deviation+=(error-m_meanError)*(error-m_meanError);
        m_deviation=std::sqrt(m_deviation/m_result.hitErrors.size());
    }
    // 停止可能残留的音乐
    sakura::audio::AudioManager::GetInstance().StopMusic();

    // ── 保存成绩到数据库 ──────────────────────────────────────────────────────
    m_seasonBannerText.clear();
    m_seasonPromoted = false;
    const auto seasonSpec = sakura::game::SeasonEngine::ComputeSeasonSpec(m_options.seasonId);
    const int seasonSlot  = sakura::game::SeasonEngine::MatchSeasonSlot(seasonSpec, m_result.chartId, m_result.difficulty);
    const auto prevSeasonStanding = (m_seasonEligible && seasonSlot >= 0)
        ? sakura::game::SeasonEngine::ComputeLocalStanding(seasonSpec, sakura::data::Database::GetInstance().GetAllBestScores())
        : sakura::game::SeasonStanding{};

    if (m_rankedEligible) {
        auto& db=sakura::data::Database::GetInstance();const auto best=db.GetBestScore(m_result.chartId,m_result.difficulty,m_result.chartHash);
        m_newBest=!best || m_result.score>best->score; m_scoreDelta=m_result.score-(best?best->score:0);
        m_savedScore=db.SaveScore(m_result);
        if(!m_savedScore)sakura::ui::ToastManager::Instance().Show("成绩未能保存，请检查数据目录和剩余空间",sakura::ui::ToastType::Error,6);
    }

    if (m_seasonEligible && std::abs(m_options.rate - 1.0f) < 0.01f && seasonSlot >= 0)
    {
        const auto nextStanding = sakura::game::SeasonEngine::ComputeLocalStanding(
            seasonSpec, sakura::data::Database::GetInstance().GetAllBestScores());
        const int stageSP = sakura::game::SeasonEngine::CalculateStageSP(
            m_result, seasonSpec.stages[static_cast<std::size_t>(seasonSlot)].difficultyLevel, seasonSlot, m_options.rate);
        const int deltaSP = std::max(0, nextStanding.totalSP - prevSeasonStanding.totalSP);
        m_seasonPromoted  = (nextStanding.tier.tierIndex > prevSeasonStanding.tier.tierIndex);
        auto& cfg = sakura::core::Config::GetInstance();
        cfg.Set("online.season_id", seasonSpec.seasonId);
        cfg.Set("online.season_total_sp", std::max(nextStanding.totalSP, cfg.Get<int>("online.season_total_sp", 0)));
        cfg.Save();

        if (m_seasonPromoted)
        {
            m_seasonBannerText = "段位晋升！「" + prevSeasonStanding.tier.tierName + "」→「" +
                nextStanding.tier.tierName + "」 (" + std::to_string(nextStanding.totalSP) + " SP)";
            sakura::ui::ToastManager::Instance().Show(m_seasonBannerText, sakura::ui::ToastType::Achievement, 4.5f);
            sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::RankPromote);
        }
        else
        {
            m_seasonBannerText = "樱华排位 " + std::to_string(stageSP) + " SP" +
                (deltaSP > 0 ? (" (+" + std::to_string(deltaSP) + ")") : "") +
                "  ·  「" + nextStanding.tier.tierName + "」 " + std::to_string(nextStanding.totalSP) + " SP";
        }
    }
    else if ((m_options.isSeasonMatch || seasonSlot >= 0) && m_rankedEligible && !m_seasonEligible)
    {
        m_seasonBannerText = "随机轨模组 [RD] 不计入樱华排位固定课题积分";
    }

    if (m_savedScore) for (const auto& achievement : sakura::game::AchievementManager::GetInstance().CheckAndUnlock(m_result))
    {
        sakura::ui::ToastManager::Instance().Show(
            "成就解锁: " + achievement.definition.title,
            sakura::ui::ToastType::Achievement,
            4.0f);
        sakura::audio::AudioManager::GetInstance().PlayUISFX(
            sakura::audio::UISFXType::Toast);
    }

    // ── 在线排行榜成绩自动异步上报 ─────────────────────────────────────────────
    *m_alive = true;
    m_onlineRankReady = false;
    if (m_result.failedByMod)
    {
        m_onlineStatusText = "ONLINE · 试炼未完赛，不更新个人最佳与在线排行榜";
    }
    else if (m_result.assisted)
    {
        m_onlineStatusText = "ONLINE · 辅助模式不参与全球排名";
    }
    else if (!m_rankedEligible)
    {
        m_onlineStatusText = "ONLINE · 非标准倍速或非排位模组不参与全球排名";
    }
    else
    {
        auto& api = sakura::net::APIClient::GetInstance();
        m_onlineStatusText = api.IsAuthenticated() ? "ONLINE · 正在同步全球排行榜..." : "ONLINE · 未登录（成绩已缓存待同步）";
        auto alive = m_alive;
        api.SubmitScoreAsync(m_result, [this, alive](sakura::net::ScoreSubmitResult sub)
        {
            if (!*alive) return;
            if (sub.ok)
            {
                m_onlineRankReady = true;
                std::ostringstream oss;
                oss << "全球排行 #" << sub.rank << "  ·  " << std::fixed << std::setprecision(1) << sub.pp << " PP";
                if (sub.newBest) oss << " (PB)";
                m_onlineStatusText = oss.str();
                if (sakura::core::Config::GetInstance().Get<bool>("online.auto_cloud_sync", true))
                    sakura::net::APIClient::GetInstance().SyncCloudSaveAsync();
            }
            else if (sub.queuedOffline)
            {
                m_onlineStatusText = "离线已缓存 · 联网登录后自动补传";
            }
            else
            {
                m_onlineStatusText = "未计入全球榜：" + sub.error;
            }
        });
        if (m_options.isDailyChallenge && sakura::net::APIClient::GetInstance().IsAuthenticated())
        {
            sakura::net::APIClient::GetInstance().SubmitDailyScoreAsync(
                m_options.dailyDate, m_result,
                [this, alive](sakura::net::DailyScoreSubmitResult dres)
                {
                    if (!*alive || !dres.ok) return;
                    m_onlineStatusText += "  ·  今日日榜 #" + std::to_string(dres.rank);
                });
        }
        if (m_seasonEligible && std::abs(m_options.rate - 1.0f) < 0.01f && seasonSlot >= 0 &&
            sakura::net::APIClient::GetInstance().IsAuthenticated())
        {
            sakura::net::APIClient::GetInstance().SubmitSeasonScoreAsync(
                seasonSpec.seasonId, m_result,
                [this, alive](sakura::net::SeasonSubmitResult sres)
                {
                    if (!*alive || !sres.ok) return;
                    auto& c = sakura::core::Config::GetInstance();
                    c.Set("online.season_id", sres.seasonId);
                    c.Set("online.season_total_sp", sres.totalSP);
                    c.Save();
                    if (sres.rank > 0)
                        m_seasonBannerText += "  ·  全球 #" + std::to_string(sres.rank);
                });
        }
    }

    // ── 樱花飘落持续发射器 ────────────────────────────────────────────────────
    m_particles.Clear();
    auto petalCfg = sakura::effects::ParticlePresets::SakuraPetal();
    m_sakuraPetalEmitter = m_particles.EmitContinuous(0.5f, -0.02f, 4.0f, petalCfg);
    if (m_seasonPromoted)
    {
        m_particles.Emit(0.24f, 0.365f, 52, sakura::effects::ParticlePresets::ComboMilestone());
    }
}

// ── OnExit ────────────────────────────────────────────────────────────────────

void SceneResult::OnExit()
{
    *m_alive = false;
    LOG_INFO("[SceneResult] 退出结算场景");
    if (m_sakuraPetalEmitter >= 0)
        m_particles.StopEmitter(m_sakuraPetalEmitter);
    m_particles.Clear();
    m_bgCover.UnloadImage();
}

// ── OnUpdate ──────────────────────────────────────────────────────────────────

void SceneResult::OnUpdate(float dt)
{
    if(sakura::core::Config::GetInstance().Get<bool>("graphics.reduced_motion",false))dt=10;
    m_elemTimer  += dt;
    m_scoreTimer += dt;

    // 分数滚动动画（EaseOutExpo，1.5 秒）
    if (m_scoreTimer < SCORE_ANIM_DURATION)
    {
        float t       = m_scoreTimer / SCORE_ANIM_DURATION;
        float eased   = sakura::utils::EaseOutExpo(t);
        m_displayScore = static_cast<int>(m_result.score * eased);
    }
    else
    {
        m_displayScore = m_result.score;
    }

    // 评级大字弹入（EaseOutElastic，等待元素1淡入后开始）
    float gradeStartDelay = 1 * FADE_INTERVAL + 0.05f;
    if (m_elemTimer > gradeStartDelay)
    {
        m_gradeScaleTimer += dt;
        float t = std::min(m_gradeScaleTimer / GRADE_ANIM_DURATION, 1.0f);
        m_gradeScale = sakura::utils::EaseOutElastic(t);
    }

    // FC/AP 或高评级印章落定粒子爆发
    if (!m_particlesBurst && ElemAlpha(2) > 0.5f)
    {
        m_particlesBurst = true;
        if (!m_result.failedByMod && (m_result.isAllPerfect || m_result.isFullCombo ||
            m_result.grade == sakura::game::Grade::SS || m_result.grade == sakura::game::Grade::S))
        {
            auto preset = (m_result.isAllPerfect || m_result.grade == sakura::game::Grade::SS)
                ? sakura::effects::ParticlePresets::ComboMilestone()
                : sakura::effects::ParticlePresets::HitBurst(
                    sakura::core::Color{ 246, 178, 206, 255 });
            m_particles.Emit(0.24f, 0.365f, 36, preset);
        }
    }

    m_bgCover.Update(dt);
    // 粒子更新
    m_particles.Update(dt);


    if (m_showDetail)
    {
        if (m_btnOverlayReplay) m_btnOverlayReplay->Update(dt);
        if (m_btnPracticeWeak)  m_btnPracticeWeak->Update(dt);
        if (m_btnCloseDetail)   m_btnCloseDetail->Update(dt);
        return;
    }
    if (m_btnDetail)        m_btnDetail->Update(dt);
    if (m_btnQuickPractice) m_btnQuickPractice->Update(dt);
    if (m_btnReplay)        m_btnReplay->Update(dt);
    if (m_btnRetry)         m_btnRetry->Update(dt);
    if (m_btnBack)          m_btnBack->Update(dt);
}

// ── ElemAlpha ─────────────────────────────────────────────────────────────────

float SceneResult::ElemAlpha(int elemIndex) const
{
    float startTime = elemIndex * FADE_INTERVAL;
    float elapsed   = m_elemTimer - startTime;
    if (elapsed <= 0.0f) return 0.0f;
    if (elapsed >= FADE_DURATION) return 1.0f;
    return elapsed / FADE_DURATION;
}

// ── GradeColor / GradeText ────────────────────────────────────────────────────

sakura::core::Color SceneResult::GradeColor(sakura::game::Grade grade)
{
    using sakura::game::Grade;
    switch (grade)
    {
        case Grade::SS: return { 252, 222, 152, 255 };
        case Grade::S:  return { 248, 198, 126, 255 };
        case Grade::A:  return { 246, 172, 204, 255 };
        case Grade::B:  return { 136, 206, 246, 255 };
        case Grade::C:  return { 184, 178, 224, 255 };
        default:        return { 236, 124, 142, 255 };
    }
}

const char* SceneResult::GradeText(sakura::game::Grade grade)
{
    using sakura::game::Grade;
    switch (grade)
    {
        case Grade::SS: return "SS";
        case Grade::S:  return "S";
        case Grade::A:  return "A";
        case Grade::B:  return "B";
        case Grade::C:  return "C";
        default:        return "D";
    }
}

// ── OnRender ──────────────────────────────────────────────────────────────────
void SceneResult::OnRender(sakura::core::Renderer& r)
{
    using namespace sakura::core;
    using sakura::ui::IconId;
    using sakura::ui::UIIcon;
    using sakura::ui::VisualStyle;

    g_resultScreenW = std::max(1, r.GetScreenWidth());
    g_resultScreenH = std::max(1, r.GetScreenHeight());
    const ResultSafeBand band = MakeResultSafeBand(g_resultScreenW, g_resultScreenH);
    SyncResultMainButtons(
        band, m_btnBack.get(), m_btnDetail.get(), m_btnQuickPractice.get(), m_btnReplay.get(), m_btnRetry.get());

    const Color pink{ 246, 178, 206, 255 };
    const Color gold{ 250, 216, 157, 255 };
    const Color cyan{ 138, 218, 248, 255 };
    const Color dim{ 168, 178, 204, 255 };
    const Color white{ 248, 242, 248, 255 };
    auto number = [](double value, int p)
    {
        std::ostringstream s;
        s << std::fixed << std::setprecision(p) << value;
        return s.str();
    };
    const float aspect  = static_cast<float>(g_resultScreenH) / static_cast<float>(g_resultScreenW);
    const float shortPx = static_cast<float>(std::min(g_resultScreenW, g_resultScreenH));
    const float circleHorizScale = shortPx / static_cast<float>(g_resultScreenW);

    VisualStyle::DrawSceneBackground(r);
    if (m_bgCover.HasImage()) {
        m_bgCover.Render(r);
        VisualStyle::DrawSakuraLandscape(r, m_elemTimer * 0.45f, 0.25f);
    } else {
        VisualStyle::DrawSakuraLandscape(r, m_elemTimer * 0.45f, 0.70f);
    }
    r.DrawGradientRect({0.0f,0.0f,1.0f,1.0f},{8,12,26,130},{12,16,34,105},{8,12,26,180},{10,14,30,165});

    const float a0 = ElemAlpha(0);
    VisualStyle::DrawBadgePill(
        r, band.Rect(0.04f, 0.032f, 0.172f, 0.026f),
        "PERFORMANCE RECORD", m_fontUI, 0.0126f,
        Color{ 48, 36, 70, static_cast<uint8_t>(208 * a0) },
        Color{ 250, 216, 157, static_cast<uint8_t>(165 * a0) },
        gold.WithAlpha(static_cast<uint8_t>(255 * a0)),
        IconId::Trophy);
    if (!m_modBadgeText.empty())
    {
        const bool hasRd = sakura::game::HasMod(m_result.modFlags, sakura::game::ModFlags::Random);
        const Color pillFill = m_result.failedByMod
            ? Color{ 72, 28, 44, static_cast<uint8_t>(226 * a0) }
            : (hasRd ? Color{ 30, 44, 74, static_cast<uint8_t>(218 * a0) }
                     : Color{ 44, 34, 68, static_cast<uint8_t>(214 * a0) });
        const Color pillBorder = m_result.failedByMod
            ? Color{ 255, 126, 152, static_cast<uint8_t>(228 * a0) }
            : (hasRd ? Color{ 138, 224, 252, static_cast<uint8_t>(210 * a0) }
                     : Color{ 250, 216, 157, static_cast<uint8_t>(190 * a0) });
        const Color pillText = m_result.failedByMod
            ? Color{ 255, 206, 218, static_cast<uint8_t>(255 * a0) }
            : (hasRd ? Color{ 190, 240, 255, static_cast<uint8_t>(255 * a0) }
                     : gold.WithAlpha(static_cast<uint8_t>(255 * a0)));
        VisualStyle::DrawBadgePill(
            r, band.Rect(0.222f, 0.032f, 0.258f, 0.026f), m_modBadgeText, m_fontUI, 0.0124f,
            pillFill, pillBorder, pillText,
            m_result.failedByMod ? IconId::Warning : IconId::Sparkle);
    }
    VisualStyle::DrawTextEllipsis(
        r, m_fontUI, "PERFORMANCE / 演奏结算",
        band.X(0.04f), 0.062f, 0.038f, band.W(0.92f),
        white.WithAlpha(static_cast<uint8_t>(255 * a0)));
    const std::string headerSub =
        (m_result.chartTitle.empty() ? m_result.chartId : m_result.chartTitle) +
        "   ·   " + sakura::game::FormatDifficultyBadge(m_result.difficulty, m_result.difficultyLevel);
    VisualStyle::DrawTextEllipsis(
        r, m_fontUI, headerSub,
        band.X(0.04f), 0.114f, 0.023f, band.W(0.92f),
        dim.WithAlpha(static_cast<uint8_t>(240 * a0)));

    // ── 左侧评级印章与总分琉璃卡片 ───────────────────────────────────────────
    VisualStyle::DrawGlassCard(r, band.Rect(0.04f, 0.185f, 0.40f, 0.68f),
        {24,30,56,222},{14,18,36,236},{250,216,157,185},{246,178,206,82},0.018f,0.58f);

    const auto grade = GradeColor(m_result.grade);
    const float stampScale = std::max(0.0f, m_gradeScale);
    const float ringCX = band.X(0.24f), ringCY = 0.358f;

    r.SetBlendMode(BlendMode::Additive);
    r.DrawRadialGradient(ringCX, ringCY, 0.16f * std::min(1.1f, stampScale), 0.16f * std::min(1.1f, stampScale),
        grade.WithAlpha(static_cast<uint8_t>(58 * ElemAlpha(1))), grade.WithAlpha(0), 48);
    r.SetBlendMode(BlendMode::Alpha);

    r.DrawRingGradient(ringCX, ringCY, 0.118f, 0.138f, grade.WithAlpha(48), grade.WithAlpha(0), 72);
    r.DrawCircleOutline(ringCX, ringCY, 0.124f, grade.WithAlpha(72), 0.0013f, 80);
    const float accSweep = std::clamp(static_cast<float>(m_result.accuracy), 0.0f, 100.0f) * 3.6f * ElemAlpha(2);
    if (accSweep > 1.0f) {
        r.DrawArc(ringCX, ringCY, 0.134f, -90.0f, -90.0f + accSweep, grade.WithAlpha(220), 0.0038f, 96);
        r.DrawArc(ringCX, ringCY, 0.114f, -90.0f, -90.0f + accSweep, gold.WithAlpha(135), 0.0016f, 72);
    }

    const auto rankTex = VisualStyle::GetRankEmblemTexture(GradeText(m_result.grade));
    if (rankTex != INVALID_HANDLE && stampScale > 0.01f) {
        const float eh = 0.205f * stampScale;
        const float ew = eh * aspect;
        r.DrawSprite(rankTex, { ringCX - ew * 0.5f, ringCY - eh * 0.5f, ew, eh }, 0.0f, Color::White, std::min(1.0f, ElemAlpha(1) * 1.15f));
    } else if (stampScale > 0.01f) {
        r.DrawText(m_fontGrade, GradeText(m_result.grade), ringCX, ringCY - 0.068f * stampScale,
                   0.122f * stampScale, grade, TextAlign::Center);
    }

    if (!m_modBadgeText.empty())
    {
        const bool hasRd = sakura::game::HasMod(m_result.modFlags, sakura::game::ModFlags::Random);
        VisualStyle::DrawBadgePill(
            r, band.Rect(0.095f, 0.194f, 0.290f, 0.025f), m_modBadgeText, m_fontUI, 0.0124f,
            m_result.failedByMod ? Color{ 74, 28, 46, 232 } : (hasRd ? Color{ 30, 44, 74, 224 } : Color{ 44, 34, 68, 220 }),
            m_result.failedByMod ? Color{ 255, 132, 156, 235 } : (hasRd ? Color{ 138, 224, 252, 218 } : Color{ 250, 216, 157, 200 }),
            m_result.failedByMod ? Color{ 255, 212, 222, 255 } : (hasRd ? Color{ 192, 240, 255, 255 } : gold),
            m_result.failedByMod ? IconId::Warning : IconId::Sparkle);
    }

    // ── ALL PERFECT / FULL COMBO 流光皇冠与星芒勋章胶囊 ─────────────────────
    const std::string abortBadge = sakura::game::HasMod(m_result.modFlags, sakura::game::ModFlags::AllPerfectTrial)
        ? "[试炼未完赛 · AP]"
        : (sakura::game::HasMod(m_result.modFlags, sakura::game::ModFlags::SuddenDeath)
            ? "[试炼未完赛 · SD]"
            : "[试炼未完赛 · SD/AP]");
    const bool isLuminousAP = !m_result.failedByMod && m_result.isAllPerfect;
    const bool isLuminousFC = !m_result.failedByMod && !m_result.isAllPerfect && m_result.isFullCombo;
    const std::string badge = m_result.failedByMod
        ? abortBadge
        : (isLuminousAP ? "ALL PERFECT" : (isLuminousFC ? "FULL COMBO" : "TRACK COMPLETE"));
    const IconId badgeIcon = m_result.failedByMod
        ? IconId::Warning
        : (isLuminousAP ? IconId::Crown : (isLuminousFC ? IconId::Sparkle : IconId::Check));
    const NormRect honorPill = band.Rect(0.115f, 0.504f, 0.250f, 0.035f);

    if (isLuminousAP || isLuminousFC)
    {
        const float pulse = 0.5f + 0.5f * std::sin(m_elemTimer * 2.6f);
        const Color glowCore = isLuminousAP
            ? Color{ 255, 224, 154, static_cast<uint8_t>(56 + pulse * 30.0f) }
            : Color{ 142, 224, 255, static_cast<uint8_t>(48 + pulse * 26.0f) };
        const Color glowAccent = isLuminousAP
            ? Color{ 248, 178, 210, static_cast<uint8_t>(38 + pulse * 22.0f) }
            : Color{ 246, 178, 206, static_cast<uint8_t>(34 + pulse * 18.0f) };
        r.SetBlendMode(BlendMode::Additive);
        r.DrawRadialGradient(
            honorPill.x + honorPill.width * 0.5f,
            honorPill.y + honorPill.height * 0.5f,
            honorPill.width * 0.62f, honorPill.height * 1.45f,
            glowCore, glowCore.WithAlpha(0), 36);
        r.DrawRoundedGradientRect(
            { honorPill.x - 0.004f, honorPill.y - 0.003f, honorPill.width + 0.008f, honorPill.height + 0.006f },
            (honorPill.height + 0.006f) * 0.5f,
            glowCore, glowAccent, glowAccent.WithAlpha(0), glowCore.WithAlpha(0), 10, true);
        r.SetBlendMode(BlendMode::Alpha);
    }

    const Color badgeFill = m_result.failedByMod
        ? Color{ 72, 28, 46, 232 }
        : (isLuminousAP ? Color{ 88, 56, 92, 240 }
                        : (isLuminousFC ? Color{ 34, 58, 92, 236 } : Color{ 44, 36, 68, 218 }));
    const Color badgeBorder = m_result.failedByMod
        ? Color{ 255, 126, 152, 238 }
        : (isLuminousAP ? Color{ 255, 228, 162, 250 }
                        : (isLuminousFC ? Color{ 148, 228, 255, 244 } : pink.WithAlpha(168)));
    const Color badgeTextCol = m_result.failedByMod
        ? Color{ 255, 210, 220, 255 }
        : (isLuminousAP ? Color{ 255, 242, 198, 255 }
                        : (isLuminousFC ? Color{ 226, 248, 255, 255 } : white));
    VisualStyle::DrawBadgePill(
        r, honorPill, badge, m_fontUI, 0.0152f,
        badgeFill, badgeBorder, badgeTextCol, badgeIcon);

    std::ostringstream scoreStr;
    scoreStr << std::setw(7) << std::setfill('0') << m_displayScore;
    r.DrawText(m_fontScore, scoreStr.str(), ringCX, 0.552f, 0.068f, white, TextAlign::Center);
    VisualStyle::DrawGildedDivider(r, band.X(0.08f), band.X(0.40f), 0.652f, 0.68f);

    const NormRect accCard   = band.Rect(0.065f, 0.672f, 0.165f, 0.095f);
    const NormRect comboCard = band.Rect(0.250f, 0.672f, 0.165f, 0.095f);
    r.DrawRoundedGradientRect(accCard, 0.010f, {32,38,68,185}, {22,28,50,195}, {24,30,54,195}, {18,22,42,205}, 8, true);
    r.DrawRoundedRectOutlineGradient(accCard, 0.010f, {250,216,157,95}, {154,164,206,35}, 0.0012f, 8);
    r.DrawText(m_fontUI, "ACCURACY / 准确率", accCard.x + accCard.width * 0.5f, 0.684f, 0.014f, dim, TextAlign::Center);
    r.DrawText(m_fontUI, number(m_result.accuracy, 2) + "%", accCard.x + accCard.width * 0.5f, 0.714f, 0.032f, gold, TextAlign::Center);

    r.DrawRoundedGradientRect(comboCard, 0.010f, {32,38,68,185}, {22,28,50,195}, {24,30,54,195}, {18,22,42,205}, 8, true);
    r.DrawRoundedRectOutlineGradient(comboCard, 0.010f, {246,178,206,95}, {154,164,206,35}, 0.0012f, 8);
    r.DrawText(m_fontUI, "MAX COMBO / 最大连击", comboCard.x + comboCard.width * 0.5f, 0.684f, 0.014f, dim, TextAlign::Center);
    r.DrawText(m_fontUI, std::to_string(m_result.maxCombo) + "×", comboCard.x + comboCard.width * 0.5f, 0.714f, 0.032f, pink, TextAlign::Center);

    const std::string status = m_result.failedByMod ? "试炼未完赛 · 不覆盖最佳纪录与在线榜单"
        : m_result.assisted ? "辅助演奏 · 不记录成绩与 PP"
        : !m_rankedEligible ? "非排位倍率 · 不记录最佳纪录与 PP"
        : !m_savedScore ? "保存失败 · 请检查存储空间"
        : m_newBest ? "NEW BEST  /  新纪录  +" + std::to_string(m_scoreDelta)
        : "成绩已保存  ·  " + number(m_resultPP, 2) + " PP";
    const IconId statusIcon = m_newBest
        ? IconId::Crown
        : ((m_rankedEligible && m_savedScore) ? IconId::Check : IconId::Info);
    VisualStyle::DrawBadgePill(r, band.Rect(0.068f, 0.778f, 0.344f, 0.035f), status, m_fontUI, 0.0155f,
        m_newBest ? Color{78, 52, 86, 228} : Color{28, 34, 62, 204},
        m_newBest ? gold : Color{186, 174, 218, 114},
        m_newBest ? gold : pink,
        statusIcon);
    if (!m_onlineStatusText.empty())
    {
        const float onIconH = 0.016f;
        const float onIconW = onIconH * aspect;
        const float onLeftX = band.X(0.072f);
        const Color onCol   = m_onlineRankReady ? gold : dim;
        UIIcon::Draw(r, m_onlineRankReady ? IconId::Trophy : IconId::OnlineDot,
            { onLeftX, 0.819f, onIconW, onIconH }, onCol);
        const float onTxtX  = onLeftX + onIconW + 0.005f;
        const float onMaxW  = std::max(0.05f, band.X(0.410f) - onTxtX);
        VisualStyle::DrawTextEllipsis(r, m_fontUI, m_onlineStatusText, onTxtX, 0.819f, 0.0140f, onMaxW, onCol);
    }
    if (!m_seasonBannerText.empty())
    {
        VisualStyle::DrawBadgePill(r, band.Rect(0.068f, 0.840f, 0.344f, 0.024f), m_seasonBannerText, m_fontUI, 0.0116f,
            m_seasonPromoted ? Color{86, 44, 78, 232} : Color{30, 38, 68, 212},
            m_seasonPromoted ? gold : Color{158, 240, 255, 185},
            m_seasonPromoted ? gold : Color{158, 240, 255, 255},
            m_seasonPromoted ? IconId::Crown : (m_seasonEligible ? IconId::Sparkle : IconId::Info));
    }

    // ── 右上判定明细琉璃卡片 ─────────────────────────────────────────────────
    VisualStyle::DrawGlassCard(r, band.Rect(0.47f, 0.185f, 0.49f, 0.375f),
        {24,30,56,220},{14,18,36,234},{250,216,157,168},{168,158,214,68},0.018f,0.52f);
    float judgeTitleMaxW = band.W(0.440f);
    if (m_result.synergyCount > 0 || m_result.feverCount > 0 || m_result.thumbHitCount > 0)
    {
        const std::string synSummary = "连携 " + std::to_string(m_result.synergyCount)
            + "  ·  横梁 " + std::to_string(m_result.thumbHitCount)
            + "  ·  满开 " + std::to_string(m_result.feverCount);
        const float synW = r.MeasureTextWidth(m_fontUI, synSummary, 0.0152f);
        r.DrawText(m_fontUI, synSummary, band.X(0.935f), 0.210f, 0.0152f, gold, TextAlign::Right);
        judgeTitleMaxW = std::max(0.08f, (band.X(0.935f) - synW - 0.012f) - band.X(0.495f));
    }
    VisualStyle::DrawTextEllipsis(r, m_fontUI, "JUDGMENTS / 判定明细", band.X(0.495f), 0.206f, 0.0205f, judgeTitleMaxW, white);
    VisualStyle::DrawGildedDivider(r, band.X(0.495f), band.X(0.935f), 0.246f, 0.58f);

    const char* labels[]={"PERFECT","GREAT","GOOD","BAD","MISS"};
    const int counts[]={m_result.perfectCount,m_result.greatCount,m_result.goodCount,m_result.badCount,m_result.missCount};
    const Color colors[]={{250,218,154,255},{138,212,246,255},{154,226,188,255},{244,184,132,255},{238,124,146,255}};
    const int maxC = std::max(1, *std::max_element(std::begin(counts), std::end(counts)));
    for(int i=0;i<5;++i){
        const float ea = ElemAlpha(3 + i);
        const float y = 0.268f + i * 0.054f;
        r.DrawText(m_fontUI,labels[i],band.X(0.495f),y,0.018f,colors[i].WithAlpha(static_cast<uint8_t>(255*ea)));
        const NormRect barTrack = band.Rect(0.60f, y + 0.010f, 0.255f, 0.011f);
        r.DrawRoundedRect(barTrack,0.0055f,{42,46,74,static_cast<uint8_t>(145*ea)},true,8);
        if(counts[i] > 0){
            const float fillW = std::max(0.011f, barTrack.width * (static_cast<float>(counts[i]) / maxC) * ea);
            const Color cL = colors[i].WithAlpha(static_cast<uint8_t>(235*ea));
            const Color cR = Color{ static_cast<uint8_t>(std::min(255, colors[i].r + 24)),
                                    static_cast<uint8_t>(std::min(255, colors[i].g + 24)),
                                    static_cast<uint8_t>(std::min(255, colors[i].b + 24)),
                                    static_cast<uint8_t>(245*ea) };
            r.DrawRoundedGradientRect({barTrack.x,y+0.010f,fillW,0.011f},0.0055f,cL,cR,cL,cR,8,true);
        }
        r.DrawText(m_fontUI,std::to_string(counts[i]),band.X(0.935f),y-0.002f,0.022f,white.WithAlpha(static_cast<uint8_t>(255*ea)),TextAlign::Right);
    }

    // ── 右下击打偏差直方图琉璃卡片 ───────────────────────────────────────────
    VisualStyle::DrawGlassCard(r, band.Rect(0.47f, 0.585f, 0.49f, 0.28f),
        {24,30,56,220},{14,18,36,234},{250,216,157,168},{168,158,214,68},0.018f,0.52f);
    const std::string timingStat = m_result.hitErrors.empty()
        ? std::string("没有有效击打数据")
        : ("均值 " + number(m_meanError, 1) + " ms  ·  标准差 " + number(m_deviation, 1) + " ms");
    const float timingStatW  = r.MeasureTextWidth(m_fontUI, timingStat, 0.0152f);
    const float timingHdrMax = std::max(0.08f, (band.X(0.935f) - timingStatW - 0.012f) - band.X(0.495f));
    VisualStyle::DrawTextEllipsis(r, m_fontUI, "TIMING DISTRIBUTION / 击打偏差", band.X(0.495f), 0.606f, 0.0195f, timingHdrMax, white);
    r.DrawText(m_fontUI, timingStat, band.X(0.935f), 0.610f, 0.0152f, gold, TextAlign::Right);
    VisualStyle::DrawGildedDivider(r, band.X(0.495f), band.X(0.935f), 0.642f, 0.55f);

    // Perfect / Great 背景窗口色带
    r.DrawRoundedRect(band.Rect(0.501f, 0.656f, 0.430f, 0.132f), 0.008f, {16,20,38,145}, true, 8);
    r.DrawFilledRect(band.Rect(0.716f - 0.114f, 0.656f, 0.228f, 0.132f), {68,112,148,36});
    r.DrawFilledRect(band.Rect(0.716f - 0.036f, 0.656f, 0.072f, 0.132f), {250,216,157,38});

    const int peak=std::max(1,*std::max_element(m_histogram.begin(),m_histogram.end()));
    const float histAlpha = ElemAlpha(8);
    for(int i=0;i<41;++i){
        const int val = m_histogram[40-i];
        if (val <= 0) continue;
        const float h = std::max(0.004f, 0.112f * (static_cast<float>(val) / peak) * histAlpha);
        const float x = band.X(0.503f + i * 0.0104f);
        const int dist = std::abs(i - 20);
        const Color topC = dist <= 3 ? Color{252, 224, 162, 240} : (dist <= 11 ? Color{144, 214, 246, 225} : Color{236, 152, 178, 210});
        const Color botC = dist <= 3 ? Color{216, 168, 108, 175} : (dist <= 11 ? Color{88, 148, 198, 165} : Color{168, 92, 124, 155});
        r.DrawRoundedGradientRect({x, 0.786f - h, band.W(0.0080f), h}, 0.003f, topC, topC, botC, botC, 4, true);
    }
    r.DrawLine(band.X(0.501f), 0.787f, band.X(0.931f), 0.787f, {168,178,210,130}, 0.0012f);
    r.DrawLine(band.X(0.716f), 0.656f, band.X(0.716f), 0.792f, {250,216,157,165}, 0.0015f);
    r.DrawText(m_fontUI, "EARLY  +150 ms", band.X(0.501f), 0.798f, 0.0138f, dim);
    r.DrawText(m_fontUI, "0 ms", band.X(0.716f), 0.798f, 0.0138f, gold, TextAlign::Center);
    r.DrawText(m_fontUI, "−150 ms  LATE", band.X(0.931f), 0.798f, 0.0138f, dim, TextAlign::Right);

    // 原生圆点色标图例（替代手拼字符图例）
    {
        struct HistLegendItem { const char* text; Color dot; };
        const HistLegendItem hLeg[3] = {
            { "±25ms Perfect", { 252, 224, 162, 245 } },
            { "±50ms Great",   { 144, 214, 246, 240 } },
            { ">50ms 偏移",     { 236, 152, 178, 235 } }
        };
        constexpr float kDotR   = 0.0034f;
        constexpr float kLegSz  = 0.0124f;
        const float dotSpanX    = kDotR * 2.0f * circleHorizScale;
        const float itemGap     = band.W(0.022f);
        float totalW            = 0.0f;
        float widths[3]         = {};
        for (int k = 0; k < 3; ++k)
        {
            widths[k] = dotSpanX + 0.0045f + r.MeasureTextWidth(m_fontUI, hLeg[k].text, kLegSz);
            totalW   += widths[k] + (k < 2 ? itemGap : 0.0f);
        }
        float curX      = band.X(0.716f) - totalW * 0.5f;
        const float cy  = 0.836f;
        for (int k = 0; k < 3; ++k)
        {
            const float dotCX = curX + dotSpanX * 0.5f;
            r.DrawCircleFilled(dotCX, cy, kDotR, hLeg[k].dot, 16);
            r.DrawCircleOutline(dotCX, cy, kDotR + 0.0005f, cyan.WithAlpha(55), 0.0006f, 16);
            const auto tm = r.MeasureText(m_fontUI, hLeg[k].text, kLegSz);
            r.DrawText(m_fontUI, hLeg[k].text, curX + dotSpanX + 0.0045f, cy - tm.height * 0.5f, kLegSz, dim);
            curX += widths[k] + itemGap;
        }
    }

    if (m_btnDetail)        m_btnDetail->Render(r);
    if (m_btnQuickPractice) m_btnQuickPractice->Render(r);
    if (m_btnBack)          m_btnBack->Render(r);
    if (m_btnReplay)        m_btnReplay->Render(r);
    if (m_btnRetry)         m_btnRetry->Render(r);
    m_particles.Render(r);
    if (m_showDetail) RenderDetailOverlay(r);
}

// ── 一键特训最弱段落 & 进入回放剧场 ───────────────────────────────────────────

void SceneResult::LaunchWeakPractice()
{
    sakura::game::PlayOptions opts{};
    opts.mode     = sakura::game::PlayMode::Practice;
    opts.rate     = (m_options.rate > 0.0f ? m_options.rate : 1.0f);
    opts.startMs  = m_weakWindow.practiceStartMs;
    opts.endMs    = m_weakWindow.practiceEndMs;
    opts.loop     = true;
    opts.modFlags = m_options.modFlags;
    opts.modSeed  = m_options.modSeed;
    m_manager.SwitchScene(
        std::make_unique<SceneGame>(m_manager, m_chartInfo, m_result.difficultyIndex, opts),
        sakura::scene::TransitionType::SakuraSweep, 0.40f);
}

void SceneResult::LaunchReplayTheater()
{
    if (m_result.replayFile.empty() &&
        m_options.replayFile.empty() &&
        m_options.mode != sakura::game::PlayMode::Replay)
    {
        return;
    }
    auto opts     = m_options;
    opts.mode     = sakura::game::PlayMode::Replay;
    opts.startMs  = 0;
    opts.endMs    = 0;
    opts.loop     = false;
    opts.modFlags = m_result.modFlags != 0 ? m_result.modFlags : m_options.modFlags;
    opts.modSeed  = m_result.modSeed != 0 ? m_result.modSeed : m_options.modSeed;
    if (!m_result.replayFile.empty())
        opts.replayFile = m_result.replayFile;
    m_manager.SwitchScene(
        std::make_unique<SceneGame>(m_manager, m_chartInfo, m_result.difficultyIndex, opts),
        sakura::scene::TransitionType::SakuraSweep, 0.40f);
}

// ── 深度结算遥测看板 v2 (NormRect{ 0.06f, 0.07f, 0.88f, 0.84f }) ─────────────

void SceneResult::RenderDetailOverlay(sakura::core::Renderer& renderer)
{
    using namespace sakura::core;
    using namespace sakura::ui;

    auto fmt = [](double value, int prec = 1)
    {
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(prec) << value;
        return oss.str();
    };
    auto fmtSignedMs = [&fmt](double value)
    {
        if (std::abs(value) < 0.05)
            return std::string("0.0ms");
        return (value > 0.0 ? "+" : "") + fmt(value, 1) + "ms";
    };
    auto judgePointColor = [](sakura::game::JudgeResult jr)
    {
        switch (jr)
        {
        case sakura::game::JudgeResult::Perfect: return Color{ 252, 222, 156, 226 };
        case sakura::game::JudgeResult::Great:   return Color{ 138, 214, 248, 222 };
        case sakura::game::JudgeResult::Good:    return Color{ 154, 228, 188, 222 };
        case sakura::game::JudgeResult::Bad:     return Color{ 246, 178, 116, 232 };
        case sakura::game::JudgeResult::Miss:    return Color{ 244, 96, 126, 240 };
        default:                                 return Color{ 196, 204, 228, 190 };
        }
    };

    const Color gold{ 250, 216, 157, 255 };
    const Color pink{ 246, 178, 206, 255 };
    const Color cyan{ 138, 218, 248, 255 };
    const Color crimson{ 242, 92, 122, 255 };
    const Color amber{ 248, 174, 98, 255 };
    const Color white{ 248, 244, 252, 255 };
    const Color dim{ 170, 178, 208, 255 };

    VisualStyle::DrawScrim(renderer, 0.80f);

    // 主弹层严格限制在 NormRect{ 0.06f, 0.07f, 0.88f, 0.84f }
    constexpr NormRect kOverlayRect{ 0.06f, 0.07f, 0.88f, 0.84f };
    VisualStyle::DrawGlassCard(
        renderer, kOverlayRect,
        { 20, 24, 46, 246 }, { 12, 16, 32, 250 },
        { 250, 216, 157, 198 }, { 168, 158, 214, 88 }, 0.018f, 0.56f);

    // ── 顶栏标题与快捷动作按钮 (y: 0.078 ~ 0.132) ─────────────────────────────
    VisualStyle::DrawTextEllipsis(
        renderer, m_fontUI,
        "PERFORMANCE ANALYTICS v2  ·  深度结算遥测",
        0.080f, 0.081f, 0.0205f, 0.415f, white);

    const std::string weakHeaderSub =
        sakura::game::FormatDifficultyBadge(m_result.difficulty, m_result.difficultyLevel) +
        "  ·  最弱12s窗口 " + FormatTimeSec(m_weakWindow.windowStartMs) + "–" +
        FormatTimeSec(m_weakWindow.windowEndMs) +
        (m_weakWindow.valid
             ? ("  (局部准度 " + fmt(m_weakWindow.localAccuracy, 1) + "% · 失误 " +
                std::to_string(m_weakWindow.missAndBadCount) + ")")
             : std::string("  (特训 " + FormatTimeSec(m_weakWindow.practiceStartMs) + "–" +
                           FormatTimeSec(m_weakWindow.practiceEndMs) + ")"));
    VisualStyle::DrawTextEllipsis(
        renderer, m_fontUI, weakHeaderSub,
        0.080f, 0.106f, 0.0128f, 0.415f, gold);

    if (m_btnOverlayReplay) m_btnOverlayReplay->Render(renderer);
    if (m_btnPracticeWeak)  m_btnPracticeWeak->Render(renderer);
    if (m_btnCloseDetail)   m_btnCloseDetail->Render(renderer);
    VisualStyle::DrawGildedDivider(renderer, 0.080f, 0.920f, 0.132f, 0.68f);

    // =========================================================================
    // 1. Top Full-Width Panel: ±150ms Scatter Timeline + Drift + Weak 12s Band
    //    Bounds: { 0.080f, 0.144f, 0.840f, 0.330f } (y: 0.144 ~ 0.474)
    // =========================================================================
    constexpr NormRect kTopPanel{ 0.080f, 0.144f, 0.840f, 0.330f };
    VisualStyle::DrawGlassCard(
        renderer, kTopPanel,
        { 16, 20, 38, 224 }, { 11, 14, 28, 236 },
        { 250, 216, 157, 118 }, { 130, 142, 188, 52 }, 0.012f, 0.34f);

    const double urValue = m_scatterReport.unstableRate > 0.0
        ? static_cast<double>(m_scatterReport.unstableRate)
        : m_deviation * 10.0;
    const double meanOffsetVal = !m_scatterReport.points.empty()
        ? static_cast<double>(m_scatterReport.meanOffsetMs)
        : m_meanError;
    const double stdDevVal = !m_scatterReport.points.empty()
        ? static_cast<double>(m_scatterReport.stdDevMs)
        : m_deviation;
    const std::string tendencyTag =
        meanOffsetVal > 1.5 ? "偏早" : (meanOffsetVal < -1.5 ? "偏晚" : "居中");
    const std::string urSummary =
        "UR " + fmt(urValue, 1) + "   ·   均值偏移 " + fmtSignedMs(meanOffsetVal) +
        " (" + tendencyTag + ")   ·   标准差 " + fmt(stdDevVal, 1) + "ms";
    const float urSummaryW   = renderer.MeasureTextWidth(m_fontUI, urSummary, 0.0142f);
    const float scatterHdrW  = std::max(0.12f, (0.904f - urSummaryW - 0.014f) - 0.096f);
    VisualStyle::DrawTextEllipsis(
        renderer, m_fontUI,
        "HIT-ERROR SCATTER & DRIFT  ·  全曲 ±150ms 判定散点与漂移",
        0.096f, 0.155f, 0.0158f, scatterHdrW, white);
    renderer.DrawText(m_fontUI, urSummary, 0.904f, 0.156f, 0.0142f, gold, TextAlign::Right);

    constexpr float kPlotX0   = 0.148f;
    constexpr float kPlotW    = 0.752f;
    constexpr float kPlotTop  = 0.188f;
    constexpr float kPlotH    = 0.250f;
    constexpr float kPlotBot  = kPlotTop + kPlotH; // 0.438f
    constexpr float kPlotMid  = kPlotTop + kPlotH * 0.5f; // 0.313f
    constexpr float kPlotHalf = kPlotH * 0.5f; // 0.125f
    constexpr NormRect kPlotRect{ kPlotX0, kPlotTop, kPlotW, kPlotH };

    renderer.DrawRoundedRect(kPlotRect, 0.007f, { 9, 12, 24, 204 }, true, 8);

    // ±Great (50ms) & ±Perfect (25ms) 柔和背景参考窗
    const float greatOffY = kPlotHalf * (50.0f / 150.0f);
    const float perfOffY  = kPlotHalf * (25.0f / 150.0f);
    renderer.DrawFilledRect({ kPlotX0, kPlotMid - greatOffY, kPlotW, greatOffY * 2.0f }, { 64, 128, 174, 24 });
    renderer.DrawFilledRect({ kPlotX0, kPlotMid - perfOffY,  kPlotW, perfOffY  * 2.0f }, { 250, 216, 157, 26 });

    // 顶/底非具时 Miss 警示边带
    renderer.DrawFilledRect({ kPlotX0, kPlotTop, kPlotW, 0.007f }, { 238, 82, 114, 34 });
    renderer.DrawFilledRect({ kPlotX0, kPlotBot - 0.007f, kPlotW, 0.007f }, { 238, 82, 114, 34 });

    // 最弱 12s 窗口半透明绯红/琥珀高亮阴影带
    const float songDurF = static_cast<float>(std::max(1, m_songDurationMs));
    const float weakStartNorm = std::clamp(static_cast<float>(m_weakWindow.windowStartMs) / songDurF, 0.0f, 1.0f);
    const float weakEndNorm   = std::clamp(static_cast<float>(m_weakWindow.windowEndMs)   / songDurF, 0.0f, 1.0f);
    if (weakEndNorm > weakStartNorm)
    {
        const float bandX = kPlotX0 + weakStartNorm * kPlotW;
        const float bandW = std::max(0.006f, std::min(kPlotX0 + kPlotW - bandX, (weakEndNorm - weakStartNorm) * kPlotW));
        renderer.DrawGradientRect(
            { bandX, kPlotTop, bandW, kPlotH },
            { 242, 88, 118, 66 }, { 242, 88, 118, 66 },
            { 248, 172, 92, 52 }, { 248, 172, 92, 52 });
        renderer.DrawLine(bandX, kPlotTop, bandX, kPlotBot, { 252, 134, 134, 195 }, 0.0014f);
        renderer.DrawLine(bandX + bandW, kPlotTop, bandX + bandW, kPlotBot, { 248, 184, 112, 195 }, 0.0014f);
        const float labelCX = std::clamp(bandX + bandW * 0.5f, kPlotX0 + 0.036f, kPlotX0 + kPlotW - 0.036f);
        renderer.DrawText(
            m_fontUI, "WEAK 12s",
            labelCX, kPlotTop + 0.005f, 0.0110f,
            { 255, 214, 186, 238 }, TextAlign::Center);
    }

    // 0ms 实线 + ±Perfect (±25ms) / ±Great (±50ms) 虚线参考线
    DrawDashedHorizontalLine(renderer, kPlotX0, kPlotX0 + kPlotW, kPlotMid - greatOffY, { 138, 214, 248, 108 }, 0.0010f, 48);
    DrawDashedHorizontalLine(renderer, kPlotX0, kPlotX0 + kPlotW, kPlotMid + greatOffY, { 138, 214, 248, 108 }, 0.0010f, 48);
    DrawDashedHorizontalLine(renderer, kPlotX0, kPlotX0 + kPlotW, kPlotMid - perfOffY,  { 250, 216, 157, 126 }, 0.0011f, 48);
    DrawDashedHorizontalLine(renderer, kPlotX0, kPlotX0 + kPlotW, kPlotMid + perfOffY,  { 250, 216, 157, 126 }, 0.0011f, 48);
    renderer.DrawLine(kPlotX0, kPlotMid, kPlotX0 + kPlotW, kPlotMid, { 250, 216, 157, 190 }, 0.0015f);

    // 散点与平滑漂移折线裁剪绘制
    renderer.PushClipRect(kPlotRect);
    for (const auto& pt : m_scatterReport.points)
    {
        const float tNorm = std::clamp(pt.normTime, 0.0f, 1.0f);
        const float px    = kPlotX0 + tNorm * kPlotW;
        if (!pt.timed || pt.result == sakura::game::JudgeResult::Miss)
        {
            const float edgeY = pt.isKeyboard ? (kPlotBot - 0.0045f) : (kPlotTop + 0.0045f);
            renderer.DrawCircleFilled(px, edgeY, 0.0028f, crimson.WithAlpha(235), 8);
            continue;
        }
        const float clampedErr = std::clamp(pt.clampedErrorMs, -150.0f, 150.0f);
        const float py = kPlotMid - (clampedErr / 150.0f) * kPlotHalf;
        const Color dotColor = judgePointColor(pt.result);
        renderer.DrawCircleFilled(px, py, pt.isKeyboard ? 0.0023f : 0.0027f, dotColor, 8);
        if (!pt.isKeyboard)
        {
            renderer.DrawCircleOutline(px, py, 0.0036f, cyan.WithAlpha(130), 0.0008f, 10);
        }
    }

    // 平滑早晚漂移曲线 (driftCurve)
    if (m_scatterReport.driftCurve.size() >= 2)
    {
        float prevX = 0.0f;
        float prevY = 0.0f;
        for (std::size_t idx = 0; idx < m_scatterReport.driftCurve.size(); ++idx)
        {
            const auto& ds = m_scatterReport.driftCurve[idx];
            const float dx = kPlotX0 + std::clamp(ds.normTime, 0.0f, 1.0f) * kPlotW;
            const float dy = kPlotMid - (std::clamp(ds.smoothedErrorMs, -150.0f, 150.0f) / 150.0f) * kPlotHalf;
            if (idx > 0)
            {
                renderer.DrawLine(prevX, prevY, dx, dy, { 246, 178, 206, 78 }, 0.0038f);
                renderer.DrawLine(prevX, prevY, dx, dy, { 255, 238, 198, 242 }, 0.0019f);
            }
            prevX = dx;
            prevY = dy;
        }
    }
    renderer.PopClipRect();
    renderer.DrawRoundedRect(kPlotRect, 0.007f, { 164, 176, 216, 78 }, false, 8, 0.0011f);

    // 左侧纵轴刻度（严格不重叠）
    renderer.DrawText(m_fontUI, "+150", kPlotX0 - 0.006f, kPlotTop - 0.004f,             0.0112f, cyan,               TextAlign::Right);
    renderer.DrawText(m_fontUI, "+50",  kPlotX0 - 0.006f, kPlotMid - greatOffY - 0.006f, 0.0108f, cyan.WithAlpha(195), TextAlign::Right);
    renderer.DrawText(m_fontUI, "+25",  kPlotX0 - 0.006f, kPlotMid - perfOffY  - 0.006f, 0.0108f, gold.WithAlpha(205), TextAlign::Right);
    renderer.DrawText(m_fontUI, "0ms",  kPlotX0 - 0.006f, kPlotMid - 0.006f,             0.0112f, gold,               TextAlign::Right);
    renderer.DrawText(m_fontUI, "-25",  kPlotX0 - 0.006f, kPlotMid + perfOffY  - 0.006f, 0.0108f, gold.WithAlpha(205), TextAlign::Right);
    renderer.DrawText(m_fontUI, "-50",  kPlotX0 - 0.006f, kPlotMid + greatOffY - 0.006f, 0.0108f, pink.WithAlpha(205), TextAlign::Right);
    renderer.DrawText(m_fontUI, "-150", kPlotX0 - 0.006f, kPlotBot - 0.009f,             0.0112f, pink,               TextAlign::Right);

    // 底部时间轴与原生几何色点图例（零手拼字符圆点）
    renderer.DrawText(m_fontUI, "0:00", kPlotX0, 0.445f, 0.0116f, dim, TextAlign::Left);
    renderer.DrawText(m_fontUI, FormatTimeSec(m_songDurationMs), kPlotX0 + kPlotW, 0.445f, 0.0116f, dim, TextAlign::Right);
    {
        const int outW           = std::max(1, renderer.GetScreenWidth());
        const int outH           = std::max(1, renderer.GetScreenHeight());
        const float dotHorizSpan = 0.0033f * 2.0f * (static_cast<float>(std::min(outW, outH)) / static_cast<float>(outW));
        constexpr float kLegFont = 0.0110f;
        constexpr float kLegCY   = 0.452f;
        constexpr float kLineW   = 0.013f;
        constexpr float kBandW   = 0.012f;

        struct DotLegendSpec { const char* label; Color color; };
        const DotLegendSpec dotSpecs[5] = {
            { "Perfect", { 252, 222, 156, 245 } },
            { "Great",   { 138, 214, 248, 245 } },
            { "Good",    { 154, 228, 188, 245 } },
            { "Bad",     { 246, 178, 116, 245 } },
            { "Miss",    { 244,  96, 126, 248 } }
        };

        const float driftTxtW = renderer.MeasureTextWidth(m_fontUI, "漂移趋势", kLegFont);
        const float bandTxtW  = renderer.MeasureTextWidth(m_fontUI, "最弱12s窗", kLegFont);
        float dotTxtW[5]      = {};
        float contentSumW     = (kLineW + 0.004f + driftTxtW) + (kBandW + 0.004f + bandTxtW);
        for (int di = 0; di < 5; ++di)
        {
            dotTxtW[di]  = renderer.MeasureTextWidth(m_fontUI, dotSpecs[di].label, kLegFont);
            contentSumW += dotHorizSpan + 0.0038f + dotTxtW[di];
        }

        const float availW  = (kPlotW - 0.096f);
        const float itemGap = std::clamp((availW - contentSumW) / 6.0f, 0.007f, 0.018f);
        const float rowW    = contentSumW + itemGap * 6.0f;
        float curX          = kPlotX0 + kPlotW * 0.5f - rowW * 0.5f;

        // 1) 漂移趋势折线图例
        renderer.DrawLine(curX, kLegCY, curX + kLineW, kLegCY, { 246, 178, 206, 92 }, 0.0036f);
        renderer.DrawLine(curX, kLegCY, curX + kLineW, kLegCY, { 255, 238, 198, 245 }, 0.0018f);
        const auto driftM = renderer.MeasureText(m_fontUI, "漂移趋势", kLegFont);
        renderer.DrawText(m_fontUI, "漂移趋势", curX + kLineW + 0.004f, kLegCY - driftM.height * 0.5f, kLegFont, dim);
        curX += kLineW + 0.004f + driftTxtW + itemGap;

        // 2) 五档判定原生实心圆色点图例
        for (int di = 0; di < 5; ++di)
        {
            const float dotCX = curX + dotHorizSpan * 0.5f;
            renderer.DrawCircleFilled(dotCX, kLegCY, 0.0033f, dotSpecs[di].color, 16);
            const auto dm = renderer.MeasureText(m_fontUI, dotSpecs[di].label, kLegFont);
            renderer.DrawText(
                m_fontUI, dotSpecs[di].label,
                curX + dotHorizSpan + 0.0038f, kLegCY - dm.height * 0.5f,
                kLegFont, dim);
            curX += dotHorizSpan + 0.0038f + dotTxtW[di] + itemGap;
        }

        // 3) 最弱12s窗口色带图例
        renderer.DrawRoundedGradientRect(
            { curX, kLegCY - 0.0045f, kBandW, 0.0090f }, 0.0025f,
            { 242, 88, 118, 210 }, { 248, 172, 92, 210 },
            { 242, 88, 118, 190 }, { 248, 172, 92, 190 }, 4, true);
        const auto bandM = renderer.MeasureText(m_fontUI, "最弱12s窗", kLegFont);
        renderer.DrawText(m_fontUI, "最弱12s窗", curX + kBandW + 0.004f, kLegCY - bandM.height * 0.5f, kLegFont, dim);
    }

    // =========================================================================
    // 2. Bottom-Left Panel: Per-Lane Accuracy & Bi-Directional Mean Offset
    //    Bounds: { 0.080f, 0.488f, 0.411f, 0.408f } (y: 0.488 ~ 0.896)
    // =========================================================================
    constexpr NormRect kLanePanel{ 0.080f, 0.488f, 0.411f, 0.408f };
    VisualStyle::DrawGlassCard(
        renderer, kLanePanel,
        { 16, 20, 38, 224 }, { 11, 14, 28, 236 },
        { 250, 216, 157, 118 }, { 130, 142, 188, 52 }, 0.012f, 0.34f);

    VisualStyle::DrawTextEllipsis(
        renderer, m_fontUI, "PER-LANE TELEMETRY  ·  分轨准确率与均值偏移",
        0.096f, 0.499f, 0.0155f, 0.380f, white);

    static constexpr const char* kLaneTitles[6] = {
        "L1 (A)", "L2 (S)", "L3 (D)", "L4 (F)", "Space", "Mouse"
    };
    const float invOverlayAspect = static_cast<float>(renderer.GetScreenHeight()) /
                                   static_cast<float>(std::max(1, renderer.GetScreenWidth()));
    const int weakLane = m_laneReport.weakestLaneIndex;
    if (weakLane >= 0 && weakLane < 5)
    {
        const auto& wl = m_laneReport.lanes[static_cast<std::size_t>(weakLane)];
        const std::string weakCallout =
            std::string("薄弱手指轨：") + kLaneTitles[weakLane] +
            "  ·  准度 " + fmt(wl.weightedAccuracy, 1) + "%  ·  偏移 " +
            fmtSignedMs(wl.meanOffsetMs);
        const float icH = 0.014f;
        const float icW = icH * invOverlayAspect;
        UIIcon::Draw(renderer, IconId::Warning, { 0.096f, 0.521f, icW, icH }, amber);
        VisualStyle::DrawTextEllipsis(
            renderer, m_fontUI, weakCallout,
            0.096f + icW + 0.004f, 0.521f, 0.0122f, 0.380f - icW - 0.004f, amber);
    }
    else
    {
        const float icH = 0.014f;
        const float icW = icH * invOverlayAspect;
        UIIcon::Draw(renderer, IconId::Check, { 0.096f, 0.521f, icW, icH }, cyan);
        VisualStyle::DrawTextEllipsis(
            renderer, m_fontUI, "各手指轨道发挥均衡（有效样本不足 5 或全轨表现一致）",
            0.096f + icW + 0.004f, 0.521f, 0.0120f, 0.380f - icW - 0.004f, dim);
    }

    // 表头列标签
    renderer.DrawText(m_fontUI, "轨道",       0.096f, 0.544f, 0.0110f, dim, TextAlign::Left);
    renderer.DrawText(m_fontUI, "准确率",     0.172f, 0.544f, 0.0110f, dim, TextAlign::Left);
    renderer.DrawText(m_fontUI, "晚- | +早",  0.390f, 0.544f, 0.0110f, dim, TextAlign::Center);
    renderer.DrawText(m_fontUI, "均值",       0.477f, 0.544f, 0.0110f, dim, TextAlign::Right);

    for (int idx = 0; idx < 6; ++idx)
    {
        const auto& entry = (idx < 5)
            ? m_laneReport.lanes[static_cast<std::size_t>(idx)]
            : m_laneReport.mouseSummary;
        const int   notes    = entry.totalNotes;
        const float acc      = std::clamp(entry.weightedAccuracy, 0.0f, 100.0f);
        const float meanMs   = entry.meanOffsetMs;
        const int   misses   = entry.missCount;
        const bool  isWeak   = (idx < 5 && idx == weakLane);

        const float rowY = 0.564f + static_cast<float>(idx) * 0.049f;
        const NormRect rowCapsule{ 0.091f, rowY, 0.391f, 0.042f };
        if (isWeak)
        {
            renderer.DrawRoundedGradientRect(
                rowCapsule, 0.007f,
                { 84, 30, 48, 190 }, { 56, 24, 42, 198 },
                { 72, 28, 44, 195 }, { 48, 20, 36, 204 }, 8, true);
            renderer.DrawRoundedRectOutlineGradient(
                rowCapsule, 0.007f, { 252, 142, 134, 228 }, { 248, 184, 112, 135 }, 0.0014f, 8);
        }
        else
        {
            renderer.DrawRoundedRect(
                rowCapsule, 0.007f,
                (idx % 2 == 0) ? Color{ 24, 30, 56, 116 } : Color{ 18, 24, 44, 96 },
                true, 8);
        }

        const Color titleColor = isWeak ? amber : (idx == 4 ? gold : (idx == 5 ? cyan : white));
        renderer.DrawText(m_fontUI, kLaneTitles[idx], 0.097f, rowY + 0.004f, 0.0136f, titleColor);
        const std::string subCount = notes > 0
            ? (std::to_string(notes) + "音" + (misses > 0 ? ("·M" + std::to_string(misses)) : ""))
            : std::string("无样本");
        renderer.DrawText(m_fontUI, subCount, 0.097f, rowY + 0.023f, 0.0102f, isWeak ? pink : dim);

        // 准确率水平柱 (0.172 ~ 0.288)
        constexpr float kAccBarX = 0.172f;
        constexpr float kAccBarW = 0.116f;
        const float barMidY = rowY + 0.016f;
        renderer.DrawRoundedRect({ kAccBarX, barMidY, kAccBarW, 0.010f }, 0.005f, { 34, 40, 68, 175 }, true, 6);
        if (notes > 0)
        {
            const float fillW = std::max(0.008f, kAccBarW * (acc / 100.0f));
            const Color cLeft = isWeak ? crimson : (idx == 4 ? gold : (idx == 5 ? cyan : pink));
            const Color cRight = isWeak ? amber : gold;
            renderer.DrawRoundedGradientRect(
                { kAccBarX, barMidY, fillW, 0.010f }, 0.005f,
                cLeft, cRight, cLeft, cRight, 6, true);
        }
        renderer.DrawText(
            m_fontUI,
            notes > 0 ? (fmt(acc, 1) + "%") : std::string("—"),
            0.344f, rowY + 0.011f, 0.0130f,
            isWeak ? gold : white, TextAlign::Right);

        // 双向均值毫秒偏移条 (0.352 ~ 0.428, 中心 0.390, 量程 ±50ms)
        constexpr float kOffBarX   = 0.352f;
        constexpr float kOffBarW   = 0.076f;
        constexpr float kOffMidX   = kOffBarX + kOffBarW * 0.5f; // 0.390f
        constexpr float kOffHalfW  = kOffBarW * 0.5f;            // 0.038f
        renderer.DrawRoundedRect({ kOffBarX, barMidY, kOffBarW, 0.010f }, 0.004f, { 28, 34, 58, 180 }, true, 6);
        if (notes > 0 && std::abs(meanMs) > 0.05f)
        {
            const float ratio = std::clamp(meanMs / 50.0f, -1.0f, 1.0f);
            if (ratio >= 0.0f)
            {
                const float w = std::max(0.003f, ratio * kOffHalfW);
                renderer.DrawFilledRect({ kOffMidX, barMidY + 0.001f, w, 0.008f }, cyan.WithAlpha(232));
            }
            else
            {
                const float w = std::max(0.003f, (-ratio) * kOffHalfW);
                renderer.DrawFilledRect({ kOffMidX - w, barMidY + 0.001f, w, 0.008f }, pink.WithAlpha(232));
            }
        }
        renderer.DrawLine(kOffMidX, barMidY - 0.003f, kOffMidX, barMidY + 0.013f, gold.WithAlpha(185), 0.0012f);

        const Color msTextCol = notes == 0 ? dim : (meanMs > 1.0f ? cyan : (meanMs < -1.0f ? pink : gold));
        renderer.DrawText(
            m_fontUI,
            notes > 0 ? fmtSignedMs(meanMs) : std::string("—"),
            0.477f, rowY + 0.011f, 0.0124f,
            msTextCol, TextAlign::Right);
    }

    {
        const int outW       = std::max(1, renderer.GetScreenWidth());
        const int outH       = std::max(1, renderer.GetScreenHeight());
        const float dotSpanX = 0.0032f * 2.0f * (static_cast<float>(std::min(outW, outH)) / static_cast<float>(outW));
        constexpr float kCy  = 0.873f;
        constexpr float kSz  = 0.0112f;

        renderer.DrawText(m_fontUI, "双向偏移 ±50ms", 0.096f, 0.866f, kSz, dim);
        float lx = 0.214f;
        renderer.DrawCircleFilled(lx + dotSpanX * 0.5f, kCy, 0.0032f, pink.WithAlpha(240), 16);
        const auto mLate = renderer.MeasureText(m_fontUI, "偏晚 (Late)", kSz);
        renderer.DrawText(m_fontUI, "偏晚 (Late)", lx + dotSpanX + 0.004f, kCy - mLate.height * 0.5f, kSz, dim);
        lx += dotSpanX + 0.004f + mLate.width + 0.016f;
        renderer.DrawCircleFilled(lx + dotSpanX * 0.5f, kCy, 0.0032f, cyan.WithAlpha(240), 16);
        const auto mEarly = renderer.MeasureText(m_fontUI, "偏早 (Early)", kSz);
        renderer.DrawText(m_fontUI, "偏早 (Early)", lx + dotSpanX + 0.004f, kCy - mEarly.height * 0.5f, kSz, dim);
    }

    // =========================================================================
    // 3. Bottom-Right Panel: 8x8 Spatial Mouse Accuracy Heatmap + Hover Tooltip
    //    Bounds: { 0.509f, 0.488f, 0.411f, 0.408f } (y: 0.488 ~ 0.896)
    // =========================================================================
    constexpr NormRect kHeatmapPanel{ 0.509f, 0.488f, 0.411f, 0.408f };
    VisualStyle::DrawGlassCard(
        renderer, kHeatmapPanel,
        { 16, 20, 38, 224 }, { 11, 14, 28, 236 },
        { 250, 216, 157, 118 }, { 130, 142, 188, 52 }, 0.012f, 0.34f);

    const std::string mouseCountLabel = "鼠标采样 " + std::to_string(m_heatmapReport.totalMouseSamples);
    const float mouseCountW           = renderer.MeasureTextWidth(m_fontUI, mouseCountLabel, 0.0132f);
    VisualStyle::DrawTextEllipsis(
        renderer, m_fontUI, "MOUSE SPATIAL HEATMAP  ·  8×8 鼠标空间热力矩阵",
        0.525f, 0.499f, 0.0155f, std::max(0.10f, (0.904f - mouseCountW - 0.012f) - 0.525f), white);
    renderer.DrawText(m_fontUI, mouseCountLabel, 0.904f, 0.501f, 0.0132f, cyan, TextAlign::Right);
    VisualStyle::DrawTextEllipsis(
        renderer, m_fontUI,
        "悬停任意非空热力格可查看该格音符数、准确率与均值 |ms|",
        0.525f, 0.521f, 0.0118f, 0.379f, dim);

    constexpr float kGridX0 = 0.526f;
    constexpr float kGridY0 = 0.550f;
    constexpr float kGridW  = 0.224f;
    constexpr float kGridH  = 0.304f;
    constexpr float kCellW  = kGridW / 8.0f;
    constexpr float kCellH  = kGridH / 8.0f;
    constexpr float kPadX   = 0.0018f;
    constexpr float kPadY   = 0.0022f;

    renderer.DrawRoundedRect(
        { kGridX0 - 0.004f, kGridY0 - 0.004f, kGridW + 0.008f, kGridH + 0.008f },
        0.008f, { 9, 12, 24, 196 }, true, 8);

    const auto [mouseX, mouseY] = Input::GetMousePosition();
    int hoverCol = -1;
    int hoverRow = -1;
    if (mouseX >= kGridX0 && mouseX < kGridX0 + kGridW &&
        mouseY >= kGridY0 && mouseY < kGridY0 + kGridH)
    {
        hoverCol = std::clamp(static_cast<int>((mouseX - kGridX0) / kCellW), 0, 7);
        hoverRow = std::clamp(static_cast<int>((mouseY - kGridY0) / kCellH), 0, 7);
    }

    auto cellAt = [this](int col, int row) -> const sakura::game::SpatialHeatmapCell&
    {
        return m_heatmapReport.grid[static_cast<std::size_t>(row)][static_cast<std::size_t>(col)];
    };

    for (int row = 0; row < 8; ++row)
    {
        for (int col = 0; col < 8; ++col)
        {
            const auto& cell      = cellAt(col, row);
            const bool  populated = cell.populated;
            const float cellAcc   = cell.accuracy;
            const NormRect cellRect{
                kGridX0 + static_cast<float>(col) * kCellW + kPadX,
                kGridY0 + static_cast<float>(row) * kCellH + kPadY,
                kCellW - kPadX * 2.0f,
                kCellH - kPadY * 2.0f
            };

            if (!populated)
            {
                renderer.DrawRoundedRect(cellRect, 0.0035f, { 26, 32, 56, 86 }, true, 4);
                renderer.DrawRoundedRect(cellRect, 0.0035f, { 126, 138, 184, 36 }, false, 4, 0.0008f);
            }
            else
            {
                const Color baseC = HeatmapAccuracyColor(cellAcc);
                const Color topC  = (cellAcc >= 96.0f)
                    ? LerpAnalyticsColor(baseC, { 252, 232, 172, 240 }, 0.36f)
                    : LerpAnalyticsColor(baseC, { 255, 245, 248, 240 }, 0.16f);
                const Color botC  = LerpAnalyticsColor(baseC, { 18, 22, 42, 232 }, 0.24f);
                renderer.DrawRoundedGradientRect(cellRect, 0.0035f, topC, baseC, baseC, botC, 4, true);

                const bool isHoveredCell = (col == hoverCol && row == hoverRow);
                const bool isWorstCell   = (col == m_heatmapReport.worstCol && row == m_heatmapReport.worstRow &&
                                            m_heatmapReport.totalMouseSamples > 0 && cellAcc < 99.9f);
                const Color outlineC = isHoveredCell
                    ? Color{ 255, 244, 198, 255 }
                    : (isWorstCell ? Color{ 255, 118, 136, 245 } : Color{ 250, 224, 184, 118 });
                renderer.DrawRoundedRect(
                    cellRect, 0.0035f, outlineC, false, 4,
                    (isHoveredCell || isWorstCell) ? 0.0016f : 0.0009f);
            }
        }
    }

    // 网格底部坐标提示
    renderer.DrawText(m_fontUI, "左上 (0,0)", kGridX0,           0.866f, 0.0110f, dim, TextAlign::Left);
    renderer.DrawText(m_fontUI, "右下 (1,1)", kGridX0 + kGridW,  0.866f, 0.0110f, dim, TextAlign::Right);

    // 右侧色阶图例与薄弱象限概览 (x: 0.764 ~ 0.906)
    constexpr float kLegX = 0.764f;
    renderer.DrawText(m_fontUI, "色阶图例", kLegX, 0.552f, 0.0132f, gold);

    struct LegendItem
    {
        const char* label;
        Color       swatch;
    };
    const LegendItem legendItems[5] = {
        { "100% 极星青金", HeatmapAccuracyColor(100.0f) },
        { "92%  樱华粉金", HeatmapAccuracyColor(92.0f)  },
        { "80%  琥珀预警", HeatmapAccuracyColor(80.0f)  },
        { "<70% 绯红失误", HeatmapAccuracyColor(65.0f)  },
        { "空白 无音符格", Color{ 26, 32, 56, 135 }     }
    };
    {
        const int outW       = std::max(1, renderer.GetScreenWidth());
        const int outH       = std::max(1, renderer.GetScreenHeight());
        const float dotSpanX = 0.0048f * 2.0f * (static_cast<float>(std::min(outW, outH)) / static_cast<float>(outW));
        for (int li = 0; li < 5; ++li)
        {
            const float ly    = 0.578f + static_cast<float>(li) * 0.030f;
            const float dotCY = ly + 0.0085f;
            const float dotCX = kLegX + dotSpanX * 0.5f + 0.002f;
            renderer.DrawCircleFilled(dotCX, dotCY, 0.0048f, legendItems[li].swatch, 18);
            renderer.DrawCircleOutline(dotCX, dotCY, 0.0052f, { 220, 224, 246, 95 }, 0.0008f, 18);
            const auto lm = renderer.MeasureText(m_fontUI, legendItems[li].label, 0.0116f);
            VisualStyle::DrawTextEllipsis(
                renderer, m_fontUI, legendItems[li].label,
                kLegX + dotSpanX + 0.008f, dotCY - lm.height * 0.5f,
                0.0116f, 0.142f - dotSpanX - 0.008f, dim);
        }
    }

    // 右下焦点格摘要卡（默认展示最弱热力格，悬停时联动显示）
    const NormRect focusCard{ kLegX, 0.740f, 0.142f, 0.114f };
    renderer.DrawRoundedRect(focusCard, 0.008f, { 22, 28, 52, 185 }, true, 6);
    renderer.DrawRoundedRect(focusCard, 0.008f, { 250, 216, 157, 92 }, false, 6, 0.0010f);

    const bool validHoverPopulated = (hoverCol >= 0 && hoverRow >= 0 && cellAt(hoverCol, hoverRow).populated);
    const int inspectCol = validHoverPopulated ? hoverCol : m_heatmapReport.worstCol;
    const int inspectRow = validHoverPopulated ? hoverRow : m_heatmapReport.worstRow;
    if (inspectCol >= 0 && inspectCol < 8 && inspectRow >= 0 && inspectRow < 8 &&
        cellAt(inspectCol, inspectRow).populated)
    {
        const auto& ic = cellAt(inspectCol, inspectRow);
        const bool isHoveringCell = (inspectCol == hoverCol && inspectRow == hoverRow);
        VisualStyle::DrawTextEllipsis(
            renderer, m_fontUI,
            (isHoveringCell ? "当前悬停 (" : "薄弱焦点 (") +
                std::to_string(inspectCol + 1) + "," + std::to_string(inspectRow + 1) + ")",
            kLegX + 0.008f, 0.748f, 0.0118f, 0.126f, isHoveringCell ? cyan : amber);
        VisualStyle::DrawTextEllipsis(
            renderer, m_fontUI,
            "音符 " + std::to_string(ic.noteCount) +
                " · 失误 " + std::to_string(ic.missCount),
            kLegX + 0.008f, 0.774f, 0.0114f, 0.126f, white);
        VisualStyle::DrawTextEllipsis(
            renderer, m_fontUI,
            "准度 " + fmt(ic.accuracy, 1) + "%",
            kLegX + 0.008f, 0.799f, 0.0118f, 0.126f, gold);
        VisualStyle::DrawTextEllipsis(
            renderer, m_fontUI,
            "均值|ms| " + fmt(ic.meanAbsTimingMs, 1) + "ms",
            kLegX + 0.008f, 0.824f, 0.0114f, 0.126f, pink);
    }
    else
    {
        VisualStyle::DrawTextEllipsis(renderer, m_fontUI, "暂无鼠标区采样", kLegX + 0.008f, 0.784f, 0.0116f, 0.126f, dim);
    }

    // 悬停非空热力格时的跟随浮窗 Tooltip（严格钳制在 kHeatmapPanel 内）
    if (hoverCol >= 0 && hoverRow >= 0)
    {
        const auto& hoveredCell = cellAt(hoverCol, hoverRow);
        if (hoveredCell.populated)
        {
            constexpr float kTipW = 0.188f;
            constexpr float kTipH = 0.082f;
            const float tipX = std::clamp(mouseX + 0.014f, kHeatmapPanel.x + 0.008f, kHeatmapPanel.x + kHeatmapPanel.width - kTipW - 0.008f);
            const float tipY = std::clamp(mouseY - kTipH - 0.010f, kHeatmapPanel.y + 0.008f, kHeatmapPanel.y + kHeatmapPanel.height - kTipH - 0.008f);
            const NormRect tipRect{ tipX, tipY, kTipW, kTipH };

            VisualStyle::DrawGlassCard(
                renderer, tipRect,
                { 18, 22, 44, 248 }, { 10, 14, 28, 252 },
                { 250, 216, 157, 225 }, { 138, 218, 248, 130 }, 0.009f, 0.45f);
            VisualStyle::DrawTextEllipsis(
                renderer, m_fontUI,
                "网格 (" + std::to_string(hoverCol + 1) + ", " + std::to_string(hoverRow + 1) +
                    ")  ·  音符 " + std::to_string(hoveredCell.noteCount),
                tipX + 0.010f, tipY + 0.009f, 0.0124f, kTipW - 0.020f, gold);
            VisualStyle::DrawTextEllipsis(
                renderer, m_fontUI,
                "准确率：" + fmt(hoveredCell.accuracy, 1) + "%",
                tipX + 0.010f, tipY + 0.032f, 0.0122f, kTipW - 0.020f, white);
            VisualStyle::DrawTextEllipsis(
                renderer, m_fontUI,
                "均值 |ms|：" + fmt(hoveredCell.meanAbsTimingMs, 1) + " ms",
                tipX + 0.010f, tipY + 0.054f, 0.0120f, kTipW - 0.020f, cyan);
        }
    }
}

// ── OnEvent ───────────────────────────────────────────────────────────────────
void SceneResult::OnEvent(const SDL_Event& event)
{
    if (event.type == SDL_EVENT_WINDOW_RESIZED || event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
    {
        if (event.window.data1 > 0 && event.window.data2 > 0)
        {
            g_resultScreenW = event.window.data1;
            g_resultScreenH = event.window.data2;
            SyncResultMainButtons(
                MakeResultSafeBand(g_resultScreenW, g_resultScreenH),
                m_btnBack.get(), m_btnDetail.get(), m_btnQuickPractice.get(), m_btnReplay.get(), m_btnRetry.get());
        }
    }
    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.scancode == SDL_SCANCODE_TAB)
    {
        m_showDetail = !m_showDetail;
        return;
    }
    if (m_showDetail)
    {
        if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_ESCAPE)
        {
            m_showDetail = false;
            return;
        }
        if (m_btnCloseDetail   && m_btnCloseDetail->HandleEvent(event))   return;
        if (m_btnPracticeWeak  && m_btnPracticeWeak->HandleEvent(event))  return;
        if (m_btnOverlayReplay && m_btnOverlayReplay->HandleEvent(event)) return;
        return;
    }
    // ESC / Enter → 返回选歌
    if (event.type == SDL_EVENT_KEY_DOWN &&
        (event.key.scancode == SDL_SCANCODE_ESCAPE || event.key.scancode == SDL_SCANCODE_RETURN))
    {
        m_manager.SwitchScene(
            std::make_unique<SceneSelect>(m_manager),
            sakura::scene::TransitionType::SilkShutter, 0.38f);
        return;
    }

    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.scancode == SDL_SCANCODE_R)
    {
        if (m_btnRetry) m_btnRetry->Activate();
        return;
    }
    if (m_btnDetail)        m_btnDetail->HandleEvent(event);
    if (m_btnQuickPractice) m_btnQuickPractice->HandleEvent(event);
    if (m_btnReplay)        m_btnReplay->HandleEvent(event);
    if (m_btnRetry)         m_btnRetry->HandleEvent(event);
    if (m_btnBack)          m_btnBack->HandleEvent(event);
}

} // namespace sakura::scene
