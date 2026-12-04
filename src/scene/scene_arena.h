#pragma once

// scene_arena.h — 在线多人对战大厅与赛后领奖台场景 (v4.5.0)

#include "scene.h"
#include "scene_manager.h"
#include "core/renderer.h"
#include "core/resource_manager.h"
#include "effects/particle_system.h"
#include "game/chart.h"
#include "game/season.h"
#include "net/api_client.h"
#include "ui/button.h"
#include "ui/profile_card_modal.h"
#include "ui/scroll_layout_math.h"
#include "ui/text_input.h"
#include "ui/top_bar.h"

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sakura::scene
{

class SceneArena final : public Scene
{
public:
    explicit SceneArena(SceneManager& mgr, std::string initialRoomCode = {});

    void OnEnter() override;
    void OnExit() override;
    void OnUpdate(float dt) override;
    void OnRender(sakura::core::Renderer& renderer) override;
    void OnEvent(const SDL_Event& event) override;

    bool IsInRoom() const { return m_currentRoom.has_value(); }

private:
    SceneManager& m_manager;
    std::string   m_initialRoomCode;
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);

    sakura::core::FontHandle m_font = sakura::core::INVALID_HANDLE;
    std::unique_ptr<sakura::ui::TopBar> m_topBar;
    std::unique_ptr<sakura::ui::ProfileCardModal> m_profileModal;
    sakura::ui::LayoutRect m_safeViewport{ 0.0f, 0.0f, 1.0f, 1.0f };
    int   m_layoutW      = 0;
    int   m_layoutH      = 0;
    bool  m_layoutInRoom = false;
    sakura::effects::ParticleSystem m_particles;
    int   m_petalEmitter = -1;
    float m_time         = 0.0f;
    float m_pollTimer    = 0.0f;
    float m_chatCooldown = 0.0f;
    bool  m_busy         = false;
    bool  m_launchingMatch = false;
    bool  m_chartSyncing = false;
    float m_chartSyncProgress = 0.0f;
    std::string m_roomChartCheckKey;
    bool  m_roomChartMissing      = false;
    bool  m_roomChartHashMismatch = false;
    std::string m_statusText;

    std::vector<sakura::game::ChartInfo>   m_charts;
    int                                    m_selectedChartIdx = 0;
    int                                    m_selectedDiffIdx  = 0;
    std::vector<sakura::net::ArenaRoomState> m_rooms;
    int                                    m_selectedRoomRow  = 0;
    std::optional<sakura::net::ArenaRoomState> m_currentRoom;

    std::unique_ptr<sakura::ui::TextInput> m_codeInput;
    std::unique_ptr<sakura::ui::TextInput> m_roomNameInput;

    // 大厅态按钮
    int m_arenaTabMode = 0; // 0=Season Ranked, 1=Arena Rooms
    sakura::game::SeasonSpec m_seasonSpec;
    sakura::game::SeasonStanding m_seasonStanding;
    std::optional<int> m_seasonMyRank;
    std::vector<sakura::net::SeasonLeaderboardRow> m_seasonLbEntries;
    int m_seasonLbScroll = 0;
    std::string m_seasonStatusText;
    std::unique_ptr<sakura::ui::Button> m_btnTabSeason;
    std::unique_ptr<sakura::ui::Button> m_btnTabRooms;
    std::unique_ptr<sakura::ui::Button> m_btnRefreshSeason;
    std::array<std::unique_ptr<sakura::ui::Button>, 3> m_btnPlaySeasonStage;

    std::unique_ptr<sakura::ui::Button> m_btnGuideReconnect;
    std::unique_ptr<sakura::ui::Button> m_btnGuideSoloGhost;

    std::unique_ptr<sakura::ui::Button> m_btnBack;
    std::unique_ptr<sakura::ui::Button> m_btnRefreshLobby;
    std::unique_ptr<sakura::ui::Button> m_btnCreateRoom;
    std::unique_ptr<sakura::ui::Button> m_btnJoinByCode;
    std::unique_ptr<sakura::ui::Button> m_btnJoinSelected;

    // 房间内按钮
    std::unique_ptr<sakura::ui::Button> m_btnLeaveRoom;
    std::unique_ptr<sakura::ui::Button> m_btnPrevSong;
    std::unique_ptr<sakura::ui::Button> m_btnNextSong;
    std::unique_ptr<sakura::ui::Button> m_btnPrevDiff;
    std::unique_ptr<sakura::ui::Button> m_btnNextDiff;
    std::unique_ptr<sakura::ui::Button> m_btnApplyChart;
    std::unique_ptr<sakura::ui::Button> m_btnReadyOrStart;
    std::array<std::unique_ptr<sakura::ui::Button>, 6> m_chatButtons;

    void ApplyLayout(int screenW, int screenH);
    void SyncSelectorBounds();
    bool ShouldShowGuidanceCard() const noexcept;
    void RenderGuidanceCard(sakura::core::Renderer& renderer,
                            sakura::core::NormRect unitCard,
                            bool forSeasonTab,
                            bool isOffline);
    void RescanLocalCharts();
    void AttachRoomRealtimeSubscription(const std::string& roomCode);
    void UpdateRoomChartSyncState(const sakura::net::ArenaRoomState& room);
    void StartRoomChartSync();
    void SendQuickChat(int phraseId);
    void RefreshLobby();
    void CreateRoom();
    void DoCreateRoom();
    void JoinRoom(const std::string& code);
    void DoJoinRoom(const std::string& cleanCode);
    void LeaveCurrentRoom();
    void PollRoomState();
    void ApplyHostChartSelection();
    void ToggleReadyOrStart();
    void TryLaunchArenaMatch(const sakura::net::ArenaRoomState& room);
    void RefreshSeasonData();
    void LaunchSeasonStage(int slotIndex);
};

} // namespace sakura::scene
