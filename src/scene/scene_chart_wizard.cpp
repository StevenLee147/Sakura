// scene_chart_wizard.cpp — 新建谱面向导实现

#include "scene_chart_wizard.h"
#include "core/paths.h"
#include "game/chart_converter.h"
#include "utils/encoding.h"
#include "utils/file_io.h"
#include "utils/utf8_path.h"
#include "scene_menu.h"
#include "scene_editor.h"
#include "core/resource_manager.h"
#include "utils/logger.h"
#include "core/theme.h"
#include "ui/toast.h"
#include "ui/visual_style.h"

#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <thread>
#include <vector>

#ifdef DrawText
#undef DrawText
#endif

namespace fs   = std::filesystem;
using     json = nlohmann::json;

namespace sakura::scene
{

// ═════════════════════════════════════════════════════════════════════════════
// 构造
// ═════════════════════════════════════════════════════════════════════════════

SceneChartWizard::SceneChartWizard(SceneManager& mgr)
    : m_manager(mgr)
{
}

// ═════════════════════════════════════════════════════════════════════════════
// OnEnter
// ═════════════════════════════════════════════════════════════════════════════

void SceneChartWizard::OnEnter()
{
    LOG_INFO("[SceneChartWizard] 进入新建谱面向导");

    m_importingExternal     = false;
    m_tempoCandidates.clear();
    m_selectedTempoCandidate = -1;
    m_tempoAnalyzing         = false;
    m_tempoStatusText.clear();
    m_lastAnalyzedAudioPath.clear();
    if (m_tempoMailbox)
    {
        std::scoped_lock lock(m_tempoMailbox->mutex);
        ++m_tempoMailbox->latestRequestId;
        m_tempoMailbox->hasResult = false;
    }

    auto& rm     = sakura::core::ResourceManager::GetInstance();
    m_fontTitle  = rm.GetDefaultFontHandle();
    m_fontLabel  = rm.GetDefaultFontHandle();

    SetupFields();
    SetupButtons();
    FocusField(0);
}

// ═════════════════════════════════════════════════════════════════════════════
// OnExit
// ═════════════════════════════════════════════════════════════════════════════

void SceneChartWizard::OnExit()
{
    if (m_tempoMailbox)
    {
        std::scoped_lock lock(m_tempoMailbox->mutex);
        ++m_tempoMailbox->latestRequestId;
        m_tempoMailbox->hasResult = false;
    }
    // 停止所有文本输入
    for (auto& f : m_fields)
        if (f) f->SetFocused(false);
    LOG_INFO("[SceneChartWizard] 退出向导");
}

// ═════════════════════════════════════════════════════════════════════════════
// SetupFields
// ═════════════════════════════════════════════════════════════════════════════

void SceneChartWizard::SetupFields()
{
    // 表单区域
    constexpr float FORM_LEFT  = 0.38f;  // 输入框左边缘
    constexpr float FORM_W     = 0.33f;  // 输入框宽度
    constexpr float FIELD_H    = 0.044f;
    constexpr float FIELD_Y0   = 0.175f;
    constexpr float FIELD_STEP = 0.068f;

    const char* placeholders[FIELD_COUNT] = {
        "必填：歌曲标题（如 Cherry Blossoms）",
        "可选：作曲家/艺术家",
        "必填：BPM（如 120 或 120.5）",
        "可选：初始偏移（毫秒，如 0）",
        "必填：难度名称（如 Normal）",
        "必填：点击右侧添加，选择音乐源文件",
        "可选：点击右侧添加，选择封面源文件",
        "可选：点击右侧添加，选择背景源文件",
        "自动生成（可修改输出目录）"
    };

    for (int i = 0; i < FIELD_COUNT; ++i)
    {
        const float y = FIELD_Y0 + i * FIELD_STEP;
        const float w = (i == FIELD_BPM || i == FIELD_OFFSET) ? 0.145f : FORM_W;
        m_fields[i] = std::make_unique<sakura::ui::InputField>(
            sakura::core::NormRect{ FORM_LEFT, y, w, FIELD_H },
            placeholders[i],
            m_fontLabel,
            0.020f);
        m_fields[i]->SetMaxLength(200);
    }

    // 默认值
    m_fields[FIELD_BPM]->SetText("120");
    m_fields[FIELD_OFFSET]->SetText("0");
    m_fields[FIELD_DIFF_NAME]->SetText("Normal");

    // 当曲名变化时，自动更新输出目录
    m_fields[FIELD_TITLE]->SetOnChange([this](const std::string& title) {
        if (!title.empty())
        {
            std::string slug = Slugify(title);
            m_fields[FIELD_OUTPUT_DIR]->SetText(sakura::core::Paths::User("charts/" + slug));
        }
    });

    // 当音乐源文件路径变化时，异步运行智能 BPM / 偏移分析
    m_fields[FIELD_MUSIC_SRC]->SetOnChange([this](const std::string& musicPath) {
        StartAsyncTempoAnalysis(musicPath);
    });
}

// ═════════════════════════════════════════════════════════════════════════════
// SetupButtons
// ═════════════════════════════════════════════════════════════════════════════

void SceneChartWizard::SetupButtons()
{
    m_btnImportExternal = std::make_unique<sakura::ui::Button>(
        sakura::core::NormRect{ 0.635f, 0.056f, 0.205f, 0.044f },
        "转换 .pez / .osz / .sm", m_fontLabel, 0.0175f, 0.008f);
    sakura::ui::VisualStyle::ApplyButton(m_btnImportExternal.get(), sakura::ui::ButtonVariant::Accent);
    m_btnImportExternal->SetOnClick([this]()
    {
        OpenExternalChartDialog();
    });

    m_btnCreate = std::make_unique<sakura::ui::Button>(
        sakura::core::NormRect{ 0.38f, 0.802f, 0.20f, 0.054f },
        "创建谱面", m_fontTitle, 0.022f, 0.010f);
    sakura::ui::VisualStyle::ApplyButton(m_btnCreate.get(), sakura::ui::ButtonVariant::Primary);
    m_btnCreate->SetOnClick([this]() { ValidateAndCreate(); });

    m_btnCancel = std::make_unique<sakura::ui::Button>(
        sakura::core::NormRect{ 0.60f, 0.802f, 0.20f, 0.054f },
        "取消", m_fontTitle, 0.022f, 0.010f);
    sakura::ui::VisualStyle::ApplyButton(m_btnCancel.get(), sakura::ui::ButtonVariant::Secondary);
    m_btnCancel->SetOnClick([this]() {
        m_manager.SwitchScene(
            std::make_unique<SceneMenu>(m_manager),
            TransitionType::SlideRight, 0.4f);
    });

    // 资源添加按钮（音乐/封面/背景）
    const float btnX[3] = { 0.72f, 0.72f, 0.72f };
    const float btnY[3] = { 0.515f, 0.583f, 0.651f };
    for (int i = 0; i < 3; ++i)
    {
        m_btnPickResource[i] = std::make_unique<sakura::ui::Button>(
            sakura::core::NormRect{ btnX[i], btnY[i], 0.08f, 0.044f },
            "添加", m_fontLabel, 0.018f, 0.007f);
        sakura::ui::VisualStyle::ApplyButton(m_btnPickResource[i].get(), sakura::ui::ButtonVariant::Accent);
        m_btnPickResource[i]->SetOnClick([this, i]()
        {
            OpenResourceFileDialog(FIELD_MUSIC_SRC + i);
        });
    }

    RebuildTempoCandidateButtons();
}

// ═════════════════════════════════════════════════════════════════════════════
// FocusField
// ═════════════════════════════════════════════════════════════════════════════

void SceneChartWizard::FocusField(int index)
{
    for (int i = 0; i < FIELD_COUNT; ++i)
        if (m_fields[i]) m_fields[i]->SetFocused(i == index);
    m_focusedField = index;
}

// ═════════════════════════════════════════════════════════════════════════════
// OnUpdate
// ═════════════════════════════════════════════════════════════════════════════

void SceneChartWizard::OnUpdate(float dt)
{
    for (auto& f : m_fields) if (f) f->Update(dt);
    if (m_btnImportExternal) m_btnImportExternal->Update(dt);
    if (m_btnCreate) m_btnCreate->Update(dt);
    if (m_btnCancel) m_btnCancel->Update(dt);
    for (auto& btn : m_btnPickResource)
        if (btn) btn->Update(dt);
    for (auto& pill : m_btnTempoCandidates)
        if (pill) pill->Update(dt);

    if (m_errorTimer > 0.0f)
        m_errorTimer -= dt;

    ApplyPendingDialogResults();
    PollTempoAnalysisResult();
}

// ═════════════════════════════════════════════════════════════════════════════
// OnRender
// ═════════════════════════════════════════════════════════════════════════════

void SceneChartWizard::OnRender(sakura::core::Renderer& renderer)
{
    const auto& palette = sakura::core::Theme::GetInstance().Colors();
    sakura::ui::VisualStyle::DrawSceneBackground(renderer);
    sakura::ui::VisualStyle::DrawPanel(renderer, { 0.17f, 0.148f, 0.67f, 0.730f }, false, true);

    // 标题与徽章
    if (m_fontTitle != sakura::core::INVALID_HANDLE)
    {
        sakura::ui::VisualStyle::DrawBadgePill(renderer, { 0.43f, 0.022f, 0.14f, 0.026f }, "CHART STUDIO",
            m_fontLabel, 0.013f, { 36, 28, 56, 195 }, palette.gildedHairline, palette.accent);
        renderer.DrawText(m_fontTitle, "新建谱面向导",
            0.5f, 0.056f, 0.040f,
            palette.text,
            sakura::core::TextAlign::Center);

        renderer.DrawText(m_fontTitle, "配置曲目元数据与音频封面资源，创建后自动进入制谱工作台",
            0.5f, 0.104f, 0.0185f,
            palette.textDim,
            sakura::core::TextAlign::Center);
    }

    sakura::ui::VisualStyle::DrawGildedDivider(renderer, 0.22f, 0.79f, 0.138f, 0.78f);

    // 字段标签 + 输入框
    const char* labelTexts[FIELD_COUNT] = {
        "曲名", "作曲 / 艺术家", "基准 BPM", "初始偏移 (ms)", "难度名称",
        "音乐源文件", "封面源文件", "背景源文件", "输出目录"
    };
    constexpr float LABEL_X    = 0.362f;
    constexpr float FIELD_H    = 0.044f;
    constexpr float LABEL_SIZE = 0.0195f;
    constexpr float FIELD_Y0   = 0.175f;
    constexpr float FIELD_STEP = 0.068f;

    const bool required[FIELD_COUNT] = { true, false, true, false, true, true, false, false, false };

    for (int i = 0; i < FIELD_COUNT; ++i)
    {
        const float y = FIELD_Y0 + static_cast<float>(i) * FIELD_STEP;
        const bool focused = (i == m_focusedField);
        if (focused)
        {
            const float rowW = (i == FIELD_BPM || i == FIELD_OFFSET) ? 0.326f : 0.610f;
            renderer.DrawRoundedGradientRect({ 0.205f, y - 0.006f, rowW, FIELD_H + 0.012f }, 0.009f,
                { 42, 32, 64, 95 }, { 26, 24, 48, 55 }, { 42, 32, 64, 95 }, { 26, 24, 48, 55 });
        }

        // 标签
        if (m_fontLabel != sakura::core::INVALID_HANDLE)
        {
            const sakura::core::Color labelColor = focused ? palette.accent : palette.textDim;
            renderer.DrawText(m_fontLabel, labelTexts[i],
                LABEL_X, y + (FIELD_H - LABEL_SIZE) * 0.5f, LABEL_SIZE,
                labelColor,
                sakura::core::TextAlign::Right);

            if (required[i])
            {
                renderer.DrawCircleFilled(LABEL_X + 0.008f, y + FIELD_H * 0.5f, 0.0032f,
                    palette.primary, 16);
            }
        }

        // 输入框
        if (m_fields[i]) m_fields[i]->Render(renderer);
    }

    // 快捷键提示
    if (m_fontLabel != sakura::core::INVALID_HANDLE)
    {
        renderer.DrawText(m_fontLabel,
            "Tab / Shift+Tab 切换字段   ·   Enter 下一项 / 提交   ·   ESC 返回主菜单",
            0.5f, 0.772f, 0.0155f,
            palette.textMuted,
            sakura::core::TextAlign::Center);
    }

    // 智能 BPM / 偏移候选面板
    sakura::ui::VisualStyle::DrawGlassCard(renderer,
        { 0.534f, 0.305f, 0.281f, 0.122f },
        { 28, 24, 52, 175 }, { 18, 20, 40, 195 },
        { 246, 198, 218, 95 }, { 126, 138, 178, 55 },
        0.010f, 0.28f);
    if (m_tempoAnalyzing && m_fontLabel != sakura::core::INVALID_HANDLE)
    {
        sakura::ui::VisualStyle::DrawBadgePill(renderer,
            { 0.550f, 0.346f, 0.249f, 0.040f },
            "正在分析音频 BPM 与首拍偏移...",
            m_fontLabel, 0.0145f,
            { 44, 34, 72, 220 }, palette.gildedHairline, palette.accent);
    }
    else if (!m_tempoCandidates.empty())
    {
        for (auto& pill : m_btnTempoCandidates)
            if (pill) pill->Render(renderer);
    }
    else if (m_fontLabel != sakura::core::INVALID_HANDLE)
    {
        const std::string hint = m_tempoStatusText.empty()
            ? "选择音乐后自动检测 Top-3 节拍候选"
            : m_tempoStatusText;
        sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_fontLabel, hint,
            0.6745f, 0.356f, 0.0142f, 0.260f,
            palette.textMuted, sakura::core::TextAlign::Center);
    }

    // 按钮
    if (m_btnImportExternal) m_btnImportExternal->Render(renderer);
    for (auto& btn : m_btnPickResource)
        if (btn) btn->Render(renderer);
    if (m_btnCreate) m_btnCreate->Render(renderer);
    if (m_btnCancel) m_btnCancel->Render(renderer);

    // 错误信息气泡
    if (m_errorTimer > 0.0f && !m_errorMsg.empty() && m_fontLabel != sakura::core::INVALID_HANDLE)
    {
        sakura::ui::VisualStyle::DrawBadgePill(renderer, { 0.25f, 0.892f, 0.50f, 0.042f },
            m_errorMsg, m_fontLabel, 0.0175f,
            { 88, 24, 38, 225 }, { 255, 120, 140, 215 }, { 255, 228, 232, 245 });
    }
}

// ═════════════════════════════════════════════════════════════════════════════
// OnEvent
// ═════════════════════════════════════════════════════════════════════════════

void SceneChartWizard::OnEvent(const SDL_Event& event)
{
    if (event.type == SDL_EVENT_DROP_FILE && event.drop.data)
    {
        std::string droppedPath = event.drop.data;
        std::string ext = sakura::utils::PathToUtf8(sakura::utils::Utf8ToPath(droppedPath).extension());
        std::transform(ext.begin(), ext.end(), ext.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if ((ext == ".ogg" || ext == ".mp3" || ext == ".wav" || ext == ".flac") && m_fields[FIELD_MUSIC_SRC])
        {
            m_fields[FIELD_MUSIC_SRC]->SetText(droppedPath);
            StartAsyncTempoAnalysis(droppedPath);
            return;
        }
        ImportExternalChartFile(droppedPath);
        return;
    }

    // 先分发到按钮
    for (auto& pill : m_btnTempoCandidates)
    {
        if (pill && pill->HandleEvent(event))
            return;
    }
    if (m_btnImportExternal) m_btnImportExternal->HandleEvent(event);
    if (m_btnCreate) m_btnCreate->HandleEvent(event);
    if (m_btnCancel) m_btnCancel->HandleEvent(event);
    for (auto& btn : m_btnPickResource)
        if (btn) btn->HandleEvent(event);

    // 全局键盘
    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat)
    {
        const SDL_Scancode sc = event.key.scancode;

        if (sc == SDL_SCANCODE_ESCAPE)
        {
            m_manager.SwitchScene(
                std::make_unique<SceneMenu>(m_manager),
                TransitionType::SlideRight, 0.4f);
            return;
        }

        if (sc == SDL_SCANCODE_TAB)
        {
            // Shift+Tab = 向前，Tab = 向后
            bool shift = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
            int next = m_focusedField + (shift ? -1 : 1);
            if (next < 0)           next = FIELD_COUNT - 1;
            if (next >= FIELD_COUNT) next = 0;
            FocusField(next);
            return;
        }

        if (sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER)
        {
            // 若在最后一个字段 Enter = 提交；否则移到下一字段
            if (m_focusedField == FIELD_COUNT - 1)
            {
                ValidateAndCreate();
            }
            else
            {
                FocusField(m_focusedField + 1);
            }
            return;
        }
    }

    // 分发到各输入框
    for (int i = 0; i < FIELD_COUNT; ++i)
    {
        if (!m_fields[i]) continue;
        if (m_fields[i]->HandleEvent(event))
        {
            // 输入框被点击时更新聚焦索引
            if (m_fields[i]->IsFocused())
                m_focusedField = i;
            break;
        }
    }
}

// ═════════════════════════════════════════════════════════════════════════════
// ShowError
// ═════════════════════════════════════════════════════════════════════════════

void SceneChartWizard::ShowError(const std::string& msg)
{
    m_errorMsg   = msg;
    m_errorTimer = 4.0f;
    LOG_WARN("[SceneChartWizard] 错误: {}", msg);
}

// ═════════════════════════════════════════════════════════════════════════════
// Slugify
// ═════════════════════════════════════════════════════════════════════════════

std::string SceneChartWizard::Slugify(const std::string& title)
{
    std::string result;
    for (unsigned char c : title)
    {
        if (c >= 128) // Preserve UTF-8 titles instead of collapsing every CJK title to "chart".
            result += static_cast<char>(c);
        else if (std::isalnum(c))
            result += static_cast<char>(std::tolower(c));
        else if (std::isspace(c) || c == '-' || c == '_')
            result += '_';
    }
    if (result.empty()) result = "chart";
    return result;
}

// ═════════════════════════════════════════════════════════════════════════════
// ValidateAndCreate
// ═════════════════════════════════════════════════════════════════════════════

bool SceneChartWizard::ValidateAndCreate()
{
    if (!m_fields[FIELD_TITLE] || !m_fields[FIELD_BPM]
        || !m_fields[FIELD_DIFF_NAME] || !m_fields[FIELD_OUTPUT_DIR])
        return false;

    // 验证必填字段
    std::string title          = m_fields[FIELD_TITLE]->GetText();
    std::string artist         = m_fields[FIELD_ARTIST] ? m_fields[FIELD_ARTIST]->GetText() : "";
    std::string bpmStr         = m_fields[FIELD_BPM]->GetText();
    std::string offsetStr      = m_fields[FIELD_OFFSET] ? m_fields[FIELD_OFFSET]->GetText() : "0";
    std::string diffName       = m_fields[FIELD_DIFF_NAME]->GetText();
    std::string musicSource    = m_fields[FIELD_MUSIC_SRC] ? m_fields[FIELD_MUSIC_SRC]->GetText() : "";
    std::string coverSource    = m_fields[FIELD_COVER_SRC] ? m_fields[FIELD_COVER_SRC]->GetText() : "";
    std::string backgroundSource = m_fields[FIELD_BG_SRC] ? m_fields[FIELD_BG_SRC]->GetText() : "";
    std::string outFolder      = m_fields[FIELD_OUTPUT_DIR]->GetText();

    if (title.empty())
    {
        ShowError("曲名不能为空");
        FocusField(FIELD_TITLE);
        return false;
    }

    float bpm = 120.0f;
    try { size_t used=0;bpm = std::stof(bpmStr,&used);if(used!=bpmStr.size())bpm=0; } catch (...) {bpm=0;}
    if (!std::isfinite(bpm) || bpm < 10.0f || bpm > 999.0f)
    {
        ShowError("BPM 必须在 10~999 之间");
        FocusField(FIELD_BPM);
        return false;
    }

    int offsetMs = 0;
    try { size_t used=0;offsetMs = std::stoi(offsetStr,&used);if(used!=offsetStr.size() || std::abs(static_cast<long long>(offsetMs))>60000)throw std::invalid_argument("offset"); } catch (...) {ShowError("偏移必须为 −60000 到 60000 的整数");return false;}

    if (diffName.empty())
    {
        ShowError("难度名称不能为空");
        FocusField(FIELD_DIFF_NAME);
        return false;
    }

    if (outFolder.empty())
    {
        outFolder = sakura::core::Paths::User("charts/" + Slugify(title));
    }

    const fs::path outFolderPath = sakura::utils::Utf8ToPath(outFolder);
    if(fs::exists(outFolderPath/"info.json")){ShowError("该目录已有谱面，请选择一个新目录");return false;}
    if(musicSource.empty()){ShowError("请选择音乐文件");FocusField(FIELD_MUSIC_SRC);return false;}
    // 生成难度文件名
    std::string diffFile = Slugify(diffName) + ".json";

    const fs::path staging=sakura::utils::Utf8ToPath(outFolder+".creating-"+std::to_string(SDL_GetTicksNS()));
    try{
        if(fs::exists(outFolderPath)&&!fs::is_empty(outFolderPath)){ShowError("请选择空目录，避免覆盖已有文件");return false;}
        if(!CreateChartFiles(sakura::utils::PathToUtf8(staging),title,artist,bpm,offsetMs,diffName,musicSource,coverSource,backgroundSource)){
            std::error_code cleanup;fs::remove_all(staging,cleanup);return false;
        }
        if(fs::exists(outFolderPath))fs::remove(outFolderPath); // confirmed empty above
        fs::rename(staging,outFolderPath);
    }catch(const std::exception& e){std::error_code cleanup;fs::remove_all(staging,cleanup);ShowError(std::string("创建失败：")+e.what());return false;}

    sakura::ui::ToastManager::Instance().Show(
        "谱面已创建，正在打开编辑器...", sakura::ui::ToastType::Success);

    m_manager.SwitchScene(
        std::make_unique<SceneEditor>(m_manager, outFolder, diffFile),
        TransitionType::SlideLeft, 0.4f);
    return true;
}

// ═════════════════════════════════════════════════════════════════════════════
// CreateChartFiles
// ═════════════════════════════════════════════════════════════════════════════

bool SceneChartWizard::CreateChartFiles(const std::string& folderPath,
                                        const std::string& title,
                                        const std::string& artist,
                                        float bpm, int offsetMs,
                                        const std::string& diffName,
                                        const std::string& musicSourceFile,
                                        const std::string& coverSourceFile,
                                        const std::string& backgroundSourceFile)
{
    const fs::path folderFsPath = sakura::utils::Utf8ToPath(folderPath);
    try
    {
        // 创建目录
        fs::create_directories(folderFsPath);
        LOG_INFO("[SceneChartWizard] 创建目录: {}", folderPath);
    }
    catch (const fs::filesystem_error& e)
    {
        ShowError("无法创建目录: " + std::string(e.what()));
        return false;
    }

    std::string chartId  = Slugify(title);
    std::string diffFile = Slugify(diffName) + ".json";
    std::string musicFileName;
    std::string coverFileName;
    std::string backgroundFileName;

    if (!CopyResourceToChartFolder(
            musicSourceFile, folderPath, "music", ".ogg", "音乐文件",
            { ".ogg", ".mp3", ".wav", ".flac" }, musicFileName))
        return false;
    if (!CopyResourceToChartFolder(
            coverSourceFile, folderPath, "cover", ".png", "封面文件",
            { ".png", ".jpg", ".jpeg", ".webp", ".bmp" }, coverFileName, true))
        return false;
    if (!CopyResourceToChartFolder(
            backgroundSourceFile, folderPath, "bg", ".png", "背景文件",
            { ".png", ".jpg", ".jpeg", ".webp", ".bmp" }, backgroundFileName, true))
        return false;

    // ── 写 info.json ──────────────────────────────────────────────────────────
    {
        json info;
        info["version"]         = 2;
        info["id"]              = chartId;
        info["title"]           = title;
        info["artist"]          = artist.empty() ? "Unknown" : artist;
        info["charter"]         = "Me";
        info["source"]          = "";
        info["tags"]            = json::array();
        info["music_file"]      = musicFileName;
        info["cover_file"]      = coverFileName;
        info["background_file"] = backgroundFileName;
        info["preview_time"]    = 0;
        info["bpm"]             = bpm;
        info["offset"]          = offsetMs;

        json diff;
        diff["name"]             = diffName;
        diff["level"]            = 5.0f;
        diff["chart_file"]       = diffFile;
        diff["note_count"]       = 0;
        diff["hold_count"]       = 0;
        diff["mouse_note_count"] = 0;
        info["difficulties"]     = json::array({ diff });

        const fs::path infoPath = folderFsPath / "info.json";
        if (!sakura::utils::AtomicWrite(infoPath,info.dump(2)))
        {
            ShowError("无法写入 info.json");
            return false;
        }

        LOG_INFO("[SceneChartWizard] 写入 info.json: {}", sakura::utils::PathToUtf8(infoPath));
    }

    // ── 写空难度文件 ──────────────────────────────────────────────────────────
    {
        json chart;
        chart["version"] = 2;

        json tp;
        tp["time"]           = 0;
        tp["bpm"]            = bpm;
        tp["time_signature"] = json::array({ 4, 4 });
        chart["timing_points"] = json::array({ tp });

        chart["sv_points"]       = json::array();
        chart["keyboard_notes"]  = json::array();
        chart["mouse_notes"]     = json::array();

        const fs::path chartPath = folderFsPath / sakura::utils::Utf8ToPath(diffFile);
        if (!sakura::utils::AtomicWrite(chartPath,chart.dump(2)))
        {
            ShowError("无法写入难度文件: " + diffFile);
            return false;
        }

        LOG_INFO("[SceneChartWizard] 写入难度文件: {}", sakura::utils::PathToUtf8(chartPath));
    }

    return true;
}

bool SceneChartWizard::CopyResourceToChartFolder(const std::string& sourcePath,
                                                 const std::string& folderPath,
                                                 const std::string& standardBaseName,
                                                 const std::string& defaultExtension,
                                                 const std::string& resourceLabel,
                                                 const std::vector<std::string>& allowedExtensions,
                                                 std::string& outFileName,
                                                 bool convertToPng)
{
    auto normalizeExtension = [](const std::string& ext, const std::string& fallback) -> std::string
    {
        std::string lower = ext.empty() ? fallback : ext;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c)
        {
            return static_cast<char>(std::tolower(c));
        });
        if (lower.empty()) lower = fallback;
        if (lower.empty() || lower[0] != '.') lower.insert(lower.begin(), '.');
        if (lower.size() <= 1) return fallback;
        for (size_t i = 1; i < lower.size(); ++i)
        {
            if (!std::isalnum(static_cast<unsigned char>(lower[i])))
                return fallback;
        }
        return lower;
    };

    // 如果需要转 PNG，始终输出 .png 文件名
    if (convertToPng)
        outFileName = standardBaseName + ".png";
    else
        outFileName = standardBaseName + normalizeExtension("", defaultExtension);
    if (sourcePath.empty()) {outFileName.clear();return true;}

    fs::path source = sakura::utils::Utf8ToPath(sourcePath);
    if (!fs::exists(source) || !fs::is_regular_file(source))
    {
        ShowError(resourceLabel + "不存在或不可读");
        return false;
    }

    std::string ext = normalizeExtension(sakura::utils::PathToUtf8(source.extension()), defaultExtension);
    if (!allowedExtensions.empty())
    {
        bool matched = std::any_of(allowedExtensions.begin(), allowedExtensions.end(),
            [&ext](const std::string& allowed)
            {
                return ext == allowed;
            });
        if (!matched)
        {
            ShowError(resourceLabel + "格式不支持: " + ext);
            return false;
        }
    }
    if (!convertToPng)
        outFileName = standardBaseName + ext;
    // convertToPng 情况下 outFileName 已在前面设置为 standardBaseName + ".png"

    const fs::path folderFs = sakura::utils::Utf8ToPath(folderPath);
    fs::path target = folderFs / sakura::utils::Utf8ToPath(outFileName);
    try
    {
        if (convertToPng)
        {
            // 通过 SDL_image 加载再保存，去除所有特殊元数据，确保与 SDL_Renderer 兼容
            const std::string sourceUtf8Path = sakura::utils::PathToUtf8(source);
            const std::string targetUtf8Path = sakura::utils::PathToUtf8(target);
            SDL_Surface* surface = IMG_Load(sourceUtf8Path.c_str());
            if (surface)
            {
                bool saved = IMG_SavePNG(surface, targetUtf8Path.c_str());
                SDL_DestroySurface(surface);
                if (saved)
                {
                    LOG_INFO("[SceneChartWizard] 已转换{}为 PNG: {} -> {}", resourceLabel, sourcePath, targetUtf8Path);
                    return true;
                }
                LOG_WARN("[SceneChartWizard] IMG_SavePNG 失败 ({}), 回退到直接复制", SDL_GetError());
            }
            else
            {
                LOG_WARN("[SceneChartWizard] IMG_Load 失败 ({}), 回退到直接复制", SDL_GetError());
            }
            // 回退：直接复制（保留原扩展名）
            outFileName = standardBaseName + ext;
            target = folderFs / sakura::utils::Utf8ToPath(outFileName);
        }

        if (fs::exists(target) && fs::equivalent(source, target))
            return true;

        fs::copy_file(source, target, fs::copy_options::overwrite_existing);
        LOG_INFO("[SceneChartWizard] 已复制{}: {} -> {}", resourceLabel, sourcePath, sakura::utils::PathToUtf8(target));
    }
    catch (const fs::filesystem_error& e)
    {
        ShowError("复制" + resourceLabel + "失败: " + std::string(e.what()));
        return false;
    }
    return true;
}

void SceneChartWizard::OpenResourceFileDialog(int fieldIndex)
{
    struct DialogRequest
    {
        std::shared_ptr<DialogMailbox> mailbox;
        int field = -1;
    };

    auto req = std::make_unique<DialogRequest>();
    req->mailbox = m_mailbox;
    req->field  = fieldIndex;
    SDL_ClearError();
    SDL_ShowOpenFileDialog(
        [](void* userdata, const char* const* filelist, int)
        {
            std::unique_ptr<DialogRequest> holder(static_cast<DialogRequest*>(userdata));
            if (!holder) return;
            std::lock_guard lock(holder->mailbox->mutex);
            if (!filelist)
            {
                const char* err = SDL_GetError();
                holder->mailbox->results.push_back({-1,"",std::string("打开文件选择器失败: ") + (err ? err : "未知错误")});
                return;
            }
            if (filelist[0] == nullptr) return; // 用户主动取消，属于正常行为
            holder->mailbox->results.push_back({holder->field,filelist[0],""});
        },
        req.release(),
        nullptr, nullptr, 0, nullptr, false);
    const char* err = SDL_GetError();
    if (err && err[0] != '\0')
        QueueResourceFileError(std::string("打开文件选择器失败: ") + err);
}

void SceneChartWizard::OpenExternalChartDialog()
{
    if (m_importingExternal) return;

    static const SDL_DialogFileFilter kFilters[] = {
        { "External Charts (.pez; .osz; .sm; .osu)", "pez;osz;sm;osu;json" }
    };

    auto holderPtr = std::make_unique<std::shared_ptr<DialogMailbox>>(m_mailbox);
    SDL_ClearError();
    SDL_ShowOpenFileDialog(
        [](void* userdata, const char* const* filelist, int)
        {
            std::unique_ptr<std::shared_ptr<DialogMailbox>> holder(
                static_cast<std::shared_ptr<DialogMailbox>*>(userdata));
            if (!holder || !*holder) return;
            std::lock_guard lock((*holder)->mutex);
            if (!filelist)
            {
                const char* err = SDL_GetError();
                (*holder)->results.push_back(PendingDialogResult{
                    -1, "", std::string("打开文件选择器失败: ") + (err ? err : "未知错误"), false });
                return;
            }
            if (filelist[0] == nullptr) return; // 用户主动取消
            (*holder)->results.push_back(PendingDialogResult{ -1, filelist[0], "", true });
        },
        holderPtr.release(),
        SDL_GetKeyboardFocus(),
        kFilters,
        1,
        nullptr,
        false);

    const char* err = SDL_GetError();
    if (err && err[0] != '\0')
        QueueResourceFileError(std::string("打开文件选择器失败: ") + err);
}

void SceneChartWizard::QueueResourceFileSelection(int fieldIndex, const std::string& filePath)
{
    std::scoped_lock lock(m_mailbox->mutex);
    m_mailbox->results.push_back(PendingDialogResult{ fieldIndex, filePath, "", false });
}

void SceneChartWizard::QueueExternalChartSelection(const std::string& filePath)
{
    std::scoped_lock lock(m_mailbox->mutex);
    m_mailbox->results.push_back(PendingDialogResult{ -1, filePath, "", true });
}

void SceneChartWizard::QueueResourceFileError(const std::string& errorMsg)
{
    std::scoped_lock lock(m_mailbox->mutex);
    m_mailbox->results.push_back(PendingDialogResult{ -1, "", errorMsg, false });
}

void SceneChartWizard::ApplyPendingDialogResults()
{
    std::vector<PendingDialogResult> pending;
    {
        std::scoped_lock lock(m_mailbox->mutex);
        if (m_mailbox->results.empty()) return;
        pending.swap(m_mailbox->results);
    }

    for (const auto& item : pending)
    {
        if (!item.errorMessage.empty())
        {
            ShowError(item.errorMessage);
            continue;
        }
        if (item.isExternalImport)
        {
            if (ImportExternalChartFile(item.filePath))
                return;
            continue;
        }
        if (item.fieldIndex < 0 || item.fieldIndex >= FIELD_COUNT || !m_fields[item.fieldIndex])
            continue;
        m_fields[item.fieldIndex]->SetText(item.filePath);
        if (item.fieldIndex == FIELD_MUSIC_SRC)
            StartAsyncTempoAnalysis(item.filePath);
    }
}

bool SceneChartWizard::ImportExternalChartFile(const std::string& filePath)
{
    if (m_importingExternal) return false;
    if (filePath.empty())
    {
        ShowError("未选择要转换的外部谱面文件");
        return false;
    }

    fs::path sourcePath = sakura::utils::Utf8ToPath(filePath);
    std::error_code ec;
    if (!fs::exists(sourcePath, ec) && !sakura::utils::IsValidUtf8(filePath))
    {
        fs::path fallbackPath = sakura::utils::Utf8ToPath(sakura::utils::NormalizeToUtf8(filePath));
        if (fs::exists(fallbackPath, ec))
            sourcePath = std::move(fallbackPath);
    }

    const fs::path destChartsRoot = sakura::utils::Utf8ToPath(sakura::core::Paths::User("charts"));
    LOG_INFO("[SceneChartWizard] 开始转换外部谱面: {} -> {}", filePath, sakura::utils::PathToUtf8(destChartsRoot));

    const auto conv = sakura::game::ChartConverter::ImportExternalPackage(sourcePath, destChartsRoot);
    if (!conv.ok || conv.chartInfo.difficulties.empty())
    {
        ShowError(conv.error.empty() ? "外部谱面转换失败" : conv.error);
        return false;
    }

    m_importingExternal = true;
    const std::string title = conv.chartInfo.title.empty() ? "外部谱面" : conv.chartInfo.title;
    sakura::ui::ToastManager::Instance().Show(
        "已转换谱面「" + title + "」，正在打开编辑器...",
        sakura::ui::ToastType::Success,
        4.0f);

    m_manager.SwitchScene(
        std::make_unique<SceneEditor>(
            m_manager,
            conv.outputChartDir,
            conv.chartInfo.difficulties.front().chartFile,
            0),
        TransitionType::SlideLeft, 0.4f);
    return true;
}

namespace
{
std::string FormatCandidateBpm(float bpm)
{
    const float clamped = std::clamp(std::isfinite(bpm) ? bpm : 120.0f, 10.0f, 999.0f);
    const float nearest = std::round(clamped);
    if (std::abs(clamped - nearest) < 0.05f)
        return std::to_string(static_cast<int>(nearest));
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2) << clamped;
    std::string out = oss.str();
    while (!out.empty() && out.back() == '0')
        out.pop_back();
    if (!out.empty() && out.back() == '.')
        out.pop_back();
    return out.empty() ? "120" : out;
}
} // namespace

void SceneChartWizard::StartAsyncTempoAnalysis(const std::string& audioPath)
{
    if (!m_tempoMailbox) return;

    fs::path resolved = sakura::utils::Utf8ToPath(audioPath);
    std::error_code ec;
    if (!fs::is_regular_file(resolved, ec) && !sakura::utils::IsValidUtf8(audioPath))
    {
        ec.clear();
        fs::path fallback = sakura::utils::Utf8ToPath(sakura::utils::NormalizeToUtf8(audioPath));
        if (fs::is_regular_file(fallback, ec))
            resolved = std::move(fallback);
    }

    ec.clear();
    if (audioPath.empty() || !fs::is_regular_file(resolved, ec) || ec)
    {
        std::scoped_lock lock(m_tempoMailbox->mutex);
        ++m_tempoMailbox->latestRequestId;
        m_tempoMailbox->hasResult = false;
        m_lastAnalyzedAudioPath.clear();
        m_tempoAnalyzing         = false;
        m_tempoCandidates.clear();
        m_selectedTempoCandidate = -1;
        m_tempoStatusText.clear();
        RebuildTempoCandidateButtons();
        return;
    }

    const std::string resolvedUtf8 = sakura::utils::PathToUtf8(resolved);
    if (resolvedUtf8 == m_lastAnalyzedAudioPath && (m_tempoAnalyzing || !m_tempoCandidates.empty()))
        return;

    m_lastAnalyzedAudioPath  = resolvedUtf8;
    m_tempoAnalyzing         = true;
    m_tempoCandidates.clear();
    m_selectedTempoCandidate = -1;
    m_tempoStatusText.clear();
    RebuildTempoCandidateButtons();

    std::uint64_t reqId = 0;
    {
        std::scoped_lock lock(m_tempoMailbox->mutex);
        reqId                     = ++m_tempoMailbox->latestRequestId;
        m_tempoMailbox->hasResult = false;
    }

    auto mailbox = m_tempoMailbox;
    std::thread([mailbox, reqId, resolvedUtf8]()
    {
        auto det = sakura::audio::TempoDetector::AnalyzeAudioFile(std::string_view(resolvedUtf8));
        std::scoped_lock lock(mailbox->mutex);
        if (reqId != mailbox->latestRequestId)
            return;
        mailbox->result          = std::move(det);
        mailbox->resultRequestId = reqId;
        mailbox->hasResult       = true;
    }).detach();
}

void SceneChartWizard::PollTempoAnalysisResult()
{
    if (!m_tempoMailbox) return;

    sakura::audio::TempoDetectionResult det;
    {
        std::scoped_lock lock(m_tempoMailbox->mutex);
        if (!m_tempoMailbox->hasResult || m_tempoMailbox->resultRequestId != m_tempoMailbox->latestRequestId)
            return;
        det                       = std::move(m_tempoMailbox->result);
        m_tempoMailbox->hasResult = false;
    }

    m_tempoAnalyzing = false;
    m_tempoCandidates.clear();
    m_selectedTempoCandidate = -1;

    if (!det.ok)
    {
        m_tempoStatusText = det.error.empty() ? "未能自动识别节拍，请手动输入 BPM" : det.error;
        RebuildTempoCandidateButtons();
        return;
    }

    const std::size_t count = std::min<std::size_t>(MAX_TEMPO_CANDIDATES, det.candidates.size());
    for (std::size_t i = 0; i < count; ++i)
        m_tempoCandidates.push_back(det.candidates[i]);
    if (m_tempoCandidates.empty())
        m_tempoCandidates.push_back(sakura::audio::TempoCandidate{ det.bpm, det.offsetMs, det.confidence });

    m_tempoStatusText.clear();
    RebuildTempoCandidateButtons();
    ApplyTempoCandidate(0);
}

void SceneChartWizard::ApplyTempoCandidate(int index)
{
    if (index < 0 || index >= static_cast<int>(m_tempoCandidates.size()))
        return;
    const auto& cand = m_tempoCandidates[static_cast<std::size_t>(index)];
    m_selectedTempoCandidate = index;
    if (m_fields[FIELD_BPM])
        m_fields[FIELD_BPM]->SetText(FormatCandidateBpm(cand.bpm));
    if (m_fields[FIELD_OFFSET])
        m_fields[FIELD_OFFSET]->SetText(std::to_string(std::clamp(cand.offsetMs, -60000, 60000)));

    for (int i = 0; i < MAX_TEMPO_CANDIDATES; ++i)
    {
        if (m_btnTempoCandidates[static_cast<std::size_t>(i)])
        {
            sakura::ui::VisualStyle::ApplyButton(
                m_btnTempoCandidates[static_cast<std::size_t>(i)].get(),
                i == m_selectedTempoCandidate ? sakura::ui::ButtonVariant::Primary : sakura::ui::ButtonVariant::Secondary);
        }
    }
}

void SceneChartWizard::RebuildTempoCandidateButtons()
{
    for (auto& pill : m_btnTempoCandidates)
        pill.reset();

    const int count = std::min<int>(MAX_TEMPO_CANDIDATES, static_cast<int>(m_tempoCandidates.size()));
    for (int i = 0; i < count; ++i)
    {
        const auto& cand = m_tempoCandidates[static_cast<std::size_t>(i)];
        const int clampedOffset = std::clamp(cand.offsetMs, -60000, 60000);
        const int confPct = static_cast<int>(std::lround(std::clamp(cand.confidence, 0.0f, 1.0f) * 100.0f));
        const std::string sign = (clampedOffset >= 0) ? "+" : "";
        const std::string label = "#" + std::to_string(i + 1) + "  " + FormatCandidateBpm(cand.bpm) + " BPM  ·  "
                                + sign + std::to_string(clampedOffset) + "ms  (" + std::to_string(confPct) + "%)";

        const float pillY = 0.311f + static_cast<float>(i) * 0.038f;
        auto btn = std::make_unique<sakura::ui::Button>(
            sakura::core::NormRect{ 0.542f, pillY, 0.265f, 0.034f },
            label, m_fontLabel, 0.0145f, 0.015f);
        btn->SetTextAlign(sakura::core::TextAlign::Center);
        sakura::ui::VisualStyle::ApplyButton(
            btn.get(),
            i == m_selectedTempoCandidate ? sakura::ui::ButtonVariant::Primary : sakura::ui::ButtonVariant::Secondary);
        btn->SetOnClick([this, i]() { ApplyTempoCandidate(i); });
        m_btnTempoCandidates[static_cast<std::size_t>(i)] = std::move(btn);
    }
}

} // namespace sakura::scene
