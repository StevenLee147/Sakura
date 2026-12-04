#pragma once
#include "scene.h"
#include "scene_manager.h"
#include "game/chart.h"
#include "game/chart_utils.h"
#include "game/course.h"
#include "game/play_session.h"
#include "game/select_context.h"
#include "net/api_client.h"
#include "ui/button.h"
#include "ui/profile_card_modal.h"
#include "ui/scroll_layout_math.h"
#include "ui/scroll_panel.h"
#include "ui/text_input.h"
#include "ui/toggle.h"
#include "ui/top_bar.h"
#include "effects/background.h"
#include "effects/particle_system.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace sakura::scene {
class SceneSelect final : public Scene {
public:
    explicit SceneSelect(SceneManager& manager) : m_manager(manager) {}
    ~SceneSelect() override = default;
    sakura::game::PlayMode CurrentMode() const { return m_options.mode; }
    sakura::game::GhostMode CurrentGhostMode() const { return m_options.ghostMode; }
    std::uint32_t CurrentModFlags() const noexcept { return m_options.modFlags; }
    std::uint32_t CurrentModSeed() const noexcept { return m_options.modSeed; }
    bool IsModDrawerOpen() const noexcept { return m_modDrawerOpen; }
    int CurrentRightTab() const noexcept { return m_rightTab; }
    void SetRightTab(int tab);
    const sakura::ui::SelectScreenLayout& CurrentLayout() const noexcept { return m_layout; }
    // Selects a visible chart by id (offline recording preselection); false when it is not listed.
    bool SelectChart(const std::string& id, int difficulty);
    void OnEnter() override;
    void OnExit() override;
    void OnUpdate(float dt) override;
    void OnRender(sakura::core::Renderer& renderer) override;
    void OnEvent(const SDL_Event& event) override;
private:
    struct LocalReplayEntry {
        std::string title;
        std::string subtitle;
        std::string path;
        bool isPersonalBest = false;
    };

    SceneManager& m_manager;
    sakura::ui::SelectScreenLayout m_layout{};
    int m_layoutW = 0;
    int m_layoutH = 0;
    int m_rightTab = 0; // 0=曲目详情, 1=排行天梯, 2=练习与回放

    std::vector<sakura::game::ChartInfo> m_charts;
    std::set<std::string> m_officialChartIds;
    std::vector<int> m_visible;
    std::set<std::string> m_favorites;
    std::vector<sakura::game::SongCollection> m_collections;
    int m_sourceFilter = 0; // 0=全部, 1=官方曲库, 2=社区导入
    int m_collectionFilter = 0;
    int m_activeCollectionIndex = 0;
    int m_selected = -1, m_difficulty = 0, m_scroll = 0, m_sort = 0;
    float m_scrollPos = 0.0f, m_scrollTarget = 0.0f;
    bool m_restoringContext = false;
    float m_filterMinLevel = 1.0f, m_filterMaxLevel = 15.0f;
    int m_levelPresetIdx = 0;
    sakura::game::SelectLampFilter m_lampFilter = sakura::game::SelectLampFilter::All;
    std::unordered_map<std::string, sakura::game::SelectLamp> m_chartLamps;
    std::vector<std::optional<sakura::game::Grade>> m_diffBestGrades;
    sakura::game::DualZoneNpsProfile m_npsProfile;
    int m_draggingPracticeHandle = 0; // 0=none, 1=start, 2=end
    bool m_draggingSpeedTrack = false;
    bool m_rouletteActive = false;
    float m_rouletteTimer = 0.0f;
    float m_rouletteStepAccum = 0.0f;
    int m_rouletteFinalChart = -1;
    bool m_rebuild = false;
    float m_previewTimer = 0.0f, m_time = 0.0f, m_marqueeTimer = 0.0f;
    bool m_previewPlaying = false;
    sakura::core::FontHandle m_font = 0;
    sakura::core::TextureHandle m_cover = 0;
    sakura::effects::BackgroundRenderer m_bgCover;
    sakura::effects::ParticleSystem m_particles;
    int m_petalEmitter = -1;
    std::optional<sakura::game::GameResult> m_best;
    int m_noteCount = 0, m_chartEnd = 0;
    int m_kbNoteCount = 0, m_holdNoteCount = 0, m_mouseNoteCount = 0;
    float m_minBpm = 0.0f, m_maxBpm = 0.0f;
    sakura::game::PlayOptions m_options;
    std::optional<sakura::game::DailyChallengeSpec> m_dailyActiveSpec;
    std::string m_dailyResolvedChartId;
    std::optional<int> m_dailyMyRank;
    bool m_playAsDaily = false;

    std::unique_ptr<sakura::ui::TopBar> m_topBar;
    std::unique_ptr<sakura::ui::ProfileCardModal> m_profileModal;
    std::unique_ptr<sakura::ui::TextInput> m_search, m_startInput, m_endInput;
    std::unique_ptr<sakura::ui::ScrollPanel> m_songScrollPanel;
    std::unique_ptr<sakura::ui::ScrollPanel> m_leaderboardScrollPanel;
    std::unique_ptr<sakura::ui::ScrollPanel> m_replayScrollPanel;
    std::vector<std::unique_ptr<sakura::ui::Button>> m_buttons, m_detailButtons, m_dockButtons;
    std::unique_ptr<sakura::ui::Button> m_modsButton;
    std::unique_ptr<sakura::ui::Button> m_startButton;
    bool m_modDrawerOpen = false;
    bool m_modSeedAutoRoll = false;
    std::uint32_t m_modSeedRollCounter = 0;
    std::vector<std::unique_ptr<sakura::ui::Button>> m_modDrawerButtons;
    std::unique_ptr<sakura::ui::Toggle> m_apAutoRetryToggle;

    struct DialogState { std::mutex mutex; bool ready = false; std::string path; };
    std::shared_ptr<DialogState> m_dialog = std::make_shared<DialogState>();
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);

    bool m_showGlobalLeaderboard = false;
    int m_leaderboardViewMode = 0; // 0=本地排行, 1=全球排行, 2=劲敌排行
    bool m_leaderboardLoading = false;
    bool m_leaderboardPendingFetch = false;
    float m_leaderboardDebounce = 0.0f;
    bool m_ghostDownloading = false;
    std::string m_leaderboardStatus;
    std::optional<int> m_globalMyRank;
    std::vector<sakura::net::LeaderboardRow> m_globalEntries;
    std::vector<sakura::game::GameResult> m_localScores;
    std::vector<LocalReplayEntry> m_localReplays;

    void ApplyLayout(int screenW, int screenH);
    void RefreshFilterButtons();
    void RefreshDockButtons();
    void RefreshModsButtonLabel();
    void RefreshStartButtonLabel();
    bool IsFixedLaneModContext() const noexcept;
    void SyncModFlags(bool persistToConfig);
    void OpenModDrawer();
    void CloseModDrawer();
    void ToggleModDrawer();
    void ResetAllMods();
    void RerollModSeed();
    void BuildModDrawerControls();
    void RenderModDrawer(sakura::core::Renderer& renderer);
    void RefreshLocalReplays();
    void SyncSongScrollMetrics();
    void SyncLeaderboardScrollMetrics();
    void SyncReplayScrollMetrics();
    sakura::core::NormRect SongListViewport() const noexcept;
    sakura::core::NormRect LeaderboardViewport() const noexcept;
    sakura::core::NormRect ReplayListViewport() const noexcept;
    sakura::core::NormRect PracticeNpsRect() const noexcept;
    sakura::core::NormRect SpeedTrackRect() const noexcept;
    void StartReplayFile(const std::string& replayPath);

    bool ApplyCachedLeaderboard(const std::string& chartId, const std::string& diffName);
    void FetchGlobalLeaderboard();
    void WatchOnlineReplay(const sakura::net::LeaderboardRow& row);
    void CreatePresetCollection();
    void ToggleCurrentInCollection();
    void ActivateDailyChallenge();
    bool IsSelectedMatchingDaily() const;
    void PersistSelectContext(bool flushToDisk = false);
    void RefreshChartLamps();
    void TriggerRandomRoulette();
    void Scan();
    void Filter(bool allowFallbackSelect = true);
    void Select(int index, int difficulty = -1);
    void SelectRelative(int delta);
    void BuildDetail();
    void Start(sakura::game::PlayMode mode);
    void ImportFolder();
    void AcceptImport(const std::string& path);
    void Favorite();
    void FavoriteById(const std::string& chartId);
    void Back();
    std::unique_ptr<sakura::ui::Button> Button(sakura::core::NormRect rect, const std::string& label,
        std::function<void()> action, bool primary = false, float fontSize = 0.021f);
};
}
