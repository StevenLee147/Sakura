#pragma once

// scene_menu.h — 主菜单场景

#include "scene.h"
#include "scene_manager.h"
#include "core/renderer.h"
#include "core/resource_manager.h"
#include "game/chart.h"
#include "game/course.h"
#include "game/pp_calculator.h"
#include "game/season.h"
#include "ui/button.h"
#include "ui/focus_navigator.h"
#include "ui/scroll_layout_math.h"
#include "ui/top_bar.h"
#include "effects/particle_system.h"
#include "effects/glow.h"

#include <array>
#include <memory>
#include <string>
#include <vector>

namespace sakura::scene
{

// SceneMenu — 主菜单（v3.4.0 月夜琉璃「樱华实时看板 Live Hub」与多层景深微视差）
class SceneMenu final : public Scene
{
public:
    explicit SceneMenu(SceneManager& mgr);

    void OnEnter() override;
    void OnExit()  override;
    void OnUpdate(float dt) override;
    void OnRender(sakura::core::Renderer& renderer) override;
    void OnEvent(const SDL_Event& event) override;

private:
    SceneManager&         m_manager;
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);

    // 字体
    sakura::core::FontHandle m_fontTitle  = sakura::core::INVALID_HANDLE;
    sakura::core::FontHandle m_fontSub    = sakura::core::INVALID_HANDLE;
    sakura::core::FontHandle m_fontButton = sakura::core::INVALID_HANDLE;

    // 跨宽高比动态布局
    int                       m_screenW = 1600;
    int                       m_screenH = 900;
    sakura::ui::MenuHubLayout m_layout{};

    // 左侧导航按钮组（开始/教程/统计/谱面编辑器/设置/退出）
    static constexpr int BUTTON_COUNT = 6;
    std::array<std::unique_ptr<sakura::ui::Button>, BUTTON_COUNT> m_buttons;

    // ── 入场动画 ──────────────────────────────────────────────────────────────
    struct EnterAnim
    {
        float titleOffsetX = -0.15f;
        float titleTimer   = 0.0f;
        static constexpr float TITLE_DURATION = 0.30f;

        std::array<float, BUTTON_COUNT> btnOffsetX = {
            -0.25f, -0.25f, -0.25f, -0.25f, -0.25f, -0.25f
        };
        static constexpr float BTN_DURATION = 0.32f;
        static constexpr float BTN_STAGGER  = 0.08f;

        float hubProgress = 0.0f;
        static constexpr float HUB_DURATION = 0.48f;

        bool done = false;
    } m_anim;

    float                      m_enterTimer    = 0.0f;
    int                        m_keyboardFocus = 0;
    sakura::ui::FocusNavigator m_focusNav;

    // ── 谱面编辑器子菜单 ───────────────────────────────────────────────────────
    bool m_showEditorMenu = false;
    std::unique_ptr<sakura::ui::Button> m_btnEditorOpen;
    std::unique_ptr<sakura::ui::Button> m_btnEditorNew;
    std::unique_ptr<sakura::ui::Button> m_btnEditorCancel;

    static constexpr const char* CUSTOM_CHARTS_PATH = "resources/charts/";
    static constexpr int EDITOR_VISIBLE_ROWS = 5;

    struct ChartEntry
    {
        std::string id;
        std::string folderPath;
        std::string title;
        std::string artist;
        std::string charter;
        float       bpm         = 120.0f;
        bool        isUserChart = false;
        std::vector<sakura::game::DifficultyInfo> difficulties;
    };
    std::vector<ChartEntry> m_customCharts;
    int   m_selectedChartIdx      = -1;
    int   m_selectedEditorDiffIdx = 0;
    int   m_editorScrollRow       = 0;
    int   m_hoveredEditorRow      = -1;
    float m_editorWheelAccum      = 0.0f;
    bool  m_draggingEditorScroll  = false;

    // ── 全局顶栏与「樱华实时看板 (Live Hub)」──────────────────────────────────
    std::unique_ptr<sakura::ui::TopBar> m_topBar;
    bool                                m_wasDrawerOpen  = false;
    int                                 m_hoveredHubCard = -1;

    std::unique_ptr<sakura::ui::Button> m_btnHubSeason;
    std::unique_ptr<sakura::ui::Button> m_btnHubDaily;
    std::unique_ptr<sakura::ui::Button> m_btnHubMarket;
    std::unique_ptr<sakura::ui::Button> m_btnHubDojo;
    std::unique_ptr<sakura::ui::Button> m_btnHubB30;

    struct LiveHubData
    {
        sakura::game::SeasonSpec         seasonSpec{};
        sakura::game::SeasonStanding     seasonStanding{};
        sakura::game::SeasonTierInfo     seasonTier{};
        int                              seasonEffectiveSP   = 0;
        int                              seasonClearedStages = 0;

        sakura::game::DailyChallengeSpec dailySpec{};
        std::string                      dailyChartId;
        std::string                      dailyChartTitle;
        std::string                      dailyDiffName;
        int                              dailyDiffIdx     = 0;
        float                            dailyLevel       = 1.0f;
        bool                             dailyHasPB       = false;
        bool                             dailyGoalCleared = false;
        int                              dailyBestScore   = 0;
        float                            dailyBestAcc     = 0.0f;

        int                              localChartCount     = 0;
        int                              communityChartCount = 0;
        int                              onlineMarketTotal   = 0;
        bool                             hasOnlineSpotlight  = false;
        std::string                      spotlightTitle;
        std::string                      spotlightAuthor;
        double                           spotlightRating     = 0.0;
        int                              clearedCourses      = 0;
        int                              totalCourses        = 6;

        sakura::game::RatingSummary      ratingSummary{};
        double                           displayRating  = 0.0;
        double                           totalPP        = 0.0;
        std::string                      ratingTierName = "青樱 · Bud";
        std::string                      danBadge       = "未段位";
        bool                             hasDanCleared  = false;
    } m_hubData;

    // ── 退出确认对话框 ─────────────────────────────────────────────────────────
    bool m_showExitConfirm = false;
    std::unique_ptr<sakura::ui::Button> m_btnConfirmYes;
    std::unique_ptr<sakura::ui::Button> m_btnConfirmNo;

    // ── 多层鼠标微视差（graphics.reduced_motion 感知）─────────────────────────
    float m_mouseNormX = 0.5f;
    float m_mouseNormY = 0.5f;
    float m_parallaxX  = 0.0f;
    float m_parallaxY  = 0.0f;

    // 内部工具
    void SetupButtons();
    void SetupConfirmButtons();
    void SetupEditorMenuButtons();
    void SetupLiveHubButtons();
    void RefreshLiveHubData();
    void ApplyHubLayout();
    void SyncFocusNodes();
    bool ActivateFocusedNode();
    void LaunchDailyChallenge();
    void RenderLiveHub(sakura::core::Renderer& renderer, float breath);
    void ScanCustomCharts();
    void SelectEditorChart(int idx, bool ensureVisible = true);
    void ScrollEditorListBy(int deltaRows);
    void UpdateEditorScrollFromMouseY(float normY);
    void OpenEditorForChart(int idx);
    void UpdateEnterAnimation(float dt);

    // ── 视觉特效 ─────────────────────────────────────────────────────────────
    sakura::effects::ParticleSystem m_particles;
    int   m_sakuraPetalEmitterFG = -1;
    int   m_sakuraPetalEmitterMG = -1;
    int   m_sakuraPetalEmitterBG = -1;
    int   m_bgFloatEmitter       = -1;
    float m_glowPhase            = 0.0f;

    struct ClickRing
    {
        float x     = 0.0f;
        float y     = 0.0f;
        float timer = 0.0f;
    };
    std::vector<ClickRing> m_clickRings;
};

} // namespace sakura::scene
