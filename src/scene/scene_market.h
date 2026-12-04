#pragma once

// scene_market.h — 在线谱面市场场景（搜索、排序、难度过滤、星级评价、SHA-256 校验安装）

#include "scene.h"
#include "scene_manager.h"
#include "effects/particle_system.h"
#include "net/api_client.h"
#include "ui/button.h"
#include "ui/progress_bar.h"
#include "ui/scroll_layout_math.h"
#include "ui/slider.h"
#include "ui/text_input.h"
#include "ui/top_bar.h"

#include <array>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace sakura::scene
{

class SceneMarket final : public Scene
{
public:
    explicit SceneMarket(SceneManager& manager);

    void OnEnter() override;
    void OnExit() override;
    void OnUpdate(float dt) override;
    void OnRender(sakura::core::Renderer& renderer) override;
    void OnEvent(const SDL_Event& event) override;

private:
    struct UploadDialogState
    {
        std::mutex  mutex;
        bool        ready = false;
        std::string path;
    };

    SceneManager&                        m_manager;
    std::shared_ptr<bool>                m_alive  = std::make_shared<bool>(true);
    std::shared_ptr<UploadDialogState>   m_dialog = std::make_shared<UploadDialogState>();
    sakura::core::FontHandle             m_font   = sakura::core::INVALID_HANDLE;
    std::unique_ptr<sakura::ui::TopBar>  m_topBar;
    sakura::effects::ParticleSystem      m_particles;
    int                                  m_petalEmitter = -1;
    float                                m_time         = 0.0f;

    // 搜索、排序与难度过滤控件
    std::unique_ptr<sakura::ui::TextInput>   m_searchInput;
    std::array<std::unique_ptr<sakura::ui::Button>, 3> m_sortButtons;
    std::unique_ptr<sakura::ui::Slider>      m_minLevelSlider;
    std::unique_ptr<sakura::ui::Slider>      m_maxLevelSlider;
    std::unique_ptr<sakura::ui::Button>      m_btnApplyFilter;

    // 顶部与底部导航按钮
    std::unique_ptr<sakura::ui::Button>      m_btnBatchUpdate;
    std::unique_ptr<sakura::ui::Button>      m_btnUploadPackage;
    std::unique_ptr<sakura::ui::Button>      m_btnRefresh;
    std::unique_ptr<sakura::ui::Button>      m_btnGoLibrary;
    std::unique_ptr<sakura::ui::Button>      m_btnBack;

    // 右侧详情交互控件
    std::unique_ptr<sakura::ui::Button>      m_btnPreviewToggle;
    std::array<std::unique_ptr<sakura::ui::Button>, 5> m_starButtons;
    std::unique_ptr<sakura::ui::ProgressBar> m_downloadBar;
    std::unique_ptr<sakura::ui::Button>      m_btnDownload;
    std::unique_ptr<sakura::ui::Button>      m_btnPlayInstalled;

    // 超宽屏安全视口缓存
    sakura::ui::LayoutRect               m_safeViewport{ 0.0f, 0.0f, 1.0f, 1.0f };
    int                                  m_layoutW      = 0;
    int                                  m_layoutH      = 0;

    // 异步封面缩略图缓存与淡入状态
    std::unordered_map<std::string, sakura::core::TextureHandle> m_coverTextures;
    std::unordered_map<std::string, float>                       m_coverFadeAlpha;
    std::unordered_set<std::string>                              m_coverPending;
    std::unordered_set<std::string>                              m_coverFailed;
    std::shared_ptr<sakura::net::CancelToken>                    m_coverCancelToken;

    // 云端防抖试听预览状态
    float                                    m_previewDebounceTimer = -1.0f;
    std::string                              m_previewTargetId;
    std::string                              m_playingPreviewId;
    bool                                     m_previewLoading = false;
    std::shared_ptr<sakura::net::CancelToken> m_previewCancelToken;

    // 已装谱面串行一键批量更新状态
    std::vector<int>                         m_batchUpdateQueue;
    int                                      m_batchTotal     = 0;
    int                                      m_batchCompleted = 0;
    int                                      m_batchFailed    = 0;
    bool                                     m_batchUpdating  = false;

    // 市场数据状态
    std::string                              m_sortMode = "newest";
    std::vector<sakura::net::MarketChartItem> m_items;
    std::vector<sakura::net::MarketInstallState> m_installStates;
    std::vector<std::string>                 m_installedChartIds;
    int                                      m_selected = -1;
    int                                      m_scroll   = 0;
    int                                      m_total    = 0;
    int                                      m_hoveredStar = 0;
    float                                    m_downloadElapsedSec = 0.0f;
    float                                    m_downloadSpeedBps   = 0.0f;
    std::size_t                              m_downloadTotalBytes = 0;
    bool                                     m_loading  = false;
    bool                                     m_downloading = false;
    bool                                     m_uploading   = false;
    std::string                              m_statusMessage;

    void ApplyLayout(int screenW, int screenH);
    void RefreshMarket();
    void RefreshInstallStates();
    void SelectItem(int index);
    void UpdateSortButtonStyles();
    void UpdateStarButtonStyles();
    void UpdateDetailButtons();
    void UpdateBatchUpdateButton();
    void RequestCoverIfNeeded(const sakura::net::MarketChartItem& item);
    void RequestVisibleCovers();
    void ReleaseCoverTextures();
    void StartPreviewForTarget(const std::string& chartId);
    void TogglePreviewSelected();
    void StopPreviewPlayback(bool resumeMenuBgm);
    void StartDownloadSelected();
    void StartBatchUpdate();
    void ProcessNextBatchUpdate();
    void SubmitRating(int stars);
    void OpenUploadFileDialog();
    void UploadPackageFile(const std::string& filePath);
    void PlaySelectedInLibrary();
};

} // namespace sakura::scene
