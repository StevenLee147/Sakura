// scene_menu.cpp — 主菜单场景

#include "scene_menu.h"
#include "scene_select.h"
#include "scene_market.h"
#include "scene_course.h"
#include "scene_arena.h"
#include "data/database.h"
#include "scene_stats.h"
#include "scene_tutorial.h"
#include "scene_settings.h"
#include "scene_editor.h"
#include "scene_chart_wizard.h"
#include "audio/audio_manager.h"
#include "audio/audio_visualizer.h"
#include "core/input.h"
#include "core/config.h"
#include "core/paths.h"
#include "game/chart_loader.h"
#include "game/chart_utils.h"
#include "game/select_context.h"
#include "net/api_client.h"
#include "utils/logger.h"
#include "utils/easing.h"
#include "effects/particle_system.h"
#include "effects/glow.h"
#include "ui/command_palette.h"
#include "ui/tooltip.h"
#include "ui/ui_icon.h"
#include "ui/visual_style.h"

// version.h 由 CMake 生成
#if __has_include("version.h")
#  include "version.h"
#else
#  define SAKURA_VERSION_STRING "0.0.0"
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <functional>
#include <iomanip>
#include <memory>
#include <sstream>

namespace sakura::scene
{

namespace
{
constexpr sakura::core::NormRect EDITOR_MODAL_RECT { 0.240f, 0.140f, 0.520f, 0.700f };
constexpr sakura::core::NormRect EDITOR_LIST_RECT  { 0.268f, 0.270f, 0.464f, 0.408f };
constexpr float EDITOR_ROW_X          = 0.276f;
constexpr float EDITOR_ROW_Y0         = 0.278f;
constexpr float EDITOR_ROW_H          = 0.072f;
constexpr float EDITOR_ROW_STRIDE     = 0.080f;
constexpr float EDITOR_ROW_W_SCROLL   = 0.434f;
constexpr float EDITOR_ROW_W_FULL     = 0.448f;
constexpr float EDITOR_SCROLL_TRACK_X = 0.718f;
constexpr float EDITOR_SCROLL_TRACK_Y = 0.278f;
constexpr float EDITOR_SCROLL_TRACK_W = 0.006f;
constexpr float EDITOR_SCROLL_TRACK_H = 0.392f;
constexpr float EDITOR_DIFF_LABEL_X   = 0.268f;
constexpr float EDITOR_DIFF_X0        = 0.340f;
constexpr float EDITOR_DIFF_Y         = 0.690f;
constexpr float EDITOR_DIFF_W         = 0.392f;
constexpr float EDITOR_DIFF_H         = 0.032f;

constexpr float PARALLAX_BG_AMP    = 0.0065f;
constexpr float PARALLAX_MG_AMP    = 0.0035f;
constexpr float PARALLAX_SHEEN_AMP = 0.0020f;

constexpr sakura::core::NormRect ToNormRect(const sakura::ui::LayoutRect& r) noexcept
{
    return { r.x, r.y, r.width, r.height };
}

constexpr sakura::ui::LayoutRect ToLayoutRect(const sakura::core::NormRect& r) noexcept
{
    return { r.x, r.y, r.width, r.height };
}

constexpr sakura::core::NormRect kMenuTopTitleHintRect  { 0.012f, 0.004f, 0.280f, 0.030f };
constexpr sakura::core::NormRect kMenuTopPendingPillRect{ 0.584f, 0.004f, 0.090f, 0.030f };
constexpr sakura::core::NormRect kMenuTopPingPillRect   { 0.680f, 0.004f, 0.094f, 0.030f };
constexpr sakura::core::NormRect kMenuTopAccountPillRect{ 0.780f, 0.004f, 0.208f, 0.030f };

constexpr int kFocusHubSeason  = 10;
constexpr int kFocusHubDaily   = 11;
constexpr int kFocusHubMarket  = 12;
constexpr int kFocusHubDojo    = 13;
constexpr int kFocusHubB30     = 14;
constexpr int kFocusTopPending = 20;
constexpr int kFocusTopPing    = 21;
constexpr int kFocusTopAccount = 22;

std::string FormatEditorNumber(float value, int precision = 0)
{
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(precision) << value;
    return oss.str();
}

std::string FormatEditorLevel(float level)
{
    const float rounded = std::round(level);
    if (std::abs(level - rounded) < 0.05f)
        return FormatEditorNumber(rounded, 0);
    return FormatEditorNumber(level, 1);
}

std::string FormatFixedDouble(double value, int precision)
{
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(precision) << value;
    return oss.str();
}

std::string FormatThousandsInt(int value)
{
    const bool neg         = (value < 0);
    const long long absVal = neg ? -static_cast<long long>(value) : static_cast<long long>(value);
    const std::string raw  = std::to_string(absVal);
    std::string out;
    out.reserve(raw.size() + raw.size() / 3 + 2);
    int group = 0;
    for (auto it = raw.rbegin(); it != raw.rend(); ++it)
    {
        if (group == 3)
        {
            out.push_back(',');
            group = 0;
        }
        out.push_back(*it);
        ++group;
    }
    if (neg)
        out.push_back('-');
    std::reverse(out.begin(), out.end());
    return out;
}

std::string ToLowerAscii(std::string text)
{
    for (char& ch : text)
    {
        const unsigned char uc = static_cast<unsigned char>(ch);
        if (uc < 128u)
            ch = static_cast<char>(std::tolower(uc));
    }
    return text;
}

constexpr sakura::core::Color kHubPink { 246, 178, 206, 255 };
constexpr sakura::core::Color kHubGold { 250, 216, 157, 248 };
constexpr sakura::core::Color kHubMint { 152, 236, 194, 255 };
constexpr sakura::core::Color kHubCyan { 138, 218, 248, 255 };
constexpr sakura::core::Color kHubWhite{ 248, 244, 250, 255 };
constexpr sakura::core::Color kHubDim  { 176, 184, 210, 235 };

struct HubCardBox
{
    float                  ix          = 0.0f;
    float                  iy          = 0.0f;
    float                  iw          = 0.0f;
    float                  ih          = 0.0f;
    float                  pillW       = 0.110f;
    float                  pillH       = 0.022f;
    float                  dividerY    = 0.0f;
    float                  bodyY       = 0.0f;
    float                  bodyH       = 0.0f;
    bool                   wide        = true;
    sakura::core::NormRect primaryBtn{};
    sakura::core::NormRect secondaryBtn{};
    float                  btnFontSize = 0.0160f;
};

HubCardBox ComputeHubCardBox(const sakura::ui::LayoutRect& card, bool twinActions) noexcept
{
    HubCardBox out;
    if (card.IsEmpty())
        return out;

    const float padLeft  = std::clamp(card.width * 0.038f, 0.014f, 0.020f);
    const float padRight = std::clamp(card.width * 0.034f, 0.012f, 0.018f);
    const float padY     = 0.010f;

    out.ix       = card.x + padLeft;
    out.iy       = card.y + padY;
    out.iw       = std::max(0.06f, card.width - padLeft - padRight);
    out.ih       = std::max(0.04f, card.height - 2.0f * padY);
    out.wide     = (card.width >= card.height * 1.55f);
    out.pillH    = std::clamp(out.ih * 0.165f, 0.020f, 0.023f);
    out.pillW    = std::clamp(out.iw * (out.wide ? 0.285f : 0.450f), 0.088f, 0.134f);
    out.dividerY = out.iy + out.pillH + 0.0055f;
    out.bodyY    = out.dividerY + 0.0070f;
    out.bodyH    = std::max(0.024f, (out.iy + out.ih) - out.bodyY);

    if (out.wide)
    {
        const float btnH = std::clamp(out.bodyH * 0.36f, 0.033f, 0.040f);
        const float btnY = out.iy + out.ih - btnH;
        if (twinActions)
        {
            const float gapX = std::clamp(out.iw * 0.018f, 0.006f, 0.010f);
            const float btnW = std::clamp(out.iw * 0.220f, 0.080f, 0.108f);
            const float x2   = out.ix + out.iw - btnW;
            const float x1   = x2 - gapX - btnW;
            out.primaryBtn   = { x1, btnY, btnW, btnH };
            out.secondaryBtn = { x2, btnY, btnW, btnH };
            out.btnFontSize  = std::clamp(btnH * 0.42f, 0.0142f, 0.0172f);
        }
        else
        {
            const float btnW = std::clamp(out.iw * 0.255f, 0.090f, 0.122f);
            out.primaryBtn   = { out.ix + out.iw - btnW, btnY, btnW, btnH };
            out.btnFontSize  = std::clamp(btnH * 0.43f, 0.0145f, 0.0176f);
        }
    }
    else
    {
        const float btnH = std::clamp(out.bodyH * 0.32f, 0.032f, 0.040f);
        const float btnY = out.iy + out.ih - btnH;
        if (twinActions)
        {
            const float gapX = std::clamp(out.iw * 0.030f, 0.006f, 0.010f);
            const float btnW = std::max(0.03f, (out.iw - gapX) * 0.5f);
            out.primaryBtn   = { out.ix, btnY, btnW, btnH };
            out.secondaryBtn = { out.ix + btnW + gapX, btnY, btnW, btnH };
            out.btnFontSize  = std::clamp(btnH * 0.41f, 0.0140f, 0.0170f);
        }
        else
        {
            out.primaryBtn  = { out.ix, btnY, out.iw, btnH };
            out.btnFontSize = std::clamp(btnH * 0.43f, 0.0145f, 0.0176f);
        }
    }
    return out;
}
} // namespace

// ── 构造 ──────────────────────────────────────────────────────────────────────

SceneMenu::SceneMenu(SceneManager& mgr)
    : m_manager(mgr)
{
}

// ── OnEnter ───────────────────────────────────────────────────────────────────

void SceneMenu::OnEnter()
{
    LOG_INFO("[SceneMenu] 进入主菜单");
    *m_alive = true;

    auto& rm        = sakura::core::ResourceManager::GetInstance();
    m_fontTitle     = rm.GetDefaultFontHandle();
    m_fontSub       = rm.GetDefaultFontHandle();
    m_fontButton    = rm.GetDefaultFontHandle();
    m_topBar        = std::make_unique<sakura::ui::TopBar>("SAKURA  ·  月夜墨樱", m_fontSub);
    m_wasDrawerOpen = false;
    sakura::audio::AudioManager::GetInstance().EnsureMenuBgm();

    auto& cfg = sakura::core::Config::GetInstance();
    m_screenW = std::max(1, cfg.Get<int>(sakura::core::ConfigKeys::kWindowWidth, 1600));
    m_screenH = std::max(1, cfg.Get<int>(sakura::core::ConfigKeys::kWindowHeight, 900));
    if (SDL_Window* focusWin = SDL_GetKeyboardFocus())
    {
        int ww = 0;
        int wh = 0;
        SDL_GetWindowSize(focusWin, &ww, &wh);
        if (ww > 0 && wh > 0)
        {
            m_screenW = ww;
            m_screenH = wh;
        }
    }

    const bool reducedMotion = cfg.Get<bool>("graphics.reduced_motion", false);
    m_enterTimer             = 0.0f;
    m_anim.titleOffsetX      = reducedMotion ? 0.0f : -0.15f;
    m_anim.titleTimer        = reducedMotion ? EnterAnim::TITLE_DURATION : 0.0f;
    m_anim.hubProgress       = reducedMotion ? 1.0f : 0.0f;
    m_anim.done              = reducedMotion;
    for (int i = 0; i < BUTTON_COUNT; ++i)
        m_anim.btnOffsetX[i] = reducedMotion ? 0.0f : -0.25f;

    const auto [initMx, initMy] = sakura::core::Input::GetMousePosition();
    m_mouseNormX     = std::clamp(initMx, 0.0f, 1.0f);
    m_mouseNormY     = std::clamp(initMy, 0.0f, 1.0f);
    m_parallaxX      = 0.0f;
    m_parallaxY      = 0.0f;
    m_hoveredHubCard = -1;

    m_showExitConfirm       = false;
    m_showEditorMenu        = false;
    m_selectedChartIdx      = -1;
    m_selectedEditorDiffIdx = 0;
    m_editorScrollRow       = 0;
    m_hoveredEditorRow      = -1;
    m_editorWheelAccum      = 0.0f;
    m_draggingEditorScroll  = false;
    m_customCharts.clear();

    m_particles.Clear();
    m_glowPhase = 0.0f;
    m_clickRings.clear();

    auto cfgFG = sakura::effects::ParticlePresets::SakuraPetalForeground();
    m_sakuraPetalEmitterFG = m_particles.EmitContinuous(0.5f, -0.05f, 2.0f, cfgFG);

    auto cfgMG = sakura::effects::ParticlePresets::SakuraPetalMidground();
    m_sakuraPetalEmitterMG = m_particles.EmitContinuous(0.5f, -0.05f, 5.0f, cfgMG);

    auto cfgBG = sakura::effects::ParticlePresets::SakuraPetalBackground();
    m_sakuraPetalEmitterBG = m_particles.EmitContinuous(0.5f, -0.05f, 10.0f, cfgBG);

    auto bgCfg = sakura::effects::ParticlePresets::BackgroundFloat();
    m_bgFloatEmitter = m_particles.EmitContinuous(0.5f, 0.5f, 3.0f, bgCfg);

    m_layout = sakura::ui::ComputeMenuHubLayout(m_screenW, m_screenH);
    SetupButtons();
    SetupConfirmButtons();
    SetupEditorMenuButtons();
    SetupLiveHubButtons();
    RefreshLiveHubData();
    ApplyHubLayout();
    m_keyboardFocus = 0;
    m_focusNav.SetFocusedId(0, false);
}

// ── SetupButtons ──────────────────────────────────────────────────────────────

void SceneMenu::SetupButtons()
{
    const char* labels[BUTTON_COUNT] = {
        "开始旅程   /   PLAY",
        "初次见面   /   教程",
        "我的记录   /   统计",
        "谱面工房   /   编辑器",
        "偏好设置   /   SETTINGS",
        "离开游戏"
    };

    for (int i = 0; i < BUTTON_COUNT; ++i)
    {
        sakura::core::NormRect bounds = { 0.075f, 0.405f + static_cast<float>(i) * 0.068f, 0.28f, 0.052f };
        m_buttons[i] = std::make_unique<sakura::ui::Button>(
            bounds, labels[i], m_fontButton, 0.025f, 0.012f);
        sakura::ui::VisualStyle::ApplyButton(
            m_buttons[i].get(),
            i == 0 ? sakura::ui::ButtonVariant::Primary
                   : (i == BUTTON_COUNT - 1 ? sakura::ui::ButtonVariant::Danger
                                            : sakura::ui::ButtonVariant::Secondary));
        m_buttons[i]->SetTextAlign(sakura::core::TextAlign::Left);
        m_buttons[i]->SetTextPadding(0.02f);
    }

    // 开始游戏 → 切换到选歌场景
    m_buttons[0]->SetOnClick([this]()
    {
        LOG_INFO("[SceneMenu] 点击：开始游戏");
        m_manager.SwitchScene(
            std::make_unique<SceneSelect>(m_manager),
            TransitionType::SakuraSweep, 0.45f);
    });

    // 教程 → 新手教程场景
    m_buttons[1]->SetOnClick([this]()
    {
        LOG_INFO("[SceneMenu] 点击：教程");
        m_manager.SwitchScene(
            std::make_unique<SceneTutorial>(m_manager, false),
            TransitionType::SilkShutter, 0.42f);
    });

    // 统计 → 进入统计场景
    m_buttons[2]->SetOnClick([this]()
    {
        LOG_INFO("[SceneMenu] 点击：统计");
        m_manager.SwitchScene(
            std::make_unique<SceneStats>(m_manager),
            TransitionType::SilkShutter, 0.42f);
    });

    // 谱面编辑器 → 显示编辑器子菜单
    m_buttons[3]->SetOnClick([this]()
    {
        LOG_INFO("[SceneMenu] 点击：谱面编辑器");
        ScanCustomCharts();
        m_showEditorMenu = true;
    });

    // 设置 → 切换到设置场景
    m_buttons[4]->SetOnClick([this]()
    {
        LOG_INFO("[SceneMenu] 点击：设置");
        m_manager.SwitchScene(
            std::make_unique<SceneSettings>(m_manager),
            TransitionType::SilkShutter, 0.42f);
    });

    // 退出 → 弹出确认对话框
    m_buttons[5]->SetOnClick([this]()
    {
        LOG_INFO("[SceneMenu] 点击：退出（显示确认框）");
        m_showExitConfirm = true;
    });
}

// ── SetupEditorMenuButtons ────────────────────────────────────────────────────

void SceneMenu::SetupEditorMenuButtons()
{
    // 面板区域：x=0.24, y=0.14, w=0.52, h=0.70；底部操作按钮横排
    m_btnEditorOpen = std::make_unique<sakura::ui::Button>(
        sakura::core::NormRect{ 0.268f, 0.738f, 0.205f, 0.054f },
        "打开选中谱面", m_fontButton, 0.023f, 0.010f);
    sakura::ui::VisualStyle::ApplyButton(m_btnEditorOpen.get(), sakura::ui::ButtonVariant::Primary);
    m_btnEditorOpen->SetTextAlign(sakura::core::TextAlign::Center);
    m_btnEditorOpen->SetOnClick([this]()
    {
        if (m_customCharts.empty())
        {
            LOG_INFO("[SceneMenu] 暂无可编辑谱面，无法打开");
        }
        else
        {
            const int idx = (m_selectedChartIdx >= 0 &&
                             m_selectedChartIdx < static_cast<int>(m_customCharts.size()))
                            ? m_selectedChartIdx : 0;
            OpenEditorForChart(idx);
        }
    });

    m_btnEditorNew = std::make_unique<sakura::ui::Button>(
        sakura::core::NormRect{ 0.485f, 0.738f, 0.135f, 0.054f },
        "新建谱面", m_fontButton, 0.023f, 0.010f);
    sakura::ui::VisualStyle::ApplyButton(m_btnEditorNew.get(), sakura::ui::ButtonVariant::Accent);
    m_btnEditorNew->SetTextAlign(sakura::core::TextAlign::Center);
    m_btnEditorNew->SetOnClick([this]()
    {
        LOG_INFO("[SceneMenu] 点击：新建谱面向导");
        m_showEditorMenu       = false;
        m_draggingEditorScroll = false;
        m_manager.SwitchScene(
            std::make_unique<SceneChartWizard>(m_manager),
            TransitionType::SlideLeft, 0.4f);
    });

    m_btnEditorCancel = std::make_unique<sakura::ui::Button>(
        sakura::core::NormRect{ 0.632f, 0.738f, 0.100f, 0.054f },
        "关 闭", m_fontButton, 0.022f, 0.010f);
    sakura::ui::VisualStyle::ApplyButton(m_btnEditorCancel.get(), sakura::ui::ButtonVariant::Secondary);
    m_btnEditorCancel->SetTextAlign(sakura::core::TextAlign::Center);
    m_btnEditorCancel->SetOnClick([this]()
    {
        m_showEditorMenu       = false;
        m_draggingEditorScroll = false;
    });
}

// ── ScanCustomCharts ──────────────────────────────────────────────────────────

void SceneMenu::ScanCustomCharts()
{
    m_customCharts.clear();
    m_selectedChartIdx      = -1;
    m_selectedEditorDiffIdx = 0;
    m_editorScrollRow       = 0;
    m_hoveredEditorRow      = -1;
    m_editorWheelAccum      = 0.0f;
    m_draggingEditorScroll  = false;

    // 确保谱面目录存在
    std::error_code ec;
    std::filesystem::create_directories(sakura::core::Paths::User("charts"), ec);

    sakura::game::ChartLoader loader;
    auto userCharts    = loader.ScanCharts(sakura::core::Paths::User("charts"));
    auto builtinCharts = loader.ScanCharts(CUSTOM_CHARTS_PATH);

    auto sortByTitle = [](const sakura::game::ChartInfo& a, const sakura::game::ChartInfo& b)
    {
        const std::string& ta = a.title.empty() ? a.id : a.title;
        const std::string& tb = b.title.empty() ? b.id : b.title;
        if (ta != tb) return ta < tb;
        return a.id < b.id;
    };
    std::stable_sort(userCharts.begin(), userCharts.end(), sortByTitle);
    std::stable_sort(builtinCharts.begin(), builtinCharts.end(), sortByTitle);

    auto appendChart = [this](sakura::game::ChartInfo& ci, bool isUser)
    {
        ChartEntry entry;
        entry.id           = ci.id;
        entry.folderPath   = ci.folderPath;
        entry.title        = ci.title.empty() ? ci.id : ci.title;
        entry.artist       = ci.artist.empty() ? "Unknown Artist" : ci.artist;
        entry.charter      = ci.charter;
        entry.bpm          = ci.bpm;
        entry.isUserChart  = isUser;
        entry.difficulties = std::move(ci.difficulties);
        if (entry.difficulties.empty())
        {
            sakura::game::DifficultyInfo fallback;
            fallback.name      = "Normal";
            fallback.level     = 1.0f;
            fallback.chartFile = "normal.json";
            entry.difficulties.push_back(std::move(fallback));
        }
        m_customCharts.push_back(std::move(entry));
    };

    for (auto& ci : userCharts)
        appendChart(ci, true);

    for (auto& ci : builtinCharts)
    {
        const bool existsInUser = std::any_of(
            m_customCharts.begin(), m_customCharts.end(),
            [&](const ChartEntry& other) { return !ci.id.empty() && other.id == ci.id; });
        if (!existsInUser)
            appendChart(ci, false);
    }

    if (!m_customCharts.empty())
    {
        int initialIdx = 0;
        const std::string lastChart = sakura::core::Config::GetInstance().Get<std::string>("library.last_chart", "");
        if (!lastChart.empty())
        {
            for (int i = 0; i < static_cast<int>(m_customCharts.size()); ++i)
            {
                if (m_customCharts[i].id == lastChart)
                {
                    initialIdx = i;
                    break;
                }
            }
        }
        SelectEditorChart(initialIdx, true);
        if (!lastChart.empty() && m_customCharts[initialIdx].id == lastChart)
        {
            const int lastDiff = sakura::core::Config::GetInstance().Get<int>("library.last_difficulty", 0);
            m_selectedEditorDiffIdx = std::clamp(
                lastDiff, 0, static_cast<int>(m_customCharts[initialIdx].difficulties.size()) - 1);
        }
    }

    LOG_INFO("[SceneMenu] 扫描可编辑谱面: {} 首", m_customCharts.size());
}

void SceneMenu::SelectEditorChart(int idx, bool ensureVisible)
{
    if (m_customCharts.empty())
    {
        m_selectedChartIdx      = -1;
        m_selectedEditorDiffIdx = 0;
        m_editorScrollRow       = 0;
        return;
    }

    const int total   = static_cast<int>(m_customCharts.size());
    const int clamped = std::clamp(idx, 0, total - 1);
    if (clamped != m_selectedChartIdx)
    {
        m_selectedChartIdx      = clamped;
        m_selectedEditorDiffIdx = 0;
    }
    else
    {
        m_selectedEditorDiffIdx = std::clamp(
            m_selectedEditorDiffIdx, 0,
            static_cast<int>(m_customCharts[m_selectedChartIdx].difficulties.size()) - 1);
    }

    if (ensureVisible)
    {
        if (m_selectedChartIdx < m_editorScrollRow)
            m_editorScrollRow = m_selectedChartIdx;
        else if (m_selectedChartIdx >= m_editorScrollRow + EDITOR_VISIBLE_ROWS)
            m_editorScrollRow = m_selectedChartIdx - EDITOR_VISIBLE_ROWS + 1;
    }

    const int maxScroll = std::max(0, total - EDITOR_VISIBLE_ROWS);
    m_editorScrollRow = std::clamp(m_editorScrollRow, 0, maxScroll);
}

void SceneMenu::ScrollEditorListBy(int deltaRows)
{
    const int total     = static_cast<int>(m_customCharts.size());
    const int maxScroll = std::max(0, total - EDITOR_VISIBLE_ROWS);
    m_editorScrollRow   = std::clamp(m_editorScrollRow + deltaRows, 0, maxScroll);
}

void SceneMenu::UpdateEditorScrollFromMouseY(float normY)
{
    const int total     = static_cast<int>(m_customCharts.size());
    const int maxScroll = std::max(0, total - EDITOR_VISIBLE_ROWS);
    if (maxScroll <= 0)
    {
        m_editorScrollRow = 0;
        return;
    }

    const float thumbH = std::max(
        0.042f,
        EDITOR_SCROLL_TRACK_H * static_cast<float>(EDITOR_VISIBLE_ROWS) / static_cast<float>(total));
    const float usable = std::max(0.001f, EDITOR_SCROLL_TRACK_H - thumbH);
    const float ratio  = std::clamp(
        (normY - EDITOR_SCROLL_TRACK_Y - thumbH * 0.5f) / usable, 0.0f, 1.0f);
    m_editorScrollRow = static_cast<int>(std::round(ratio * static_cast<float>(maxScroll)));
}

// ── OpenEditorForChart ────────────────────────────────────────────────────────

void SceneMenu::OpenEditorForChart(int idx)
{
    if (idx < 0 || idx >= static_cast<int>(m_customCharts.size())) return;

    const auto& entry = m_customCharts[idx];
    const int diffCount = static_cast<int>(entry.difficulties.size());
    const int diffIdx   = diffCount > 0
        ? std::clamp(m_selectedEditorDiffIdx, 0, diffCount - 1)
        : 0;
    const std::string diffFile = (diffCount > 0 && !entry.difficulties[diffIdx].chartFile.empty())
        ? entry.difficulties[diffIdx].chartFile
        : "normal.json";

    if (!entry.id.empty())
    {
        sakura::core::Config::GetInstance().Set("library.last_chart", entry.id);
        sakura::core::Config::GetInstance().Set("library.last_difficulty", diffIdx);
    }

    LOG_INFO("[SceneMenu] 打开谱面编辑器: {} ({})", entry.folderPath, diffFile);
    m_showEditorMenu       = false;
    m_draggingEditorScroll = false;
    m_manager.SwitchScene(
        std::make_unique<SceneEditor>(m_manager,
                                      entry.folderPath,
                                      diffFile,
                                      diffIdx),
        TransitionType::SlideLeft, 0.4f);
}

// ── SetupConfirmButtons ───────────────────────────────────────────────────────

void SceneMenu::SetupConfirmButtons()
{
    // 确认框内两个按钮，居中布局
    // 面板: x=0.32 y=0.35 w=0.36 h=0.26
    m_btnConfirmYes = std::make_unique<sakura::ui::Button>(
        sakura::core::NormRect{ 0.348f, 0.505f, 0.13f, 0.055f },
        "确认退出", m_fontButton, 0.026f, 0.010f);
    sakura::ui::VisualStyle::ApplyButton(m_btnConfirmYes.get(), sakura::ui::ButtonVariant::Danger);
    m_btnConfirmYes->SetOnClick([]()
    {
        LOG_INFO("[SceneMenu] 确认退出");
        SDL_Event quitEvent;
        quitEvent.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&quitEvent);
    });

    m_btnConfirmNo = std::make_unique<sakura::ui::Button>(
        sakura::core::NormRect{ 0.502f, 0.505f, 0.13f, 0.055f },
        "取 消", m_fontButton, 0.026f, 0.010f);
    sakura::ui::VisualStyle::ApplyButton(m_btnConfirmNo.get(), sakura::ui::ButtonVariant::Secondary);
    m_btnConfirmNo->SetOnClick([this]()
    {
        LOG_INFO("[SceneMenu] 取消退出");
        m_showExitConfirm = false;
    });
}

// ── Live Hub 按钮与实时数据摘要 ────────────────────────────────────────────────

void SceneMenu::SetupLiveHubButtons()
{
    auto makeBtn = [this](const char* label,
                          sakura::ui::IconId icon,
                          sakura::ui::ButtonVariant variant,
                          std::function<void()> cb)
    {
        auto btn = std::make_unique<sakura::ui::Button>(
            sakura::core::NormRect{ 0.78f, 0.24f, 0.10f, 0.038f },
            label, m_fontButton, 0.0165f, 0.010f);
        sakura::ui::VisualStyle::ApplyButton(btn.get(), variant);
        btn->SetIcon(icon, 0.44f);
        btn->SetTextAlign(sakura::core::TextAlign::Center);
        btn->SetOnClick(std::move(cb));
        return btn;
    };

    m_btnHubSeason = makeBtn("排位对战", sakura::ui::IconId::RivalSwords, sakura::ui::ButtonVariant::Accent, [this]()
    {
        m_manager.SwitchScene(std::make_unique<SceneArena>(m_manager), TransitionType::SakuraSweep, 0.42f);
    });
    m_btnHubDaily = makeBtn("挑战课题", sakura::ui::IconId::Play, sakura::ui::ButtonVariant::Primary, [this]()
    {
        LaunchDailyChallenge();
    });
    m_btnHubMarket = makeBtn("谱面市场", sakura::ui::IconId::MusicNote, sakura::ui::ButtonVariant::Accent, [this]()
    {
        m_manager.SwitchScene(std::make_unique<SceneMarket>(m_manager), TransitionType::SakuraSweep, 0.42f);
    });
    m_btnHubDojo = makeBtn("段位道场", sakura::ui::IconId::DanCrest, sakura::ui::ButtonVariant::Secondary, [this]()
    {
        m_manager.SwitchScene(std::make_unique<SceneCourse>(m_manager), TransitionType::SakuraSweep, 0.42f);
    });
    m_btnHubB30 = makeBtn("战绩档案", sakura::ui::IconId::Trophy, sakura::ui::ButtonVariant::Primary, [this]()
    {
        m_manager.SwitchScene(std::make_unique<SceneStats>(m_manager), TransitionType::SilkShutter, 0.42f);
    });
}

void SceneMenu::LaunchDailyChallenge()
{
    auto& cfg = sakura::core::Config::GetInstance();
    auto mem  = sakura::game::SelectContextManager::Load(cfg);
    if (!m_hubData.dailyChartId.empty())
    {
        mem.chartId          = m_hubData.dailyChartId;
        mem.difficultyIndex  = std::max(0, m_hubData.dailyDiffIdx);
        mem.difficultyName   = m_hubData.dailyDiffName;
        mem.collectionFilter = 0;
        mem.minLevel         = 1.0f;
        mem.maxLevel         = 15.0f;
        mem.lampFilter       = sakura::game::SelectLampFilter::All;
        sakura::game::SelectContextManager::Save(cfg, mem, false);
    }
    m_manager.SwitchScene(std::make_unique<SceneSelect>(m_manager), TransitionType::SakuraSweep, 0.42f);
}

void SceneMenu::RefreshLiveHubData()
{
    auto& db  = sakura::data::Database::GetInstance();
    auto& cfg = sakura::core::Config::GetInstance();
    auto& api = sakura::net::APIClient::GetInstance();

    const auto bestScores   = db.GetAllBestScores();
    const auto recentScores = db.GetRecentScores(10);

    // 1) 赛季排位进度
    m_hubData.seasonSpec     = sakura::game::SeasonEngine::ComputeSeasonSpec();
    m_hubData.seasonStanding = sakura::game::SeasonEngine::ComputeLocalStanding(m_hubData.seasonSpec, bestScores);
    int effSP                = m_hubData.seasonStanding.totalSP;
    if (cfg.Get<std::string>("online.season_id", "") == m_hubData.seasonSpec.seasonId)
        effSP = std::max(effSP, cfg.Get<int>("online.season_total_sp", 0));
    m_hubData.seasonEffectiveSP = effSP;
    m_hubData.seasonTier        = sakura::game::SeasonEngine::EvaluateTier(effSP);

    int clearedStages = 0;
    for (int sp : m_hubData.seasonStanding.stageSP)
    {
        if (sp > 0) ++clearedStages;
    }
    m_hubData.seasonClearedStages = clearedStages;

    // 本地曲库与自制谱统计
    sakura::game::ChartLoader loader;
    auto allCharts = loader.ScanCharts("resources/charts");
    std::error_code ec;
    const std::string userDir = sakura::core::Paths::User("charts");
    std::vector<sakura::game::ChartInfo> customCharts;
    if (std::filesystem::exists(userDir, ec) && !ec)
        customCharts = loader.ScanCharts(userDir);

    m_hubData.communityChartCount = static_cast<int>(customCharts.size());
    for (auto& c : customCharts)
    {
        auto it = std::find_if(allCharts.begin(), allCharts.end(),
            [&](const sakura::game::ChartInfo& e) { return e.id == c.id; });
        if (it == allCharts.end()) allCharts.push_back(std::move(c));
        else *it = std::move(c);
    }
    m_hubData.localChartCount = static_cast<int>(allCharts.size());

    // 2) 今日挑战速启
    m_hubData.dailySpec       = sakura::game::ComputeOfflineDailyChallenge(sakura::game::GetCurrentDateUtc8());
    m_hubData.dailyChartId    = m_hubData.dailySpec.chartId;
    m_hubData.dailyChartTitle = m_hubData.dailySpec.chartTitle.empty() ? m_hubData.dailySpec.chartId : m_hubData.dailySpec.chartTitle;
    m_hubData.dailyDiffName   = m_hubData.dailySpec.difficultyName.empty() ? "Normal" : m_hubData.dailySpec.difficultyName;
    m_hubData.dailyDiffIdx    = 0;
    m_hubData.dailyLevel      = m_hubData.dailySpec.difficultyLevel;

    if (!allCharts.empty())
    {
        int matched = -1;
        for (int i = 0; i < static_cast<int>(allCharts.size()); ++i)
        {
            if (allCharts[static_cast<std::size_t>(i)].id == m_hubData.dailySpec.chartId) { matched = i; break; }
        }
        if (matched < 0 && !m_hubData.dailySpec.chartTitle.empty())
        {
            const std::string want = ToLowerAscii(m_hubData.dailySpec.chartTitle);
            for (int i = 0; i < static_cast<int>(allCharts.size()); ++i)
            {
                if (ToLowerAscii(allCharts[static_cast<std::size_t>(i)].title) == want) { matched = i; break; }
            }
        }
        if (matched < 0) matched = 0;

        const auto& mc = allCharts[static_cast<std::size_t>(matched)];
        m_hubData.dailyChartId    = mc.id;
        m_hubData.dailyChartTitle = mc.title.empty() ? mc.id : mc.title;
        m_hubData.dailyDiffIdx    = std::max(0, sakura::game::ResolveMatchingDifficultyIndex(
            mc, m_hubData.dailySpec.difficultyName, m_hubData.dailySpec.difficultyLevel));
        if (!mc.difficulties.empty() && m_hubData.dailyDiffIdx < static_cast<int>(mc.difficulties.size()))
        {
            const auto& d           = mc.difficulties[static_cast<std::size_t>(m_hubData.dailyDiffIdx)];
            m_hubData.dailyDiffName = d.name;
            m_hubData.dailyLevel    = d.level;
        }

        if (!m_hubData.hasOnlineSpotlight)
        {
            const auto& sc            = customCharts.empty() ? mc : customCharts.front();
            m_hubData.spotlightTitle  = sc.title.empty() ? sc.id : sc.title;
            m_hubData.spotlightAuthor = sc.charter.empty() ? (sc.artist.empty() ? "Sakura Atelier" : sc.artist) : sc.charter;
        }
    }

    const auto dailyPB         = db.GetBestScore(m_hubData.dailyChartId, m_hubData.dailyDiffName);
    m_hubData.dailyHasPB       = dailyPB.has_value();
    m_hubData.dailyBestScore   = dailyPB ? dailyPB->score : 0;
    m_hubData.dailyBestAcc     = dailyPB ? dailyPB->accuracy : 0.0f;
    m_hubData.dailyGoalCleared = dailyPB.has_value() && (dailyPB->score >= m_hubData.dailySpec.targetScore);

    // 3) 社区市场与道场摘要
    m_hubData.totalCourses = std::max(1, static_cast<int>(sakura::game::GetOfficialCourses().size()));
    int clearedCourses     = 0;
    for (const auto& rec : db.GetAllCourseRecords())
    {
        if (rec.cleared) ++clearedCourses;
    }
    m_hubData.clearedCourses = clearedCourses;

    if (api.GetStatus() == sakura::net::OnlineStatus::Online)
    {
        sakura::net::MarketQuery q;
        q.sort     = "popular";
        q.page     = 1;
        q.pageSize = 4;
        auto alive = m_alive;
        api.FetchMarketChartsAsync(q, [this, alive](sakura::net::MarketListResult res)
        {
            if (!*alive || !res.ok) return;
            m_hubData.onlineMarketTotal = res.total;
            if (!res.charts.empty())
            {
                const auto& top              = res.charts.front();
                m_hubData.hasOnlineSpotlight = true;
                m_hubData.spotlightTitle     = top.title.empty() ? top.chartSlug : top.title;
                m_hubData.spotlightAuthor    = top.charter.empty() ? top.uploaderName : top.charter;
                m_hubData.spotlightRating    = top.ratingAvg;
            }
        });
    }

    // 4) 个人 B30 战力与段位铭牌
    sakura::game::PPCalculator ppCalc;
    ppCalc.RecalculateTotal(bestScores);
    m_hubData.totalPP       = ppCalc.GetTotalPP();
    m_hubData.ratingSummary = sakura::game::PPCalculator::CalculateSakuraRating(bestScores, recentScores);
    m_hubData.displayRating = m_hubData.ratingSummary.sakuraRating;
    if (api.IsAuthenticated())
        m_hubData.displayRating = std::max(m_hubData.displayRating, api.GetCurrentUser().sakuraRating);
    m_hubData.ratingTierName = sakura::game::PPCalculator::GetRatingTierName(m_hubData.displayRating);

    if (const auto highestDan = db.GetHighestClearedCourse(); highestDan && !highestDan->badgeText.empty())
    {
        m_hubData.danBadge      = highestDan->badgeText;
        m_hubData.hasDanCleared = true;
    }
    else
    {
        std::string badge = cfg.Get<std::string>("online.dan_badge", "");
        if (badge.empty()) badge = api.GetCurrentUser().danBadge;
        m_hubData.hasDanCleared = !badge.empty();
        m_hubData.danBadge      = m_hubData.hasDanCleared ? badge : "未段位";
    }
}

void SceneMenu::ApplyHubLayout()
{
    m_layout = sakura::ui::ComputeMenuHubLayout(m_screenW, m_screenH);

    const auto& nav = m_layout.navColumn;
    if (!nav.IsEmpty())
    {
        const float navPadX  = std::clamp(nav.width * 0.042f, 0.008f, 0.014f);
        const float stagger  = std::min(0.006f, nav.width * 0.022f);
        const float btnW     = std::max(0.08f, nav.width - 2.0f * navPadX - stagger);
        const float btnH     = std::clamp(nav.height / 7.2f, 0.034f, 0.054f);
        const float maxSpan  = std::max(btnH, nav.height - 0.016f);
        const float rawStep  = (maxSpan - btnH) / static_cast<float>(BUTTON_COUNT - 1);
        const float stepY    = std::min(rawStep, btnH * 1.32f);
        const float usedSpan = btnH + stepY * static_cast<float>(BUTTON_COUNT - 1);
        const float startY   = nav.y + std::max(0.0f, (nav.height - usedSpan) * 0.5f);
        const float btnFont  = std::clamp(btnH * 0.47f, 0.0165f, 0.0245f);

        for (int i = 0; i < BUTTON_COUNT; ++i)
        {
            if (!m_buttons[i]) continue;
            const float x = nav.x + navPadX + ((i % 2 == 1) ? stagger : 0.0f);
            const float y = startY + static_cast<float>(i) * stepY;
            m_buttons[i]->SetBounds({ x, y, btnW, btnH });
            m_buttons[i]->SetFontSize(btnFont);
            m_buttons[i]->SetTextPadding(std::clamp(btnW * 0.065f, 0.012f, 0.020f));
        }
    }

    if (m_btnHubSeason)
    {
        const HubCardBox box = ComputeHubCardBox(m_layout.seasonCard, false);
        m_btnHubSeason->SetBounds(box.primaryBtn);
        m_btnHubSeason->SetFontSize(box.btnFontSize);
    }
    if (m_btnHubDaily)
    {
        const HubCardBox box = ComputeHubCardBox(m_layout.dailyCard, false);
        m_btnHubDaily->SetBounds(box.primaryBtn);
        m_btnHubDaily->SetFontSize(box.btnFontSize);
    }
    if (m_btnHubMarket && m_btnHubDojo)
    {
        const HubCardBox box = ComputeHubCardBox(m_layout.marketCard, true);
        m_btnHubMarket->SetBounds(box.primaryBtn);
        m_btnHubMarket->SetFontSize(box.btnFontSize);
        m_btnHubDojo->SetBounds(box.secondaryBtn);
        m_btnHubDojo->SetFontSize(box.btnFontSize);
    }
    if (m_btnHubB30)
    {
        const HubCardBox box = ComputeHubCardBox(m_layout.b30Card, false);
        m_btnHubB30->SetBounds(box.primaryBtn);
        m_btnHubB30->SetFontSize(box.btnFontSize);
    }

    SyncFocusNodes();
}

void SceneMenu::SyncFocusNodes()
{
    std::vector<sakura::ui::FocusableNode> nodes;
    nodes.reserve(static_cast<std::size_t>(BUTTON_COUNT) + 8U);

    for (int i = 0; i < BUTTON_COUNT; ++i)
    {
        const auto idx = static_cast<std::size_t>(i);
        if (!m_buttons[idx]) continue;
        nodes.push_back({ i, ToLayoutRect(m_buttons[idx]->GetBounds()), 0, m_buttons[idx]->IsEnabled() });
    }

    if (m_btnHubSeason && !m_layout.seasonCard.IsEmpty())
        nodes.push_back({ kFocusHubSeason, ToLayoutRect(m_btnHubSeason->GetBounds()), 1, m_btnHubSeason->IsEnabled() });
    if (m_btnHubDaily && !m_layout.dailyCard.IsEmpty())
        nodes.push_back({ kFocusHubDaily, ToLayoutRect(m_btnHubDaily->GetBounds()), 1, m_btnHubDaily->IsEnabled() });
    if (m_btnHubMarket && !m_layout.marketCard.IsEmpty())
        nodes.push_back({ kFocusHubMarket, ToLayoutRect(m_btnHubMarket->GetBounds()), 1, m_btnHubMarket->IsEnabled() });
    if (m_btnHubDojo && !m_layout.marketCard.IsEmpty())
        nodes.push_back({ kFocusHubDojo, ToLayoutRect(m_btnHubDojo->GetBounds()), 1, m_btnHubDojo->IsEnabled() });
    if (m_btnHubB30 && !m_layout.b30Card.IsEmpty())
        nodes.push_back({ kFocusHubB30, ToLayoutRect(m_btnHubB30->GetBounds()), 1, m_btnHubB30->IsEnabled() });

    const bool hasPending = (sakura::net::APIClient::GetInstance().GetPendingScoreCount() > 0);
    nodes.push_back({ kFocusTopPending, ToLayoutRect(kMenuTopPendingPillRect), 2, hasPending });
    nodes.push_back({ kFocusTopPing,    ToLayoutRect(kMenuTopPingPillRect),    2, m_topBar != nullptr });
    nodes.push_back({ kFocusTopAccount, ToLayoutRect(kMenuTopAccountPillRect), 2, m_topBar != nullptr });

    const int  prevId  = m_focusNav.GetFocusedId();
    const bool prevVis = m_focusNav.IsKeyboardFocusVisible();
    m_focusNav.SetNodes(nodes);
    if (prevId >= 0 && m_focusNav.FindNode(prevId) != nullptr && m_focusNav.FindNode(prevId)->enabled)
        m_focusNav.SetFocusedId(prevId, prevVis);
    else if (m_focusNav.GetFocusedId() < 0)
        m_focusNav.SetFocusedId(std::clamp(m_keyboardFocus, 0, BUTTON_COUNT - 1), false);
}

bool SceneMenu::ActivateFocusedNode()
{
    int fid = m_focusNav.GetFocusedId();
    if (fid < 0)
        fid = std::clamp(m_keyboardFocus, 0, BUTTON_COUNT - 1);

    if (fid >= 0 && fid < BUTTON_COUNT)
    {
        auto& btn = m_buttons[static_cast<std::size_t>(fid)];
        if (btn) { btn->Activate(); return true; }
        return false;
    }
    switch (fid)
    {
    case kFocusHubSeason: if (m_btnHubSeason) { m_btnHubSeason->Activate(); return true; } break;
    case kFocusHubDaily:  if (m_btnHubDaily)  { m_btnHubDaily->Activate();  return true; } break;
    case kFocusHubMarket: if (m_btnHubMarket) { m_btnHubMarket->Activate(); return true; } break;
    case kFocusHubDojo:   if (m_btnHubDojo)   { m_btnHubDojo->Activate();   return true; } break;
    case kFocusHubB30:    if (m_btnHubB30)    { m_btnHubB30->Activate();    return true; } break;
    case kFocusTopPending:
        if (sakura::net::APIClient::GetInstance().GetPendingScoreCount() > 0)
        {
            sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
            sakura::net::APIClient::GetInstance().FlushPendingActionsAsync([](int) {});
            return true;
        }
        break;
    case kFocusTopPing:
        sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
        sakura::net::APIClient::GetInstance().TriggerLatencyProbeAsync();
        return true;
    case kFocusTopAccount:
        if (m_topBar)
        {
            sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
            m_topBar->OpenAccountDrawer();
            return true;
        }
        break;
    default:
        break;
    }
    return false;
}

// ── OnExit ────────────────────────────────────────────────────────────────────

void SceneMenu::OnExit()
{
    LOG_INFO("[SceneMenu] 退出主菜单");
    *m_alive = false;
    m_particles.StopEmitter(m_sakuraPetalEmitterFG);
    m_particles.StopEmitter(m_sakuraPetalEmitterMG);
    m_particles.StopEmitter(m_sakuraPetalEmitterBG);
    m_particles.StopEmitter(m_bgFloatEmitter);
    m_sakuraPetalEmitterFG = -1;
    m_sakuraPetalEmitterMG = -1;
    m_sakuraPetalEmitterBG = -1;
    m_bgFloatEmitter       = -1;
    m_particles.Clear();
    for (auto& btn : m_buttons) btn.reset();
    m_btnHubSeason.reset();
    m_btnHubDaily.reset();
    m_btnHubMarket.reset();
    m_btnHubDojo.reset();
    m_btnHubB30.reset();
    m_btnConfirmYes.reset();
    m_btnConfirmNo.reset();
    m_btnEditorOpen.reset();
    m_btnEditorNew.reset();
    m_btnEditorCancel.reset();
    m_focusNav.Clear();
    sakura::ui::TooltipManager::Instance().ClearImmediate();
    m_topBar.reset();
}

// ── UpdateEnterAnimation ──────────────────────────────────────────────────────

void SceneMenu::UpdateEnterAnimation(float dt)
{
    if (m_anim.done) return;

    m_enterTimer += dt;
    m_anim.titleTimer += dt;
    const float t       = std::min(1.0f, m_anim.titleTimer / EnterAnim::TITLE_DURATION);
    m_anim.titleOffsetX = -0.15f * (1.0f - sakura::utils::EaseOutBack(t));

    const float hubT   = std::clamp((m_enterTimer - 0.06f) / EnterAnim::HUB_DURATION, 0.0f, 1.0f);
    m_anim.hubProgress = sakura::utils::EaseOutCubic(hubT);

    bool allDone = (t >= 1.0f) && (hubT >= 1.0f);
    for (int i = 0; i < BUTTON_COUNT; ++i)
    {
        const float startTime = EnterAnim::TITLE_DURATION + static_cast<float>(i) * EnterAnim::BTN_STAGGER;
        const float elapsed   = m_enterTimer - startTime;
        if (elapsed <= 0.0f)
        {
            m_anim.btnOffsetX[i] = -0.25f;
            allDone = false;
        }
        else
        {
            const float bt       = std::min(1.0f, elapsed / EnterAnim::BTN_DURATION);
            m_anim.btnOffsetX[i] = -0.25f * (1.0f - sakura::utils::EaseOutCubic(bt));
            if (bt < 1.0f) allDone = false;
        }
    }
    if (allDone) m_anim.done = true;
}

// ── OnUpdate ──────────────────────────────────────────────────────────────────

void SceneMenu::OnUpdate(float dt)
{
    if (m_topBar)
        m_topBar->Update(dt);

    const bool drawerOpen = m_topBar && m_topBar->IsDrawerOpen();
    if (m_wasDrawerOpen && !drawerOpen)
        RefreshLiveHubData();
    m_wasDrawerOpen = drawerOpen;

    const bool reducedMotion = sakura::core::Config::GetInstance().Get<bool>("graphics.reduced_motion", false);
    UpdateEnterAnimation(reducedMotion ? 10.0f : dt);
    ApplyHubLayout();

    const auto [mx, my] = sakura::core::Input::GetMousePosition();
    m_mouseNormX        = std::clamp(mx, 0.0f, 1.0f);
    m_mouseNormY        = std::clamp(my, 0.0f, 1.0f);
    if (reducedMotion)
    {
        m_parallaxX = 0.0f;
        m_parallaxY = 0.0f;
    }
    else
    {
        const float targetX = std::clamp((m_mouseNormX - 0.5f) * 2.0f, -1.0f, 1.0f);
        const float targetY = std::clamp((m_mouseNormY - 0.5f) * 2.0f, -1.0f, 1.0f);
        const float smooth  = 1.0f - std::exp(-std::max(0.0f, dt) * 8.5f);
        m_parallaxX += (targetX - m_parallaxX) * smooth;
        m_parallaxY += (targetY - m_parallaxY) * smooth;
    }

    m_particles.Update(dt);
    m_glowPhase += reducedMotion ? 0.0f : dt;

    for (auto it = m_clickRings.begin(); it != m_clickRings.end(); )
    {
        it->timer += dt;
        if (it->timer > 0.4f) it = m_clickRings.erase(it);
        else ++it;
    }

    const bool modalBlocked = drawerOpen || m_showEditorMenu || m_showExitConfirm;
    if (!modalBlocked)
    {
        for (int i = 0; i < BUTTON_COUNT; ++i)
        {
            if (!m_buttons[i]) continue;
            const auto origBounds             = m_buttons[i]->GetBounds();
            sakura::core::NormRect animBounds = origBounds;
            animBounds.x += m_anim.btnOffsetX[i];
            m_buttons[i]->SetBounds(animBounds);
            m_buttons[i]->Update(dt);
            m_buttons[i]->SetBounds(origBounds);
        }

        if (m_btnHubSeason) m_btnHubSeason->Update(dt);
        if (m_btnHubDaily)  m_btnHubDaily->Update(dt);
        if (m_btnHubMarket) m_btnHubMarket->Update(dt);
        if (m_btnHubDojo)   m_btnHubDojo->Update(dt);
        if (m_btnHubB30)    m_btnHubB30->Update(dt);

        int hoverCard = -1;
        if (m_layout.seasonCard.Contains(m_mouseNormX, m_mouseNormY))      hoverCard = 0;
        else if (m_layout.dailyCard.Contains(m_mouseNormX, m_mouseNormY))  hoverCard = 1;
        else if (m_layout.marketCard.Contains(m_mouseNormX, m_mouseNormY)) hoverCard = 2;
        else if (m_layout.b30Card.Contains(m_mouseNormX, m_mouseNormY))    hoverCard = 3;
        m_hoveredHubCard = hoverCard;
    }
    else
    {
        m_hoveredHubCard = -1;
    }

    if (m_showEditorMenu)
    {
        const int total     = static_cast<int>(m_customCharts.size());
        const float rowMaxX = (total > EDITOR_VISIBLE_ROWS)
            ? (EDITOR_ROW_X + EDITOR_ROW_W_SCROLL + 0.006f)
            : (EDITOR_ROW_X + EDITOR_ROW_W_FULL + 0.006f);
        int newHover = -1;
        if (!m_draggingEditorScroll && total > 0 &&
            mx >= EDITOR_ROW_X && mx <= rowMaxX &&
            my >= EDITOR_ROW_Y0 && my < EDITOR_ROW_Y0 + EDITOR_VISIBLE_ROWS * EDITOR_ROW_STRIDE)
        {
            const float relY = my - EDITOR_ROW_Y0;
            const int slot   = static_cast<int>(relY / EDITOR_ROW_STRIDE);
            const float inY  = relY - static_cast<float>(slot) * EDITOR_ROW_STRIDE;
            if (slot >= 0 && slot < EDITOR_VISIBLE_ROWS && inY <= EDITOR_ROW_H)
            {
                const int idx = m_editorScrollRow + slot;
                if (idx >= 0 && idx < total) newHover = idx;
            }
        }
        if (newHover != m_hoveredEditorRow)
        {
            m_hoveredEditorRow = newHover;
            if (m_hoveredEditorRow >= 0)
                sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonHover);
        }
        if (m_btnEditorOpen)   m_btnEditorOpen->Update(dt);
        if (m_btnEditorNew)    m_btnEditorNew->Update(dt);
        if (m_btnEditorCancel) m_btnEditorCancel->Update(dt);
    }

    if (m_showExitConfirm)
    {
        if (m_btnConfirmYes) m_btnConfirmYes->Update(dt);
        if (m_btnConfirmNo)  m_btnConfirmNo->Update(dt);
    }
}

// ── RenderLiveHub ─────────────────────────────────────────────────────────────

void SceneMenu::RenderLiveHub(sakura::core::Renderer& renderer, float breath)
{
    const auto& outer = m_layout.liveHubOuter;
    if (outer.IsEmpty()) return;

    const float hubSlideX = (1.0f - m_anim.hubProgress) * 0.028f;
    auto shiftRect = [&](sakura::core::NormRect r) -> sakura::core::NormRect
    {
        r.x += hubSlideX;
        return r;
    };

    const sakura::core::NormRect outerRect = shiftRect(ToNormRect(outer));
    sakura::ui::VisualStyle::DrawGlassCard(
        renderer, outerRect,
        { 18, 24, 48, 186 }, { 10, 14, 28, 214 },
        { 250, 216, 157, 145 }, { 156, 164, 212, 58 }, 0.020f, 0.50f);

    // Live Hub 琉璃高光折射层（±0.0020f 微视差）
    {
        const float sheenDx = m_parallaxX * PARALLAX_SHEEN_AMP;
        const float sheenDy = m_parallaxY * PARALLAX_SHEEN_AMP;
        const float inset   = 0.004f;
        const float sheenW  = outerRect.width * 0.62f;
        const float sheenH  = std::min(outerRect.height * 0.22f, 0.13f);
        const float sx      = std::clamp(outerRect.x + outerRect.width * 0.19f + sheenDx,
                                         outerRect.x + inset,
                                         std::max(outerRect.x + inset, outerRect.x + outerRect.width - inset - sheenW));
        const float sy      = std::clamp(outerRect.y + 0.006f + sheenDy,
                                         outerRect.y + inset,
                                         std::max(outerRect.y + inset, outerRect.y + outerRect.height - inset - sheenH));
        renderer.SetBlendMode(sakura::core::BlendMode::Additive);
        renderer.DrawRoundedGradientRect(
            { sx, sy, sheenW, sheenH }, 0.014f,
            { 255, 236, 244, static_cast<uint8_t>(18 + breath * 10.0f) },
            { 250, 216, 157, static_cast<uint8_t>(14 + breath * 8.0f) },
            { 246, 178, 206, 0 }, { 138, 218, 248, 0 }, 10, true);
        renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
    }

    float minCardY = outer.y + outer.height;
    for (const auto* sub : { &m_layout.seasonCard, &m_layout.dailyCard, &m_layout.marketCard, &m_layout.b30Card })
    {
        if (!sub->IsEmpty()) minCardY = std::min(minCardY, sub->y);
    }
    const float invAspect  = static_cast<float>(renderer.GetScreenHeight()) /
                             static_cast<float>(std::max(1, renderer.GetScreenWidth()));
    const float innerHeadH = minCardY - outer.y;
    const float headPadX   = std::clamp(outer.width * 0.038f, 0.014f, 0.022f);
    const bool  isOnline   = (sakura::net::APIClient::GetInstance().GetStatus() == sakura::net::OnlineStatus::Online);
    const std::string netLabel = isOnline ? "云端实时同步" : "本地离线就绪";
    const sakura::ui::IconId netIcon = isOnline ? sakura::ui::IconId::OnlineDot : sakura::ui::IconId::OfflineRing;
    const sakura::core::Color netCol = isOnline ? kHubMint : kHubGold;

    if (innerHeadH >= 0.038f)
    {
        const float titleSz   = std::clamp(innerHeadH * 0.42f, 0.0165f, 0.0230f);
        const float pillH     = std::clamp(innerHeadH * 0.46f, 0.021f, 0.026f);
        const float pillW     = std::clamp(outer.width * 0.255f, 0.098f, 0.132f);
        const float pillX     = outerRect.x + outerRect.width - headPadX - pillW;
        const float headIconH = titleSz * 1.08f;
        const float headIconW = headIconH * invAspect;
        const float headX     = outerRect.x + headPadX;
        sakura::ui::UIIcon::Draw(
            renderer, sakura::ui::IconId::Sparkle,
            { headX, outerRect.y + (innerHeadH - headIconH) * 0.5f, headIconW, headIconH }, kHubGold);
        const float titleX   = headX + headIconW + 0.006f;
        const float maxHeadW = std::max(0.08f, pillX - titleX - 0.012f);
        const float titleH   = std::max(titleSz, renderer.MeasureText(m_fontTitle, "樱华实时看板  ·  LIVE HUB", titleSz).height);
        sakura::ui::VisualStyle::DrawTextEllipsis(
            renderer, m_fontTitle, "樱华实时看板  ·  LIVE HUB",
            titleX, outerRect.y + (innerHeadH - titleH) * 0.5f,
            titleSz, maxHeadW, kHubWhite);
        sakura::ui::VisualStyle::DrawBadgePill(
            renderer, { pillX, outerRect.y + (innerHeadH - pillH) * 0.5f, pillW, pillH },
            netLabel, m_fontSub, std::clamp(pillH * 0.50f, 0.0112f, 0.0132f),
            { 28, 34, 62, 215 }, netCol.WithAlpha(165), netCol, netIcon);
        sakura::ui::VisualStyle::DrawGildedDivider(
            renderer, outerRect.x + headPadX, outerRect.x + outerRect.width - headPadX,
            outerRect.y + innerHeadH - 0.004f, 0.68f);
    }

    auto drawCardShellAndHeader = [&](const sakura::ui::LayoutRect& card,
                                      bool twinActions,
                                      int cardIdx,
                                      sakura::core::Color accentTop,
                                      sakura::ui::IconId headerIcon,
                                      std::string_view headerTitle,
                                      sakura::core::Color headerColor,
                                      std::string_view pillText,
                                      sakura::core::Color pillFill,
                                      sakura::core::Color pillBorder,
                                      sakura::core::Color pillTextCol,
                                      sakura::ui::IconId pillIcon) -> HubCardBox
    {
        const bool hovered              = (m_hoveredHubCard == cardIdx);
        const sakura::core::NormRect cr = shiftRect(ToNormRect(card));
        sakura::ui::VisualStyle::DrawGlassCard(
            renderer, cr,
            hovered ? sakura::core::Color{ 34, 42, 74, 224 } : sakura::core::Color{ 22, 28, 54, 204 },
            hovered ? sakura::core::Color{ 20, 26, 48, 234 } : sakura::core::Color{ 13, 17, 34, 222 },
            hovered ? accentTop : accentTop.WithAlpha(156),
            hovered ? sakura::core::Color{ 246, 178, 206, 114 } : sakura::core::Color{ 132, 144, 192, 56 },
            0.014f, hovered ? 0.44f : 0.30f);
        renderer.DrawRoundedGradientRect(
            { cr.x + 0.0048f, cr.y + cr.height * 0.15f, 0.0030f, cr.height * 0.70f },
            0.0015f, accentTop, kHubPink, accentTop, kHubPink, 6, true);

        HubCardBox box     = ComputeHubCardBox(card, twinActions);
        box.ix            += hubSlideX;
        box.primaryBtn.x  += hubSlideX;
        box.secondaryBtn.x += hubSlideX;

        const float pillX = box.ix + box.iw - box.pillW;
        sakura::ui::VisualStyle::DrawBadgePill(
            renderer, { pillX, box.iy, box.pillW, box.pillH },
            pillText, m_fontSub, std::clamp(box.pillH * 0.50f, 0.0110f, 0.0132f),
            pillFill, pillBorder, pillTextCol, pillIcon);

        const float hdrFont  = std::clamp(box.pillH * 0.72f, 0.0142f, 0.0168f);
        const float hdrIconH = box.pillH * 0.80f;
        const float hdrIconW = hdrIconH * invAspect;
        sakura::ui::UIIcon::Draw(
            renderer, headerIcon,
            { box.ix, box.iy + (box.pillH - hdrIconH) * 0.5f, hdrIconW, hdrIconH },
            headerColor);

        const float hdrTextX = box.ix + hdrIconW + 0.005f;
        const float hdrMaxW  = std::max(0.05f, pillX - hdrTextX - 0.008f);
        const float hdrLineH = std::max(hdrFont, renderer.MeasureText(m_fontSub, headerTitle, hdrFont).height);
        sakura::ui::VisualStyle::DrawTextEllipsis(
            renderer, m_fontSub, headerTitle,
            hdrTextX, box.iy + (box.pillH - hdrLineH) * 0.5f,
            hdrFont, hdrMaxW, headerColor);

        sakura::ui::VisualStyle::DrawGildedDivider(
            renderer, box.ix, box.ix + box.iw, box.dividerY, 0.58f);
        return box;
    };

    auto renderHubBtn = [&](std::unique_ptr<sakura::ui::Button>& btn)
    {
        if (!btn) return;
        const auto orig = btn->GetBounds();
        btn->SetBounds(shiftRect(orig));
        btn->Render(renderer);
        btn->SetBounds(orig);
    };

    // 1) 赛季焦点 (seasonCard)
    if (!m_layout.seasonCard.IsEmpty())
    {
        const auto& tier       = m_hubData.seasonTier;
        const bool isCrownTier = (tier.tierIndex >= 4 || tier.nextTierThreshold <= tier.minSP);
        const sakura::core::Color tierCol{ tier.colorR, tier.colorG, tier.colorB, 255 };
        const std::string seasonHdr = "赛季焦点  ·  " + m_hubData.seasonSpec.seasonId;
        const HubCardBox box = drawCardShellAndHeader(
            m_layout.seasonCard, false, 0, tierCol,
            isCrownTier ? sakura::ui::IconId::Crown : sakura::ui::IconId::RivalSwords,
            seasonHdr, kHubGold,
            tier.tierName, { 34, 28, 58, 224 }, tierCol.WithAlpha(195), tierCol,
            isCrownTier ? sakura::ui::IconId::Crown : sakura::ui::IconId::DanCrest);

        const bool isMaxTier = (tier.tierIndex >= 5 || tier.nextTierThreshold <= tier.minSP);
        const int  denomSP   = isMaxTier ? sakura::game::SeasonEngine::kMaxTotalSP : std::max(tier.minSP + 1, tier.nextTierThreshold);
        const float spRatio  = isMaxTier
            ? std::clamp(static_cast<float>(m_hubData.seasonEffectiveSP) / static_cast<float>(sakura::game::SeasonEngine::kMaxTotalSP), 0.0f, 1.0f)
            : std::clamp(static_cast<float>(m_hubData.seasonEffectiveSP - tier.minSP) / static_cast<float>(std::max(1, tier.nextTierThreshold - tier.minSP)), 0.0f, 1.0f);

        const std::string themeTitle = m_hubData.seasonSpec.themeTitle.empty()
            ? std::string("当季排位课题")
            : m_hubData.seasonSpec.themeTitle;
        const std::string spCounter = std::to_string(m_hubData.seasonEffectiveSP) + " / " + std::to_string(denomSP) + " SP";
        const std::string subLine   = isMaxTier
            ? ("极星神乐登顶  ·  课题 " + std::to_string(m_hubData.seasonClearedStages) + "/3")
            : ("课题 " + std::to_string(m_hubData.seasonClearedStages) + "/3  ·  距「" +
               tier.nextTierName + "」差 " + std::to_string(std::max(0, tier.spToNextTier)) + " SP");

        const float textW  = box.wide ? std::max(0.06f, box.primaryBtn.x - box.ix - 0.012f) : box.iw;
        const float mainSz = std::clamp(box.bodyH * (box.wide ? 0.21f : 0.16f), 0.0145f, 0.0182f);
        const float subSz  = std::clamp(box.bodyH * (box.wide ? 0.16f : 0.13f), 0.0120f, 0.0146f);
        const float mainY  = box.bodyY + box.bodyH * 0.04f;
        const float barY   = box.bodyY + box.bodyH * 0.44f;
        const float barH   = std::clamp(box.bodyH * 0.085f, 0.0075f, 0.0105f);
        const float subY   = box.bodyY + box.bodyH * 0.63f;

        const float spW         = renderer.MeasureTextWidth(m_fontSub, spCounter, mainSz * 0.90f);
        const float maxThemeW   = std::max(0.04f, textW - spW - 0.010f);
        sakura::ui::VisualStyle::DrawTextEllipsis(
            renderer, m_fontSub, themeTitle, box.ix, mainY, mainSz, maxThemeW, kHubWhite);
        renderer.DrawText(
            m_fontSub, spCounter, box.ix + textW, mainY + mainSz * 0.05f,
            mainSz * 0.90f, kHubGold, sakura::core::TextAlign::Right);

        renderer.DrawRoundedRect({ box.ix, barY, textW, barH }, barH * 0.5f, { 12, 16, 32, 220 }, true);
        renderer.DrawRoundedRectOutlineGradient(
            { box.ix, barY, textW, barH }, barH * 0.5f,
            tierCol.WithAlpha(92), { 126, 138, 186, 40 }, 0.0009f, 6);
        if (spRatio > 0.005f)
        {
            renderer.DrawRoundedGradientRect(
                { box.ix, barY, std::max(barH, textW * spRatio), barH }, barH * 0.5f,
                tierCol, kHubGold, tierCol, kHubPink, 6, true);
        }
        sakura::ui::VisualStyle::DrawTextEllipsis(
            renderer, m_fontSub, subLine, box.ix, subY, subSz, textW, kHubDim);
        renderHubBtn(m_btnHubSeason);
    }

    // 2) 每日挑战 (dailyCard)
    if (!m_layout.dailyCard.IsEmpty())
    {
        const std::string diffBadge = sakura::game::FormatDifficultyBadge(m_hubData.dailyDiffName, m_hubData.dailyLevel);
        const std::string dailyHdr  = "每日挑战  ·  " + m_hubData.dailySpec.dateUtc8;
        const HubCardBox box = drawCardShellAndHeader(
            m_layout.dailyCard, false, 1, kHubPink,
            sakura::ui::IconId::Sparkle, dailyHdr, kHubPink,
            diffBadge, { 54, 34, 68, 224 }, kHubPink.WithAlpha(190), kHubPink,
            m_hubData.dailyGoalCleared ? sakura::ui::IconId::Check : sakura::ui::IconId::MusicNote);

        std::string statusLine;
        sakura::core::Color statusCol = kHubDim;
        sakura::ui::IconId statusIcon = sakura::ui::IconId::Play;
        if (m_hubData.dailyGoalCleared)
        {
            statusLine = "已达成课题  ·  PB " + FormatThousandsInt(m_hubData.dailyBestScore) +
                         " (" + FormatFixedDouble(m_hubData.dailyBestAcc, 2) + "%)";
            statusCol  = kHubMint;
            statusIcon = sakura::ui::IconId::Trophy;
        }
        else if (m_hubData.dailyHasPB)
        {
            statusLine = "个人最佳 " + FormatThousandsInt(m_hubData.dailyBestScore) +
                         "  ·  目标 " + FormatThousandsInt(m_hubData.dailySpec.targetScore);
            statusCol  = kHubGold;
            statusIcon = sakura::ui::IconId::Sparkle;
        }
        else
        {
            statusLine = !m_hubData.dailySpec.goalText.empty()
                ? m_hubData.dailySpec.goalText
                : ("课题目标 " + FormatThousandsInt(m_hubData.dailySpec.targetScore) + " 分  ·  待首通");
            statusIcon = sakura::ui::IconId::Info;
        }

        const float textW    = box.wide ? std::max(0.06f, box.primaryBtn.x - box.ix - 0.012f) : box.iw;
        const float titleSz  = std::clamp(box.bodyH * (box.wide ? 0.23f : 0.17f), 0.0152f, 0.0195f);
        const float statusSz = std::clamp(box.bodyH * (box.wide ? 0.17f : 0.13f), 0.0120f, 0.0148f);
        const float titleY   = box.bodyY + box.bodyH * 0.07f;
        const float statusY  = box.bodyY + box.bodyH * 0.54f;

        sakura::ui::VisualStyle::DrawTextEllipsis(
            renderer, m_fontSub, m_hubData.dailyChartTitle, box.ix, titleY, titleSz, textW, kHubWhite);

        const float lineH = std::max(statusSz, renderer.MeasureText(m_fontSub, statusLine, statusSz).height);
        const float iconH = statusSz * 1.15f;
        const float iconW = iconH * invAspect;
        sakura::ui::UIIcon::Draw(
            renderer, statusIcon,
            { box.ix, statusY + (lineH - iconH) * 0.5f, iconW, iconH }, statusCol);
        const float adv = iconW + 0.0045f;
        sakura::ui::VisualStyle::DrawTextEllipsis(
            renderer, m_fontSub, statusLine, box.ix + adv, statusY, statusSz, std::max(0.04f, textW - adv), statusCol);
        renderHubBtn(m_btnHubDaily);
    }

    // 3) 社区谱面市场与樱华道场 (marketCard)
    if (!m_layout.marketCard.IsEmpty())
    {
        const std::string countBadge = (m_hubData.onlineMarketTotal > 0)
            ? ("云端 " + std::to_string(m_hubData.onlineMarketTotal) + " 谱")
            : ("曲库 " + std::to_string(m_hubData.localChartCount) + " 谱");
        const HubCardBox box = drawCardShellAndHeader(
            m_layout.marketCard, true, 2, kHubCyan,
            sakura::ui::IconId::MusicNote, "社区谱面市场  ·  樱华道场", kHubCyan,
            countBadge, { 24, 42, 66, 224 }, kHubCyan.WithAlpha(185), kHubCyan,
            (m_hubData.onlineMarketTotal > 0) ? sakura::ui::IconId::OnlineDot : sakura::ui::IconId::Folder);

        const std::string spotTitle = m_hubData.spotlightTitle.empty() ? std::string("月夜樱华精选曲库") : m_hubData.spotlightTitle;
        const std::string spotSub =
            "谱师 " + (m_hubData.spotlightAuthor.empty() ? std::string("Sakura Atelier") : m_hubData.spotlightAuthor) +
            "  ·  段位课题 " + std::to_string(m_hubData.clearedCourses) + "/" + std::to_string(m_hubData.totalCourses) + " 通关";

        const float textW  = box.wide ? std::max(0.06f, box.primaryBtn.x - box.ix - 0.012f) : box.iw;
        const float spotSz = std::clamp(box.bodyH * (box.wide ? 0.22f : 0.16f), 0.0148f, 0.0186f);
        const float subSz  = std::clamp(box.bodyH * (box.wide ? 0.165f : 0.13f), 0.0120f, 0.0146f);
        const float spotY  = box.bodyY + box.bodyH * 0.07f;
        const float subY   = box.bodyY + box.bodyH * 0.54f;

        if (m_hubData.hasOnlineSpotlight)
        {
            const std::string spotPrefix = "焦点：" + spotTitle;
            const std::string spotRt     = FormatFixedDouble(m_hubData.spotlightRating, 1);
            const auto rtM               = renderer.MeasureText(m_fontSub, spotRt, spotSz);
            const float lineH            = std::max(spotSz, rtM.height);
            const float iconH            = spotSz * 1.12f;
            const float iconW            = iconH * invAspect;
            const float rtGroupW         = iconW + 0.0035f + rtM.width;
            const float prefixMaxW       = std::max(0.04f, textW - rtGroupW - 0.010f);
            sakura::ui::VisualStyle::DrawTextEllipsis(
                renderer, m_fontSub, spotPrefix, box.ix, spotY, spotSz, prefixMaxW, kHubWhite);
            const float rtRightX = box.ix + textW;
            renderer.DrawText(m_fontSub, spotRt, rtRightX, spotY, spotSz, kHubGold, sakura::core::TextAlign::Right);
            sakura::ui::UIIcon::Draw(
                renderer, sakura::ui::IconId::StarFilled,
                { rtRightX - rtM.width - 0.0035f - iconW, spotY + (lineH - iconH) * 0.5f, iconW, iconH }, kHubGold);
        }
        else
        {
            const std::string spotSuffix = "自制 " + std::to_string(m_hubData.communityChartCount) + " 首";
            const float sufW             = renderer.MeasureTextWidth(m_fontSub, spotSuffix, spotSz * 0.88f);
            const float maxTitleW        = std::max(0.04f, textW - sufW - 0.010f);
            sakura::ui::VisualStyle::DrawTextEllipsis(
                renderer, m_fontSub, "精选：" + spotTitle, box.ix, spotY, spotSz, maxTitleW, kHubWhite);
            renderer.DrawText(
                m_fontSub, spotSuffix, box.ix + textW, spotY + spotSz * 0.06f,
                spotSz * 0.88f, kHubCyan, sakura::core::TextAlign::Right);
        }
        sakura::ui::VisualStyle::DrawTextEllipsis(
            renderer, m_fontSub, spotSub, box.ix, subY, subSz, textW, kHubDim);
        renderHubBtn(m_btnHubMarket);
        renderHubBtn(m_btnHubDojo);
    }

    // 4) 生涯档案 · B30 战力摘要 (b30Card)
    if (!m_layout.b30Card.IsEmpty())
    {
        const sakura::core::Color danCol = m_hubData.hasDanCleared ? kHubGold : kHubDim;
        const std::string b30Hdr = "生涯档案  ·  " + m_hubData.ratingTierName;
        const HubCardBox box = drawCardShellAndHeader(
            m_layout.b30Card, false, 3, kHubGold,
            sakura::ui::IconId::Trophy, b30Hdr, kHubGold,
            "[" + m_hubData.danBadge + "]",
            m_hubData.hasDanCleared ? sakura::core::Color{ 58, 40, 68, 228 } : sakura::core::Color{ 28, 34, 58, 205 },
            danCol.WithAlpha(185), danCol,
            m_hubData.hasDanCleared ? sakura::ui::IconId::DanCrest : sakura::ui::IconId::OfflineRing);

        const std::string ratingStr = "Sakura Rating  " + sakura::game::PPCalculator::FormatRating(m_hubData.displayRating);
        const std::string b30Sub    = "B30 均值 " + sakura::game::PPCalculator::FormatRating(m_hubData.ratingSummary.b30Avg) +
                                      "  ·  R10 " + sakura::game::PPCalculator::FormatRating(m_hubData.ratingSummary.r10Avg) +
                                      "  ·  " + FormatFixedDouble(m_hubData.totalPP, 0) + " PP";

        const float textW   = box.wide ? std::max(0.06f, box.primaryBtn.x - box.ix - 0.012f) : box.iw;
        const float rtSz    = std::clamp(box.bodyH * (box.wide ? 0.24f : 0.17f), 0.0155f, 0.0205f);
        const float subSz   = std::clamp(box.bodyH * (box.wide ? 0.17f : 0.13f), 0.0118f, 0.0146f);
        const float rtY     = box.bodyY + box.bodyH * 0.06f;
        const float subY    = box.bodyY + box.bodyH * 0.54f;
        const float rtLineH = std::max(rtSz, renderer.MeasureText(m_fontTitle, ratingStr, rtSz).height);
        const float rtIconH = rtSz * 1.14f;
        const float rtIconW = rtIconH * invAspect;
        sakura::ui::UIIcon::Draw(
            renderer, sakura::ui::IconId::StarFilled,
            { box.ix, rtY + (rtLineH - rtIconH) * 0.5f, rtIconW, rtIconH }, kHubGold);
        const float rtAdv = rtIconW + 0.005f;
        sakura::ui::VisualStyle::DrawTextEllipsis(
            renderer, m_fontTitle, ratingStr, box.ix + rtAdv, rtY,
            rtSz, std::max(0.04f, textW - rtAdv), kHubWhite);
        sakura::ui::VisualStyle::DrawTextEllipsis(
            renderer, m_fontSub, b30Sub, box.ix, subY, subSz, textW, kHubDim);
        renderHubBtn(m_btnHubB30);
    }
}

// ── OnRender ──────────────────────────────────────────────────────────────────
void SceneMenu::OnRender(sakura::core::Renderer& renderer)
{
    m_screenW = std::max(1, renderer.GetScreenWidth());
    m_screenH = std::max(1, renderer.GetScreenHeight());
    ApplyHubLayout();

    sakura::ui::VisualStyle::DrawSceneBackground(renderer);
    sakura::ui::VisualStyle::DrawSakuraLandscape(renderer, m_glowPhase);
    if (m_fontTitle == sakura::core::INVALID_HANDLE) return;

    const float invAspect = static_cast<float>(m_screenH) / static_cast<float>(m_screenW);
    const float breath    = 0.5f + 0.5f * std::sin(m_glowPhase * 1.8f);
    const float bgShiftX  = m_parallaxX * PARALLAX_BG_AMP;
    const float bgShiftY  = m_parallaxY * PARALLAX_BG_AMP;
    const float mgShiftX  = m_parallaxX * PARALLAX_MG_AMP;
    const float mgShiftY  = m_parallaxY * PARALLAX_MG_AMP;

    // 夜空与远山月晕层微视差 (±0.0065f)
    renderer.SetBlendMode(sakura::core::BlendMode::Additive);
    renderer.DrawRadialGradient(
        0.74f + bgShiftX, 0.25f + bgShiftY, 0.34f, 0.25f,
        { 250, 210, 186, static_cast<uint8_t>(26 + breath * 12.0f) }, { 250, 210, 186, 0 }, 48);
    renderer.DrawRadialGradient(
        0.24f + bgShiftX, 0.78f + bgShiftY, 0.38f, 0.28f,
        { 118, 142, 224, static_cast<uint8_t>(22 + breath * 10.0f) }, { 118, 142, 224, 0 }, 48);
    renderer.SetBlendMode(sakura::core::BlendMode::Alpha);

    // 中景樱纹星盘与律动光环 (±0.0035f)
    const float crestCX = (m_layout.liveHubOuter.IsEmpty()
        ? 0.70f : (m_layout.liveHubOuter.x + m_layout.liveHubOuter.width * 0.52f)) + mgShiftX;
    const float crestCY = (m_layout.liveHubOuter.IsEmpty()
        ? 0.48f : (m_layout.liveHubOuter.y + m_layout.liveHubOuter.height * 0.48f)) + mgShiftY;

    renderer.SetBlendMode(sakura::core::BlendMode::Additive);
    renderer.DrawRadialGradient(
        crestCX, crestCY, 0.24f + breath * 0.02f, 0.24f + breath * 0.02f,
        { 246, 172, 200, static_cast<uint8_t>(36 + breath * 16.0f) }, { 246, 172, 200, 0 }, 48);
    renderer.SetBlendMode(sakura::core::BlendMode::Alpha);

    sakura::audio::AudioVisualizer::GetInstance().RenderCircle(
        renderer, crestCX, crestCY, 0.148f, { 246, 178, 206, 148 }, 0.60f);
    renderer.DrawCircleOutline(crestCX, crestCY, 0.188f, { 250, 216, 157, 54 }, 0.0010f, 72);

    const auto crestTex = sakura::ui::VisualStyle::GetSakuraCrestTexture();
    if (crestTex != sakura::core::INVALID_HANDLE)
    {
        const float s = 0.20f * (0.98f + 0.03f * breath);
        const float w = s * invAspect;
        renderer.DrawSprite(crestTex, { crestCX - w * 0.5f, crestCY - s * 0.5f, w, s },
                            m_glowPhase * 7.5f, sakura::core::Color::White, 0.48f);
    }

    const auto pink = sakura::core::Color{ 246, 178, 206, 255 };
    const auto gold = sakura::core::Color{ 250, 216, 157, 245 };
    const auto dim  = sakura::core::Color{ 176, 184, 210, 235 };

    // ── 左侧品牌区 (brandHeader) 与导航列 (navColumn) ─────────────────────────
    const auto& brand = m_layout.brandHeader;
    const auto& nav   = m_layout.navColumn;
    if (!brand.IsEmpty() && !nav.IsEmpty())
    {
        const float lx = std::min(brand.x, nav.x);
        const float ly = brand.y;
        const float lr = std::max(brand.x + brand.width, nav.x + nav.width);
        const float lb = nav.y + nav.height;
        sakura::ui::VisualStyle::DrawGlassCard(
            renderer, { lx, ly, lr - lx, lb - ly },
            { 18, 24, 46, 168 }, { 10, 14, 28, 196 },
            { 250, 216, 157, 128 }, { 154, 162, 206, 48 }, 0.020f, 0.46f);
    }

    if (!brand.IsEmpty())
    {
        const float padX   = std::clamp(brand.width * 0.055f, 0.012f, 0.022f);
        const float titleX = brand.x + padX + m_anim.titleOffsetX;
        const float maxW   = std::max(0.10f, brand.width - 2.0f * padX);
        const float pillH  = std::clamp(brand.height * 0.14f, 0.022f, 0.030f);
        const float pillW  = std::min(maxW * 0.78f, 0.215f);
        const float pillY  = brand.y + brand.height * 0.05f;

        sakura::ui::VisualStyle::DrawBadgePill(
            renderer, { titleX, pillY, pillW, pillH },
            "A DUAL RHYTHM JOURNEY", m_fontSub, std::clamp(pillH * 0.46f, 0.0120f, 0.0148f),
            { 46, 34, 66, 195 }, { 250, 216, 157, 145 }, gold);

        const float mainY    = brand.y + brand.height * 0.24f;
        const float mainFont = std::clamp(brand.height * 0.36f, 0.048f, 0.086f);
        const float cnFont   = mainFont * 0.68f;

        renderer.SetBlendMode(sakura::core::BlendMode::Additive);
        renderer.DrawRadialGradient(
            titleX + maxW * 0.36f, mainY + mainFont * 0.55f, 0.14f, 0.08f,
            { 246, 172, 200, static_cast<uint8_t>(34 + breath * 20.0f) }, { 246, 172, 200, 0 }, 36);
        renderer.SetBlendMode(sakura::core::BlendMode::Alpha);

        const float cnW        = std::max(cnFont * invAspect, renderer.MeasureTextWidth(m_fontTitle, "樱", cnFont));
        const float sakuraMaxW = std::max(0.06f, maxW - cnW - 0.014f);
        const float sakuraW    = renderer.MeasureTextWidth(m_fontTitle, "Sakura", mainFont);
        sakura::ui::VisualStyle::DrawTextFit(
            renderer, m_fontTitle, "Sakura", titleX, mainY, mainFont, sakuraMaxW, { 250, 244, 248, 255 });
        const float cnX = titleX + std::min(sakuraW, sakuraMaxW) + 0.010f;
        renderer.DrawText(m_fontTitle, "樱", cnX, mainY + (mainFont - cnFont) * 0.55f, cnFont, pink);

        const float divY = brand.y + brand.height * 0.73f;
        sakura::ui::VisualStyle::DrawGildedDivider(renderer, titleX, titleX + maxW, divY, 0.78f);
        sakura::ui::VisualStyle::DrawTextFit(
            renderer, m_fontSub, "左手键盘落键 · 右手丝滑轨迹 · 月华落樱成诗",
            titleX, brand.y + brand.height * 0.79f,
            std::clamp(brand.height * 0.095f, 0.0145f, 0.0200f), maxW, dim);
    }

    for (int i = 0; i < BUTTON_COUNT; ++i)
    {
        if (!m_buttons[i]) continue;
        const auto origBounds             = m_buttons[i]->GetBounds();
        sakura::core::NormRect animBounds = origBounds;
        animBounds.x += m_anim.btnOffsetX[i];
        if (animBounds.x + animBounds.width < 0.0f) continue;

        m_buttons[i]->SetBounds(animBounds);
        m_buttons[i]->Render(renderer);
        if (i == m_keyboardFocus)
        {
            renderer.DrawRoundedGradientRect(
                { animBounds.x - 0.008f, animBounds.y + animBounds.height * 0.18f,
                  0.0032f, animBounds.height * 0.64f },
                0.0016f, gold, pink, gold, pink, 6, true);
        }
        m_buttons[i]->SetBounds(origBounds);
    }

    // ── 右侧统一月夜琉璃「樱华实时看板 (Live Hub)」───────────────────────────
    RenderLiveHub(renderer, breath);

    // ── 三层景深樱瓣与点击涟漪 ───────────────────────────────────────────────
    m_particles.Render(renderer);
    for (const auto& ring : m_clickRings)
    {
        const float rt   = std::clamp(ring.timer / 0.4f, 0.0f, 1.0f);
        const float rad  = 0.008f + sakura::utils::EaseOutCubic(rt) * 0.045f;
        const uint8_t ra = static_cast<uint8_t>((1.0f - rt) * 195.0f);
        renderer.DrawRingGradient(ring.x, ring.y, rad * 0.78f, rad, { 250, 216, 157, ra }, { 246, 172, 200, 0 }, 40);
    }

    // ── 底部版本与操作栏 (footerBar) ─────────────────────────────────────────
    if (!m_layout.footerBar.IsEmpty())
    {
        const auto& fb   = m_layout.footerBar;
        const float padX = std::min(0.010f, fb.width * 0.04f);
        const float maxW = std::max(0.08f, fb.width - 2.0f * padX);
        const float fKey = std::clamp(fb.height * 0.30f, 0.0125f, 0.0150f);
        const float fVer = std::clamp(fb.height * 0.28f, 0.0120f, 0.0145f);
        sakura::ui::VisualStyle::DrawTextFit(
            renderer, m_fontSub,
            "Tab / 方向键 导航   ·   Enter 确认   ·   Ctrl+K 命令面板   ·   Esc 退出",
            fb.x + padX, fb.y + fb.height * 0.06f, fKey, maxW,
            sakura::core::Color{ 176, 184, 210, 212 });
        sakura::ui::VisualStyle::DrawTextFit(
            renderer, m_fontSub,
            "v" SAKURA_VERSION_STRING "  ·  LUMINOUS GLASS EDITION",
            fb.x + padX, fb.y + fb.height * 0.54f, fVer, maxW,
            sakura::core::Color{ 208, 212, 232, 172 });
    }

    // ── 编辑器子菜单 ──────────────────────────────────────────────────────────
    if (m_showEditorMenu)
    {
        const auto [mx, my] = sakura::core::Input::GetMousePosition();
        sakura::ui::VisualStyle::DrawScrim(renderer, 0.68f);
        sakura::ui::VisualStyle::DrawGlassCard(
            renderer, EDITOR_MODAL_RECT,
            { 28, 34, 62, 240 }, { 14, 18, 36, 246 },
            { 250, 216, 157, 195 }, { 246, 172, 200, 96 },
            0.018f, 0.64f);

        sakura::ui::VisualStyle::DrawBadgePill(
            renderer, { 0.425f, 0.158f, 0.150f, 0.026f },
            "CHART ATELIER", m_fontSub, 0.0125f,
            { 54, 38, 74, 215 }, { 250, 216, 157, 155 }, gold);
        renderer.DrawText(m_fontSub, "谱面工房 · 选择或新建谱面",
            0.50f, 0.190f, 0.032f,
            sakura::core::Color{ 248, 242, 248, 250 },
            sakura::core::TextAlign::Center);

        const int totalCharts = static_cast<int>(m_customCharts.size());
        int userChartCount = 0;
        for (const auto& entry : m_customCharts)
        {
            if (entry.isUserChart) ++userChartCount;
        }
        const int builtinChartCount = totalCharts - userChartCount;
        renderer.DrawText(m_fontSub,
            "自制谱 " + std::to_string(userChartCount) + " 首  ·  内置曲库 " +
            std::to_string(builtinChartCount) + " 首（编辑内置谱自动建立副本）",
            0.268f, 0.232f, 0.0148f, dim, sakura::core::TextAlign::Left);
        if (totalCharts > 0 && m_selectedChartIdx >= 0)
        {
            renderer.DrawText(m_fontSub,
                "已选 " + std::to_string(m_selectedChartIdx + 1) + " / " + std::to_string(totalCharts),
                0.732f, 0.232f, 0.015f, gold, sakura::core::TextAlign::Right);
        }
        sakura::ui::VisualStyle::DrawGildedDivider(renderer, 0.268f, 0.732f, 0.256f, 0.78f);

        // 谱面列表凹槽底板
        renderer.DrawRoundedGradientRect(
            EDITOR_LIST_RECT, 0.013f,
            { 12, 16, 32, 208 }, { 14, 18, 36, 208 },
            {  8, 11, 24, 222 }, { 10, 14, 28, 222 }, 12, true);
        renderer.DrawRoundedRectOutlineGradient(
            EDITOR_LIST_RECT, 0.013f,
            { 250, 216, 157, 92 }, { 140, 150, 196, 42 }, 0.0012f, 12);

        if (m_customCharts.empty())
        {
            renderer.DrawText(m_fontSub, "暂无可编辑谱面",
                0.50f, 0.435f, 0.025f,
                sakura::core::Color{ 248, 242, 248, 245 },
                sakura::core::TextAlign::Center);
            renderer.DrawText(m_fontSub, "点击下方「新建谱面」导入音乐创建第一张作品",
                0.50f, 0.482f, 0.017f, dim, sakura::core::TextAlign::Center);
        }
        else
        {
            const bool hasScrollbar = (totalCharts > EDITOR_VISIBLE_ROWS);
            const float baseRowW    = hasScrollbar ? EDITOR_ROW_W_SCROLL : EDITOR_ROW_W_FULL;

            for (int slot = 0; slot < EDITOR_VISIBLE_ROWS && (m_editorScrollRow + slot) < totalCharts; ++slot)
            {
                const int idx        = m_editorScrollRow + slot;
                const auto& entry    = m_customCharts[idx];
                const bool selected  = (idx == m_selectedChartIdx);
                const bool hovered   = (idx == m_hoveredEditorRow);
                const float indent   = selected ? 0.006f : (hovered ? 0.003f : 0.0f);
                const float rowY     = EDITOR_ROW_Y0 + static_cast<float>(slot) * EDITOR_ROW_STRIDE;
                const sakura::core::NormRect cardRect{
                    EDITOR_ROW_X + indent, rowY, baseRowW - indent, EDITOR_ROW_H
                };

                if (selected)
                {
                    sakura::ui::VisualStyle::DrawGlassCard(
                        renderer, cardRect,
                        { 84, 52, 90, 238 }, { 46, 34, 70, 242 },
                        { 250, 216, 157, 228 }, { 246, 178, 206, 138 }, 0.011f, 0.48f);
                    renderer.DrawRoundedGradientRect(
                        { cardRect.x + 0.0045f, rowY + 0.012f, 0.0032f, EDITOR_ROW_H - 0.024f },
                        0.0016f, gold, pink, gold, pink, 6, true);
                }
                else
                {
                    sakura::ui::VisualStyle::DrawGlassCard(
                        renderer, cardRect,
                        hovered ? sakura::core::Color{ 38, 46, 78, 226 } : sakura::core::Color{ 22, 28, 52, 204 },
                        hovered ? sakura::core::Color{ 24, 30, 54, 232 } : sakura::core::Color{ 14, 18, 36, 216 },
                        hovered ? sakura::core::Color{ 246, 178, 206, 145 } : sakura::core::Color{ 166, 176, 214, 64 },
                        { 112, 122, 168, 36 }, 0.010f, 0.30f);
                }

                const sakura::ui::IconId rowIcon = selected
                    ? sakura::ui::IconId::Play
                    : (entry.isUserChart ? sakura::ui::IconId::Sparkle : sakura::ui::IconId::MusicNote);
                sakura::ui::UIIcon::Draw(
                    renderer, rowIcon,
                    { cardRect.x + 0.010f, rowY + (EDITOR_ROW_H - 0.025f) * 0.5f, 0.020f, 0.025f },
                    selected ? gold : (entry.isUserChart ? pink : dim));

                // 右上角来源标签 + 难度等级范围胶囊
                float minLv = entry.difficulties.front().level;
                float maxLv = minLv;
                for (const auto& d : entry.difficulties)
                {
                    minLv = std::min(minLv, d.level);
                    maxLv = std::max(maxLv, d.level);
                }
                const std::string lvLabel = (std::abs(maxLv - minLv) < 0.05f)
                    ? ("Lv." + FormatEditorLevel(maxLv))
                    : ("Lv." + FormatEditorLevel(minLv) + "~" + FormatEditorLevel(maxLv));

                sakura::ui::VisualStyle::DrawBadgePill(
                    renderer,
                    { cardRect.x + cardRect.width - 0.140f, rowY + 0.010f, 0.050f, 0.023f },
                    entry.isUserChart ? "自制" : "内置",
                    m_fontSub, 0.0125f,
                    entry.isUserChart ? sakura::core::Color{ 34, 64, 62, 212 } : sakura::core::Color{ 34, 42, 70, 195 },
                    entry.isUserChart ? sakura::core::Color{ 146, 232, 198, 165 } : sakura::core::Color{ 164, 174, 214, 105 },
                    entry.isUserChart ? sakura::core::Color{ 168, 245, 214, 255 } : dim);

                sakura::ui::VisualStyle::DrawBadgePill(
                    renderer,
                    { cardRect.x + cardRect.width - 0.084f, rowY + 0.010f, 0.074f, 0.023f },
                    lvLabel, m_fontSub, 0.0125f,
                    selected ? sakura::core::Color{ 104, 64, 98, 224 } : sakura::core::Color{ 36, 44, 74, 198 },
                    selected ? gold : sakura::core::Color{ 174, 184, 218, 95 },
                    selected ? gold : pink);

                const float textX     = cardRect.x + 0.034f;
                const float maxTitleW = std::max(0.10f, (cardRect.x + cardRect.width - 0.148f) - textX);
                sakura::ui::VisualStyle::DrawTextEllipsis(
                    renderer, m_fontSub, entry.title, textX, rowY + 0.009f, 0.022f, maxTitleW,
                    selected ? sakura::core::Color{ 255, 248, 250, 255 }
                             : sakura::core::Color{ 240, 242, 250, 245 });

                std::string meta = entry.artist;
                if (!entry.charter.empty())
                    meta += "  ·  谱师 " + entry.charter;
                meta += "  ·  " + FormatEditorNumber(entry.bpm, 0) + " BPM";
                const float maxMetaW = std::max(0.10f, (cardRect.x + cardRect.width - 0.138f) - textX);
                sakura::ui::VisualStyle::DrawTextEllipsis(
                    renderer, m_fontSub, meta, textX, rowY + 0.042f, 0.0148f, maxMetaW,
                    selected ? sakura::core::Color{ 220, 210, 232, 240 } : dim);

                if (selected)
                {
                    const int dIdx = std::clamp(
                        m_selectedEditorDiffIdx, 0, static_cast<int>(entry.difficulties.size()) - 1);
                    renderer.DrawText(
                        m_fontSub,
                        "编辑：" + entry.difficulties[dIdx].name + " (" +
                        std::to_string(entry.difficulties.size()) + " 难度)",
                        cardRect.x + cardRect.width - 0.010f, rowY + 0.043f, 0.0142f,
                        gold, sakura::core::TextAlign::Right);
                }
                else
                {
                    renderer.DrawText(
                        m_fontSub,
                        std::to_string(entry.difficulties.size()) + " 个难度",
                        cardRect.x + cardRect.width - 0.010f, rowY + 0.043f, 0.0142f,
                        dim, sakura::core::TextAlign::Right);
                }
            }

            // 右侧滚动条（超出可见行数时显示）
            if (hasScrollbar)
            {
                const sakura::core::NormRect trackRect{
                    EDITOR_SCROLL_TRACK_X, EDITOR_SCROLL_TRACK_Y,
                    EDITOR_SCROLL_TRACK_W, EDITOR_SCROLL_TRACK_H
                };
                renderer.DrawRoundedRect(trackRect, EDITOR_SCROLL_TRACK_W * 0.5f, { 22, 28, 52, 185 }, true);

                const int maxScroll = std::max(1, totalCharts - EDITOR_VISIBLE_ROWS);
                const float thumbH  = std::max(
                    0.042f,
                    EDITOR_SCROLL_TRACK_H * static_cast<float>(EDITOR_VISIBLE_ROWS) / static_cast<float>(totalCharts));
                const float thumbY  = EDITOR_SCROLL_TRACK_Y +
                    (EDITOR_SCROLL_TRACK_H - thumbH) *
                    (static_cast<float>(m_editorScrollRow) / static_cast<float>(maxScroll));
                const bool scrollHover = m_draggingEditorScroll ||
                    (mx >= EDITOR_SCROLL_TRACK_X - 0.008f &&
                     mx <= EDITOR_SCROLL_TRACK_X + EDITOR_SCROLL_TRACK_W + 0.008f &&
                     my >= EDITOR_SCROLL_TRACK_Y && my <= EDITOR_SCROLL_TRACK_Y + EDITOR_SCROLL_TRACK_H);

                const sakura::core::Color thumbTop = scrollHover ? gold : pink;
                const sakura::core::Color thumbBot = scrollHover
                    ? pink
                    : sakura::core::Color{ 156, 128, 210, 225 };
                renderer.DrawRoundedGradientRect(
                    { EDITOR_SCROLL_TRACK_X, thumbY, EDITOR_SCROLL_TRACK_W, thumbH },
                    EDITOR_SCROLL_TRACK_W * 0.5f,
                    thumbTop, thumbTop, thumbBot, thumbBot,
                    8, true);
            }
        }

        // 选中谱面的难度切换栏
        renderer.DrawText(m_fontSub, "编辑难度", EDITOR_DIFF_LABEL_X, EDITOR_DIFF_Y + 0.007f, 0.0155f, dim);
        if (m_selectedChartIdx >= 0 && m_selectedChartIdx < totalCharts)
        {
            const auto& selEntry = m_customCharts[m_selectedChartIdx];
            const int diffCount  = static_cast<int>(selEntry.difficulties.size());
            const int pageStart  = (m_selectedEditorDiffIdx / 4) * 4;
            const int visDiffs   = std::min(4, diffCount - pageStart);
            const float slotW    = EDITOR_DIFF_W / static_cast<float>(std::max(1, visDiffs));

            for (int k = 0; k < visDiffs; ++k)
            {
                const int di = pageStart + k;
                const auto& diff = selEntry.difficulties[di];
                const sakura::core::NormRect pillRect{
                    EDITOR_DIFF_X0 + static_cast<float>(k) * slotW,
                    EDITOR_DIFF_Y,
                    slotW - 0.008f,
                    EDITOR_DIFF_H
                };
                const bool diffSel = (di == m_selectedEditorDiffIdx);
                const bool diffHov = (mx >= pillRect.x && mx <= pillRect.x + pillRect.width &&
                                      my >= pillRect.y && my <= pillRect.y + pillRect.height);
                sakura::ui::VisualStyle::DrawBadgePill(
                    renderer, pillRect,
                    diff.name + "  Lv." + FormatEditorLevel(diff.level),
                    m_fontSub, 0.0142f,
                    diffSel ? sakura::core::Color{ 96, 58, 94, 232 }
                            : (diffHov ? sakura::core::Color{ 44, 52, 86, 220 }
                                       : sakura::core::Color{ 24, 30, 56, 200 }),
                    diffSel ? gold : (diffHov ? pink : sakura::core::Color{ 166, 176, 214, 95 }),
                    diffSel ? gold : (diffHov ? sakura::core::Color::White : dim));
            }
        }
        else
        {
            renderer.DrawText(m_fontSub, "新建谱面后可添加并切换多个难度",
                EDITOR_DIFF_X0, EDITOR_DIFF_Y + 0.007f, 0.015f, dim);
        }

        if (m_btnEditorOpen)
        {
            m_btnEditorOpen->SetEnabled(!m_customCharts.empty());
            m_btnEditorOpen->Render(renderer);
        }
        if (m_btnEditorNew)    m_btnEditorNew->Render(renderer);
        if (m_btnEditorCancel) m_btnEditorCancel->Render(renderer);

        renderer.DrawText(
            m_fontSub,
            "左键选谱 · 双击直接打开 · 滚轮翻页   |   ↑↓ 选谱 · ←→ 切换难度 · Enter 打开 · Esc 关闭",
            0.50f, 0.805f, 0.0142f, dim, sakura::core::TextAlign::Center);
    }

    // ── 退出确认对话框 ────────────────────────────────────────────────────────
    if (m_showExitConfirm)
    {
        sakura::ui::VisualStyle::DrawScrim(renderer, 0.66f);
        sakura::ui::VisualStyle::DrawGlassCard(
            renderer, { 0.315f, 0.34f, 0.37f, 0.275f },
            { 28, 34, 62, 238 }, { 16, 20, 40, 246 },
            { 250, 216, 157, 190 }, { 246, 172, 200, 92 },
            0.018f, 0.62f);

        renderer.DrawText(m_fontSub, "EXIT SAKURA",
            0.50f, 0.368f, 0.015f, gold, sakura::core::TextAlign::Center);
        sakura::ui::VisualStyle::DrawGildedDivider(renderer, 0.36f, 0.64f, 0.398f, 0.72f);
        renderer.DrawText(m_fontSub, "确定要退出游戏吗？",
            0.50f, 0.422f, 0.031f,
            sakura::core::Color{ 248, 242, 248, 250 },
            sakura::core::TextAlign::Center);

        if (m_btnConfirmYes) m_btnConfirmYes->Render(renderer);
        if (m_btnConfirmNo)  m_btnConfirmNo ->Render(renderer);
    }

    const bool overlayBlocked = (m_topBar && m_topBar->IsDrawerOpen()) ||
                                m_showEditorMenu || m_showExitConfirm ||
                                sakura::ui::CommandPalette::Instance().IsOpen();
    if (!overlayBlocked)
    {
        auto& tip = sakura::ui::TooltipManager::Instance();
        tip.Request(kMenuTopTitleHintRect,
            "全局命令面板 · 快速跳转",
            "在任意大厅界面按下 Ctrl+K 唤出模糊搜索面板，秒跳场景、曲目或系统动作",
            "Ctrl+K", sakura::ui::IconId::Search);
        if (sakura::net::APIClient::GetInstance().GetPendingScoreCount() > 0)
        {
            tip.Request(kMenuTopPendingPillRect,
                "待同步离线记录",
                "点击立即后台补交本地离线成绩队列",
                {}, sakura::ui::IconId::Upload);
        }
        tip.Request(kMenuTopPingPillRect,
            "网络传输通道与延迟探针",
            "点击立即发起服务端 RTT 延迟测速；亦可按 Ctrl+K 唤出全局命令面板",
            "Ctrl+K", sakura::ui::IconId::OnlineDot);
        tip.Request(kMenuTopAccountPillRect,
            "在线账号与漫游档案",
            "管理漫游登录会话、查看玩家档案名片或手动触发云存档同步",
            {}, sakura::ui::IconId::Sparkle);

        static constexpr struct { const char* title; const char* detail; const char* badge; sakura::ui::IconId icon; } kBtnTips[BUTTON_COUNT] = {
            { "选歌大厅 · 开始旅程", "进入曲库挑选曲目、切换双区模组，或按 Ctrl+K 模糊搜索曲名直达", "Enter / Ctrl+K", sakura::ui::IconId::Play },
            { "互动新手引导", "分步体验左手 4K 落键 + 空格横梁与右手轨迹滑条双区玩法", "", sakura::ui::IconId::Sparkle },
            { "生涯统计与 B30 档案", "查看 Sakura Rating 构成、全曲游玩分布并导出 4K 生涯名片", "", sakura::ui::IconId::Trophy },
            { "樱华制谱工坊 Atelier", "打开现有谱面或新建作品，支持频谱波形对齐与可玩性诊断", "", sakura::ui::IconId::EditPen },
            { "系统偏好设置", "调节音符流速、48kHz 低延迟音频管线、4K 高分屏缩放与键位", "", sakura::ui::IconId::Settings },
            { "安全退出游戏", "保存当前本地配置与缓存状态后退出 Sakura-樱", "Esc", sakura::ui::IconId::Close }
        };
        for (int i = 0; i < BUTTON_COUNT; ++i)
        {
            const auto idx = static_cast<std::size_t>(i);
            if (!m_buttons[idx]) continue;
            sakura::core::NormRect br = m_buttons[idx]->GetBounds();
            br.x += m_anim.btnOffsetX[idx];
            if (br.x + br.width >= 0.0f)
                tip.Request(br, kBtnTips[idx].title, kBtnTips[idx].detail, kBtnTips[idx].badge, kBtnTips[idx].icon);
        }

        const float hubSlideOffset = (1.0f - m_anim.hubProgress) * 0.028f;
        auto reqHubTip = [&](const std::unique_ptr<sakura::ui::Button>& btn, bool visible,
                             std::string_view tTitle, std::string_view tDetail, sakura::ui::IconId icon)
        {
            if (!btn || !visible) return;
            sakura::core::NormRect r = btn->GetBounds();
            r.x += hubSlideOffset;
            tip.Request(r, tTitle, tDetail, {}, icon);
        };
        reqHubTip(m_btnHubSeason, !m_layout.seasonCard.IsEmpty(), "在线竞技场 · 赛季排位", "创建或加入实时 WebSocket 多人房间，冲击当季段位 SP 积分", sakura::ui::IconId::RivalSwords);
        reqHubTip(m_btnHubDaily,  !m_layout.dailyCard.IsEmpty(),  "今日挑战课题", "直达今日指定曲目与难度，完成后自动参与全球每日挑战榜", sakura::ui::IconId::Play);
        reqHubTip(m_btnHubMarket, !m_layout.marketCard.IsEmpty(), "在线谱面市场", "流式试听云端社区谱面，支持断点续传高速下载与一键更新", sakura::ui::IconId::Download);
        reqHubTip(m_btnHubDojo,   !m_layout.marketCard.IsEmpty(), "樱华道场 · 段位认定", "挑战多曲连续继承血槽考级课题，解锁专属段位称号徽章", sakura::ui::IconId::DanCrest);
        reqHubTip(m_btnHubB30,    !m_layout.b30Card.IsEmpty(),    "Best 30 战绩档案", "查看单曲最高 PP 明细、近期 R10 走势与段位认证记录", sakura::ui::IconId::Trophy);

        if (!m_layout.footerBar.IsEmpty())
        {
            tip.Request(ToNormRect(m_layout.footerBar),
                "键盘空间导航与命令面板",
                "Tab / 方向键移动焦点 · Enter / Space 激活 · 按 Ctrl+K 打开全局模糊搜索面板",
                "Ctrl+K", sakura::ui::IconId::Search);
        }
    }

    if (m_topBar)
        m_topBar->Render(renderer);

    if (!overlayBlocked && m_focusNav.IsKeyboardFocusVisible())
    {
        const int focusedId = m_focusNav.GetFocusedId();
        const float hubSlideOffset = (1.0f - m_anim.hubProgress) * 0.028f;
        sakura::core::NormRect focusRect{};
        float focusRadius = 0.012f;
        bool hasFocusRect = false;
        if (focusedId >= 0 && focusedId < BUTTON_COUNT && m_buttons[static_cast<std::size_t>(focusedId)])
        {
            focusRect = m_buttons[static_cast<std::size_t>(focusedId)]->GetBounds();
            focusRect.x += m_anim.btnOffsetX[static_cast<std::size_t>(focusedId)];
            hasFocusRect = (focusRect.x + focusRect.width >= 0.0f);
        }
        else if (focusedId == kFocusHubSeason && m_btnHubSeason) { focusRect = m_btnHubSeason->GetBounds(); focusRect.x += hubSlideOffset; focusRadius = 0.010f; hasFocusRect = true; }
        else if (focusedId == kFocusHubDaily  && m_btnHubDaily)  { focusRect = m_btnHubDaily->GetBounds();  focusRect.x += hubSlideOffset; focusRadius = 0.010f; hasFocusRect = true; }
        else if (focusedId == kFocusHubMarket && m_btnHubMarket) { focusRect = m_btnHubMarket->GetBounds(); focusRect.x += hubSlideOffset; focusRadius = 0.010f; hasFocusRect = true; }
        else if (focusedId == kFocusHubDojo   && m_btnHubDojo)   { focusRect = m_btnHubDojo->GetBounds();   focusRect.x += hubSlideOffset; focusRadius = 0.010f; hasFocusRect = true; }
        else if (focusedId == kFocusHubB30    && m_btnHubB30)    { focusRect = m_btnHubB30->GetBounds();    focusRect.x += hubSlideOffset; focusRadius = 0.010f; hasFocusRect = true; }
        else if (focusedId == kFocusTopPending) { focusRect = kMenuTopPendingPillRect; hasFocusRect = true; }
        else if (focusedId == kFocusTopPing)    { focusRect = kMenuTopPingPillRect;    hasFocusRect = true; }
        else if (focusedId == kFocusTopAccount) { focusRect = kMenuTopAccountPillRect; hasFocusRect = true; }

        if (hasFocusRect)
            sakura::ui::VisualStyle::DrawFocusRing(renderer, focusRect, focusRadius, m_glowPhase);
    }

    if (m_topBar)
        m_topBar->RenderDrawer(renderer);
}

// ── OnEvent ───────────────────────────────────────────────────────────────────

void SceneMenu::OnEvent(const SDL_Event& event)
{
    if (event.type == SDL_EVENT_WINDOW_RESIZED || event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
    {
        if (event.window.data1 > 0 && event.window.data2 > 0)
        {
            m_screenW = event.window.data1;
            m_screenH = event.window.data2;
            ApplyHubLayout();
        }
    }

    if (event.type == SDL_EVENT_MOUSE_MOTION)
        m_focusNav.OnPointerMoved();

    if (event.type == SDL_EVENT_MOUSE_MOTION || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
    {
        const auto [mx, my] = sakura::core::Input::GetMousePosition();
        m_mouseNormX        = std::clamp(mx, 0.0f, 1.0f);
        m_mouseNormY        = std::clamp(my, 0.0f, 1.0f);
    }

    if (sakura::ui::CommandPalette::Instance().IsOpen())
        return;

    // 鼠标点击全局特效
    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT)
    {
        const auto [mx, my] = sakura::core::Input::GetMousePosition();
        m_clickRings.push_back({ mx, my, 0.0f });
        auto cfg = sakura::effects::ParticlePresets::ClickSpark();
        m_particles.Emit(mx, my, 5, cfg);
    }

    if (m_topBar && m_topBar->HandleEvent(event))
        return;
    if (m_topBar && m_topBar->IsDrawerOpen())
        return;

    // 编辑器子菜单优先
    if (m_showEditorMenu)
    {
        const int totalCharts = static_cast<int>(m_customCharts.size());
        const auto [mx, my]   = sakura::core::Input::GetMousePosition();

        if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT)
        {
            m_draggingEditorScroll = false;
        }
        else if (event.type == SDL_EVENT_MOUSE_MOTION && m_draggingEditorScroll)
        {
            UpdateEditorScrollFromMouseY(my);
            return;
        }
        else if (event.type == SDL_EVENT_MOUSE_WHEEL && totalCharts > 0)
        {
            m_editorWheelAccum -= event.wheel.y;
            int steps = 0;
            while (m_editorWheelAccum >= 0.85f)  { ++steps; m_editorWheelAccum -= 1.0f; }
            while (m_editorWheelAccum <= -0.85f) { --steps; m_editorWheelAccum += 1.0f; }
            if (steps != 0)
                ScrollEditorListBy(steps);
            return;
        }
        else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT)
        {
            // 右侧滚动条点击/拖拽
            if (totalCharts > EDITOR_VISIBLE_ROWS &&
                mx >= EDITOR_SCROLL_TRACK_X - 0.008f &&
                mx <= EDITOR_SCROLL_TRACK_X + EDITOR_SCROLL_TRACK_W + 0.010f &&
                my >= EDITOR_LIST_RECT.y && my <= EDITOR_LIST_RECT.y + EDITOR_LIST_RECT.height)
            {
                m_draggingEditorScroll = true;
                UpdateEditorScrollFromMouseY(my);
                return;
            }

            // 谱面列表条目点击选中 / 双击直接进入编辑器
            const float rowMaxX = (totalCharts > EDITOR_VISIBLE_ROWS)
                ? (EDITOR_SCROLL_TRACK_X - 0.008f)
                : (EDITOR_LIST_RECT.x + EDITOR_LIST_RECT.width);
            if (totalCharts > 0 &&
                mx >= EDITOR_LIST_RECT.x && mx < rowMaxX &&
                my >= EDITOR_ROW_Y0 && my < EDITOR_ROW_Y0 + EDITOR_VISIBLE_ROWS * EDITOR_ROW_STRIDE)
            {
                const int slot = static_cast<int>((my - EDITOR_ROW_Y0) / EDITOR_ROW_STRIDE);
                const int idx  = m_editorScrollRow + slot;
                if (slot >= 0 && slot < EDITOR_VISIBLE_ROWS && idx >= 0 && idx < totalCharts)
                {
                    const bool wasSelected = (idx == m_selectedChartIdx);
                    sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
                    SelectEditorChart(idx, false);
                    if (wasSelected && event.button.clicks >= 2)
                        OpenEditorForChart(idx);
                    return;
                }
            }

            // 底部难度胶囊点击切换
            if (m_selectedChartIdx >= 0 && m_selectedChartIdx < totalCharts &&
                my >= EDITOR_DIFF_Y && my <= EDITOR_DIFF_Y + EDITOR_DIFF_H &&
                mx >= EDITOR_DIFF_X0 && mx <= EDITOR_DIFF_X0 + EDITOR_DIFF_W)
            {
                const auto& selEntry = m_customCharts[m_selectedChartIdx];
                const int diffCount  = static_cast<int>(selEntry.difficulties.size());
                const int pageStart  = (m_selectedEditorDiffIdx / 4) * 4;
                const int visDiffs   = std::min(4, diffCount - pageStart);
                const float slotW    = EDITOR_DIFF_W / static_cast<float>(std::max(1, visDiffs));
                const int k          = static_cast<int>((mx - EDITOR_DIFF_X0) / slotW);
                if (k >= 0 && k < visDiffs)
                {
                    const float pillX = EDITOR_DIFF_X0 + static_cast<float>(k) * slotW;
                    if (mx <= pillX + slotW - 0.008f)
                    {
                        m_selectedEditorDiffIdx = pageStart + k;
                        sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
                        return;
                    }
                }
            }
        }

        if (event.type == SDL_EVENT_KEY_DOWN &&
            event.key.scancode == SDL_SCANCODE_ESCAPE)
        {
            m_showEditorMenu       = false;
            m_draggingEditorScroll = false;
            return;
        }

        // 方向键与翻页键选择谱面及难度
        if (event.type == SDL_EVENT_KEY_DOWN && totalCharts > 0)
        {
            const int maxIdx = totalCharts - 1;
            if (event.key.scancode == SDL_SCANCODE_UP)
            {
                SelectEditorChart((m_selectedChartIdx <= 0) ? maxIdx : (m_selectedChartIdx - 1), true);
                return;
            }
            if (event.key.scancode == SDL_SCANCODE_DOWN)
            {
                SelectEditorChart((m_selectedChartIdx >= maxIdx) ? 0 : (m_selectedChartIdx + 1), true);
                return;
            }
            if (event.key.scancode == SDL_SCANCODE_PAGEUP)
            {
                SelectEditorChart(std::max(0, m_selectedChartIdx - EDITOR_VISIBLE_ROWS), true);
                return;
            }
            if (event.key.scancode == SDL_SCANCODE_PAGEDOWN)
            {
                SelectEditorChart(std::min(maxIdx, m_selectedChartIdx + EDITOR_VISIBLE_ROWS), true);
                return;
            }
            if (event.key.scancode == SDL_SCANCODE_HOME)
            {
                SelectEditorChart(0, true);
                return;
            }
            if (event.key.scancode == SDL_SCANCODE_END)
            {
                SelectEditorChart(maxIdx, true);
                return;
            }
            if ((event.key.scancode == SDL_SCANCODE_LEFT || event.key.scancode == SDL_SCANCODE_RIGHT) &&
                m_selectedChartIdx >= 0 && m_selectedChartIdx < totalCharts)
            {
                const int diffCount = static_cast<int>(m_customCharts[m_selectedChartIdx].difficulties.size());
                if (diffCount > 1)
                {
                    const int delta = (event.key.scancode == SDL_SCANCODE_LEFT) ? -1 : 1;
                    m_selectedEditorDiffIdx = (m_selectedEditorDiffIdx + diffCount + delta) % diffCount;
                }
                return;
            }
            if ((event.key.scancode == SDL_SCANCODE_RETURN ||
                 event.key.scancode == SDL_SCANCODE_KP_ENTER) &&
                m_selectedChartIdx >= 0)
            {
                OpenEditorForChart(m_selectedChartIdx);
                return;
            }
        }

        if (m_btnEditorOpen)   m_btnEditorOpen->HandleEvent(event);
        if (m_btnEditorNew)    m_btnEditorNew->HandleEvent(event);
        if (m_btnEditorCancel) m_btnEditorCancel->HandleEvent(event);
        return;
    }

    // 若退出确认框可见，事件只路由给确认框按钮
    if (m_showExitConfirm)
    {
        if (event.type == SDL_EVENT_KEY_DOWN &&
            event.key.scancode == SDL_SCANCODE_ESCAPE)
        {
            // ESC 取消退出确认框
            m_showExitConfirm = false;
            return;
        }
        if (m_btnConfirmYes) m_btnConfirmYes->HandleEvent(event);
        if (m_btnConfirmNo)  m_btnConfirmNo ->HandleEvent(event);
        return;
    }

    // 二维空间键盘焦点导航 (Tab / Shift+Tab / 方向键 / Enter / Space)
    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat)
    {
        const bool hasCtrlAlt = (event.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) != 0;
        if (!hasCtrlAlt)
        {
            if (event.key.scancode == SDL_SCANCODE_TAB)
            {
                SyncFocusNodes();
                if (m_focusNav.GetFocusedId() < 0)
                    m_focusNav.SetFocusedId(std::clamp(m_keyboardFocus, 0, BUTTON_COUNT - 1), true);
                const int prevId = m_focusNav.GetFocusedId();
                const bool reverse = (event.key.mod & SDL_KMOD_SHIFT) != 0;
                int nextId = m_focusNav.StepTab(reverse);
                if (nextId < 0)
                    nextId = 0;
                m_focusNav.SetFocusedId(nextId, true);
                if (nextId >= 0 && nextId < BUTTON_COUNT)
                    m_keyboardFocus = nextId;
                if (nextId != prevId)
                    sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonHover);
                return;
            }
            if (event.key.scancode == SDL_SCANCODE_UP ||
                event.key.scancode == SDL_SCANCODE_DOWN ||
                event.key.scancode == SDL_SCANCODE_LEFT ||
                event.key.scancode == SDL_SCANCODE_RIGHT)
            {
                sakura::ui::FocusDirection dir = sakura::ui::FocusDirection::Down;
                if (event.key.scancode == SDL_SCANCODE_UP)         dir = sakura::ui::FocusDirection::Up;
                else if (event.key.scancode == SDL_SCANCODE_LEFT)  dir = sakura::ui::FocusDirection::Left;
                else if (event.key.scancode == SDL_SCANCODE_RIGHT) dir = sakura::ui::FocusDirection::Right;

                SyncFocusNodes();
                if (m_focusNav.GetFocusedId() < 0)
                    m_focusNav.SetFocusedId(std::clamp(m_keyboardFocus, 0, BUTTON_COUNT - 1), true);
                const int prevId = m_focusNav.GetFocusedId();
                const int nextId = m_focusNav.StepDirection(dir);
                if (nextId >= 0)
                {
                    m_focusNav.SetFocusedId(nextId, true);
                    if (nextId < BUTTON_COUNT)
                        m_keyboardFocus = nextId;
                    if (nextId != prevId)
                        sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonHover);
                }
                return;
            }
            if (event.key.scancode == SDL_SCANCODE_RETURN ||
                event.key.scancode == SDL_SCANCODE_KP_ENTER ||
                event.key.scancode == SDL_SCANCODE_SPACE)
            {
                ActivateFocusedNode();
                return;
            }
        }
    }
    if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_ESCAPE)
    {
        m_showExitConfirm = true;
        return;
    }

    // Live Hub 交互按钮命中测试（同步进场滑入偏移）
    const float hubSlideX = (1.0f - m_anim.hubProgress) * 0.028f;
    auto dispatchHubBtn = [&](std::unique_ptr<sakura::ui::Button>& btn) -> bool
    {
        if (!btn) return false;
        const auto orig             = btn->GetBounds();
        sakura::core::NormRect anim = orig;
        anim.x += hubSlideX;
        btn->SetBounds(anim);
        const bool handled = btn->HandleEvent(event);
        btn->SetBounds(orig);
        return handled;
    };

    if (dispatchHubBtn(m_btnHubSeason)) return;
    if (dispatchHubBtn(m_btnHubDaily))  return;
    if (dispatchHubBtn(m_btnHubMarket)) return;
    if (dispatchHubBtn(m_btnHubDojo))   return;
    if (dispatchHubBtn(m_btnHubB30))    return;

    // Live Hub 子卡片整体点击直达
    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT)
    {
        const auto [mx, my] = sakura::core::Input::GetMousePosition();
        const float hitX    = mx - hubSlideX;
        if (m_layout.b30Card.Contains(hitX, my))
        {
            sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
            m_manager.SwitchScene(std::make_unique<SceneStats>(m_manager), TransitionType::SilkShutter, 0.42f);
            return;
        }
        if (m_layout.seasonCard.Contains(hitX, my))
        {
            sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
            m_manager.SwitchScene(std::make_unique<SceneArena>(m_manager), TransitionType::SakuraSweep, 0.42f);
            return;
        }
        if (m_layout.dailyCard.Contains(hitX, my))
        {
            sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
            LaunchDailyChallenge();
            return;
        }
    }

    // 分发给左侧 6 枚主导航按钮（带当前滑入偏移做命中测试）
    for (int i = 0; i < BUTTON_COUNT; ++i)
    {
        if (!m_buttons[i]) continue;
        const auto origBounds             = m_buttons[i]->GetBounds();
        sakura::core::NormRect animBounds = origBounds;
        animBounds.x += m_anim.btnOffsetX[i];
        m_buttons[i]->SetBounds(animBounds);
        const bool handled = m_buttons[i]->HandleEvent(event);
        m_buttons[i]->SetBounds(origBounds);
        if (handled) return;
    }
}

} // namespace sakura::scene
