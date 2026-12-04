#pragma once

#include "scene.h"
#include "scene_manager.h"
#include "core/updater.h"
#include "net/api_client.h"
#include "ui/button.h"
#include "ui/dropdown.h"
#include "ui/focus_navigator.h"
#include "ui/icon_catalog.h"
#include "ui/scroll_panel.h"
#include "ui/slider.h"
#include "ui/text_input.h"
#include "ui/top_bar.h"
#include "ui/ui_base.h"
#include <string>
#include <string_view>
#include <vector>

#if __has_include("version.h")
#  include "version.h"
#else
#  define SAKURA_VERSION_STRING "0.0.0"
#endif
#include <array>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>

namespace sakura::scene
{
class SceneSettings final : public Scene
{
public:
    static constexpr int kCategoryCount = 6;
    static constexpr float kBottomSafePadding = 0.038f;
    static constexpr float kRowLeftColumnRatio = 0.56f;
    static sakura::ui::IconId CategoryIcon(int pageIndex) noexcept;

    explicit SceneSettings(SceneManager& manager) : m_manager(manager) {}
    int CurrentPage() const { return m_page; }
    bool CanClose() override;
    void OnEnter() override;
    void OnExit() override;
    void OnUpdate(float dt) override;
    void OnRender(sakura::core::Renderer& renderer) override;
    void OnEvent(const SDL_Event& event) override;
private:
    struct Row
    {
        std::string title;
        std::string hint;
        std::string keywords;
        std::unique_ptr<sakura::ui::UIBase> control;
    };
    struct VisibleRowRef
    {
        int pageIndex = 0;
        std::size_t rowIndex = 0;
    };
    struct DialogState { std::mutex mutex; std::string directory; };
    SceneManager& m_manager;
    sakura::core::FontHandle m_font = 0;
    std::unique_ptr<sakura::ui::TopBar> m_topBar;
    std::unique_ptr<sakura::ui::ScrollPanel> m_scrollPanel;
    std::unique_ptr<sakura::ui::TextInput> m_searchInput;
    std::unique_ptr<sakura::ui::Button> m_clearSearchBtn;
    std::array<std::vector<Row>, 6> m_pages;
    std::vector<VisibleRowRef> m_visibleRows;
    std::array<float, 6> m_tabScrollOffsets{};
    std::array<std::unique_ptr<sakura::ui::Button>, 6> m_tabs;
    std::vector<std::unique_ptr<sakura::ui::Button>> m_footer;
    std::vector<std::unique_ptr<sakura::ui::Button>> m_modalButtons;
    std::shared_ptr<DialogState> m_dialog = std::make_shared<DialogState>();
    nlohmann::json m_saved;
    std::string m_searchQuery;
    bool m_isSearching = false;
    int m_page = 0;
    int m_focusedVisibleIndex = -1;
    sakura::ui::FocusNavigator m_focusNav;
    int m_listening = -1;
    float m_listenTime = 0;
    float m_previewTime = 0.0f;
    float m_audioPreviewPulse = 0.0f;
    Uint64 m_lastAudioPulseMs = 0;
    sakura::ui::Slider* m_draggingSlider = nullptr;
    sakura::ui::Dropdown* m_windowModeDropdown = nullptr;
    std::string m_lastObservedWindowMode;
    bool m_lastObservedFullscreen = false;
    bool m_dirty = false;
    bool m_closeRequested = false;
    int m_modal = 0; // unsaved / reset / restore
    std::string m_restoreDirectory, m_lastBackupDirectory;
    std::array<int, 7> m_keys{};
    void BuildPages();
    void AddSlider(int page, const std::string& title, const std::string& hint, const std::string& key,
                   float low, float high, float step, bool integral = false, const std::string& keywords = {});
    void AddToggle(int page, const std::string& title, const std::string& hint, const std::string& key,
                   const std::string& keywords = {});
    void AddChoice(int page, const std::string& title, const std::string& hint, const std::string& key,
                   const std::vector<std::string>& labels, const std::vector<nlohmann::json>& values,
                   const std::string& keywords = {});
    void AddAction(int page, const std::string& title, const std::string& hint, const std::string& label,
                   std::function<void()> action, const std::string& keywords = {});
    void SwitchToTab(int pageIndex);
    void SyncCategoryFocusNodes();
    void ApplySearchQuery(const std::string& query);
    void ClearSearch();
    void RebuildVisibleRows();
    void SyncVisibleLayout();
    void EnsureFocusedRowVisible();
    void CloseAllDropdowns();
    sakura::ui::Dropdown* FindExpandedDropdown() const;
    void TriggerAudioVolumePreviewPulse(std::string_view key);
    void RefreshAudioPipelineHint();
    void SyncWindowModeControl();
    void RenderLivePreviewStrip(sakura::core::Renderer& renderer) const;
    void SyncAudio();
    bool Save();
    void Back();
    void ShowModal(int kind);
    bool CreateBackup();
    void RestoreBackup();
};
}
