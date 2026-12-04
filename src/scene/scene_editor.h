#pragma once

// scene_editor.h — 谱面编辑器场景
// 包含：工具栏、键盘轨道时间轴、鼠标编辑区（占位）、属性面板（占位）、底部总览轴

#include "scene.h"
#include "scene_manager.h"
#include "core/renderer.h"
#include "core/resource_manager.h"
#include "ui/button.h"
#include "ui/text_flow.h"
#include "ui/text_input.h"
#include "editor/editor_core.h"
#include "editor/editor_timeline.h"
#include "editor/editor_mouse_area.h"
#include "editor/editor_preview.h"
#include "editor/waveform_cache.h"

#include <memory>
#include <array>
#include <string>

namespace sakura::scene
{

// SceneEditor — 编辑器场景
// 快捷键：空格=播放/暂停, 1-4=音符工具, Delete=删除选中, Ctrl+S=保存, ESC=退出
class SceneEditor final : public Scene
{
public:
    // 进入编辑器：可选指定谱面目录和难度文件（空=创建新谱面）
    // difficultyIndex >= 0 时以该索引作为当前难度（属性面板 / 试玩），-1 保持默认
    explicit SceneEditor(SceneManager& mgr,
                         const std::string& folderPath    = "",
                         const std::string& difficultyFile = "normal.json",
                         int difficultyIndex = -1);

    void OnEnter() override;
    bool CanClose() override;
    bool PropertyDialogOpen() const { return m_propertyEditing; }
    void OnExit()  override;
    void OnUpdate(float dt) override;
    void OnRender(sakura::core::Renderer& renderer) override;
    void OnEvent(const SDL_Event& event) override;

private:
    SceneManager& m_manager;

    // ── 核心状态 ──────────────────────────────────────────────────────────────
    sakura::editor::EditorCore      m_core;
    sakura::editor::WaveformCache   m_waveformCache;
    sakura::editor::EditorTimeline  m_timeline;
    sakura::editor::EditorMouseArea m_mouseArea;
    sakura::editor::EditorPreview   m_preview;

    std::string m_initFolderPath;
    std::string m_initDiffFile;
    int         m_initDiffIndex = -1;

    // ── 字体 ──────────────────────────────────────────────────────────────────
    sakura::core::FontHandle m_fontUI    = sakura::core::INVALID_HANDLE;
    sakura::core::FontHandle m_fontSmall = sakura::core::INVALID_HANDLE;

    // ── 双行无碰撞工具栏 UI ───────────────────────────────────────────────────
    sakura::ui::EditorToolbarLayout m_toolbarLayout{};
    int m_lastToolbarW = 0;
    int m_lastToolbarH = 0;

    // 音符工具按钮（1-4）：1 Tap / 2 Hold / 3 Circle / 4 Slider
    static constexpr int TOOL_COUNT = 4;
    std::array<std::unique_ptr<sakura::ui::Button>, TOOL_COUNT> m_toolBtns;

    // 播放/暂停与试玩按钮
    std::unique_ptr<sakura::ui::Button> m_btnPlay;
    std::unique_ptr<sakura::ui::Button> m_btnPreview;

    // 撤销/重做按钮
    std::unique_ptr<sakura::ui::Button> m_btnUndo;
    std::unique_ptr<sakura::ui::Button> m_btnRedo;

    // 顶栏属性/保存/导出/发布/返回按钮
    std::unique_ptr<sakura::ui::Button> m_btnHeaderProps;
    std::unique_ptr<sakura::ui::Button> m_btnSave;
    std::unique_ptr<sakura::ui::Button> m_btnBack;

    // 智能测速与 BeatSnap 按钮（↓ ↑）
    std::unique_ptr<sakura::ui::Button> m_btnDetectTempo;
    std::unique_ptr<sakura::ui::Button> m_btnSnapInc;
    std::unique_ptr<sakura::ui::Button> m_btnSnapDec;

    // 难度管理（工具栏第 1 行）
    std::unique_ptr<sakura::ui::Button> m_btnDiffPrev;   // 上一难度
    std::unique_ptr<sakura::ui::Button> m_btnDiffNext;   // 下一难度
    std::unique_ptr<sakura::ui::Button> m_btnDiffAdd;    // 新建难度
    int m_currentDiffIndex = 0;                          // 当前难度索引

    // ── 按键辅助与弹窗/检视面板组件 ───────────────────────────────────────────
    bool m_ctrlHeld  = false;
    bool m_shiftHeld = false;
    bool m_altHeld   = false;
    bool m_exitDialog=false,m_closeWindow=false,m_allowClose=false;
    float m_recoveryTimer=0;
    std::vector<std::unique_ptr<sakura::ui::Button>> m_exitButtons;
    void RequestExit(bool window=false);
    void FinishExit();
    bool m_propertyEditing=false;
    int m_propertyKeyboard=-1,m_propertyMouse=-1;
    std::vector<std::string> m_propertyLabels;
    std::vector<std::unique_ptr<sakura::ui::TextInput>> m_propertyInputs;
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
    bool m_publishing = false;
    std::unique_ptr<sakura::ui::Button> m_btnProperties,m_btnExport,m_btnPublish,m_propertyApply,m_propertyCancel;
    std::unique_ptr<sakura::ui::Button> m_btnAddStageEvent;
    std::unique_ptr<sakura::ui::Button> m_btnAddLyric;
    std::unique_ptr<sakura::ui::Button> m_btnBatchMirrorH;
    std::unique_ptr<sakura::ui::Button> m_btnBatchMirrorV;
    std::unique_ptr<sakura::ui::Button> m_btnBatchHalf;
    std::unique_ptr<sakura::ui::Button> m_btnBatchDouble;
    std::unique_ptr<sakura::ui::Button> m_btnBatchLink;
    std::unique_ptr<sakura::ui::Button> m_btnDoctor;
    std::array<std::unique_ptr<sakura::ui::Button>, 3> m_btnDoctorFilters;
    std::unique_ptr<sakura::ui::Button> m_btnDoctorClose;
    bool m_showDoctorOverlay = false;
    int  m_doctorFilter = 0; // 0=全部, 1=错误, 2=警告
    int  m_doctorScrollOffset = 0;
    int  m_lastDoctorUndoCount = -1;
    int  m_lastDoctorRedoCount = -1;
    std::size_t m_lastDoctorNoteSum = static_cast<std::size_t>(-1);
    std::vector<sakura::editor::PlayabilityIssue> m_doctorIssues;
    int m_nextStageEventType = 0;
    void ReloadChartWaveform();
    void RefreshPlayabilityDoctor(bool force = false);
    void UpdateDoctorFilterButtons();
    std::vector<const sakura::editor::PlayabilityIssue*> GetFilteredDoctorIssues() const;
    bool SyncDifficultyMetadataAndValidate(bool openDoctorOnError);
    void RenderDoctorOverlay(sakura::core::Renderer& renderer);
    bool HandleDoctorOverlayEvent(const SDL_Event& event);
    void DoExportSakura();
    void DoPublishMarket();
    void OpenProperties();
    void ApplyProperties();
    void CloseProperties();
    void RenderProperties(sakura::core::Renderer& renderer);
    void StartFullPreview(int fromMs);

    // ── 内部方法 ──────────────────────────────────────────────────────────────
    void SetupToolbar();
    void ApplyToolbarLayout(int w, int h);
    bool IsTextInputFocused() const;
    void RunSmartTempoDetection();
    void UpdateToolButtons();       // 刷新工具按钮的选中状态颜色
    void UpdateUndoRedoButtons();   // 刷新撤销/重做按钮状态
    void TogglePlayback();          // 从当前光标播放/暂停
    void DoSave();                  // 保存谱面并显示 Toast
    void SwitchDifficulty(int index);  // 切换到指定难度索引
    void AddNewDifficulty();           // 新建难度（从当前难度复制）
    bool HandleOverviewAxisEvent(const SDL_Event& event);

    // ── 渲染分区 ──────────────────────────────────────────────────────────────
    void RenderToolbar       (sakura::core::Renderer& renderer);
    void RenderMouseArea     (sakura::core::Renderer& renderer);  // 现在由 m_mouseArea.Render 代替，保留占位
    void RenderPropertyPanel (sakura::core::Renderer& renderer);
    void RenderOverviewAxis  (sakura::core::Renderer& renderer);
};

} // namespace sakura::scene
