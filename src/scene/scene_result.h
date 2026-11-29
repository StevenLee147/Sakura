#pragma once

// scene_result.h — 结算场景

#include "scene.h"
#include "scene_manager.h"
#include "core/renderer.h"
#include "core/resource_manager.h"
#include "net/api_client.h"
#include "ui/button.h"
#include "ui/toast.h"
#include "game/chart.h"
#include "game/play_session.h"
#include "game/analytics.h"
#include "game/gameplay_mods.h"
#include "game/pp_calculator.h"
#include "game/season.h"
#include "effects/particle_system.h"
#include "effects/glow.h"
#include "effects/background.h"

#include <memory>

namespace sakura::scene
{

// SceneResult — 游戏结束后的结算界面
// - 评级大字、分数滚动动画（1.5s EaseOutExpo）
// - 判定统计 / 准确率 / 最大连击
// - 偏差分布图（横轴 ±150 ms）
// - "重玩" / "返回"
class SceneResult final : public Scene
{
public:
    SceneResult(SceneManager& mgr,
                sakura::game::GameResult result,
                sakura::game::ChartInfo  chartInfo, sakura::game::PlayOptions options = {});

    const sakura::game::GameResult& Result() const { return m_result; }
    void OnEnter() override;
    void OnExit()  override;
    void OnUpdate(float dt) override;
    void OnRender(sakura::core::Renderer& renderer) override;
    void OnEvent(const SDL_Event& event) override;

private:
    SceneManager&            m_manager;
    sakura::game::GameResult m_result;
    sakura::game::ChartInfo  m_chartInfo;
    sakura::game::PlayOptions m_options;
    bool m_newBest = false, m_savedScore = false;
    bool m_rankedEligible = true;
    bool m_seasonEligible = true;
    int m_scoreDelta = 0;
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
    std::string m_modBadgeText;
    std::string m_onlineStatusText;
    std::string m_seasonBannerText;
    bool m_seasonPromoted = false;
    bool m_onlineRankReady = false;
    std::array<int,41> m_histogram{};
    double m_meanError = 0, m_deviation = 0;
    std::unique_ptr<sakura::ui::Button> m_btnReplay;

    sakura::core::FontHandle m_fontUI    = sakura::core::INVALID_HANDLE;
    sakura::core::FontHandle m_fontScore = sakura::core::INVALID_HANDLE;
    sakura::core::FontHandle m_fontGrade = sakura::core::INVALID_HANDLE;

    // 元素逐步淡入（每个元素间隔 0.08 s）
    static constexpr int   NUM_ELEMENTS     = 12;
    static constexpr float FADE_INTERVAL    = 0.08f;
    static constexpr float FADE_DURATION    = 0.40f;

    // 分数滚动
    static constexpr float SCORE_ANIM_DURATION = 1.5f;
    float m_scoreTimer  = 0.0f;
    int   m_displayScore = 0;
    double m_resultPP = 0.0;

    // 元素淡入计时
    float m_elemTimer = 0.0f;

    // 按钮与深度结算分析弹层 (PerformanceAnalytics v2)
    std::unique_ptr<sakura::ui::Button> m_btnRetry;
    std::unique_ptr<sakura::ui::Button> m_btnBack;
    std::unique_ptr<sakura::ui::Button> m_btnDetail;
    std::unique_ptr<sakura::ui::Button> m_btnQuickPractice;
    std::unique_ptr<sakura::ui::Button> m_btnCloseDetail;
    std::unique_ptr<sakura::ui::Button> m_btnPracticeWeak;
    std::unique_ptr<sakura::ui::Button> m_btnOverlayReplay;
    bool m_showDetail     = false;
    int  m_songDurationMs = 1000;
    sakura::game::ScatterTimelineReport m_scatterReport{};
    sakura::game::LaneAnalyticsReport   m_laneReport{};
    sakura::game::SpatialHeatmapReport  m_heatmapReport{};
    sakura::game::WeakWindowResult      m_weakWindow{};

    void LaunchWeakPractice();
    void LaunchReplayTheater();
    void RenderDetailOverlay(sakura::core::Renderer& renderer);

    sakura::effects::BackgroundRenderer m_bgCover;
    // 粒子系统（FC/AP 庆祝 + 樱花飘落）
    sakura::effects::ParticleSystem m_particles;
    int   m_sakuraPetalEmitter = -1;
    bool  m_particlesBurst     = false;

    // 评级大字弹入动画（EaseOutElastic）
    float m_gradeScale      = 0.0f;
    float m_gradeScaleTimer = 0.0f;
    static constexpr float GRADE_ANIM_DURATION = 0.6f;

    // 帮助函数 ----------------------------------------------------------------
    static sakura::core::Color GradeColor(sakura::game::Grade grade);
    static const char* GradeText(sakura::game::Grade grade);
    float ElemAlpha(int elemIndex) const;   // 0.0~1.0
};

} // namespace sakura::scene
