// scene_editor.cpp — 谱面编辑器场景实现

#include "scene_editor.h"
#include "core/paths.h"
#include "core/theme.h"
#include "ui/visual_style.h"
#include "scene_menu.h"
#include "scene_chart_wizard.h"
#include "scene_game.h"
#include "game/chart_loader.h"
#include "core/resource_manager.h"
#include "audio/audio_manager.h"
#include "audio/tempo_detector.h"
#include "net/api_client.h"
#include "ui/toast.h"
#include "ui/ui_icon.h"
#include "utils/archive.h"
#include "utils/logger.h"
#include "utils/utf8_path.h"

#include <SDL3/SDL.h>
#include <memory>
#include <string>
#include <sstream>
#include <iomanip>
#include <cmath>
#include <algorithm>
#include <filesystem>

namespace sakura::scene
{

namespace
{
class EditPropertiesCommand final : public sakura::editor::EditorCommand {
    sakura::game::ChartData beforeData,afterData;
    sakura::game::ChartInfo beforeInfo,afterInfo;
public:
    EditPropertiesCommand(sakura::editor::EditorCore& core,sakura::game::ChartData data,sakura::game::ChartInfo info)
        :beforeData(core.GetChartData()),afterData(std::move(data)),beforeInfo(core.GetChartInfo()),afterInfo(std::move(info)){}
    void Execute(sakura::editor::EditorCore& core)override{core.GetChartData()=afterData;core.GetChartInfo()=afterInfo;core.ClearSelection();}
    void Undo(sakura::editor::EditorCore& core)override{core.GetChartData()=beforeData;core.GetChartInfo()=beforeInfo;core.ClearSelection();}
    std::string GetDescription()const override{return "编辑属性";}
};
// 底部横向全曲缩略轴 (y = 0.962 .. 0.996)
constexpr float OVERVIEW_X = 0.008f;
constexpr float OVERVIEW_Y = 0.962f;
constexpr float OVERVIEW_W = 0.984f;
constexpr float OVERVIEW_H = 0.034f;

constexpr sakura::core::NormRect ToNormRect(const sakura::ui::LayoutRect& r) noexcept
{
    return { r.x, r.y, r.width, r.height };
}
}

// ── 构造 ──────────────────────────────────────────────────────────────────────

SceneEditor::SceneEditor(SceneManager& mgr,
                         const std::string& folderPath,
                         const std::string& difficultyFile,
                         int difficultyIndex)
    : m_manager(mgr)
    , m_timeline(m_core)
    , m_mouseArea(m_core)
    , m_preview(m_core)
    , m_initFolderPath(folderPath)
    , m_initDiffFile(difficultyFile)
    , m_initDiffIndex(difficultyIndex)
{
}

// ── OnEnter ───────────────────────────────────────────────────────────────────

void SceneEditor::OnEnter()
{
    LOG_INFO("[SceneEditor] 进入编辑器场景");

    auto& rm      = sakura::core::ResourceManager::GetInstance();
    m_fontUI      = rm.GetDefaultFontHandle();
    m_fontSmall   = rm.GetDefaultFontHandle();

    m_ctrlHeld    = false;
    m_shiftHeld   = false;
    m_altHeld     = false;

    if(!m_initFolderPath.empty()) {
        try {
            namespace fs=std::filesystem;
            const auto source=fs::weakly_canonical(sakura::utils::Utf8ToPath(m_initFolderPath));
            const auto builtin=fs::weakly_canonical(sakura::utils::Utf8ToPath("resources/charts"));
            const auto relative=source.lexically_relative(builtin);
            if(!relative.empty() && *relative.begin()!="..") {
                const auto target=sakura::utils::Utf8ToPath(sakura::core::Paths::User("charts"))/source.filename();
                if(!fs::exists(target)) {fs::create_directories(target);fs::copy(source,target,fs::copy_options::recursive);}
                m_initFolderPath=sakura::utils::PathToUtf8(target);
            }
        }catch(const std::exception& e){
            sakura::ui::ToastManager::Instance().Show(std::string("无法创建可编辑副本：")+e.what(),sakura::ui::ToastType::Error);
            m_manager.SwitchScene(std::make_unique<SceneMenu>(m_manager));return;
        }
    }
    // 加载或新建谱面
    if (!m_initFolderPath.empty())
    {
        if (!m_core.LoadChart(m_initFolderPath, m_initDiffFile))
        {
            sakura::ui::ToastManager::Instance().Show("谱面加载失败，请检查文件",sakura::ui::ToastType::Error);
            m_manager.SwitchScene(std::make_unique<SceneMenu>(m_manager));return;
        }
        // 调用方显式给出难度索引时（离线录制），属性面板与试玩使用对应难度
        if (m_initDiffIndex >= 0 && m_initDiffIndex < static_cast<int>(m_core.GetChartInfo().difficulties.size()))
            m_currentDiffIndex = m_initDiffIndex;
    }
    else
    {
        m_manager.SwitchScene(std::make_unique<SceneChartWizard>(m_manager));return;
    }

    // 音频停止（回到编辑器时停止游戏音乐）
    sakura::audio::AudioManager::GetInstance().StopMusic();

    // 初始化时间轴字体
    m_timeline.SetFont(m_fontSmall);
    m_mouseArea.SetFont(m_fontSmall);
    m_preview.SetFont(m_fontSmall);

    ReloadChartWaveform();

    // 初始滚动：让 t=0 在时间轴靠下位置
    m_timeline.CenterOnTime(0);

    *m_alive = true;
    m_publishing = false;
    m_lastToolbarW = 0;
    m_lastToolbarH = 0;
    SetupToolbar();

    // CRITICAL SMOKE-TEST INVARIANT: 保持 m_btnProperties 覆盖 (0.585f, 0.852f)
    m_btnProperties = std::make_unique<sakura::ui::Button>(
        sakura::core::NormRect{ 0.530f, 0.832f, 0.110f, 0.040f }, "编辑属性", m_fontUI, 0.0155f, 0.008f);
    m_btnProperties->SetTextAlign(sakura::core::TextAlign::Center);
    m_btnProperties->SetTextPadding(0.0f);
    m_btnProperties->SetIcon(sakura::ui::IconId::Settings, 0.44f);
    sakura::ui::VisualStyle::ApplyButton(m_btnProperties.get(), sakura::ui::ButtonVariant::Secondary);
    m_btnProperties->SetOnClick([this]() { OpenProperties(); });

    // 右侧检视器 Card 2：Stage V4 演出事件与双语歌词
    m_nextStageEventType = 0;
    m_btnAddStageEvent = std::make_unique<sakura::ui::Button>(
        sakura::core::NormRect{ 0.774f, 0.640f, 0.099f, 0.042f }, "+演出", m_fontUI, 0.0150f, 0.008f);
    m_btnAddStageEvent->SetIcon(sakura::ui::IconId::Sparkle, 0.42f);
    m_btnAddStageEvent->SetTextAlign(sakura::core::TextAlign::Center);
    m_btnAddStageEvent->SetTextPadding(0.0f);
    sakura::ui::VisualStyle::ApplyButton(m_btnAddStageEvent.get(), sakura::ui::ButtonVariant::Secondary);
    m_btnAddStageEvent->SetOnClick([this]()
    {
        static constexpr std::array<const char*, 4> kTypes = {
            "pulse", "petal_burst", "tint", "vignette"
        };
        const int t = std::max(0, m_core.QuantizeTime(m_core.GetCurrentTimeMs()));
        sakura::game::StageEvent ev;
        ev.time      = t;
        ev.duration  = 800;
        ev.type      = kTypes[static_cast<std::size_t>(m_nextStageEventType % 4)];
        ev.intensity = 0.65f;
        ++m_nextStageEventType;
        m_core.AddStageEvent(ev);
        UpdateUndoRedoButtons();
        sakura::ui::ToastManager::Instance().Show(
            "已添加舞台演出: " + ev.type + " (" + std::to_string(t) + " ms)",
            sakura::ui::ToastType::Success);
    });

    m_btnAddLyric = std::make_unique<sakura::ui::Button>(
        sakura::core::NormRect{ 0.881f, 0.640f, 0.099f, 0.042f }, "+歌词", m_fontUI, 0.0150f, 0.008f);
    m_btnAddLyric->SetIcon(sakura::ui::IconId::MusicNote, 0.42f);
    m_btnAddLyric->SetTextAlign(sakura::core::TextAlign::Center);
    m_btnAddLyric->SetTextPadding(0.0f);
    sakura::ui::VisualStyle::ApplyButton(m_btnAddLyric.get(), sakura::ui::ButtonVariant::Secondary);
    m_btnAddLyric->SetOnClick([this]()
    {
        const int t = std::max(0, m_core.QuantizeTime(m_core.GetCurrentTimeMs()));
        sakura::game::LyricLine line;
        line.time    = t;
        line.endTime = t + 3000;
        line.text    = "樱花随节拍飘落";
        line.subText = "Petals fall with the rhythm";
        m_core.AddLyricLine(line);
        UpdateUndoRedoButtons();
        sakura::ui::ToastManager::Instance().Show(
            "已添加双语歌词 (" + std::to_string(t) + " ms)",
            sakura::ui::ToastType::Success);
    });

    // 右侧检视器 Card 3：选区批处理快捷按钮
    auto makeBatchBtn = [this](sakura::core::NormRect rect,
                               const char* label,
                               sakura::ui::ButtonVariant variant,
                               sakura::ui::IconId icon,
                               std::function<void()> cb)
    {
        auto btn = std::make_unique<sakura::ui::Button>(rect, label, m_fontUI, 0.0148f, 0.008f);
        if (icon != sakura::ui::IconId::None)
            btn->SetIcon(icon, 0.40f);
        btn->SetTextAlign(sakura::core::TextAlign::Center);
        btn->SetTextPadding(0.0f);
        sakura::ui::VisualStyle::ApplyButton(btn.get(), variant);
        btn->SetOnClick(std::move(cb));
        return btn;
    };

    m_btnBatchMirrorH = makeBatchBtn(
        { 0.774f, 0.784f, 0.099f, 0.044f }, "水平镜像", sakura::ui::ButtonVariant::Secondary, sakura::ui::IconId::None,
        [this]()
        {
            if (m_core.MirrorSelectionHorizontal())
            {
                UpdateUndoRedoButtons();
                RefreshPlayabilityDoctor(false);
                sakura::ui::ToastManager::Instance().Show("已完成选区双区水平镜像", sakura::ui::ToastType::Success);
            }
            else
            {
                sakura::ui::ToastManager::Instance().Show("请先框选或点选音符后再执行水平镜像", sakura::ui::ToastType::Info);
            }
        });

    m_btnBatchMirrorV = makeBatchBtn(
        { 0.881f, 0.784f, 0.099f, 0.044f }, "垂直镜像", sakura::ui::ButtonVariant::Secondary, sakura::ui::IconId::None,
        [this]()
        {
            if (m_core.MirrorSelectionVertical())
            {
                UpdateUndoRedoButtons();
                RefreshPlayabilityDoctor(false);
                sakura::ui::ToastManager::Instance().Show("已完成选区鼠标垂直镜像", sakura::ui::ToastType::Success);
            }
            else
            {
                sakura::ui::ToastManager::Instance().Show("请先框选或点选鼠标音符后再执行垂直镜像", sakura::ui::ToastType::Info);
            }
        });

    m_btnBatchHalf = makeBatchBtn(
        { 0.774f, 0.836f, 0.099f, 0.044f }, "0.5x 加密", sakura::ui::ButtonVariant::Secondary, sakura::ui::IconId::None,
        [this]()
        {
            if (m_core.ScaleSelectionTime(0.5f))
            {
                UpdateUndoRedoButtons();
                RefreshPlayabilityDoctor(false);
                sakura::ui::ToastManager::Instance().Show("已将选区时间加密缩放 0.5x", sakura::ui::ToastType::Success);
            }
            else
            {
                sakura::ui::ToastManager::Instance().Show("请先框选多个音符后再执行 0.5x 缩放", sakura::ui::ToastType::Info);
            }
        });

    m_btnBatchDouble = makeBatchBtn(
        { 0.881f, 0.836f, 0.099f, 0.044f }, "2.0x 舒展", sakura::ui::ButtonVariant::Secondary, sakura::ui::IconId::None,
        [this]()
        {
            if (m_core.ScaleSelectionTime(2.0f))
            {
                UpdateUndoRedoButtons();
                RefreshPlayabilityDoctor(false);
                sakura::ui::ToastManager::Instance().Show("已将选区时间舒展缩放 2.0x", sakura::ui::ToastType::Success);
            }
            else
            {
                sakura::ui::ToastManager::Instance().Show("请先框选多个音符后再执行 2.0x 缩放", sakura::ui::ToastType::Info);
            }
        });

    m_btnBatchLink = makeBatchBtn(
        { 0.774f, 0.888f, 0.206f, 0.046f }, "绑定双区同押 (LINK)", sakura::ui::ButtonVariant::Accent, sakura::ui::IconId::Sparkle,
        [this]()
        {
            if (m_core.BindSelectionLinkChord())
            {
                UpdateUndoRedoButtons();
                RefreshPlayabilityDoctor(false);
                sakura::ui::ToastManager::Instance().Show("已更新所选双区音符同押联动", sakura::ui::ToastType::Success);
            }
            else
            {
                sakura::ui::ToastManager::Instance().Show("请同时框选相近时间的键鼠音符后再绑定同押", sakura::ui::ToastType::Info);
            }
        });

    // 可玩性诊断医官筛选按钮（全部 / 错误 / 警告）与关闭按钮
    const std::array<const char*, 3> filterLabels = { "全部", "错误", "警告" };
    const std::array<sakura::ui::IconId, 3> filterIcons = {
        sakura::ui::IconId::Filter,
        sakura::ui::IconId::Close,
        sakura::ui::IconId::Warning
    };
    for (int f = 0; f < 3; ++f)
    {
        m_btnDoctorFilters[static_cast<std::size_t>(f)] = std::make_unique<sakura::ui::Button>(
            sakura::core::NormRect{ 0.290f + static_cast<float>(f) * 0.144f, 0.204f, 0.132f, 0.036f },
            filterLabels[static_cast<std::size_t>(f)], m_fontSmall, 0.0150f, 0.008f);
        auto& fb = m_btnDoctorFilters[static_cast<std::size_t>(f)];
        fb->SetIcon(filterIcons[static_cast<std::size_t>(f)], 0.42f);
        fb->SetTextAlign(sakura::core::TextAlign::Center);
        fb->SetTextPadding(0.0f);
        sakura::ui::VisualStyle::ApplyButton(fb.get(), sakura::ui::ButtonVariant::Secondary);
        fb->SetOnClick([this, f]()
        {
            m_doctorFilter = f;
            m_doctorScrollOffset = 0;
            UpdateDoctorFilterButtons();
        });
    }

    m_btnDoctorClose = std::make_unique<sakura::ui::Button>(
        sakura::core::NormRect{ 0.42f, 0.768f, 0.16f, 0.046f },
        "关闭诊断面板", m_fontUI, 0.019f, 0.009f);
    m_btnDoctorClose->SetTextAlign(sakura::core::TextAlign::Center);
    sakura::ui::VisualStyle::ApplyButton(m_btnDoctorClose.get(), sakura::ui::ButtonVariant::Secondary);
    m_btnDoctorClose->SetOnClick([this]() { m_showDoctorOverlay = false; });

    m_doctorFilter = 0;
    m_showDoctorOverlay = false;
    RefreshPlayabilityDoctor(true);
    UpdateToolButtons();
    UpdateUndoRedoButtons();
}

// ── OnExit ────────────────────────────────────────────────────────────────────

void SceneEditor::OnExit()
{
    *m_alive = false;
    LOG_INFO("[SceneEditor] 退出编辑器场景");
    m_core.StopPlayback();
}

// ── SetupToolbar & ApplyToolbarLayout ─────────────────────────────────────────

void SceneEditor::SetupToolbar()
{
    auto initBtn = [this](const char* text,
                          sakura::ui::IconId icon,
                          float iconRatio,
                          sakura::ui::ButtonVariant variant,
                          std::function<void()> onClick)
    {
        constexpr sakura::core::NormRect kPlaceholder{ 0.0f, 0.005f, 0.06f, 0.038f };
        constexpr float kFont  = 0.0145f;
        constexpr float kRadii = 0.007f;
        auto btn = std::make_unique<sakura::ui::Button>(kPlaceholder, text, m_fontUI, kFont, kRadii);
        if (icon != sakura::ui::IconId::None)
            btn->SetIcon(icon, iconRatio);
        btn->SetTextAlign(sakura::core::TextAlign::Center);
        btn->SetTextPadding(0.0f);
        sakura::ui::VisualStyle::ApplyButton(btn.get(), variant);
        btn->SetOnClick(std::move(onClick));
        return btn;
    };

    // Row 1: 返回 · 谱面胶囊 · 难度切换/新建 · 属性 · 保存 · 导出 · 发布工坊
    m_btnBack = initBtn("返回", sakura::ui::IconId::Back, 0.42f, sakura::ui::ButtonVariant::Secondary,
        [this]() { RequestExit(); });

    m_btnDiffPrev = initBtn("", sakura::ui::IconId::ChevronLeft, 0.44f, sakura::ui::ButtonVariant::Secondary,
        [this]()
        {
            const int cnt = static_cast<int>(m_core.GetChartInfo().difficulties.size());
            if (cnt > 1)
                SwitchDifficulty((m_currentDiffIndex + cnt - 1) % cnt);
        });

    m_btnDiffNext = initBtn("", sakura::ui::IconId::ChevronRight, 0.44f, sakura::ui::ButtonVariant::Secondary,
        [this]()
        {
            const int cnt = static_cast<int>(m_core.GetChartInfo().difficulties.size());
            if (cnt > 1)
                SwitchDifficulty((m_currentDiffIndex + 1) % cnt);
        });

    m_btnDiffAdd = initBtn("+难度", sakura::ui::IconId::None, 0.42f, sakura::ui::ButtonVariant::Accent,
        [this]() { AddNewDifficulty(); });

    m_btnHeaderProps = initBtn("属性", sakura::ui::IconId::Settings, 0.42f, sakura::ui::ButtonVariant::Secondary,
        [this]() { OpenProperties(); });

    m_btnSave = initBtn("保存", sakura::ui::IconId::Check, 0.42f, sakura::ui::ButtonVariant::Accent,
        [this]() { DoSave(); });

    m_btnExport = initBtn("导出", sakura::ui::IconId::Download, 0.42f, sakura::ui::ButtonVariant::Secondary,
        [this]() { DoExportSakura(); });

    m_btnPublish = initBtn("发布工坊", sakura::ui::IconId::Upload, 0.40f, sakura::ui::ButtonVariant::Primary,
        [this]() { DoPublishMarket(); });

    // Row 2: 播放 · 试玩 · 撤销 · 重做 · 1-4 工具分段 · BPM胶囊 · 拍分调节 · 可玩性医官
    m_btnPlay = initBtn("播放", sakura::ui::IconId::Play, 0.42f, sakura::ui::ButtonVariant::Primary,
        [this]() { TogglePlayback(); });

    m_btnPreview = initBtn("试玩", sakura::ui::IconId::Sparkle, 0.42f, sakura::ui::ButtonVariant::Accent,
        [this]()
        {
            StartFullPreview(std::max(0, m_core.GetCurrentTimeMs() - 2000));
        });

    m_btnUndo = initBtn("撤销", sakura::ui::IconId::Replay, 0.42f, sakura::ui::ButtonVariant::Secondary,
        [this]()
        {
            m_core.Undo();
            UpdateUndoRedoButtons();
            sakura::ui::ToastManager::Instance().Show(
                "撤销: " + (m_core.CanRedo() ? m_core.GetRedoDescription() : ""),
                sakura::ui::ToastType::Info);
        });

    m_btnRedo = initBtn("重做", sakura::ui::IconId::Forward, 0.42f, sakura::ui::ButtonVariant::Secondary,
        [this]()
        {
            m_core.Redo();
            UpdateUndoRedoButtons();
            sakura::ui::ToastManager::Instance().Show(
                "重做: " + (m_core.CanUndo() ? m_core.GetUndoDescription() : ""),
                sakura::ui::ToastType::Info);
        });

    const char* toolLabels[TOOL_COUNT] = { "1 Tap", "2 Hold", "3 Circle", "4 Slider" };
    for (int i = 0; i < TOOL_COUNT; ++i)
    {
        const int toolIdx = i;
        m_toolBtns[i] = initBtn(toolLabels[i], sakura::ui::IconId::None, 0.42f, sakura::ui::ButtonVariant::Secondary,
            [this, toolIdx]()
            {
                if (m_core.HasWipSlider())
                    m_core.CancelSlider();
                m_core.SetNoteTool(static_cast<sakura::editor::NoteToolType>(toolIdx));
                UpdateToolButtons();
            });
    }

    m_btnDetectTempo = initBtn("智能测速", sakura::ui::IconId::None, 0.42f, sakura::ui::ButtonVariant::Accent,
        [this]() { RunSmartTempoDetection(); });

    m_btnSnapDec = initBtn("", sakura::ui::IconId::ChevronDown, 0.44f, sakura::ui::ButtonVariant::Secondary,
        [this]()
        {
            const int cur = m_core.GetBeatSnap();
            const int vals[] = { 1, 2, 4, 8, 16 };
            for (int k = static_cast<int>(std::size(vals)) - 1; k >= 0; --k)
            {
                if (vals[k] < cur) { m_core.SetBeatSnap(vals[k]); break; }
            }
        });

    m_btnSnapInc = initBtn("", sakura::ui::IconId::ChevronUp, 0.44f, sakura::ui::ButtonVariant::Secondary,
        [this]()
        {
            const int cur = m_core.GetBeatSnap();
            const int vals[] = { 1, 2, 4, 8, 16 };
            for (int v : vals)
            {
                if (v > cur) { m_core.SetBeatSnap(v); break; }
            }
        });

    m_btnDoctor = initBtn("0错 · 0警", sakura::ui::IconId::Doctor, 0.42f, sakura::ui::ButtonVariant::Secondary,
        [this]()
        {
            RefreshPlayabilityDoctor(true);
            m_doctorScrollOffset = 0;
            m_showDoctorOverlay  = !m_showDoctorOverlay;
        });

    int initW = 1920;
    int initH = 1080;
    int winCount = 0;
    if (SDL_Window** wins = SDL_GetWindows(&winCount))
    {
        if (winCount > 0 && wins[0] != nullptr)
            SDL_GetWindowSizeInPixels(wins[0], &initW, &initH);
        SDL_free(wins);
    }
    ApplyToolbarLayout(initW, initH);
}

void SceneEditor::ApplyToolbarLayout(int w, int h)
{
    const int safeW = std::max(1, w);
    const int safeH = std::max(1, h);
    m_toolbarLayout = sakura::ui::ComputeEditorToolbarLayout(safeW, safeH);
    m_lastToolbarW  = safeW;
    m_lastToolbarH  = safeH;

    const float aspect = static_cast<float>(safeW) / static_cast<float>(safeH);
    constexpr float kRefAspect = 16.0f / 9.0f;
    const float widthScale = std::clamp(kRefAspect / aspect, 0.72f, 1.25f);
    const std::array<sakura::ui::ToolbarSlotSpec, 14> row2Specs{{
        {  0, sakura::ui::ToolbarAnchor::Left,   0.072f * widthScale, 0.052f,              0.7f },
        {  1, sakura::ui::ToolbarAnchor::Left,   0.074f * widthScale, 0.054f,              0.7f },
        {  2, sakura::ui::ToolbarAnchor::Left,   0.064f * widthScale, 0.048f,              0.8f },
        {  3, sakura::ui::ToolbarAnchor::Left,   0.064f * widthScale, 0.048f,              0.8f },
        {  4, sakura::ui::ToolbarAnchor::Center, 0.062f * widthScale, 0.046f,              0.8f },
        {  5, sakura::ui::ToolbarAnchor::Center, 0.062f * widthScale, 0.046f,              0.8f },
        {  6, sakura::ui::ToolbarAnchor::Center, 0.062f * widthScale, 0.046f,              0.8f },
        {  7, sakura::ui::ToolbarAnchor::Center, 0.062f * widthScale, 0.046f,              0.8f },
        {  8, sakura::ui::ToolbarAnchor::Right,  0.080f * widthScale, 0.058f,              1.0f },
        {  9, sakura::ui::ToolbarAnchor::Right,  0.078f * widthScale, 0.058f,              0.9f },
        { 10, sakura::ui::ToolbarAnchor::Right,  0.025f * widthScale, 0.021f * widthScale, 0.0f },
        { 11, sakura::ui::ToolbarAnchor::Right,  0.050f * widthScale, 0.038f,              0.6f },
        { 12, sakura::ui::ToolbarAnchor::Right,  0.025f * widthScale, 0.021f * widthScale, 0.0f },
        { 13, sakura::ui::ToolbarAnchor::Right,  0.114f * widthScale, 0.082f,              1.3f }
    }};
    sakura::ui::LayoutRect detectTempoSlot{};
    const auto row2 = sakura::ui::SolveHorizontalToolbar(m_toolbarLayout.row2Rect, row2Specs, 0.0045f, 0.008f);
    if (row2.size() == row2Specs.size())
    {
        m_toolbarLayout.btnPlay     = row2[0];
        m_toolbarLayout.btnPreview  = row2[1];
        m_toolbarLayout.btnUndo     = row2[2];
        m_toolbarLayout.btnRedo     = row2[3];
        m_toolbarLayout.toolBtns[0] = row2[4];
        m_toolbarLayout.toolBtns[1] = row2[5];
        m_toolbarLayout.toolBtns[2] = row2[6];
        m_toolbarLayout.toolBtns[3] = row2[7];
        m_toolbarLayout.bpmBadge    = row2[8];
        detectTempoSlot             = row2[9];
        m_toolbarLayout.btnSnapDec  = row2[10];
        m_toolbarLayout.snapBadge   = row2[11];
        m_toolbarLayout.btnSnapInc  = row2[12];
        m_toolbarLayout.btnDoctor   = row2[13];
    }

    auto bindSlot = [](std::unique_ptr<sakura::ui::Button>& btn, const sakura::ui::LayoutRect& slot)
    {
        if (!btn || slot.IsEmpty()) return;
        btn->SetBounds(ToNormRect(slot));
        btn->SetFontSize(std::clamp(slot.height * 0.38f, 0.0120f, 0.0150f));
        btn->SetCornerRadius(std::clamp(slot.height * 0.20f, 0.005f, 0.008f));
    };

    bindSlot(m_btnBack,        m_toolbarLayout.btnBack);
    bindSlot(m_btnDiffPrev,    m_toolbarLayout.btnDiffPrev);
    bindSlot(m_btnDiffNext,    m_toolbarLayout.btnDiffNext);
    bindSlot(m_btnDiffAdd,     m_toolbarLayout.btnDiffAdd);
    bindSlot(m_btnHeaderProps, m_toolbarLayout.btnHeaderProps);
    bindSlot(m_btnSave,        m_toolbarLayout.btnSave);
    bindSlot(m_btnExport,      m_toolbarLayout.btnExport);
    bindSlot(m_btnPublish,     m_toolbarLayout.btnPublish);

    bindSlot(m_btnPlay,        m_toolbarLayout.btnPlay);
    bindSlot(m_btnPreview,     m_toolbarLayout.btnPreview);
    bindSlot(m_btnUndo,        m_toolbarLayout.btnUndo);
    bindSlot(m_btnRedo,        m_toolbarLayout.btnRedo);
    for (int i = 0; i < TOOL_COUNT; ++i)
        bindSlot(m_toolBtns[static_cast<std::size_t>(i)], m_toolbarLayout.toolBtns[static_cast<std::size_t>(i)]);
    bindSlot(m_btnDetectTempo, detectTempoSlot);
    bindSlot(m_btnSnapDec,     m_toolbarLayout.btnSnapDec);
    bindSlot(m_btnSnapInc,     m_toolbarLayout.btnSnapInc);
    bindSlot(m_btnDoctor,      m_toolbarLayout.btnDoctor);
}

bool SceneEditor::IsTextInputFocused() const
{
    if (m_propertyEditing)
        return true;
    return std::any_of(m_propertyInputs.begin(), m_propertyInputs.end(),
        [](const std::unique_ptr<sakura::ui::TextInput>& input) {
            return input != nullptr && input->IsFocused();
        });
}

void SceneEditor::RunSmartTempoDetection()
{
    const auto& info = m_core.GetChartInfo();
    if (info.folderPath.empty() || info.musicFile.empty())
    {
        sakura::ui::ToastManager::Instance().Show(
            "当前谱面未配置音频文件，无法执行智能测速",
            sakura::ui::ToastType::Warning);
        return;
    }

    const std::filesystem::path audioPath =
        sakura::utils::Utf8ToPath(info.folderPath) / sakura::utils::Utf8ToPath(info.musicFile);
    const auto result = sakura::audio::TempoDetector::AnalyzeAudioFile(audioPath);
    if (!result.ok)
    {
        sakura::ui::ToastManager::Instance().Show(
            "智能测速失败: " + (result.error.empty() ? std::string("无法解析音频节拍") : result.error),
            sakura::ui::ToastType::Warning);
        return;
    }

    const sakura::audio::TempoCandidate top = result.candidates.empty()
        ? sakura::audio::TempoCandidate{ result.bpm, result.offsetMs, result.confidence }
        : result.candidates.front();

    const bool changed = m_core.ApplyDetectedTempoWithUndo(top.bpm, top.offsetMs);
    UpdateUndoRedoButtons();
    RefreshPlayabilityDoctor(false);

    std::ostringstream ss;
    ss << (changed ? "智能测速已应用: BPM " : "智能测速与当前一致: BPM ");
    if (std::abs(top.bpm - std::round(top.bpm)) < 0.05f)
        ss << static_cast<int>(std::round(top.bpm));
    else
        ss << std::fixed << std::setprecision(1) << top.bpm;
    ss << " · Offset " << (top.offsetMs >= 0 ? "+" : "") << top.offsetMs << "ms";
    if (changed)
        ss << "（Ctrl+Z 可撤销）";

    sakura::ui::ToastManager::Instance().Show(
        ss.str(),
        changed ? sakura::ui::ToastType::Success : sakura::ui::ToastType::Info);
}

// ── UpdateToolButtons ─────────────────────────────────────────────────────────

void SceneEditor::UpdateToolButtons()
{
    int current = static_cast<int>(m_core.GetNoteTool());
    for (int i = 0; i < TOOL_COUNT; ++i)
    {
        if (!m_toolBtns[i]) continue;
        sakura::ui::ButtonColors c;
        if (i == current)
        {
            c = sakura::ui::VisualStyle::ButtonColorsFor(sakura::ui::ButtonVariant::Primary);
        }
        else
        {
            c = sakura::ui::VisualStyle::ButtonColorsFor(sakura::ui::ButtonVariant::Secondary);
        }
        m_toolBtns[i]->SetColors(c);
    }
}

// ── UpdateUndoRedoButtons ─────────────────────────────────────────────────────
void SceneEditor::UpdateUndoRedoButtons()
{
    const auto& palette = sakura::core::Theme::GetInstance().Colors();
    if (m_btnUndo)
    {
        sakura::ui::ButtonColors c = sakura::ui::VisualStyle::ButtonColorsFor(sakura::ui::ButtonVariant::Secondary);
        if (!m_core.CanUndo())
        {
            c.normal  = { 16, 18, 32, 110 };
            c.hover   = { 20, 22, 38, 120 };
            c.pressed = { 14, 16, 28, 110 };
            c.border  = { 90, 95, 130, 55 };
            c.text    = palette.textMuted;
        }
        m_btnUndo->SetColors(c);
        m_btnUndo->SetText("撤销");
    }

    if (m_btnRedo)
    {
        sakura::ui::ButtonColors c = sakura::ui::VisualStyle::ButtonColorsFor(sakura::ui::ButtonVariant::Secondary);
        if (!m_core.CanRedo())
        {
            c.normal  = { 16, 18, 32, 110 };
            c.hover   = { 20, 22, 38, 120 };
            c.pressed = { 14, 16, 28, 110 };
            c.border  = { 90, 95, 130, 55 };
            c.text    = palette.textMuted;
        }
        m_btnRedo->SetColors(c);
        m_btnRedo->SetText("重做");
    }
}

// ── TogglePlayback ───────────────────────────────────────────────────────────

void SceneEditor::TogglePlayback()
{
    if (!m_core.IsPlaying())
    {
        const auto& info = m_core.GetChartInfo();
        if (!info.musicFile.empty() && !info.folderPath.empty())
        {
            auto& audio = sakura::audio::AudioManager::GetInstance();
            if (!audio.IsPlaying() && !audio.IsPaused())
            {
                std::string path = info.folderPath + "/" + info.musicFile;
                audio.PlayMusic(path, 0);
            }
        }
    }

    m_core.TogglePlayback();

    if (m_btnPlay)
    {
        m_btnPlay->SetText(m_core.IsPlaying() ? "暂停" : "播放");
        m_btnPlay->SetIcon(m_core.IsPlaying() ? sakura::ui::IconId::Pause : sakura::ui::IconId::Play, 0.42f);
    }
}

// ── DoSave ────────────────────────────────────────────────────────────────────

void SceneEditor::DoSave()
{
    bool ok = m_core.SaveChart();
    if (ok)
    {
        sakura::ui::ToastManager::Instance().Show(
            "谱面已保存", sakura::ui::ToastType::Success);
    }
    else
    {
        sakura::ui::ToastManager::Instance().Show(
            "保存失败，请检查路径", sakura::ui::ToastType::Error);
    }
}

void SceneEditor::ReloadChartWaveform()
{
    m_waveformCache.Clear();
    const auto& info = m_core.GetChartInfo();
    if (!info.musicFile.empty() && !info.folderPath.empty())
    {
        const std::string musicPath = info.folderPath + "/" + info.musicFile;
        (void)m_waveformCache.LoadFromAudioFile(musicPath);
        m_timeline.LoadWaveform(musicPath);
    }
    m_timeline.SetWaveformCache(&m_waveformCache);
}

void SceneEditor::RefreshPlayabilityDoctor(bool force)
{
    const int undoCnt = m_core.GetUndoCount();
    const int redoCnt = m_core.GetRedoCount();
    const std::size_t noteSum = m_core.GetChartData().keyboardNotes.size()
                              + m_core.GetChartData().mouseNotes.size();
    if (!force && undoCnt == m_lastDoctorUndoCount &&
        redoCnt == m_lastDoctorRedoCount && noteSum == m_lastDoctorNoteSum)
    {
        return;
    }
    m_lastDoctorUndoCount = undoCnt;
    m_lastDoctorRedoCount = redoCnt;
    m_lastDoctorNoteSum   = noteSum;
    m_doctorIssues        = m_core.DiagnosePlayability();

    if (m_btnDoctor)
    {
        int errCount  = 0;
        int warnCount = 0;
        for (const auto& iss : m_doctorIssues)
        {
            if (iss.severity == sakura::editor::IssueSeverity::Error) ++errCount;
            else if (iss.severity == sakura::editor::IssueSeverity::Warning) ++warnCount;
        }
        m_btnDoctor->SetText(std::to_string(errCount) + "错 · " + std::to_string(warnCount) + "警");

        sakura::ui::ButtonColors c = sakura::ui::VisualStyle::ButtonColorsFor(sakura::ui::ButtonVariant::Secondary);
        if (errCount > 0)
        {
            c = sakura::ui::VisualStyle::ButtonColorsFor(sakura::ui::ButtonVariant::Danger);
            c.normal  = { 72, 22, 38, 232 };
            c.hover   = { 96, 30, 50, 244 };
            c.pressed = { 54, 16, 30, 248 };
            c.border  = { 255, 114, 138, 228 };
            c.text    = { 255, 224, 232, 255 };
        }
        else if (warnCount > 0)
        {
            c = sakura::ui::VisualStyle::ButtonColorsFor(sakura::ui::ButtonVariant::Accent);
            c.normal  = { 64, 46, 20, 232 };
            c.hover   = { 86, 62, 28, 244 };
            c.pressed = { 48, 34, 16, 248 };
            c.border  = { 250, 208, 116, 228 };
            c.text    = { 255, 240, 192, 255 };
        }
        else
        {
            c.normal  = { 18, 54, 44, 228 };
            c.hover   = { 26, 74, 60, 242 };
            c.pressed = { 14, 40, 34, 246 };
            c.border  = { 118, 238, 186, 220 };
            c.text    = { 186, 252, 222, 255 };
        }
        m_btnDoctor->SetColors(c);
    }
    UpdateDoctorFilterButtons();
}

void SceneEditor::UpdateDoctorFilterButtons()
{
    int errCount  = 0;
    int warnCount = 0;
    for (const auto& iss : m_doctorIssues)
    {
        if (iss.severity == sakura::editor::IssueSeverity::Error) ++errCount;
        else if (iss.severity == sakura::editor::IssueSeverity::Warning) ++warnCount;
    }
    const std::array<std::string, 3> labels = {
        "全部 (" + std::to_string(m_doctorIssues.size()) + ")",
        "错误 (" + std::to_string(errCount) + ")",
        "警告 (" + std::to_string(warnCount) + ")"
    };
    const std::array<sakura::ui::ButtonVariant, 3> activeVariants = {
        sakura::ui::ButtonVariant::Primary,
        sakura::ui::ButtonVariant::Danger,
        sakura::ui::ButtonVariant::Accent
    };
    for (int f = 0; f < 3; ++f)
    {
        auto& btn = m_btnDoctorFilters[static_cast<std::size_t>(f)];
        if (!btn) continue;
        btn->SetText(labels[static_cast<std::size_t>(f)]);
        sakura::ui::VisualStyle::ApplyButton(
            btn.get(),
            (m_doctorFilter == f) ? activeVariants[static_cast<std::size_t>(f)]
                                  : sakura::ui::ButtonVariant::Secondary);
    }
}

std::vector<const sakura::editor::PlayabilityIssue*> SceneEditor::GetFilteredDoctorIssues() const
{
    std::vector<const sakura::editor::PlayabilityIssue*> out;
    out.reserve(m_doctorIssues.size());
    for (const auto& iss : m_doctorIssues)
    {
        if (m_doctorFilter == 1 && iss.severity != sakura::editor::IssueSeverity::Error)
            continue;
        if (m_doctorFilter == 2 && iss.severity != sakura::editor::IssueSeverity::Warning)
            continue;
        out.push_back(&iss);
    }
    return out;
}

bool SceneEditor::SyncDifficultyMetadataAndValidate(bool openDoctorOnError)
{
    auto& info = m_core.GetChartInfo();
    const auto& activeData = m_core.GetChartData();
    if (m_currentDiffIndex >= 0 && m_currentDiffIndex < static_cast<int>(info.difficulties.size()))
    {
        auto& d = info.difficulties[m_currentDiffIndex];
        d.noteCount      = static_cast<int>(activeData.keyboardNotes.size());
        d.mouseNoteCount = static_cast<int>(activeData.mouseNotes.size());
        int holds = 0, thumbs = 0, syn = 0;
        for (const auto& kn : activeData.keyboardNotes)
        {
            if (kn.type == sakura::game::NoteType::Hold) ++holds;
            if (kn.lane == 4) ++thumbs;
            if (kn.linkId > 0) ++syn;
        }
        for (const auto& mn : activeData.mouseNotes)
        {
            if (mn.linkId > 0 || mn.requireLane >= 0) ++syn;
        }
        d.holdCount    = holds;
        d.thumbCount   = thumbs;
        d.synergyCount = syn;
    }
    if (!m_core.SaveChart())
    {
        sakura::ui::ToastManager::Instance().Show("保存谱面文件失败", sakura::ui::ToastType::Error);
        return false;
    }
    RefreshPlayabilityDoctor(true);
    const bool hasDoctorErr = std::any_of(m_doctorIssues.begin(), m_doctorIssues.end(),
        [](const sakura::editor::PlayabilityIssue& i) { return i.severity == sakura::editor::IssueSeverity::Error; });
    if (hasDoctorErr)
    {
        if (openDoctorOnError)
        {
            m_doctorScrollOffset = 0;
            m_showDoctorOverlay  = true;
        }
        sakura::ui::ToastManager::Instance().Show(
            "体检发现结构性错误，请在诊断面板点击定位并修复后再打包发布",
            sakura::ui::ToastType::Warning, 4.2f);
        return false;
    }
    return true;
}

void SceneEditor::DoExportSakura()
{
    if (!SyncDifficultyMetadataAndValidate(true))
        return;
    const auto& info = m_core.GetChartInfo();
    std::string safeId = info.id.empty() ? "chart" : info.id;
    for (char& c : safeId)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_')) c = '_';
    const auto outPath = sakura::utils::Utf8ToPath(sakura::core::Paths::User("exports")) / sakura::utils::Utf8ToPath(safeId + ".sakura");
    if (sakura::utils::CreateZipArchive(sakura::utils::Utf8ToPath(m_core.GetFolderPath()), outPath))
        sakura::ui::ToastManager::Instance().Show("已通过体检并导出：" + sakura::utils::PathToUtf8(outPath.filename()), sakura::ui::ToastType::Success, 4.5f);
    else
        sakura::ui::ToastManager::Instance().Show(".sakura 谱面包导出失败", sakura::ui::ToastType::Error);
}

void SceneEditor::DoPublishMarket()
{
    if (m_publishing) return;
    auto& api = sakura::net::APIClient::GetInstance();
    if (!api.IsAuthenticated())
    {
        sakura::ui::ToastManager::Instance().Show("请先在主菜单右上角登录在线账号后再发布至市场", sakura::ui::ToastType::Info, 3.8f);
        return;
    }
    if (!SyncDifficultyMetadataAndValidate(true))
        return;

    sakura::game::ChartLoader loader;
    const auto& info = m_core.GetChartInfo();
    std::size_t totalNotes = 0;
    for (const auto& diff : info.difficulties)
    {
        const auto data = loader.LoadChartData(info.folderPath + "/" + diff.chartFile);
        if (!data || !loader.ValidateChartData(*data))
        {
            sakura::ui::ToastManager::Instance().Show("谱面数据未通过合法性校验：" + diff.name, sakura::ui::ToastType::Warning, 4.0f);
            return;
        }
        const auto diffIssues = sakura::editor::DiagnoseChartPlayability(*data, info);
        if (std::any_of(diffIssues.begin(), diffIssues.end(),
                [](const sakura::editor::PlayabilityIssue& i) { return i.severity == sakura::editor::IssueSeverity::Error; }))
        {
            sakura::ui::ToastManager::Instance().Show("难度「" + diff.name + "」存在可玩性体检错误，请先修复", sakura::ui::ToastType::Warning, 4.2f);
            return;
        }
        totalNotes += data->keyboardNotes.size() + data->mouseNotes.size();
    }
    if (totalNotes == 0)
    {
        sakura::ui::ToastManager::Instance().Show("请至少放置 1 个有效音符后再发布至市场", sakura::ui::ToastType::Info, 3.5f);
        return;
    }

    std::string safeId = info.id.empty() ? "chart" : info.id;
    for (char& c : safeId)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_')) c = '_';
    const auto outPath = sakura::utils::Utf8ToPath(sakura::core::Paths::User("exports")) / sakura::utils::Utf8ToPath(safeId + ".sakura");
    if (!sakura::utils::CreateZipArchive(sakura::utils::Utf8ToPath(m_core.GetFolderPath()), outPath))
    {
        sakura::ui::ToastManager::Instance().Show("打包 .sakura 失败，无法上传", sakura::ui::ToastType::Error);
        return;
    }

    m_publishing = true;
    if (m_btnPublish) m_btnPublish->SetEnabled(false);
    sakura::ui::ToastManager::Instance().Show("正在打包并上传谱面至在线市场...", sakura::ui::ToastType::Info, 2.5f);

    auto alive = m_alive;
    api.PublishChartPackageAsync(sakura::utils::PathToUtf8(outPath), info.source, [this, alive](sakura::net::MarketPublishResult res)
    {
        if (!*alive) return;
        m_publishing = false;
        if (m_btnPublish) m_btnPublish->SetEnabled(true);
        if (res.ok)
        {
            sakura::ui::ToastManager::Instance().Show(
                "已发布至在线工坊：" + res.chart.title + " [#" + res.chart.id + "]",
                sakura::ui::ToastType::Success, 4.5f);
        }
        else
        {
            sakura::ui::ToastManager::Instance().Show("市场发布失败：" + res.error, sakura::ui::ToastType::Error, 4.5f);
        }
    });
}

// ── SwitchDifficulty ──────────────────────────────────────────────────────────

void SceneEditor::SwitchDifficulty(int index)
{
    const auto& diffs = m_core.GetChartInfo().difficulties;
    if (diffs.empty() || index < 0 || index >= static_cast<int>(diffs.size())) return;
    if (index == m_currentDiffIndex) return;

    // 先保存当前难度
    if (m_core.IsDirty()) { DoSave(); if(m_core.IsDirty()) return; }

    m_currentDiffIndex = index;
    const std::string& folderPath = m_core.GetFolderPath();
    const std::string& diffFile   = diffs[index].chartFile;

    if (!m_core.LoadChart(folderPath, diffFile))
    {
        sakura::ui::ToastManager::Instance().Show(
            "难度加载失败: " + diffFile, sakura::ui::ToastType::Error);
        return;
    }

    ReloadChartWaveform();
    RefreshPlayabilityDoctor(true);
    m_timeline.CenterOnTime(0);
    sakura::ui::ToastManager::Instance().Show(
        "已切换到难度: " + diffs[index].name, sakura::ui::ToastType::Info);
}

// ── AddNewDifficulty ──────────────────────────────────────────────────────────

void SceneEditor::AddNewDifficulty()
{
    auto& info = m_core.GetChartInfo();
    int newIdx = static_cast<int>(info.difficulties.size());

    // 新难度名
    std::string newName  = "Hard";
    if (newIdx == 1)      newName = "Hard";
    else if (newIdx == 2) newName = "Expert";
    else if (newIdx == 3) newName = "Master";
    else                  newName = "Extra" + std::to_string(newIdx);

    std::string newFile = newName;
    std::transform(newFile.begin(), newFile.end(), newFile.begin(), ::tolower);
    newFile += ".json";

    // 先保存当前
    if (m_core.IsDirty()) { DoSave(); if(m_core.IsDirty()) return; }

    // 从当前难度复制到新文件
    bool ok = m_core.SaveChartTo(info.folderPath + "/" + newFile);
    if (!ok)
    {
        sakura::ui::ToastManager::Instance().Show(
            "新建难度失败", sakura::ui::ToastType::Error);
        return;
    }

    m_core.LoadChart(m_core.GetFolderPath(),newFile);
    m_currentDiffIndex = newIdx;
    m_timeline.CenterOnTime(0);

    sakura::ui::ToastManager::Instance().Show(
        "已添加并切换到难度: " + newName, sakura::ui::ToastType::Info);
}

// ── OnUpdate ──────────────────────────────────────────────────────────────────

void SceneEditor::StartFullPreview(int fromMs){
    m_core.StopPlayback();
    if(m_core.IsDirty()){DoSave();if(m_core.IsDirty())return;}
    if(m_core.GetChartData().keyboardNotes.empty()&&m_core.GetChartData().mouseNotes.empty()){
        sakura::ui::ToastManager::Instance().Show("先放置一些音符，再开始试玩",sakura::ui::ToastType::Info);return;
    }
    sakura::game::PlayOptions options;options.mode=sakura::game::PlayMode::Practice;options.startMs=std::max(0,fromMs);options.returnToEditor=true;
    m_manager.PushScene(std::make_unique<SceneGame>(m_manager,m_core.GetChartInfo(),m_currentDiffIndex,options),TransitionType::Fade,0.25f);
}

void SceneEditor::OpenProperties(){
    m_preview.Stop();m_core.StopPlayback();m_propertyEditing=true;
    m_propertyKeyboard=m_core.GetSelectedKbNote();m_propertyMouse=m_core.GetSelectedMouseNote();
    std::vector<std::string> values;
    const auto& data=m_core.GetChartData();
    if(m_propertyKeyboard>=0&&m_propertyKeyboard<static_cast<int>(data.keyboardNotes.size())){
        const auto& n=data.keyboardNotes[m_propertyKeyboard];
        m_propertyLabels={"时间 / ms","轨道 / 1–5 (5=Space)","持续时间 / ms（Tap 为 0）"};
        values={std::to_string(n.time),std::to_string(n.lane+1),std::to_string(n.duration)};
    }else if(m_propertyMouse>=0&&m_propertyMouse<static_cast<int>(data.mouseNotes.size())){
        const auto& n=data.mouseNotes[m_propertyMouse];
        m_propertyLabels={"时间 / ms","横向位置 / 0–1","纵向位置 / 0–1","持续时间 / ms（Circle 为 0）"};
        values={std::to_string(n.time),std::to_string(n.x),std::to_string(n.y),std::to_string(n.sliderDuration)};
    }else{
        m_propertyKeyboard=m_propertyMouse=-1;const auto& info=m_core.GetChartInfo();const auto& d=info.difficulties[m_currentDiffIndex];
        m_propertyLabels={"初始 BPM（后续变速点保留）","谱面偏移 / ms","难度名称","难度等级 / 1–20"};
        values={std::to_string(info.bpm),std::to_string(info.offset),d.name,std::to_string(d.level)};
    }
    m_propertyInputs.clear();
    for(size_t i=0;i<values.size();++i){
        auto input=std::make_unique<sakura::ui::TextInput>(sakura::core::NormRect{0.53f,0.32f+i*0.088f,0.20f,0.047f},m_fontUI,0.023f,48);
        input->SetText(values[i]);input->SetOnSubmit([this](const std::string&){ApplyProperties();});m_propertyInputs.push_back(std::move(input));
    }
    m_propertyApply=std::make_unique<sakura::ui::Button>(sakura::core::NormRect{0.53f,0.73f,0.20f,0.053f},"应用修改",m_fontUI,0.024f);
    m_propertyCancel=std::make_unique<sakura::ui::Button>(sakura::core::NormRect{0.27f,0.73f,0.20f,0.053f},"取消",m_fontUI,0.024f);
    for(auto* b:{m_propertyApply.get(),m_propertyCancel.get()})b->SetTextAlign(sakura::core::TextAlign::Center);
    sakura::ui::VisualStyle::ApplyButton(m_propertyApply.get(),sakura::ui::ButtonVariant::Primary);
    sakura::ui::VisualStyle::ApplyButton(m_propertyCancel.get(),sakura::ui::ButtonVariant::Secondary);
    m_propertyApply->SetOnClick([this]{ApplyProperties();});m_propertyCancel->SetOnClick([this]{CloseProperties();});
}
void SceneEditor::CloseProperties(){m_propertyEditing=false;for(auto& i:m_propertyInputs)i->SetFocused(false);}
void SceneEditor::ApplyProperties(){
    try{
        auto number=[this](int i,double low,double high){size_t used=0;const auto& text=m_propertyInputs[i]->GetText();const double value=std::stod(text,&used);
            if(used!=text.size()||!std::isfinite(value)||value<low||value>high)throw std::runtime_error("请输入范围内的有效数值");return value;};
        auto data=m_core.GetChartData();auto info=m_core.GetChartInfo();
        if(m_propertyKeyboard>=0){auto& n=data.keyboardNotes[m_propertyKeyboard];n.time=static_cast<int>(number(0,0,3600000));n.lane=static_cast<int>(number(1,1,5))-1;
            n.duration=static_cast<int>(number(2,0,600000));n.type=n.duration>0?sakura::game::NoteType::Hold:sakura::game::NoteType::Tap;
        }else if(m_propertyMouse>=0){auto& n=data.mouseNotes[m_propertyMouse];n.time=static_cast<int>(number(0,0,3600000));n.x=static_cast<float>(number(1,0,1));n.y=static_cast<float>(number(2,0,1));
            n.sliderDuration=static_cast<int>(number(3,n.type==sakura::game::NoteType::Slider?1:0,n.type==sakura::game::NoteType::Slider?600000:0));
        }else{
            info.bpm=static_cast<float>(number(0,20,1000));info.offset=static_cast<int>(number(1,-10000,10000));
            auto& d=info.difficulties[m_currentDiffIndex];d.name=m_propertyInputs[2]->GetText();if(d.name.empty())throw std::runtime_error("难度名称不能为空");d.level=static_cast<float>(number(3,1,20));
            for(size_t i=0;i<info.difficulties.size();++i)if(i!=m_currentDiffIndex&&info.difficulties[i].name==d.name)throw std::runtime_error("难度名称已经存在");
            if(!data.timingPoints.empty())data.timingPoints.front().bpm=info.bpm;
        }
        std::stable_sort(data.keyboardNotes.begin(),data.keyboardNotes.end(),[](const auto& a,const auto& b){return a.time<b.time;});
        std::stable_sort(data.mouseNotes.begin(),data.mouseNotes.end(),[](const auto& a,const auto& b){return a.time<b.time;});
        if(!sakura::game::ChartLoader{}.ValidateChartData(data))throw std::runtime_error("修改后的谱面数据无效");
        m_core.ExecuteCommand(std::make_unique<EditPropertiesCommand>(m_core,std::move(data),std::move(info)));
        CloseProperties();sakura::ui::ToastManager::Instance().Show("属性已更新 · Ctrl+Z 可撤销",sakura::ui::ToastType::Success);
    }catch(const std::exception& e){sakura::ui::ToastManager::Instance().Show(e.what(),sakura::ui::ToastType::Warning);}
}
void SceneEditor::RenderProperties(sakura::core::Renderer& r){
    const auto& palette = sakura::core::Theme::GetInstance().Colors();
    sakura::ui::VisualStyle::DrawScrim(r, 0.66f);
    sakura::ui::VisualStyle::DrawPanel(r, {0.23f, 0.20f, 0.54f, 0.64f}, true, true);
    r.DrawText(m_fontUI,
        m_propertyKeyboard >= 0 ? "键盘音符属性" : (m_propertyMouse >= 0 ? "鼠标音符属性" : "谱面元数据与节奏属性"),
        0.27f, 0.232f, 0.033f, palette.text);
    sakura::ui::VisualStyle::DrawGildedDivider(r, 0.27f, 0.73f, 0.285f, 0.72f);
    for (size_t i = 0; i < m_propertyInputs.size(); ++i)
    {
        const float rowY = 0.320f + static_cast<float>(i) * 0.088f;
        if (m_propertyInputs[i]->IsFocused())
        {
            r.DrawRoundedGradientRect({0.26f, rowY - 0.008f, 0.48f, 0.063f}, 0.009f,
                {42, 32, 64, 95}, {26, 24, 48, 55}, {42, 32, 64, 95}, {26, 24, 48, 55});
        }
        r.DrawText(m_fontSmall, m_propertyLabels[i], 0.275f, rowY + 0.010f, 0.020f,
            m_propertyInputs[i]->IsFocused() ? palette.accent : palette.textDim);
        m_propertyInputs[i]->Render(r);
    }
    r.DrawText(m_fontSmall, "Enter 应用修改  ·  Tab 切换输入框  ·  ESC 取消", 0.27f, 0.682f, 0.0175f, palette.textMuted);
    m_propertyApply->Render(r);
    m_propertyCancel->Render(r);
}

bool SceneEditor::CanClose() {
    if(m_allowClose||!m_core.IsDirty())return true;
    RequestExit(true);return false;
}
void SceneEditor::FinishExit(){
    m_exitDialog=false;
    if(m_closeWindow){m_allowClose=true;SDL_Event quit{};quit.type=SDL_EVENT_QUIT;SDL_PushEvent(&quit);}
    else m_manager.SwitchScene(std::make_unique<SceneMenu>(m_manager),TransitionType::SlideRight,0.3f);
}
void SceneEditor::RequestExit(bool window){
    if(m_exitDialog){m_closeWindow|=window;return;}
    CloseProperties();m_closeWindow=window;
    if(!m_core.IsDirty()){FinishExit();return;}
    m_preview.Stop();m_core.StopPlayback();
    m_exitDialog=true;m_exitButtons.clear();
    const char* labels[]={"继续编辑","放弃修改","保存并退出"};
    for(int i=0;i<3;++i){
        auto button=std::make_unique<sakura::ui::Button>(sakura::core::NormRect{0.28f+i*0.15f,0.57f,0.14f,0.055f},labels[i],m_fontUI,0.023f);
        button->SetTextAlign(sakura::core::TextAlign::Center);
        sakura::ui::VisualStyle::ApplyButton(button.get(),i==2?sakura::ui::ButtonVariant::Primary:sakura::ui::ButtonVariant::Secondary);
        button->SetOnClick([this,i]{if(i==0){m_exitDialog=false;return;}if(i==2){DoSave();if(m_core.IsDirty())return;}FinishExit();});
        m_exitButtons.push_back(std::move(button));
    }
}

void SceneEditor::OnUpdate(float dt)
{
    if (m_exitDialog)
    {
        for (auto& button : m_exitButtons) button->Update(dt);
        return;
    }
    if (m_propertyEditing)
    {
        for (auto& i : m_propertyInputs) i->Update(dt);
        if (m_propertyApply)  m_propertyApply->Update(dt);
        if (m_propertyCancel) m_propertyCancel->Update(dt);
        return;
    }
    if (m_showDoctorOverlay)
    {
        for (auto& fb : m_btnDoctorFilters) if (fb) fb->Update(dt);
        if (m_btnDoctorClose) m_btnDoctorClose->Update(dt);
        return;
    }

    // 更新双行工具栏所有按钮动画
    if (m_btnBack)        m_btnBack->Update(dt);
    if (m_btnDiffPrev)    m_btnDiffPrev->Update(dt);
    if (m_btnDiffNext)    m_btnDiffNext->Update(dt);
    if (m_btnDiffAdd)     m_btnDiffAdd->Update(dt);
    if (m_btnHeaderProps) m_btnHeaderProps->Update(dt);
    if (m_btnSave)        m_btnSave->Update(dt);
    if (m_btnExport)      m_btnExport->Update(dt);
    if (m_btnPublish)     m_btnPublish->Update(dt);
    if (m_btnPlay)        m_btnPlay->Update(dt);
    if (m_btnPreview)     m_btnPreview->Update(dt);
    if (m_btnUndo)        m_btnUndo->Update(dt);
    if (m_btnRedo)        m_btnRedo->Update(dt);
    for (auto& btn : m_toolBtns) if (btn) btn->Update(dt);
    if (m_btnDetectTempo) m_btnDetectTempo->Update(dt);
    if (m_btnSnapDec)     m_btnSnapDec->Update(dt);
    if (m_btnSnapInc)     m_btnSnapInc->Update(dt);
    if (m_btnDoctor)      m_btnDoctor->Update(dt);

    // 更新中下卡片与右侧检视器三卡片按钮动画
    if (!m_preview.IsActive())
    {
        if (m_btnProperties)    m_btnProperties->Update(dt);
        if (m_btnAddStageEvent) m_btnAddStageEvent->Update(dt);
        if (m_btnAddLyric)      m_btnAddLyric->Update(dt);
        if (m_btnBatchMirrorH)  m_btnBatchMirrorH->Update(dt);
        if (m_btnBatchMirrorV)  m_btnBatchMirrorV->Update(dt);
        if (m_btnBatchHalf)     m_btnBatchHalf->Update(dt);
        if (m_btnBatchDouble)   m_btnBatchDouble->Update(dt);
        if (m_btnBatchLink)     m_btnBatchLink->Update(dt);
    }

    RefreshPlayabilityDoctor(false);
    m_recoveryTimer += dt;
    if (m_recoveryTimer >= 45.0f)
    {
        m_recoveryTimer = 0.0f;
        if (m_core.IsDirty() && !m_core.GetChartInfo().folderPath.empty())
        {
            const auto path = sakura::utils::Utf8ToPath(m_core.GetChartInfo().folderPath)
                            / sakura::utils::Utf8ToPath("recovery_" + m_core.GetDiffFile());
            if (!m_core.SaveChartTo(sakura::utils::PathToUtf8(path), false))
                sakura::ui::ToastManager::Instance().Show("恢复副本写入失败，请及时保存", sakura::ui::ToastType::Warning);
        }
    }

    // 预览模式下只更新预览
    if (m_preview.IsActive())
    {
        m_preview.Update(dt);
        m_timeline.CenterOnTime(m_preview.GetCurrentMs());
        return;
    }

    m_core.Update(dt);
    m_timeline.Update(dt);

    // 同步播放按钮标签
    if (m_btnPlay)
    {
        m_btnPlay->SetText(m_core.IsPlaying() ? "暂停" : "播放");
        m_btnPlay->SetIcon(m_core.IsPlaying() ? sakura::ui::IconId::Pause : sakura::ui::IconId::Play, 0.42f);
    }

    // 同步撤销/重做按钮状态
    UpdateUndoRedoButtons();
}

// ── OnRender ──────────────────────────────────────────────────────────────────

void SceneEditor::OnRender(sakura::core::Renderer& renderer)
{
    const int sw = renderer.GetScreenWidth();
    const int sh = renderer.GetScreenHeight();
    if (sw > 0 && sh > 0 && (sw != m_lastToolbarW || sh != m_lastToolbarH))
    {
        ApplyToolbarLayout(sw, sh);
    }

    sakura::ui::VisualStyle::DrawSceneBackground(renderer);

    // 1. 双行无碰撞琉璃工具栏
    RenderToolbar(renderer);

    // 2. 键盘时间轴（EditorTimeline: y = 0.094 .. 0.960）
    m_timeline.Render(renderer);

    // 3. 中央与右侧工作区
    if (m_preview.IsActive())
    {
        m_preview.Render(renderer);
    }
    else
    {
        m_mouseArea.Render(renderer);
        RenderPropertyPanel(renderer);
    }

    // 4. 底部横向全曲缩略轴（y = 0.962 .. 0.996）
    RenderOverviewAxis(renderer);

    if (m_showDoctorOverlay) RenderDoctorOverlay(renderer);
    if (m_propertyEditing)   RenderProperties(renderer);
    if (m_exitDialog)
    {
        const auto& palette = sakura::core::Theme::GetInstance().Colors();
        sakura::ui::VisualStyle::DrawScrim(renderer, 0.66f);
        sakura::ui::VisualStyle::DrawPanel(renderer, { 0.24f, 0.34f, 0.52f, 0.34f }, true, true);
        renderer.DrawText(m_fontUI, "保存谱面的修改？", 0.5f, 0.382f, 0.036f, palette.text, sakura::core::TextAlign::Center);
        sakura::ui::VisualStyle::DrawGildedDivider(renderer, 0.31f, 0.69f, 0.440f, 0.72f);
        renderer.DrawText(m_fontSmall, "保存后可在选歌曲库中立即演奏这张谱面。", 0.5f, 0.472f, 0.021f, palette.textDim, sakura::core::TextAlign::Center);
        for (auto& button : m_exitButtons) button->Render(renderer);
    }
}

// ── RenderToolbar ─────────────────────────────────────────────────────────────
void SceneEditor::RenderToolbar(sakura::core::Renderer& renderer)
{
    const auto& palette = sakura::core::Theme::GetInstance().Colors();

    const sakura::core::NormRect barRect = m_toolbarLayout.barOuter.IsEmpty()
        ? sakura::core::NormRect{ 0.0f, 0.0f, 1.0f, 0.091f }
        : ToNormRect(m_toolbarLayout.barOuter);

    renderer.DrawRoundedGradientRect(barRect, 0.0f,
        { 20, 24, 44, 246 }, { 26, 22, 46, 246 },
        { 12, 15, 28, 250 }, { 14, 16, 30, 250 });

    const float midDividerY = (!m_toolbarLayout.row1Rect.IsEmpty() && !m_toolbarLayout.row2Rect.IsEmpty())
        ? (m_toolbarLayout.row1Rect.y + m_toolbarLayout.row1Rect.height + m_toolbarLayout.row2Rect.y) * 0.5f
        : 0.046f;
    sakura::ui::VisualStyle::DrawGildedDivider(renderer, 0.010f, 0.990f, midDividerY, 0.32f);
    sakura::ui::VisualStyle::DrawGildedDivider(renderer, 0.0f, 1.0f, barRect.y + barRect.height - 0.0012f, 0.85f);

    // ── Row 1 按钮与胶囊 ──────────────────────────────────────────────────────
    if (m_btnBack)        m_btnBack->Render(renderer);
    if (m_btnDiffPrev)    m_btnDiffPrev->Render(renderer);
    if (m_btnDiffNext)    m_btnDiffNext->Render(renderer);
    if (m_btnDiffAdd)     m_btnDiffAdd->Render(renderer);
    if (m_btnHeaderProps) m_btnHeaderProps->Render(renderer);
    if (m_btnSave)        m_btnSave->Render(renderer);
    if (m_btnExport)      m_btnExport->Render(renderer);
    if (m_btnPublish)     m_btnPublish->Render(renderer);

    if (m_fontUI != sakura::core::INVALID_HANDLE)
    {
        // 曲目名称 + 未保存圆点琉璃胶囊
        if (!m_toolbarLayout.titleBadge.IsEmpty())
        {
            const sakura::core::NormRect titleRect = ToNormRect(m_toolbarLayout.titleBadge);
            const bool dirty = m_core.IsDirty();
            sakura::ui::VisualStyle::DrawGlassCard(renderer, titleRect,
                { 26, 30, 54, 224 }, { 16, 20, 38, 238 },
                dirty ? palette.accent : palette.gildedHairline,
                palette.surfaceBorder,
                titleRect.height * 0.46f, 0.20f);

            renderer.PushClipRect(titleRect);
            const std::string titleStr = m_core.GetChartInfo().title.empty()
                ? "未命名谱面"
                : m_core.GetChartInfo().title;
            const float fontSz = std::clamp(titleRect.height * 0.42f, 0.0130f, 0.0160f);
            const float textH  = renderer.MeasureText(m_fontUI, "Ag", fontSz).height;
            const float textY  = titleRect.y + (titleRect.height - textH) * 0.5f;
            const float padX   = 0.007f;

            float textX = titleRect.x + padX;
            float maxW  = std::max(0.01f, titleRect.width - padX * 2.0f);
            if (dirty)
            {
                const sakura::core::NormRect dotSlot{
                    titleRect.x + padX,
                    titleRect.y + titleRect.height * 0.24f,
                    0.012f,
                    titleRect.height * 0.52f
                };
                sakura::ui::UIIcon::Draw(renderer, sakura::ui::IconId::OnlineDot, dotSlot, palette.accent, 0.85f);
                textX = dotSlot.x + dotSlot.width + 0.004f;
                maxW  = std::max(0.01f, (titleRect.x + titleRect.width - padX) - textX);
            }
            sakura::ui::VisualStyle::DrawTextEllipsis(
                renderer, m_fontUI, titleStr,
                textX, textY, fontSz, maxW,
                dirty ? palette.accent : palette.text,
                sakura::core::TextAlign::Left);
            renderer.PopClipRect();
        }

        // 难度名称 + 等级琉璃胶囊
        if (!m_toolbarLayout.diffLabel.IsEmpty())
        {
            const sakura::core::NormRect diffRect = ToNormRect(m_toolbarLayout.diffLabel);
            sakura::ui::VisualStyle::DrawGlassCard(renderer, diffRect,
                { 28, 32, 58, 224 }, { 18, 22, 42, 238 },
                palette.primary, palette.surfaceBorder,
                diffRect.height * 0.48f, 0.18f);

            std::string diffText = "—";
            const auto& diffs = m_core.GetChartInfo().difficulties;
            if (m_currentDiffIndex >= 0 && m_currentDiffIndex < static_cast<int>(diffs.size()))
            {
                const auto& d = diffs[static_cast<std::size_t>(m_currentDiffIndex)];
                std::ostringstream ds;
                ds << d.name << " Lv.";
                if (std::abs(d.level - std::round(d.level)) < 0.05f)
                    ds << static_cast<int>(std::round(d.level));
                else
                    ds << std::fixed << std::setprecision(1) << d.level;
                diffText = ds.str();
            }

            renderer.PushClipRect(diffRect);
            const float fontSz = std::clamp(diffRect.height * 0.40f, 0.0125f, 0.0152f);
            const float textH  = renderer.MeasureText(m_fontUI, "Ag", fontSz).height;
            sakura::ui::VisualStyle::DrawTextEllipsis(
                renderer, m_fontUI, diffText,
                diffRect.x + diffRect.width * 0.5f,
                diffRect.y + (diffRect.height - textH) * 0.5f,
                fontSz,
                std::max(0.01f, diffRect.width - 0.010f),
                palette.text,
                sakura::core::TextAlign::Center);
            renderer.PopClipRect();
        }
    }

    // ── Row 2 按钮、分段工具组与节奏胶囊 ─────────────────────────────────────
    if (m_btnPlay)    m_btnPlay->Render(renderer);
    if (m_btnPreview) m_btnPreview->Render(renderer);
    if (m_btnUndo)    m_btnUndo->Render(renderer);
    if (m_btnRedo)    m_btnRedo->Render(renderer);

    const int activeTool = static_cast<int>(m_core.GetNoteTool());
    for (int i = 0; i < TOOL_COUNT; ++i)
    {
        if (!m_toolBtns[i]) continue;
        m_toolBtns[i]->Render(renderer);
        if (i == activeTool)
        {
            const auto tb = m_toolBtns[i]->GetBounds();
            renderer.DrawRoundedGradientRect(
                { tb.x + 0.008f, tb.y + tb.height - 0.0036f, std::max(0.004f, tb.width - 0.016f), 0.0028f },
                0.0014f,
                palette.accent, palette.primary, palette.accent, palette.primary);
        }
    }

    if (m_fontUI != sakura::core::INVALID_HANDLE)
    {
        // BPM 胶囊
        if (!m_toolbarLayout.bpmBadge.IsEmpty())
        {
            const sakura::core::NormRect bpmRect = ToNormRect(m_toolbarLayout.bpmBadge);
            sakura::ui::VisualStyle::DrawGlassCard(renderer, bpmRect,
                { 26, 30, 54, 222 }, { 18, 21, 38, 236 },
                palette.gildedHairline, palette.surfaceBorder,
                bpmRect.height * 0.48f, 0.16f);

            const float curBpm = m_core.GetBpmAt(m_core.GetCurrentTimeMs());
            std::ostringstream bpmSS;
            bpmSS << "BPM ";
            if (std::abs(curBpm - std::round(curBpm)) < 0.05f)
                bpmSS << static_cast<int>(std::round(curBpm));
            else
                bpmSS << std::fixed << std::setprecision(1) << curBpm;

            renderer.PushClipRect(bpmRect);
            const float fontSz = std::clamp(bpmRect.height * 0.39f, 0.0122f, 0.0148f);
            const float textH  = renderer.MeasureText(m_fontUI, "Ag", fontSz).height;
            sakura::ui::VisualStyle::DrawTextEllipsis(
                renderer, m_fontUI, bpmSS.str(),
                bpmRect.x + bpmRect.width * 0.5f,
                bpmRect.y + (bpmRect.height - textH) * 0.5f,
                fontSz,
                std::max(0.01f, bpmRect.width - 0.008f),
                palette.accent,
                sakura::core::TextAlign::Center);
            renderer.PopClipRect();
        }

        // 1/N 拍分徽章
        if (!m_toolbarLayout.snapBadge.IsEmpty())
        {
            const sakura::core::NormRect snapRect = ToNormRect(m_toolbarLayout.snapBadge);
            sakura::ui::VisualStyle::DrawGlassCard(renderer, snapRect,
                { 28, 32, 58, 224 }, { 18, 22, 42, 238 },
                palette.gildedHairline, palette.surfaceBorder,
                snapRect.height * 0.48f, 0.16f);

            const std::string snapStr = "1/" + std::to_string(m_core.GetBeatSnap());
            renderer.PushClipRect(snapRect);
            const float fontSz = std::clamp(snapRect.height * 0.40f, 0.0125f, 0.0150f);
            const float textH  = renderer.MeasureText(m_fontUI, "Ag", fontSz).height;
            sakura::ui::VisualStyle::DrawTextEllipsis(
                renderer, m_fontUI, snapStr,
                snapRect.x + snapRect.width * 0.5f,
                snapRect.y + (snapRect.height - textH) * 0.5f,
                fontSz,
                std::max(0.008f, snapRect.width - 0.006f),
                palette.accent,
                sakura::core::TextAlign::Center);
            renderer.PopClipRect();
        }
    }

    if (m_btnDetectTempo) m_btnDetectTempo->Render(renderer);
    if (m_btnSnapDec)     m_btnSnapDec->Render(renderer);
    if (m_btnSnapInc)     m_btnSnapInc->Render(renderer);
    if (m_btnDoctor)      m_btnDoctor->Render(renderer);
}

// ── RenderMouseArea ───────────────────────────────────────────────────────────

void SceneEditor::RenderMouseArea(sakura::core::Renderer& renderer)
{
    m_mouseArea.Render(renderer);
}

// ── RenderPropertyPanel ───────────────────────────────────────────────────────
void SceneEditor::RenderPropertyPanel(sakura::core::Renderer& renderer)
{
    const auto& palette = sakura::core::Theme::GetInstance().Colors();

    // ═════════════════════════════════════════════════════════════════════════
    // A. 中下谱面概览与属性入口卡片 (x = 0.420..0.750, y = 0.668..0.952)
    //    CRITICAL: m_btnProperties 保持在 {0.530, 0.832, 0.110, 0.040}，覆盖 (0.585, 0.852)
    // ═════════════════════════════════════════════════════════════════════════
    const sakura::core::NormRect lowerCenterCard{ 0.420f, 0.668f, 0.330f, 0.284f };
    sakura::ui::VisualStyle::DrawGlassCard(renderer, lowerCenterCard,
        { 18, 22, 40, 222 }, { 12, 15, 28, 240 },
        palette.gildedHairline, palette.surfaceBorder, 0.010f, 0.34f);

    if (m_fontSmall == sakura::core::INVALID_HANDLE) return;

    const auto& info = m_core.GetChartInfo();
    const auto& data = m_core.GetChartData();

    renderer.PushClipRect(lowerCenterCard);
    {
        constexpr float centerX = 0.585f;
        constexpr float innerW  = 0.302f;

        sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
            "谱面概览与属性 · CHART TELEMETRY",
            centerX, 0.678f, 0.0142f, innerW, palette.accent, sakura::core::TextAlign::Center);
        sakura::ui::VisualStyle::DrawGildedDivider(renderer, 0.436f, 0.734f, 0.704f, 0.62f);

        const std::string metaLine = "曲目: " + (info.title.empty() ? std::string("未命名谱面") : info.title)
                                   + (info.artist.empty() ? "" : ("  ·  " + info.artist));
        sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
            metaLine, centerX, 0.714f, 0.0152f, innerW, palette.text, sakura::core::TextAlign::Center);

        const int curMs   = m_core.GetCurrentTimeMs();
        const float curBpm = m_core.GetBpmAt(curMs);
        std::ostringstream cursorSS;
        cursorSS << "游标: " << (curMs < 0 ? "-" : "")
                 << (std::abs(curMs) / 1000) << "."
                 << std::setw(3) << std::setfill('0') << (std::abs(curMs) % 1000) << "s"
                 << "  ·  Offset: " << (info.offset >= 0 ? "+" : "") << info.offset << "ms"
                 << "  ·  BPM " << static_cast<int>(std::round(curBpm));
        sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
            cursorSS.str(), centerX, 0.742f, 0.0148f, innerW, palette.accent, sakura::core::TextAlign::Center);

        int synCount = 0;
        for (const auto& kn : data.keyboardNotes) if (kn.linkId > 0) ++synCount;
        for (const auto& mn : data.mouseNotes) if (mn.linkId > 0 || mn.requireLane >= 0) ++synCount;
        const std::string densityLine = "KB " + std::to_string(data.keyboardNotes.size())
            + "  ·  Mouse " + std::to_string(data.mouseNotes.size())
            + "  ·  协同 " + std::to_string(synCount)
            + "  ·  SV " + std::to_string(data.svPoints.size());
        sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
            densityLine, centerX, 0.770f, 0.0145f, innerW, palette.textDim, sakura::core::TextAlign::Center);

        sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
            "点击下方「编辑属性」修改 BPM / Offset / 难度或选中音符精确数值",
            centerX, 0.798f, 0.0132f, innerW, palette.textMuted, sakura::core::TextAlign::Center);
    }
    renderer.PopClipRect();

    if (m_btnProperties) m_btnProperties->Render(renderer);

    renderer.PushClipRect(lowerCenterCard);
    {
        sakura::ui::VisualStyle::DrawGildedDivider(renderer, 0.436f, 0.734f, 0.884f, 0.42f);
        sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
            "Alt+拖拽首拍旗标校准 Offset  ·  Ctrl+滚轮缩放时间轴",
            0.585f, 0.896f, 0.0128f, 0.302f, palette.textMuted, sakura::core::TextAlign::Center);
        sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
            "F5 实机试玩  ·  F6 选区前2秒试玩  ·  F8 内嵌预览",
            0.585f, 0.920f, 0.0128f, 0.302f, palette.textMuted, sakura::core::TextAlign::Center);
    }
    renderer.PopClipRect();

    // ═════════════════════════════════════════════════════════════════════════
    // B. 右侧三段式琉璃检视器 (x = 0.762..0.992, y = 0.094..0.952)
    // ═════════════════════════════════════════════════════════════════════════
    constexpr float kInspX      = 0.762f;
    constexpr float kInspW      = 0.230f;
    constexpr float kInspInnerX = 0.774f;
    constexpr float kInspInnerW = 0.206f;
    constexpr float kInspCenterX = kInspX + kInspW * 0.5f;

    // ── Card 1: 选区检视器 / 空选区双列快捷键速查表 (y = 0.094..0.490) ───────
    const sakura::core::NormRect card1Rect{ kInspX, 0.094f, kInspW, 0.396f };
    sakura::ui::VisualStyle::DrawGlassCard(renderer, card1Rect,
        { 18, 22, 42, 224 }, { 12, 15, 28, 242 },
        palette.gildedHairline, palette.surfaceBorder, 0.010f, 0.34f);

    renderer.PushClipRect(card1Rect);
    {
        sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
            "选区检视器 · INSPECTOR",
            kInspCenterX, 0.106f, 0.0145f, kInspInnerW, palette.accent, sakura::core::TextAlign::Center);
        sakura::ui::VisualStyle::DrawGildedDivider(renderer, kInspInnerX, kInspInnerX + kInspInnerW, 0.132f, 0.65f);

        const auto& selKbList = m_core.GetSelectedKbNotes();
        const auto& selMsList = m_core.GetSelectedMouseNotes();
        const std::size_t totalSel = selKbList.size() + selMsList.size();
        const int selKb    = m_core.GetSelectedKbNote();
        const int selMouse = m_core.GetSelectedMouseNote();

        auto drawFieldRow = [&](float ry, std::string_view key, std::string_view val, sakura::core::Color valCol)
        {
            renderer.DrawRoundedGradientRect(
                { kInspInnerX, ry - 0.004f, kInspInnerW, 0.036f }, 0.006f,
                { 26, 30, 54, 130 }, { 20, 24, 44, 110 },
                { 22, 26, 48, 110 }, { 18, 20, 38, 95 });
            sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
                key, kInspInnerX + 0.008f, ry + 0.005f, 0.0140f, 0.080f,
                palette.textDim, sakura::core::TextAlign::Left);
            sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
                val, kInspInnerX + kInspInnerW - 0.008f, ry + 0.005f, 0.0142f, 0.112f,
                valCol, sakura::core::TextAlign::Right);
        };

        if (totalSel > 1)
        {
            int minT = 3600000;
            int maxT = 0;
            int linkedCnt = 0;
            for (int idx : selKbList)
            {
                if (idx >= 0 && idx < static_cast<int>(data.keyboardNotes.size()))
                {
                    const auto& n = data.keyboardNotes[static_cast<std::size_t>(idx)];
                    minT = std::min(minT, n.time);
                    maxT = std::max(maxT, n.time + std::max(0, n.duration));
                    if (n.linkId > 0) ++linkedCnt;
                }
            }
            for (int idx : selMsList)
            {
                if (idx >= 0 && idx < static_cast<int>(data.mouseNotes.size()))
                {
                    const auto& n = data.mouseNotes[static_cast<std::size_t>(idx)];
                    minT = std::min(minT, n.time);
                    maxT = std::max(maxT, n.time + std::max(0, n.sliderDuration));
                    if (n.linkId > 0) ++linkedCnt;
                }
            }
            if (minT > maxT) minT = maxT = 0;

            sakura::ui::VisualStyle::DrawBadgePill(renderer,
                { kInspInnerX + 0.020f, 0.144f, kInspInnerW - 0.040f, 0.030f },
                "已选 " + std::to_string(totalSel) + " 枚双区音符",
                m_fontSmall, 0.0142f, { 30, 36, 64, 220 }, palette.accent, palette.accent);

            drawFieldRow(0.190f, "键盘音符", std::to_string(selKbList.size()) + " 枚", palette.text);
            drawFieldRow(0.236f, "鼠标音符", std::to_string(selMsList.size()) + " 枚", palette.text);
            drawFieldRow(0.282f, "起始时间", std::to_string(minT) + " ms", palette.accent);
            drawFieldRow(0.328f, "跨度时长", std::to_string(std::max(0, maxT - minT)) + " ms", palette.text);
            drawFieldRow(0.374f, "同押联动", std::to_string(linkedCnt) + " 枚已绑定", linkedCnt > 0 ? palette.accent : palette.textDim);

            sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
                "使用下方批处理卡片一键镜像 / 变速 / 同押",
                kInspCenterX, 0.438f, 0.0130f, kInspInnerW, palette.textMuted, sakura::core::TextAlign::Center);
        }
        else if (selKb >= 0 && selKb < static_cast<int>(data.keyboardNotes.size()))
        {
            const auto& n = data.keyboardNotes[static_cast<std::size_t>(selKb)];
            sakura::ui::VisualStyle::DrawBadgePill(renderer,
                { kInspInnerX + 0.020f, 0.144f, kInspInnerW - 0.040f, 0.030f },
                "键盘音符 #" + std::to_string(selKb),
                m_fontSmall, 0.0142f, { 30, 36, 64, 220 }, palette.accent, palette.accent);

            const std::string laneStr = (n.lane == 4)
                ? "第 5 轨 (Space)"
                : ("第 " + std::to_string(n.lane + 1) + " 轨");
            const std::string typeStr = (n.type == sakura::game::NoteType::Hold)
                ? "Hold 长按"
                : (n.lane == 4 ? "樱枝横梁" : "Tap 单键");
            const std::string linkStr = (n.linkId > 0)
                ? ("LINK #" + std::to_string(n.linkId))
                : "未绑定";

            drawFieldRow(0.190f, "音符类型", typeStr, palette.text);
            drawFieldRow(0.236f, "判定时间", std::to_string(n.time) + " ms", palette.accent);
            drawFieldRow(0.282f, "所属轨道", laneStr, palette.text);
            drawFieldRow(0.328f, "持续时长", std::to_string(n.duration) + " ms", palette.text);
            drawFieldRow(0.374f, "跨区同押", linkStr, n.linkId > 0 ? palette.accent : palette.textDim);

            sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
                "点击顶栏「属性」可精确编辑毫秒与轨道",
                kInspCenterX, 0.438f, 0.0130f, kInspInnerW, palette.textMuted, sakura::core::TextAlign::Center);
        }
        else if (selMouse >= 0 && selMouse < static_cast<int>(data.mouseNotes.size()))
        {
            const auto& mn = data.mouseNotes[static_cast<std::size_t>(selMouse)];
            sakura::ui::VisualStyle::DrawBadgePill(renderer,
                { kInspInnerX + 0.020f, 0.144f, kInspInnerW - 0.040f, 0.030f },
                "鼠标音符 #" + std::to_string(selMouse),
                m_fontSmall, 0.0142f, { 30, 36, 64, 220 }, palette.accent, palette.accent);

            std::ostringstream posSS;
            posSS << "(" << std::fixed << std::setprecision(2) << mn.x << ", " << mn.y << ")";
            const std::string typeStr = (mn.type == sakura::game::NoteType::Slider)
                ? ("Slider (" + std::to_string(mn.sliderPath.size()) + "点)")
                : "Hit Circle";
            const char* reqStr =
                (mn.requireLane == -1) ? "无修饰" :
                (mn.requireLane == 4)  ? "按住 Space" :
                (mn.requireLane == 5)  ? "右键触发" : "按住轨道键";
            std::string synStr = reqStr;
            if (mn.linkId > 0)
                synStr += " · #" + std::to_string(mn.linkId);

            drawFieldRow(0.190f, "音符类型", typeStr, palette.text);
            drawFieldRow(0.236f, "判定时间", std::to_string(mn.time) + " ms", palette.accent);
            drawFieldRow(0.282f, "画布坐标", posSS.str(), palette.text);
            drawFieldRow(0.328f, "滑条时长", std::to_string(mn.sliderDuration) + " ms", palette.text);
            drawFieldRow(0.374f, "协同联动", synStr, (mn.linkId > 0 || mn.requireLane >= 0) ? palette.accent : palette.textDim);

            sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
                "按 G 切换鼠标协同按键  ·  按 L 绑定同押",
                kInspCenterX, 0.438f, 0.0130f, kInspInnerW, palette.textMuted, sakura::core::TextAlign::Center);
        }
        else
        {
            // 空选区：双列无溢出快捷键速查表
            sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
                "未选中音符 · 快捷键速查",
                kInspCenterX, 0.142f, 0.0138f, kInspInnerW, palette.textDim, sakura::core::TextAlign::Center);

            struct ShortcutItem { const char* left; const char* right; };
            static constexpr std::array<ShortcutItem, 8> kRows = {{
                { "Space 播放/暂停", "1–4 音符工具" },
                { "Shift+拖 框选",   "Ctrl+点 多选" },
                { "Ctrl+C/V 复制",   "Ctrl+A 全选" },
                { "Ctrl+Z/Y 撤重",   "Del 删除选区" },
                { "Ctrl+M 水平镜",   "Ctrl+⇧+M 垂直" },
                { "Ctrl+[ 0.5x密",   "Ctrl+] 2.0x展" },
                { "L 双区同押组",    "G 鼠标协同键" },
                { "B / V 变速点",    "F5 / F8 试玩" }
            }};

            constexpr float colW  = 0.099f;
            constexpr float col1X = kInspInnerX;
            constexpr float col2X = kInspInnerX + colW + 0.008f;
            for (std::size_t r = 0; r < kRows.size(); ++r)
            {
                const float ry = 0.172f + static_cast<float>(r) * 0.036f;
                const sakura::core::NormRect cell1{ col1X, ry, colW, 0.030f };
                const sakura::core::NormRect cell2{ col2X, ry, colW, 0.030f };
                renderer.DrawRoundedGradientRect(cell1, 0.005f,
                    { 26, 30, 54, 155 }, { 20, 24, 44, 135 },
                    { 20, 24, 44, 135 }, { 16, 20, 36, 120 });
                renderer.DrawRoundedGradientRect(cell2, 0.005f,
                    { 26, 30, 54, 155 }, { 20, 24, 44, 135 },
                    { 20, 24, 44, 135 }, { 16, 20, 36, 120 });

                sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
                    kRows[r].left, cell1.x + cell1.width * 0.5f, ry + 0.006f, 0.0128f, colW - 0.008f,
                    palette.text, sakura::core::TextAlign::Center);
                sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
                    kRows[r].right, cell2.x + cell2.width * 0.5f, ry + 0.006f, 0.0128f, colW - 0.008f,
                    palette.text, sakura::core::TextAlign::Center);
            }

            sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
                "点选或 Shift+拖拽框选双区音符以检视详情",
                kInspCenterX, 0.464f, 0.0125f, kInspInnerW, palette.textMuted, sakura::core::TextAlign::Center);
        }
    }
    renderer.PopClipRect();

    // ── Card 2: Stage V4 演出事件与双语歌词 (y = 0.502..0.696) ────────────────
    const sakura::core::NormRect card2Rect{ kInspX, 0.502f, kInspW, 0.194f };
    sakura::ui::VisualStyle::DrawGlassCard(renderer, card2Rect,
        { 18, 22, 42, 224 }, { 12, 15, 28, 242 },
        palette.gildedHairline, palette.surfaceBorder, 0.010f, 0.34f);

    renderer.PushClipRect(card2Rect);
    {
        sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
            "舞台演出与双语歌词 · STAGE V4",
            kInspCenterX, 0.514f, 0.0142f, kInspInnerW, palette.accent, sakura::core::TextAlign::Center);
        sakura::ui::VisualStyle::DrawGildedDivider(renderer, kInspInnerX, kInspInnerX + kInspInnerW, 0.540f, 0.62f);

        const int stageCount = static_cast<int>(data.stageEvents.size());
        const int lyricCount = static_cast<int>(data.lyrics.size());
        sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
            "演出事件: " + std::to_string(stageCount) + " 项   ·   双语歌词: " + std::to_string(lyricCount) + " 行",
            kInspCenterX, 0.554f, 0.0145f, kInspInnerW,
            sakura::core::Color{ 132, 228, 246, 242 },
            sakura::core::TextAlign::Center);

        static constexpr std::array<const char*, 4> kStageNames = {
            "pulse (节拍脉冲)", "petal_burst (樱吹雪)", "tint (月华染色)", "vignette (暗角呼吸)"
        };
        const std::string nextStageStr = std::string("下个演出: ")
            + kStageNames[static_cast<std::size_t>(m_nextStageEventType % 4)];
        sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
            nextStageStr, kInspCenterX, 0.584f, 0.0136f, kInspInnerW, palette.textDim, sakura::core::TextAlign::Center);

        std::string lyricPreview = "在游标量化拍点插入演出或双语字幕";
        if (!data.lyrics.empty())
            lyricPreview = "最新歌词: " + data.lyrics.back().text;
        sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
            lyricPreview, kInspCenterX, 0.610f, 0.0130f, kInspInnerW, palette.textMuted, sakura::core::TextAlign::Center);
    }
    renderer.PopClipRect();

    if (m_btnAddStageEvent) m_btnAddStageEvent->Render(renderer);
    if (m_btnAddLyric)      m_btnAddLyric->Render(renderer);

    // ── Card 3: 选区批处理快捷工坊 (y = 0.708..0.952) ─────────────────────────
    const sakura::core::NormRect card3Rect{ kInspX, 0.708f, kInspW, 0.244f };
    sakura::ui::VisualStyle::DrawGlassCard(renderer, card3Rect,
        { 18, 22, 42, 224 }, { 12, 15, 28, 242 },
        palette.gildedHairline, palette.surfaceBorder, 0.010f, 0.34f);

    renderer.PushClipRect(card3Rect);
    {
        sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
            "选区批处理工坊 · BATCH OPS",
            kInspCenterX, 0.720f, 0.0142f, kInspInnerW, palette.accent, sakura::core::TextAlign::Center);
        sakura::ui::VisualStyle::DrawGildedDivider(renderer, kInspInnerX, kInspInnerX + kInspInnerW, 0.746f, 0.62f);

        const std::size_t selTotal = m_core.GetSelectedKbNotes().size() + m_core.GetSelectedMouseNotes().size();
        const std::string targetStr = (selTotal > 0)
            ? ("当前选区: 已选 " + std::to_string(selTotal) + " 枚音符 · Ctrl+Z 可撤销")
            : "请先框选双区音符以启用批处理变换";
        sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
            targetStr, kInspCenterX, 0.756f, 0.0132f, kInspInnerW,
            selTotal > 0 ? palette.text : palette.textMuted,
            sakura::core::TextAlign::Center);
    }
    renderer.PopClipRect();

    if (m_btnBatchMirrorH) m_btnBatchMirrorH->Render(renderer);
    if (m_btnBatchMirrorV) m_btnBatchMirrorV->Render(renderer);
    if (m_btnBatchHalf)    m_btnBatchHalf->Render(renderer);
    if (m_btnBatchDouble)  m_btnBatchDouble->Render(renderer);
    if (m_btnBatchLink)    m_btnBatchLink->Render(renderer);
}

void SceneEditor::RenderDoctorOverlay(sakura::core::Renderer& renderer)
{
    const auto& palette = sakura::core::Theme::GetInstance().Colors();
    sakura::ui::VisualStyle::DrawScrim(renderer, 0.70f);

    const sakura::core::NormRect modalRect{ 0.18f, 0.14f, 0.64f, 0.70f };
    sakura::ui::VisualStyle::DrawPanel(renderer, modalRect, true, true);

    sakura::ui::UIIcon::Draw(renderer, sakura::ui::IconId::Doctor,
        { 0.295f, 0.160f, 0.024f, 0.030f }, palette.accent);
    sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontUI,
        "可玩性诊断医官 · PLAYABILITY DOCTOR",
        0.512f, 0.162f, 0.024f, 0.42f, palette.text, sakura::core::TextAlign::Center);

    for (auto& fb : m_btnDoctorFilters)
        if (fb) fb->Render(renderer);

    sakura::ui::VisualStyle::DrawGildedDivider(renderer, 0.21f, 0.79f, 0.248f, 0.75f);

    const auto filtered = GetFilteredDoctorIssues();
    if (filtered.empty())
    {
        const sakura::core::Color okCol{ 142, 238, 192, 255 };
        sakura::ui::UIIcon::Draw(renderer, sakura::ui::IconId::Check,
            { 0.480f, 0.410f, 0.040f, 0.044f }, okCol);
        const std::string emptyMsg = m_doctorIssues.empty()
            ? "当前谱面零错误、零警告，完全符合双区人体工学标准！"
            : "当前筛选类别下无诊断条目，可切换上方筛选按钮查看其他项。";
        sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontUI,
            emptyMsg, 0.50f, 0.470f, 0.020f, 0.56f, okCol, sakura::core::TextAlign::Center);
    }
    else
    {
        constexpr int kVisibleRows = 7;
        const int total = static_cast<int>(filtered.size());
        const int start = std::clamp(m_doctorScrollOffset, 0, std::max(0, total - kVisibleRows));
        for (int s = 0; s < kVisibleRows && (start + s) < total; ++s)
        {
            const auto& iss = *filtered[static_cast<std::size_t>(start + s)];
            const float ry = 0.260f + static_cast<float>(s) * 0.064f;
            const bool isErr  = (iss.severity == sakura::editor::IssueSeverity::Error);
            const bool isInfo = (iss.severity == sakura::editor::IssueSeverity::Info);
            const sakura::core::Color tagCol = isErr
                ? sakura::core::Color{ 255, 118, 138, 255 }
                : (isInfo ? sakura::core::Color{ 132, 224, 255, 255 }
                          : sakura::core::Color{ 250, 212, 138, 255 });
            const sakura::ui::IconId sevIcon = isErr
                ? sakura::ui::IconId::Close
                : (isInfo ? sakura::ui::IconId::Info : sakura::ui::IconId::Warning);

            const sakura::core::NormRect rowRect{ 0.21f, ry, 0.58f, 0.055f };
            sakura::ui::VisualStyle::DrawGlassCard(renderer,
                rowRect,
                isErr ? sakura::core::Color{ 58, 24, 38, 226 } : sakura::core::Color{ 44, 38, 28, 218 },
                { 18, 20, 36, 234 }, tagCol, { 120, 130, 175, 60 }, 0.008f, 0.30f);

            renderer.PushClipRect(rowRect);
            sakura::ui::UIIcon::Draw(renderer, sevIcon,
                { 0.220f, ry + 0.012f, 0.022f, 0.031f }, tagCol, 0.90f);
            sakura::ui::VisualStyle::DrawBadgePill(renderer,
                { 0.246f, ry + 0.012f, 0.098f, 0.031f },
                (isErr ? "错误 · " : (isInfo ? "提示 · " : "警告 · ")) + std::to_string(iss.timeMs) + "ms",
                m_fontSmall, 0.0132f, { 22, 24, 42, 224 }, tagCol, tagCol);
            sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
                iss.message,
                0.354f, ry + 0.017f, 0.0158f, 0.424f,
                palette.text, sakura::core::TextAlign::Left);
            renderer.PopClipRect();
        }
        sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontSmall,
            "点击任意诊断条目立即跳转定位播放头   ·   滚轮翻页 (显示 " + std::to_string(total) + " 项)",
            0.50f, 0.728f, 0.0150f, 0.56f, palette.textDim, sakura::core::TextAlign::Center);
    }
    if (m_btnDoctorClose) m_btnDoctorClose->Render(renderer);
}

bool SceneEditor::HandleDoctorOverlayEvent(const SDL_Event& event)
{
    if (!m_showDoctorOverlay) return false;
    if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_ESCAPE)
    {
        m_showDoctorOverlay = false;
        return true;
    }
    for (auto& fb : m_btnDoctorFilters)
    {
        if (fb && fb->HandleEvent(event))
            return true;
    }
    if (m_btnDoctorClose && m_btnDoctorClose->HandleEvent(event))
        return true;

    const auto filtered = GetFilteredDoctorIssues();
    if (event.type == SDL_EVENT_MOUSE_WHEEL && !filtered.empty())
    {
        const int maxOff = std::max(0, static_cast<int>(filtered.size()) - 7);
        m_doctorScrollOffset = std::clamp(m_doctorScrollOffset - (event.wheel.y > 0 ? 1 : -1), 0, maxOff);
        return true;
    }
    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT)
    {
        SDL_Window* win = SDL_GetWindowFromID(event.button.windowID);
        int ww = 0, wh = 0;
        if (win) SDL_GetWindowSize(win, &ww, &wh);
        if (ww > 0 && wh > 0)
        {
            const float nx = event.button.x / static_cast<float>(ww);
            const float ny = event.button.y / static_cast<float>(wh);
            if (nx < 0.18f || nx > 0.82f || ny < 0.14f || ny > 0.84f)
            {
                m_showDoctorOverlay = false;
                return true;
            }
            const int total = static_cast<int>(filtered.size());
            const int start = std::clamp(m_doctorScrollOffset, 0, std::max(0, total - 7));
            for (int s = 0; s < 7 && (start + s) < total; ++s)
            {
                const float ry = 0.260f + static_cast<float>(s) * 0.064f;
                if (nx >= 0.21f && nx <= 0.79f && ny >= ry && ny <= ry + 0.055f)
                {
                    const int jumpMs = filtered[static_cast<std::size_t>(start + s)]->timeMs;
                    m_core.SetCurrentTimeMs(jumpMs);
                    m_timeline.CenterOnTime(jumpMs);
                    m_showDoctorOverlay = false;
                    return true;
                }
            }
        }
        return true;
    }
    return true;
}

// ── HandleOverviewAxisEvent (底部横向缩略轴 y = 0.962..0.996) ────────────────

bool SceneEditor::HandleOverviewAxisEvent(const SDL_Event& event)
{
    constexpr float kTrackPadLeft  = 0.068f;
    constexpr float kTrackPadRight = 0.010f;

    auto updateFromPointer = [this](float nx, float ny)
    {
        if (nx < OVERVIEW_X || nx > OVERVIEW_X + OVERVIEW_W
         || ny < OVERVIEW_Y || ny > OVERVIEW_Y + OVERVIEW_H)
        {
            return false;
        }

        const float trackX = OVERVIEW_X + kTrackPadLeft;
        const float trackW = std::max(0.05f, OVERVIEW_W - kTrackPadLeft - kTrackPadRight);
        const int totalMs  = std::max(m_core.GetTotalDurationMs(), 1000);
        const float progress = std::clamp((nx - trackX) / trackW, 0.0f, 1.0f);

        const int targetMs = static_cast<int>(std::round(progress * static_cast<float>(totalMs)));
        m_core.SetCurrentTimeMs(targetMs);
        m_timeline.CenterOnTime(targetMs);
        return true;
    };

    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN
     && event.button.button == SDL_BUTTON_LEFT)
    {
        SDL_Window* win = SDL_GetWindowFromID(event.button.windowID);
        if (!win) return false;

        int ww = 0;
        int wh = 0;
        SDL_GetWindowSize(win, &ww, &wh);
        if (ww <= 0 || wh <= 0) return false;

        const float nx = event.button.x / static_cast<float>(ww);
        const float ny = event.button.y / static_cast<float>(wh);
        return updateFromPointer(nx, ny);
    }

    if (event.type == SDL_EVENT_MOUSE_MOTION
     && (event.motion.state & SDL_BUTTON_LMASK) != 0)
    {
        SDL_Window* win = SDL_GetWindowFromID(event.motion.windowID);
        if (!win) return false;

        int ww = 0;
        int wh = 0;
        SDL_GetWindowSize(win, &ww, &wh);
        if (ww <= 0 || wh <= 0) return false;

        const float nx = event.motion.x / static_cast<float>(ww);
        const float ny = event.motion.y / static_cast<float>(wh);
        return updateFromPointer(nx, ny);
    }

    return false;
}

// ── RenderOverviewAxis (底部横向全曲缩略轴 y = 0.962..0.996) ─────────────────
void SceneEditor::RenderOverviewAxis(sakura::core::Renderer& renderer)
{
    const auto& palette = sakura::core::Theme::GetInstance().Colors();
    const sakura::core::NormRect barRect{ OVERVIEW_X, OVERVIEW_Y, OVERVIEW_W, OVERVIEW_H };
    sakura::ui::VisualStyle::DrawGlassCard(renderer,
        barRect,
        { 14, 18, 34, 226 }, { 9, 12, 24, 244 },
        palette.gildedHairline, palette.surfaceBorder, 0.008f, 0.30f);

    renderer.PushClipRect(barRect);

    constexpr float kTrackPadLeft  = 0.068f;
    constexpr float kTrackPadRight = 0.010f;
    const float trackX = OVERVIEW_X + kTrackPadLeft;
    const float trackW = std::max(0.05f, OVERVIEW_W - kTrackPadLeft - kTrackPadRight);
    const float midY   = OVERVIEW_Y + OVERVIEW_H * 0.54f;

    if (m_fontSmall != sakura::core::INVALID_HANDLE)
    {
        sakura::ui::VisualStyle::DrawBadgePill(renderer,
            { OVERVIEW_X + 0.005f, OVERVIEW_Y + 0.005f, 0.058f, OVERVIEW_H - 0.010f },
            "总览轴", m_fontSmall, 0.0122f,
            { 22, 26, 46, 210 }, palette.surfaceBorder, palette.accent);
    }

    renderer.DrawLine(trackX, midY, trackX + trackW, midY, { 150, 145, 195, 34 }, 0.0009f);

    int totalMs = m_core.GetTotalDurationMs();
    if (totalMs <= 0) totalMs = 10000;

    // Chart v4 舞台演出事件缩略刻度（青色竖向微光刻度）
    for (const auto& ev : m_core.GetChartData().stageEvents)
    {
        const float progress = std::clamp(static_cast<float>(ev.time) / static_cast<float>(totalMs), 0.0f, 1.0f);
        const float evX      = trackX + progress * trackW;
        renderer.DrawFilledRect(
            { evX - 0.0007f, OVERVIEW_Y + 0.004f, 0.0014f, OVERVIEW_H - 0.008f },
            { 92, 222, 242, 130 });
    }

    // Chart v4 同步歌词缩略刻度（暖金竖向微光刻度）
    for (const auto& ly : m_core.GetChartData().lyrics)
    {
        const float progress = std::clamp(static_cast<float>(ly.time) / static_cast<float>(totalMs), 0.0f, 1.0f);
        const float lyX      = trackX + progress * trackW;
        renderer.DrawFilledRect(
            { lyX - 0.0007f, OVERVIEW_Y + 0.004f, 0.0014f, OVERVIEW_H - 0.008f },
            { 246, 202, 108, 135 });
    }

    // 5K 键盘音符缩略点（上半带）
    const float kbTop = OVERVIEW_Y + 0.004f;
    const float kbBandH = std::max(0.008f, midY - kbTop - 0.002f);
    for (const auto& n : m_core.GetChartData().keyboardNotes)
    {
        const float progress = std::clamp(static_cast<float>(n.time) / static_cast<float>(totalMs), 0.0f, 1.0f);
        const float noteX    = trackX + progress * trackW;
        const float laneNorm = (static_cast<float>(std::clamp(n.lane, 0, 4)) + 0.5f) / 5.0f;
        const float noteY    = kbTop + laneNorm * kbBandH;
        const sakura::core::Color tickCol = (n.lane == 4)
            ? palette.accent
            : ((n.type == sakura::game::NoteType::Hold) ? palette.holdColor
                                                        : palette.laneColors[std::clamp(n.lane, 0, 3)]);
        renderer.DrawFilledRect(
            { noteX - 0.0012f, noteY - 0.0014f, 0.0024f, 0.0028f },
            { tickCol.r, tickCol.g, tickCol.b, 210 });
    }

    // 鼠标音符缩略点（下半带）
    const float msTop = midY + 0.002f;
    const float msBandH = std::max(0.006f, (OVERVIEW_Y + OVERVIEW_H - 0.004f) - msTop);
    for (const auto& mn : m_core.GetChartData().mouseNotes)
    {
        const float progress = std::clamp(static_cast<float>(mn.time) / static_cast<float>(totalMs), 0.0f, 1.0f);
        const float noteX    = trackX + progress * trackW;
        const float noteY    = msTop + std::clamp(mn.y, 0.0f, 1.0f) * msBandH;
        const sakura::core::Color dotCol = (mn.type == sakura::game::NoteType::Slider)
            ? palette.accent
            : palette.circleColor;
        renderer.DrawCircleFilled(noteX, noteY, 0.0020f, { dotCol.r, dotCol.g, dotCol.b, 210 }, 10);
    }

    // 琉璃视窗透镜框
    if (totalMs > 0)
    {
        const float scrollProgress = std::clamp(
            static_cast<float>(m_timeline.GetScrollTimeMs()) / static_cast<float>(totalMs), 0.0f, 1.0f);
        const float viewProgress = std::clamp(
            static_cast<float>(m_timeline.GetScrollTimeMs() + m_timeline.GetViewDurationMs()) / static_cast<float>(totalMs),
            0.0f, 1.0f);

        const float lensX = trackX + scrollProgress * trackW;
        const float lensW = std::max(0.010f, (viewProgress - scrollProgress) * trackW);
        const sakura::core::NormRect lensRect{
            std::min(lensX, trackX + trackW - lensW),
            OVERVIEW_Y + 0.003f,
            lensW,
            OVERVIEW_H - 0.006f
        };
        renderer.DrawRoundedGradientRect(lensRect, 0.005f,
            { 255, 195, 222, 46 }, { 195, 225, 255, 38 },
            { 255, 195, 222, 28 }, { 195, 225, 255, 24 });
        renderer.DrawRoundedRectOutlineGradient(lensRect, 0.005f,
            palette.accent, palette.primary, 0.0013f);
    }

    // 段落书签彩色旗标 (v4.8.0: Intro / Verse / Build / Drop / Finale)
    static constexpr std::array<sakura::core::Color, 5> kBookmarkColors = {{
        { 116, 214, 255, 242 },
        { 126, 236, 188, 242 },
        { 250, 206, 112, 242 },
        { 255, 132, 178, 246 },
        { 198, 152, 255, 242 }
    }};
    const auto& bookmarks = m_core.GetChartData().bookmarks;
    for (std::size_t bi = 0; bi < bookmarks.size(); ++bi)
    {
        const auto& bm = bookmarks[bi];
        const float progress = std::clamp(static_cast<float>(bm.timeMs) / static_cast<float>(totalMs), 0.0f, 1.0f);
        const float bmX      = trackX + progress * trackW;
        const sakura::core::Color flagCol =
            kBookmarkColors[static_cast<std::size_t>(bm.colorIndex) % kBookmarkColors.size()];

        renderer.DrawLine(bmX, OVERVIEW_Y + 0.0025f, bmX, OVERVIEW_Y + OVERVIEW_H - 0.0025f,
            flagCol, 0.0016f);

        float maxFlagW = std::min(0.044f, (trackX + trackW) - bmX);
        if (bi + 1 < bookmarks.size())
        {
            const float nextProg = std::clamp(
                static_cast<float>(bookmarks[bi + 1].timeMs) / static_cast<float>(totalMs), 0.0f, 1.0f);
            const float nextX = trackX + nextProg * trackW;
            maxFlagW = std::min(maxFlagW, std::max(0.006f, nextX - bmX - 0.002f));
        }
        if (maxFlagW >= 0.006f)
        {
            const float desiredW = bm.label.empty() ? 0.010f : 0.036f;
            const float flagW    = std::min(desiredW, maxFlagW);
            const sakura::core::NormRect flagRect{
                bmX,
                OVERVIEW_Y + 0.0025f,
                flagW,
                0.0132f
            };
            const sakura::core::Color flagShade{
                static_cast<std::uint8_t>((static_cast<int>(flagCol.r) * 4) / 5),
                static_cast<std::uint8_t>((static_cast<int>(flagCol.g) * 4) / 5),
                static_cast<std::uint8_t>((static_cast<int>(flagCol.b) * 4) / 5),
                236
            };
            renderer.DrawRoundedGradientRect(flagRect, 0.003f,
                flagCol, flagShade, flagCol, flagShade);

            if (!bm.label.empty() && flagW >= 0.018f && m_fontSmall != sakura::core::INVALID_HANDLE)
            {
                renderer.PushClipRect(flagRect);
                sakura::ui::VisualStyle::DrawTextEllipsis(
                    renderer, m_fontSmall, bm.label,
                    flagRect.x + flagRect.width * 0.5f,
                    flagRect.y + 0.0012f,
                    0.0096f,
                    std::max(0.006f, flagRect.width - 0.004f),
                    { 14, 18, 32, 248 },
                    sakura::core::TextAlign::Center);
                renderer.PopClipRect();
            }
        }
    }

    // 播放头鎏金发光竖线
    const int curMs = m_core.GetCurrentTimeMs();
    if (curMs >= 0)
    {
        const float progress = std::clamp(static_cast<float>(curMs) / static_cast<float>(totalMs), 0.0f, 1.0f);
        const float headX    = trackX + progress * trackW;
        renderer.DrawLine(headX, OVERVIEW_Y + 0.002f, headX, OVERVIEW_Y + OVERVIEW_H - 0.002f,
            palette.accent, 0.0022f);
    }

    renderer.PopClipRect();
}

// ── OnEvent ───────────────────────────────────────────────────────────────────

void SceneEditor::OnEvent(const SDL_Event& event)
{
    if (HandleDoctorOverlayEvent(event))
        return;

    if(m_propertyEditing){
        if(event.type==SDL_EVENT_KEY_DOWN && event.key.scancode==SDL_SCANCODE_ESCAPE){CloseProperties();return;}
        if(event.type==SDL_EVENT_KEY_DOWN && event.key.scancode==SDL_SCANCODE_TAB){
            size_t next=0;for(size_t i=0;i<m_propertyInputs.size();++i)if(m_propertyInputs[i]->IsFocused())next=(i+1)%m_propertyInputs.size();
            for(auto& i:m_propertyInputs)i->SetFocused(false);m_propertyInputs[next]->SetFocused(true);return;
        }
        for(auto& i:m_propertyInputs)i->HandleEvent(event);
        if(m_propertyEditing){m_propertyApply->HandleEvent(event);m_propertyCancel->HandleEvent(event);}return;
    }

    if(m_exitDialog){
        if(event.type==SDL_EVENT_KEY_DOWN&&event.key.scancode==SDL_SCANCODE_ESCAPE)m_exitDialog=false;
        else for(auto& button:m_exitButtons)if(button->HandleEvent(event))break;
        return;
    }
    // 追踪 Ctrl/Shift/Alt 键状态
    if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP)
    {
        bool pressed = (event.type == SDL_EVENT_KEY_DOWN);
        if (event.key.scancode == SDL_SCANCODE_LCTRL
         || event.key.scancode == SDL_SCANCODE_RCTRL)
        {
            m_ctrlHeld = pressed;
        }
        if (event.key.scancode == SDL_SCANCODE_LSHIFT
         || event.key.scancode == SDL_SCANCODE_RSHIFT)
        {
            m_shiftHeld = pressed;
        }
        if (event.key.scancode == SDL_SCANCODE_LALT
         || event.key.scancode == SDL_SCANCODE_RALT)
        {
            m_altHeld = pressed;
        }
    }

    // ── 预览模式事件（优先处理） ─────────────────────────────────────────────
    if (m_preview.IsActive())
    {
        m_preview.HandleEvent(event);
        return;  // 预览中不处理编辑器事件
    }

    // ── 键盘快捷键 ───────────────────────────────────────────────────────────
    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat)
    {
        const SDL_Scancode sc = event.key.scancode;

        // F5 → 从当前时间开始试玩
        if (sc == SDL_SCANCODE_F5)
        {
            m_core.StopPlayback();  // 停止编辑器播放
            StartFullPreview(m_core.GetCurrentTimeMs());
            sakura::ui::ToastManager::Instance().Show(
                "开始试玩 (ESC 退出)", sakura::ui::ToastType::Info);
            return;
        }

        // F6 → 从选中音符 -2s 处开始试玩
        if (sc == SDL_SCANCODE_F6)
        {
            int startMs = m_core.GetCurrentTimeMs();
            int sel = m_core.GetSelectedKbNote();
            if (sel >= 0 && sel < static_cast<int>(
                    m_core.GetChartData().keyboardNotes.size()))
            {
                startMs = m_core.GetChartData().keyboardNotes[sel].time - 2000;
            }
            startMs = std::max(0, startMs);
            m_core.StopPlayback();
            StartFullPreview(startMs);
            sakura::ui::ToastManager::Instance().Show(
                "试玩 (从 -2s 处) (ESC 退出)", sakura::ui::ToastType::Info);
            return;
        }

        if(sc==SDL_SCANCODE_F8){m_core.StopPlayback();m_preview.Start(m_core.GetCurrentTimeMs());return;}

        // ESC → 返回主菜单
        if (sc == SDL_SCANCODE_ESCAPE)
        {
            RequestExit();
            return;
        }

        // 空格 → 播放/暂停
        if (sc == SDL_SCANCODE_SPACE)
        {
            TogglePlayback();
            return;
        }

        // Ctrl+S → 保存
        if (m_ctrlHeld && !m_shiftHeld && sc == SDL_SCANCODE_S)
        {
            DoSave();
            return;
        }

        // Ctrl+Shift+S → 另存为（保存到当前难度的副本）
        if (m_ctrlHeld && m_shiftHeld && sc == SDL_SCANCODE_S)
        {
            const auto& info    = m_core.GetChartInfo();
            std::string newFile = info.folderPath + "/backup_" + m_core.GetDiffFile();
            bool ok = m_core.SaveChartTo(newFile, false);
            if (ok)
                sakura::ui::ToastManager::Instance().Show(
                    "备份已保存到: backup_" + m_core.GetDiffFile(),
                    sakura::ui::ToastType::Success);
            else
                sakura::ui::ToastManager::Instance().Show(
                    "备份保存失败", sakura::ui::ToastType::Error);
            return;
        }

        // Ctrl+Z → 撤销
        if (m_ctrlHeld && sc == SDL_SCANCODE_Z)
        {
            m_core.Undo();
            UpdateUndoRedoButtons();
            return;
        }

        // Ctrl+Y → 重做
        if (m_ctrlHeld && sc == SDL_SCANCODE_Y)
        {
            m_core.Redo();
            UpdateUndoRedoButtons();
            return;
        }

        // Ctrl+A → 全选双区音符
        if (m_ctrlHeld && sc == SDL_SCANCODE_A)
        {
            m_core.SelectAllNotes();
            const std::size_t totalSel = m_core.GetSelectedKbNotes().size() + m_core.GetSelectedMouseNotes().size();
            sakura::ui::ToastManager::Instance().Show(
                "已全选 " + std::to_string(totalSel) + " 枚双区音符",
                sakura::ui::ToastType::Info);
            return;
        }

        // Ctrl+C → 复制选中双区音符
        if (m_ctrlHeld && !m_shiftHeld && sc == SDL_SCANCODE_C)
        {
            if (m_core.CopySelection())
                sakura::ui::ToastManager::Instance().Show("已复制选区至工坊剪贴板", sakura::ui::ToastType::Success);
            else
                sakura::ui::ToastManager::Instance().Show("请先框选或点选音符后再复制", sakura::ui::ToastType::Info);
            return;
        }

        // Ctrl+V / Ctrl+Shift+V → 节拍/小节吸附粘贴（自动重映射 linkId）
        if (m_ctrlHeld && sc == SDL_SCANCODE_V)
        {
            const int pasted = m_core.PasteSelection(m_shiftHeld);
            if (pasted > 0)
                sakura::ui::ToastManager::Instance().Show(
                    "已粘贴 " + std::to_string(pasted) + " 枚音符" + (m_shiftHeld ? "（小节首拍对齐）" : ""),
                    sakura::ui::ToastType::Success);
            else
                sakura::ui::ToastManager::Instance().Show("剪贴板为空或目标位置存在重叠冲突", sakura::ui::ToastType::Info);
            return;
        }

        const bool ctrlDown    = m_ctrlHeld || ((event.key.mod & SDL_KMOD_CTRL) != 0);
        const bool altDown     = m_altHeld  || ((event.key.mod & SDL_KMOD_ALT)  != 0);
        const bool textFocused = IsTextInputFocused();

        // Alt+Left / Alt+Right → 在相邻段落书签间闪电跳转游标
        if (altDown && !ctrlDown && !textFocused &&
            (sc == SDL_SCANCODE_LEFT || sc == SDL_SCANCODE_RIGHT))
        {
            const auto& bookmarks = m_core.GetBookmarks();
            if (bookmarks.empty())
            {
                sakura::ui::ToastManager::Instance().Show(
                    "当前谱面暂无段落书签（按 M 添加）",
                    sakura::ui::ToastType::Info);
                return;
            }
            const int curMs = m_core.GetCurrentTimeMs();
            const int targetIdx = (sc == SDL_SCANCODE_LEFT)
                ? m_core.FindPreviousBookmarkIndex(curMs)
                : m_core.FindNextBookmarkIndex(curMs);
            if (targetIdx >= 0 && targetIdx < static_cast<int>(bookmarks.size()))
            {
                const auto& bm = bookmarks[static_cast<std::size_t>(targetIdx)];
                m_core.SetCurrentTimeMs(bm.timeMs);
                m_timeline.CenterOnTime(bm.timeMs);
                const std::string label = bm.label.empty() ? std::string("Bookmark") : bm.label;
                sakura::ui::ToastManager::Instance().Show(
                    "跳转书签: " + label + " (" + std::to_string(bm.timeMs) + " ms)",
                    sakura::ui::ToastType::Info);
            }
            else
            {
                sakura::ui::ToastManager::Instance().Show(
                    (sc == SDL_SCANCODE_LEFT) ? "已到达首个段落书签" : "已到达末尾段落书签",
                    sakura::ui::ToastType::Info);
            }
            return;
        }

        // M（无输入框焦点且未按修饰键）→ 添加/循环切换/移除段落书签 (Intro / Verse / Build / Drop / Finale)
        if (!ctrlDown && !altDown && !textFocused && sc == SDL_SCANCODE_M)
        {
            const std::string msg = m_core.CycleSectionBookmarkAt(std::max(0, m_core.GetCurrentTimeMs()));
            UpdateUndoRedoButtons();
            if (!msg.empty())
                sakura::ui::ToastManager::Instance().Show(msg, sakura::ui::ToastType::Success);
            return;
        }

        // Ctrl+M / Ctrl+Shift+M → 选区（或全谱）水平 / 垂直镜像
        if (ctrlDown && sc == SDL_SCANCODE_M)
        {
            if (!m_core.HasAnySelection())
                m_core.SelectAllNotes();
            const bool ok = m_shiftHeld ? m_core.MirrorSelectionVertical() : m_core.MirrorSelectionHorizontal();
            if (ok)
                sakura::ui::ToastManager::Instance().Show(
                    m_shiftHeld ? "已完成选区鼠标垂直镜像" : "已完成选区双区水平镜像",
                    sakura::ui::ToastType::Success);
            return;
        }

        // Ctrl+[ / Ctrl+] → 选区时间缩放 0.5x / 2.0x
        if (m_ctrlHeld && (sc == SDL_SCANCODE_LEFTBRACKET || sc == SDL_SCANCODE_RIGHTBRACKET))
        {
            const float factor = (sc == SDL_SCANCODE_LEFTBRACKET) ? 0.5f : 2.0f;
            if (m_core.ScaleSelectionTime(factor))
                sakura::ui::ToastManager::Instance().Show(
                    factor < 1.0f ? "已将选区时间加密缩放 0.5x" : "已将选区时间舒展缩放 2.0x",
                    sakura::ui::ToastType::Success);
            else
                sakura::ui::ToastManager::Instance().Show("请先框选多个音符后再执行时间缩放", sakura::ui::ToastType::Info);
            return;
        }

        // L → 优先绑定/解绑当前多选双区同押，无多选时回退游标 ±40ms 绑定
        if (!m_ctrlHeld && sc == SDL_SCANCODE_L)
        {
            if (!m_core.GetSelectedKbNotes().empty() && !m_core.GetSelectedMouseNotes().empty())
            {
                if (m_core.BindSelectionLinkChord())
                    sakura::ui::ToastManager::Instance().Show("已更新所选双区音符同押联动", sakura::ui::ToastType::Success);
                else
                    sakura::ui::ToastManager::Instance().Show("所选键盘与鼠标音符时间差过大，无法绑定同押", sakura::ui::ToastType::Warning);
                return;
            }
            auto data = m_core.GetChartData();
            const int t = m_core.GetCurrentTimeMs();
            std::vector<int> kbHits, msHits;
            int maxId = 0;
            for (int i = 0; i < static_cast<int>(data.keyboardNotes.size()); ++i) {
                maxId = std::max(maxId, data.keyboardNotes[i].linkId);
                if (std::abs(data.keyboardNotes[i].time - t) <= 40) kbHits.push_back(i);
            }
            for (int i = 0; i < static_cast<int>(data.mouseNotes.size()); ++i) {
                maxId = std::max(maxId, data.mouseNotes[i].linkId);
                if (std::abs(data.mouseNotes[i].time - t) <= 40) msHits.push_back(i);
            }
            if (kbHits.empty() || msHits.empty()) {
                sakura::ui::ToastManager::Instance().Show("请同时选中键鼠音符或在游标 ±40ms 放置双区音符后按 L", sakura::ui::ToastType::Info);
                return;
            }
            const bool unlink = data.keyboardNotes[kbHits.front()].linkId > 0;
            const int newId = unlink ? 0 : (maxId + 1);
            for (int idx : kbHits) data.keyboardNotes[idx].linkId = newId;
            for (int idx : msHits) data.mouseNotes[idx].linkId = newId;
            data.version = std::max(3, data.version);
            m_core.ExecuteCommand(std::make_unique<EditPropertiesCommand>(m_core, std::move(data), m_core.GetChartInfo()));
            sakura::ui::ToastManager::Instance().Show(unlink ? "已解除游标双区联动" : ("已绑定双区联动 #" + std::to_string(newId)), sakura::ui::ToastType::Success);
            return;
        }

        // V → 在当前游标添加/循环切换 SV 变速节点 (0.75x -> 1.00x -> 1.25x -> 1.50x -> 删除)
        if (!m_ctrlHeld && sc == SDL_SCANCODE_V)
        {
            auto data = m_core.GetChartData();
            const int t = std::max(0, m_core.QuantizeTime(m_core.GetCurrentTimeMs()));
            auto it = std::find_if(data.svPoints.begin(), data.svPoints.end(),
                [t](const auto& p) { return std::abs(p.time - t) <= 25; });
            std::string msg;
            if (it == data.svPoints.end()) {
                data.svPoints.push_back({ t, 1.25f, "linear" });
                msg = "已插入 SV 1.25x 节点";
            } else if (it->speed < 0.90f) { it->speed = 1.00f; msg = "SV 节点更新为 1.00x"; }
            else if (it->speed < 1.12f)   { it->speed = 1.25f; msg = "SV 节点更新为 1.25x"; }
            else if (it->speed < 1.38f)   { it->speed = 1.50f; msg = "SV 节点更新为 1.50x"; }
            else if (it->speed < 1.75f && !m_shiftHeld) { it->speed = 0.75f; msg = "SV 节点更新为 0.75x"; }
            else { data.svPoints.erase(it); msg = "已移除当前游标 SV 节点"; }
            std::stable_sort(data.svPoints.begin(), data.svPoints.end(), [](const auto& a, const auto& b) { return a.time < b.time; });
            m_core.ExecuteCommand(std::make_unique<EditPropertiesCommand>(m_core, std::move(data), m_core.GetChartInfo()));
            sakura::ui::ToastManager::Instance().Show(msg, sakura::ui::ToastType::Success);
            return;
        }

        // B → 在当前游标插入/微调 BPM 变速节点 (B: +5 BPM, Shift+B: -5 BPM)
        if (!m_ctrlHeld && sc == SDL_SCANCODE_B)
        {
            auto data = m_core.GetChartData();
            const int t = std::max(0, m_core.QuantizeTime(m_core.GetCurrentTimeMs()));
            const float step = m_shiftHeld ? -5.0f : 5.0f;
            auto it = std::find_if(data.timingPoints.begin(), data.timingPoints.end(),
                [t](const auto& p) { return std::abs(p.time - t) <= 25; });
            float newBpm = m_core.GetChartInfo().bpm;
            if (it == data.timingPoints.end()) {
                newBpm = std::clamp(std::round((newBpm + step) / 5.0f) * 5.0f, 30.0f, 400.0f);
                data.timingPoints.push_back({ t, newBpm, 4 });
            } else {
                it->bpm = std::clamp(it->bpm + step, 30.0f, 400.0f);
                newBpm = it->bpm;
            }
            std::stable_sort(data.timingPoints.begin(), data.timingPoints.end(), [](const auto& a, const auto& b) { return a.time < b.time; });
            auto info = m_core.GetChartInfo();
            if (!data.timingPoints.empty() && data.timingPoints.front().time == 0) info.bpm = data.timingPoints.front().bpm;
            m_core.ExecuteCommand(std::make_unique<EditPropertiesCommand>(m_core, std::move(data), std::move(info)));
            sakura::ui::ToastManager::Instance().Show("游标 BPM 节点: " + std::to_string(static_cast<int>(std::round(newBpm))), sakura::ui::ToastType::Success);
            return;
        }

        // G → 循环切换选中鼠标音符的协同按键修饰（无 -> Space -> A -> S -> D -> F -> RMB）
        if (!m_ctrlHeld && sc == SDL_SCANCODE_G)
        {
            const int msel = m_core.GetSelectedMouseNote();
            if (msel >= 0 && msel < static_cast<int>(m_core.GetChartData().mouseNotes.size())) {
                auto data = m_core.GetChartData();
                const int cur = data.mouseNotes[msel].requireLane;
                const int next = (cur == -1) ? 4 : (cur == 4 ? 0 : (cur == 0 ? 1 : (cur == 1 ? 2 : (cur == 2 ? 3 : (cur == 3 ? 5 : -1)))));
                data.mouseNotes[msel].requireLane = next;
                data.version = std::max(3, data.version);
                const char* name = (next == -1) ? "无修饰" : (next == 4 ? "需按住 Space" : (next == 5 ? "右键修饰" : "需按住轨道键"));
                m_core.ExecuteCommand(std::make_unique<EditPropertiesCommand>(m_core, std::move(data), m_core.GetChartInfo()));
                m_core.SelectMouseNote(msel);
                sakura::ui::ToastManager::Instance().Show(std::string("鼠标协同修饰：") + name, sakura::ui::ToastType::Success);
            }
            return;
        }

        // Enter → 完成当前进行中的 Slider
        if (sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER)
        {
            if (m_core.HasWipSlider())
            {
                m_core.FinalizeSlider();
                sakura::ui::ToastManager::Instance().Show(
                    "Slider 已完成", sakura::ui::ToastType::Success);
            }
            return;
        }

        // 1-4 → 切换音符工具（自动取消进行中的 Slider）
        if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_4)
        {
            if (m_core.HasWipSlider())
                m_core.CancelSlider();
            int toolIdx = sc - SDL_SCANCODE_1;
            m_core.SetNoteTool(
                static_cast<sakura::editor::NoteToolType>(toolIdx));
            UpdateToolButtons();
            return;
        }

        // Delete / Backspace → 批量删除当前选中的全部双区音符
        if (sc == SDL_SCANCODE_DELETE || sc == SDL_SCANCODE_BACKSPACE)
        {
            if (m_core.HasAnySelection())
            {
                const int deleted = m_core.DeleteSelection();
                sakura::ui::ToastManager::Instance().Show(
                    "已删除 " + std::to_string(deleted) + " 枚选中音符",
                    sakura::ui::ToastType::Info);
            }
            return;
        }

        // Ctrl+滚轮由 timeline 处理，但 Ctrl 单独按下时不做其他事
    }

    // ── 双行工具栏事件（命中消费后不穿透至画布） ────────────────────────────
    if (m_btnBack        && m_btnBack->HandleEvent(event))        return;
    if (m_btnDiffPrev    && m_btnDiffPrev->HandleEvent(event))    return;
    if (m_btnDiffNext    && m_btnDiffNext->HandleEvent(event))    return;
    if (m_btnDiffAdd     && m_btnDiffAdd->HandleEvent(event))     return;
    if (m_btnHeaderProps && m_btnHeaderProps->HandleEvent(event)) return;
    if (m_btnSave        && m_btnSave->HandleEvent(event))        return;
    if (m_btnExport      && m_btnExport->HandleEvent(event))      return;
    if (m_btnPublish     && m_btnPublish->HandleEvent(event))     return;

    if (m_btnPlay        && m_btnPlay->HandleEvent(event))        return;
    if (m_btnPreview     && m_btnPreview->HandleEvent(event))     return;
    if (m_btnUndo        && m_btnUndo->HandleEvent(event))        return;
    if (m_btnRedo        && m_btnRedo->HandleEvent(event))        return;
    for (auto& btn : m_toolBtns)
    {
        if (btn && btn->HandleEvent(event)) return;
    }
    if (m_btnDetectTempo && m_btnDetectTempo->HandleEvent(event)) return;
    if (m_btnSnapDec     && m_btnSnapDec->HandleEvent(event))     return;
    if (m_btnSnapInc     && m_btnSnapInc->HandleEvent(event))     return;
    if (m_btnDoctor      && m_btnDoctor->HandleEvent(event))      return;

    // ── 中下属性卡与右侧三段检视器按钮事件 ──────────────────────────────────
    if (m_btnProperties    && m_btnProperties->HandleEvent(event))    return;
    if (m_btnAddStageEvent && m_btnAddStageEvent->HandleEvent(event)) return;
    if (m_btnAddLyric      && m_btnAddLyric->HandleEvent(event))      return;
    if (m_btnBatchMirrorH  && m_btnBatchMirrorH->HandleEvent(event))  return;
    if (m_btnBatchMirrorV  && m_btnBatchMirrorV->HandleEvent(event))  return;
    if (m_btnBatchHalf     && m_btnBatchHalf->HandleEvent(event))     return;
    if (m_btnBatchDouble   && m_btnBatchDouble->HandleEvent(event))   return;
    if (m_btnBatchLink     && m_btnBatchLink->HandleEvent(event))     return;

    if (HandleOverviewAxisEvent(event))
        return;

    // ── 时间轴事件（可能消费事件） ───────────────────────────────────────────
    m_mouseArea.HandleEvent(event);
    m_timeline.HandleEvent(event);
}

} // namespace sakura::scene
