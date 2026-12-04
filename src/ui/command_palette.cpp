// command_palette.cpp — Global Ctrl+K frosted glass command palette implementation (v4.6.0)

#include "ui/command_palette.h"

#include "audio/audio_manager.h"
#include "core/config.h"
#include "core/dpi_scale.h"
#include "core/input.h"
#include "core/layout.h"
#include "core/paths.h"
#include "core/resource_manager.h"
#include "core/theme.h"
#include "game/chart_loader.h"
#include "game/select_context.h"
#include "net/api_client.h"
#include "scene/scene_arena.h"
#include "scene/scene_calibration.h"
#include "scene/scene_course.h"
#include "scene/scene_editor.h"
#include "scene/scene_game.h"
#include "scene/scene_market.h"
#include "scene/scene_menu.h"
#include "scene/scene_pause.h"
#include "scene/scene_select.h"
#include "scene/scene_settings.h"
#include "scene/scene_splash.h"
#include "scene/scene_stats.h"
#include "scene/scene_tutorial.h"
#include "ui/toast.h"
#include "ui/tooltip.h"
#include "ui/visual_style.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sakura::ui
{

namespace
{
constexpr int   kMaxVisibleRows   = 8;
constexpr std::size_t kMaxQueryBytes = 128;

constexpr float kModalWidth       = 0.540f;
constexpr float kModalX           = (1.0f - kModalWidth) * 0.5f;
constexpr float kModalBaseY       = 0.102f;
constexpr float kModalPadX        = 0.018f;
constexpr float kSearchTopOffset  = 0.016f;
constexpr float kSearchHeight     = 0.054f;
constexpr float kDividerOffset    = 0.082f;
constexpr float kRowStartOffset   = 0.094f;
constexpr float kRowHeight        = 0.060f;
constexpr float kRowGap           = 0.006f;
constexpr float kRowStride        = kRowHeight + kRowGap;
constexpr float kFooterHeight     = 0.036f;
constexpr float kEmptyBodyHeight  = 0.108f;

bool IsBlockedScene(const sakura::scene::Scene* scene) noexcept
{
    if (scene == nullptr)
    {
        return false;
    }
    return dynamic_cast<const sakura::scene::SceneGame*>(scene) != nullptr ||
           dynamic_cast<const sakura::scene::SceneTutorial*>(scene) != nullptr ||
           dynamic_cast<const sakura::scene::SceneSplash*>(scene) != nullptr ||
           dynamic_cast<const sakura::scene::ScenePause*>(scene) != nullptr;
}

bool HasNonWhitespaceUtf8(std::string_view sv) noexcept
{
    for (char ch : sv)
    {
        const auto uc = static_cast<unsigned char>(ch);
        if (uc > 0x20u && uc != 0x7Fu)
        {
            return true;
        }
    }
    return false;
}

void EraseLastUtf8Codepoint(std::string& utf8) noexcept
{
    if (utf8.empty())
    {
        return;
    }
    std::size_t pos = utf8.size();
    do
    {
        --pos;
    } while (pos > 0 && (static_cast<unsigned char>(utf8[pos]) & 0xC0u) == 0x80u);
    utf8.erase(pos);
}

void AppendSanitizedUtf8(std::string& dst, const char* rawUtf8)
{
    if (rawUtf8 == nullptr || rawUtf8[0] == '\0' || dst.size() >= kMaxQueryBytes)
    {
        return;
    }

    std::string filtered;
    for (const char* p = rawUtf8; *p != '\0'; ++p)
    {
        const auto uc = static_cast<unsigned char>(*p);
        if (uc >= 0x20u && uc != 0x7Fu)
        {
            filtered.push_back(*p);
        }
    }
    if (filtered.empty())
    {
        return;
    }

    const std::size_t budget = kMaxQueryBytes - dst.size();
    std::size_t take = std::min(filtered.size(), budget);
    while (take < filtered.size() && take > 0 &&
           (static_cast<unsigned char>(filtered[take]) & 0xC0u) == 0x80u)
    {
        --take;
    }
    dst.append(filtered, 0, take);
}

constexpr float ComputeModalHeight(int visibleRows) noexcept
{
    if (visibleRows <= 0)
    {
        return kRowStartOffset + kEmptyBodyHeight + kFooterHeight;
    }
    const float listH = static_cast<float>(visibleRows) * kRowStride - kRowGap;
    return kRowStartOffset + listH + 0.012f + kFooterHeight;
}

constexpr sakura::core::NormRect ComputeModalRect(int visibleRows, float yOffset = 0.0f) noexcept
{
    return {
        kModalX,
        kModalBaseY + yOffset,
        kModalWidth,
        ComputeModalHeight(visibleRows)
    };
}

constexpr sakura::core::NormRect ComputeRowRect(int visRow, float yOffset = 0.0f, bool hasScrollbar = false) noexcept
{
    const float scrollReserve = hasScrollbar ? 0.010f : 0.0f;
    return {
        kModalX + kModalPadX,
        kModalBaseY + yOffset + kRowStartOffset + static_cast<float>(visRow) * kRowStride,
        kModalWidth - kModalPadX * 2.0f - scrollReserve,
        kRowHeight
    };
}

constexpr bool HitNormRect(sakura::core::NormRect r, float x, float y) noexcept
{
    return x >= r.x && x <= (r.x + r.width) && y >= r.y && y <= (r.y + r.height);
}

float EaseOutCubic(float t) noexcept
{
    const float clamped = std::clamp(t, 0.0f, 1.0f);
    const float inv     = 1.0f - clamped;
    return 1.0f - inv * inv * inv;
}

sakura::core::Color ScaleColorAlpha(sakura::core::Color c, float scale) noexcept
{
    const float a = std::clamp(static_cast<float>(c.a) * std::clamp(scale, 0.0f, 1.0f), 0.0f, 255.0f);
    c.a = static_cast<std::uint8_t>(std::lround(a));
    return c;
}

std::string FormatSongLevelBadge(const sakura::game::ChartInfo& chart)
{
    if (chart.difficulties.empty())
    {
        return "曲目";
    }
    float minLv = chart.difficulties.front().level;
    float maxLv = chart.difficulties.front().level;
    for (const auto& d : chart.difficulties)
    {
        minLv = std::min(minLv, d.level);
        maxLv = std::max(maxLv, d.level);
    }
    std::ostringstream oss;
    oss << "曲目 · Lv." << std::fixed << std::setprecision(1) << minLv;
    if (std::abs(maxLv - minLv) >= 0.05f)
    {
        oss << "-" << std::fixed << std::setprecision(1) << maxLv;
    }
    return oss.str();
}
} // namespace

CommandPalette& CommandPalette::Instance()
{
    static CommandPalette instance;
    return instance;
}

void CommandPalette::Open(sakura::scene::SceneManager& sceneMgr)
{
    m_open         = true;
    const bool reducedMotion = sakura::core::Config::GetInstance().Get<bool>("graphics.reduced_motion", false);
    m_openAnim     = reducedMotion ? 1.0f : 0.0f;
    m_query.clear();
    m_selectedRow  = 0;
    m_scrollOffset = 0;

    TooltipManager::Instance().ClearImmediate();
    RebuildCatalog(sceneMgr);
    RefreshFiltered();

    if (SDL_Window* win = SDL_GetKeyboardFocus())
    {
        SDL_StartTextInput(win);
    }
}

void CommandPalette::Close() noexcept
{
    if (!m_open)
    {
        return;
    }
    m_open         = false;
    m_openAnim     = 0.0f;
    m_query.clear();
    m_selectedRow  = 0;
    m_scrollOffset = 0;

    if (SDL_Window* win = SDL_GetKeyboardFocus())
    {
        SDL_StopTextInput(win);
    }
}

void CommandPalette::Toggle(sakura::scene::SceneManager& sceneMgr)
{
    if (m_open)
    {
        Close();
    }
    else if (!IsBlockedScene(sceneMgr.GetCurrentScene()))
    {
        Open(sceneMgr);
    }
}

void CommandPalette::Update(float dt) noexcept
{
    if (!m_open)
    {
        m_openAnim = 0.0f;
        return;
    }
    if (dt > 0.0f)
    {
        m_openAnim = std::min(1.0f, m_openAnim + dt * 7.5f);
    }
}

void CommandPalette::RebuildCatalog(sakura::scene::SceneManager& sceneMgr)
{
    m_catalog.clear();
    m_catalog.reserve(48);

    // ── 1. 场景直达跳转 (Scene Jumps) ─────────────────────────────────────────
    {
        PaletteCommandItem item;
        item.id       = "scene.menu";
        item.title    = "主菜单 · SceneMenu";
        item.subtitle = "返回樱华实时看板与主导航页";
        item.keywords = "SceneMenu menu home hub 主菜单 首页 实时看板 大厅";
        item.badge    = "场景";
        item.icon     = IconId::Home;
        item.action   = [&sceneMgr]()
        {
            sceneMgr.SwitchScene(
                std::make_unique<sakura::scene::SceneMenu>(sceneMgr),
                sakura::scene::TransitionType::SakuraSweep,
                0.40f);
        };
        m_catalog.push_back(std::move(item));
    }
    {
        PaletteCommandItem item;
        item.id       = "scene.select";
        item.title    = "选歌曲库 · SceneSelect";
        item.subtitle = "浏览本地与社区谱面、排行天梯与回放";
        item.keywords = "SceneSelect select song library play 选歌 曲库 开始游戏 歌曲";
        item.badge    = "场景";
        item.icon     = IconId::MusicNote;
        item.action   = [&sceneMgr]()
        {
            sceneMgr.SwitchScene(
                std::make_unique<sakura::scene::SceneSelect>(sceneMgr),
                sakura::scene::TransitionType::SakuraSweep,
                0.40f);
        };
        m_catalog.push_back(std::move(item));
    }
    {
        PaletteCommandItem item;
        item.id       = "scene.editor";
        item.title    = "谱面编辑器 · SceneEditor";
        item.subtitle = "打开双区时间轴制谱工坊与可玩性诊断";
        item.keywords = "SceneEditor editor atelier mapper chart 谱面编辑器 制谱 作谱 工坊";
        item.badge    = "场景";
        item.icon     = IconId::EditPen;
        item.action   = [&sceneMgr]()
        {
            sceneMgr.SwitchScene(
                std::make_unique<sakura::scene::SceneEditor>(sceneMgr),
                sakura::scene::TransitionType::SilkShutter,
                0.40f);
        };
        m_catalog.push_back(std::move(item));
    }
    {
        PaletteCommandItem item;
        item.id       = "scene.arena";
        item.title    = "在线竞技场 · SceneArena";
        item.subtitle = "参与赛季排位赛与多人实时房间对战";
        item.keywords = "SceneArena arena multiplayer room season pvp 在线竞技场 多人对战 房间 排位";
        item.badge    = "场景";
        item.icon     = IconId::RivalSwords;
        item.action   = [&sceneMgr]()
        {
            sceneMgr.SwitchScene(
                std::make_unique<sakura::scene::SceneArena>(sceneMgr),
                sakura::scene::TransitionType::SakuraSweep,
                0.40f);
        };
        m_catalog.push_back(std::move(item));
    }
    {
        PaletteCommandItem item;
        item.id       = "scene.market";
        item.title    = "谱面市场 · SceneMarket";
        item.subtitle = "搜索、试听与一键下载在线社区谱面";
        item.keywords = "SceneMarket market store download online 谱面市场 在线下载 商店 社区";
        item.badge    = "场景";
        item.icon     = IconId::Download;
        item.action   = [&sceneMgr]()
        {
            sceneMgr.SwitchScene(
                std::make_unique<sakura::scene::SceneMarket>(sceneMgr),
                sakura::scene::TransitionType::SakuraSweep,
                0.40f);
        };
        m_catalog.push_back(std::move(item));
    }
    {
        PaletteCommandItem item;
        item.id       = "scene.course";
        item.title    = "段位道场 · SceneCourse";
        item.subtitle = "挑战连续曲目段位认定考核";
        item.keywords = "SceneCourse course dan dojo 段位道场 樱华道场 段位认定 考核";
        item.badge    = "场景";
        item.icon     = IconId::DanCrest;
        item.action   = [&sceneMgr]()
        {
            sceneMgr.SwitchScene(
                std::make_unique<sakura::scene::SceneCourse>(sceneMgr),
                sakura::scene::TransitionType::SakuraSweep,
                0.40f);
        };
        m_catalog.push_back(std::move(item));
    }
    {
        PaletteCommandItem item;
        item.id       = "scene.stats";
        item.title    = "战绩档案 · SceneStats";
        item.subtitle = "查看个人 Best 30、成就进度与全服天梯";
        item.keywords = "SceneStats stats profile b30 rating achievement 战绩档案 统计 成就 生涯 天梯";
        item.badge    = "场景";
        item.icon     = IconId::Trophy;
        item.action   = [&sceneMgr]()
        {
            sceneMgr.SwitchScene(
                std::make_unique<sakura::scene::SceneStats>(sceneMgr),
                sakura::scene::TransitionType::SilkShutter,
                0.40f);
        };
        m_catalog.push_back(std::move(item));
    }
    {
        PaletteCommandItem item;
        item.id       = "scene.settings";
        item.title    = "系统设置 · SceneSettings";
        item.subtitle = "调整游玩、声音、操作、显示与视觉参数";
        item.keywords = "SceneSettings settings config options preferences 系统设置 配置 选项";
        item.badge    = "场景";
        item.icon     = IconId::Settings;
        item.action   = [&sceneMgr]()
        {
            sceneMgr.SwitchScene(
                std::make_unique<sakura::scene::SceneSettings>(sceneMgr),
                sakura::scene::TransitionType::SilkShutter,
                0.40f);
        };
        m_catalog.push_back(std::move(item));
    }
    {
        PaletteCommandItem item;
        item.id       = "scene.calibration";
        item.title    = "延迟校准 · SceneCalibration";
        item.subtitle = "跟随节拍脉冲测量并校准音画全局偏移";
        item.keywords = "SceneCalibration calibration offset latency sync 延迟校准 音频校准 对拍 偏移";
        item.badge    = "场景";
        item.icon     = IconId::Volume;
        item.action   = [&sceneMgr]()
        {
            sceneMgr.SwitchScene(
                std::make_unique<sakura::scene::SceneCalibration>(sceneMgr),
                sakura::scene::TransitionType::SilkShutter,
                0.40f);
        };
        m_catalog.push_back(std::move(item));
    }

    // ── 2. 快捷操作 (Quick Actions) ───────────────────────────────────────────
    {
        PaletteCommandItem item;
        item.id       = "action.toggle_window_mode";
        item.title    = "切换窗口/无边框模式";
        item.subtitle = "在窗口模式与无边框桌面全屏之间立即切换";
        item.keywords = "window borderless fullscreen display mode f11 切换窗口 无边框模式 全屏 显示";
        item.badge    = "快捷操作";
        item.icon     = IconId::Display;
        item.action   = []()
        {
            auto& cfg = sakura::core::Config::GetInstance();
            const std::string curMode = cfg.Get<std::string>(sakura::core::ConfigKeys::kWindowMode, "windowed");
            const bool curFullscreen  = cfg.Get<bool>(sakura::core::ConfigKeys::kFullscreen, false);
            const bool isCurrentlyFullscreen = curFullscreen || curMode == "borderless" ||
                                               curMode == "borderless_desktop" || curMode == "fullscreen" ||
                                               curMode == "exclusive" || curMode == "exclusive_fullscreen";
            if (isCurrentlyFullscreen)
            {
                cfg.Set(sakura::core::ConfigKeys::kWindowMode, std::string("windowed"));
                cfg.Set(sakura::core::ConfigKeys::kFullscreen, false);
                cfg.Save();
                ToastManager::Instance().Show("已切换至窗口模式", ToastType::Info, 2.2f);
            }
            else
            {
                cfg.Set(sakura::core::ConfigKeys::kWindowMode, std::string("borderless"));
                cfg.Set(sakura::core::ConfigKeys::kFullscreen, true);
                cfg.Save();
                ToastManager::Instance().Show("已切换至无边框全屏模式", ToastType::Info, 2.2f);
            }
        };
        m_catalog.push_back(std::move(item));
    }
    {
        PaletteCommandItem item;
        item.id       = "action.open_settings";
        item.title    = "打开设置中心";
        item.subtitle = "前往全局设置面板配置音频、画面与输入绑定";
        item.keywords = "open settings center preferences config 打开设置中心 系统设置 选项";
        item.badge    = "快捷操作";
        item.icon     = IconId::Settings;
        item.action   = [&sceneMgr]()
        {
            sceneMgr.SwitchScene(
                std::make_unique<sakura::scene::SceneSettings>(sceneMgr),
                sakura::scene::TransitionType::SilkShutter,
                0.40f);
        };
        m_catalog.push_back(std::move(item));
    }
    {
        PaletteCommandItem item;
        item.id       = "action.refresh_online";
        item.title    = "刷新在线连接状态";
        item.subtitle = "重新探测 WebSocket/HTTP 延迟并刷新云端会话状态";
        item.keywords = "refresh online connection ping websocket network reconnect 刷新在线连接状态 重连 网络 延迟";
        item.badge    = "快捷操作";
        item.icon     = IconId::SyncSpin;
        item.action   = []()
        {
            auto& api = sakura::net::APIClient::GetInstance();
            if (api.IsAuthenticated())
            {
                api.EnsureWebSocketConnectedAsync();
                api.BootstrapSessionAsync(
                    sakura::core::Config::GetInstance().Get<bool>("online.auto_cloud_sync", true),
                    [](sakura::net::BootstrapSessionResult res)
                    {
                        if (res.ok)
                        {
                            ToastManager::Instance().Show("在线连接状态已同步刷新", ToastType::Success, 2.5f);
                        }
                        else
                        {
                            ToastManager::Instance().Show("当前处于离线状态，已保留本地会话", ToastType::Warning, 2.6f);
                        }
                    });
            }
            api.TriggerLatencyProbeAsync();
            ToastManager::Instance().Show("正在刷新在线连接与延迟探测...", ToastType::Info, 2.0f);
        };
        m_catalog.push_back(std::move(item));
    }

    // ── 3. 本地曲库检索直达 (Indexed Local Songs via ChartLoader) ─────────────
    sakura::game::ChartLoader loader;
    std::vector<sakura::game::ChartInfo> charts;
    std::error_code ec;
    if (std::filesystem::exists("resources/charts", ec) && !ec)
    {
        charts = loader.ScanCharts("resources/charts");
    }
    ec.clear();
    const std::string userChartsDir = sakura::core::Paths::User("charts");
    if (!userChartsDir.empty() && userChartsDir != "resources/charts" &&
        std::filesystem::exists(userChartsDir, ec) && !ec)
    {
        auto customCharts = loader.ScanCharts(userChartsDir);
        for (auto& custom : customCharts)
        {
            auto existing = std::find_if(charts.begin(), charts.end(),
                [&custom](const sakura::game::ChartInfo& other)
                {
                    return other.id == custom.id;
                });
            if (existing == charts.end())
            {
                charts.push_back(std::move(custom));
            }
            else
            {
                *existing = std::move(custom);
            }
        }
    }

    for (const auto& chart : charts)
    {
        if (chart.id.empty() && chart.title.empty())
        {
            continue;
        }

        const std::string displayTitle = chart.title.empty() ? chart.id : chart.title;
        std::ostringstream subOss;
        subOss << (chart.artist.empty() ? "Unknown Artist" : chart.artist);
        if (!chart.charter.empty())
        {
            subOss << "  ·  谱师 " << chart.charter;
        }
        subOss << "  ·  " << static_cast<int>(std::lround(chart.bpm)) << " BPM";

        std::string kw = chart.id + " " + displayTitle + " " + chart.artist + " " + chart.charter + " song chart 曲目 选歌";
        for (const auto& tag : chart.tags)
        {
            kw += " ";
            kw += tag;
        }
        for (const auto& diff : chart.difficulties)
        {
            kw += " ";
            kw += diff.name;
        }

        std::string targetChartId   = chart.id;
        std::string targetSongTitle = displayTitle;

        PaletteCommandItem item;
        item.id       = "song." + chart.id;
        item.title    = displayTitle;
        item.subtitle = subOss.str();
        item.keywords = std::move(kw);
        item.badge    = FormatSongLevelBadge(chart);
        item.icon     = IconId::MusicNote;
        item.action   = [&sceneMgr, chartId = std::move(targetChartId), songTitle = std::move(targetSongTitle)]()
        {
            auto& cfg = sakura::core::Config::GetInstance();
            sakura::game::SelectMemoryState mem = sakura::game::SelectContextManager::Load(cfg);
            mem.chartId          = chartId;
            mem.difficultyIndex  = 0;
            mem.difficultyName.clear();
            mem.collectionFilter = 0;
            mem.minLevel         = 1.0f;
            mem.maxLevel         = 15.0f;
            mem.lampFilter       = sakura::game::SelectLampFilter::All;
            sakura::game::SelectContextManager::Save(cfg, mem, false);

            if (auto* currentSelect = dynamic_cast<sakura::scene::SceneSelect*>(sceneMgr.GetCurrentScene()))
            {
                if (currentSelect->SelectChart(chartId, 0))
                {
                    ToastManager::Instance().Show("已定位曲目：「" + songTitle + "」", ToastType::Info, 2.0f);
                    return;
                }
            }

            sceneMgr.SwitchScene(
                std::make_unique<sakura::scene::SceneSelect>(sceneMgr),
                sakura::scene::TransitionType::SakuraSweep,
                0.40f);
        };
        m_catalog.push_back(std::move(item));
    }
}

void CommandPalette::RefreshFiltered() noexcept
{
    try
    {
        m_filteredIndices.clear();
        const int total = static_cast<int>(m_catalog.size());
        if (total <= 0)
        {
            m_selectedRow  = 0;
            m_scrollOffset = 0;
            return;
        }

        if (!HasNonWhitespaceUtf8(m_query))
        {
            m_filteredIndices.reserve(static_cast<std::size_t>(total));
            for (int i = 0; i < total; ++i)
            {
                m_filteredIndices.push_back(i);
            }
        }
        else
        {
            struct ScoredEntry
            {
                int index = 0;
                int score = 0;
            };
            std::vector<ScoredEntry> scored;
            scored.reserve(static_cast<std::size_t>(total));

            for (int i = 0; i < total; ++i)
            {
                const auto& item = m_catalog[static_cast<std::size_t>(i)];
                int matchScore   = ScoreCommandMatch(m_query, item.title, item.keywords);
                if (matchScore <= 0 && !item.subtitle.empty())
                {
                    matchScore = ScoreCommandMatch(m_query, item.subtitle, {});
                }
                if (matchScore > 0)
                {
                    scored.push_back({ i, matchScore });
                }
            }

            std::stable_sort(scored.begin(), scored.end(),
                [](const ScoredEntry& a, const ScoredEntry& b) noexcept
                {
                    return a.score > b.score;
                });

            m_filteredIndices.reserve(scored.size());
            for (const auto& entry : scored)
            {
                m_filteredIndices.push_back(entry.index);
            }
        }

        if (m_filteredIndices.empty())
        {
            m_selectedRow  = 0;
            m_scrollOffset = 0;
        }
        else
        {
            const int filteredCount = static_cast<int>(m_filteredIndices.size());
            m_selectedRow = std::clamp(m_selectedRow, 0, filteredCount - 1);
            const int maxScroll = std::max(0, filteredCount - kMaxVisibleRows);
            m_scrollOffset = std::clamp(m_scrollOffset, 0, maxScroll);
            if (m_selectedRow < m_scrollOffset)
            {
                m_scrollOffset = m_selectedRow;
            }
            else if (m_selectedRow >= m_scrollOffset + kMaxVisibleRows)
            {
                m_scrollOffset = m_selectedRow - kMaxVisibleRows + 1;
            }
        }
    }
    catch (...)
    {
    }
}

void CommandPalette::ExecuteSelected() noexcept
{
    if (m_filteredIndices.empty())
    {
        Close();
        return;
    }

    const int filteredCount = static_cast<int>(m_filteredIndices.size());
    const int row           = std::clamp(m_selectedRow, 0, filteredCount - 1);
    const int catalogIdx    = m_filteredIndices[static_cast<std::size_t>(row)];

    std::function<void()> chosenAction;
    if (catalogIdx >= 0 && catalogIdx < static_cast<int>(m_catalog.size()))
    {
        chosenAction = m_catalog[static_cast<std::size_t>(catalogIdx)].action;
    }

    Close();

    try
    {
        sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
        if (chosenAction)
        {
            chosenAction();
        }
    }
    catch (...)
    {
    }
}

bool CommandPalette::HandleEvent(const SDL_Event& event, sakura::scene::SceneManager& sceneMgr)
{
    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat)
    {
        const bool ctrlHeld = (event.key.mod & SDL_KMOD_CTRL) != 0;
        const bool isToggleHotkey =
            (event.key.scancode == SDL_SCANCODE_K && ctrlHeld) ||
            (event.key.scancode == SDL_SCANCODE_F1);

        if (isToggleHotkey)
        {
            if (m_open)
            {
                Close();
                sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::DrawerSlide);
                return true;
            }
            if (IsBlockedScene(sceneMgr.GetCurrentScene()))
            {
                return false;
            }
            Open(sceneMgr);
            sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::DrawerSlide);
            return true;
        }
    }

    if (!m_open)
    {
        return false;
    }

    if (IsBlockedScene(sceneMgr.GetCurrentScene()))
    {
        Close();
        return false;
    }

    const int totalFiltered = static_cast<int>(m_filteredIndices.size());
    const int visibleRows   = std::min(kMaxVisibleRows, std::max(0, totalFiltered - m_scrollOffset));
    const bool hasScrollbar = totalFiltered > kMaxVisibleRows;
    const auto modalRect    = ComputeModalRect(visibleRows);

    auto syncScrollWindow = [this, totalFiltered]() noexcept
    {
        if (totalFiltered <= 0)
        {
            m_selectedRow  = 0;
            m_scrollOffset = 0;
            return;
        }
        m_selectedRow = std::clamp(m_selectedRow, 0, totalFiltered - 1);
        const int maxScroll = std::max(0, totalFiltered - kMaxVisibleRows);
        m_scrollOffset = std::clamp(m_scrollOffset, 0, maxScroll);
        if (m_selectedRow < m_scrollOffset)
        {
            m_scrollOffset = m_selectedRow;
        }
        else if (m_selectedRow >= m_scrollOffset + kMaxVisibleRows)
        {
            m_scrollOffset = m_selectedRow - kMaxVisibleRows + 1;
        }
    };

    switch (event.type)
    {
    case SDL_EVENT_KEY_DOWN:
    {
        const bool ctrlHeld  = (event.key.mod & SDL_KMOD_CTRL) != 0;
        const bool shiftHeld = (event.key.mod & SDL_KMOD_SHIFT) != 0;
        switch (event.key.scancode)
        {
        case SDL_SCANCODE_ESCAPE:
            Close();
            sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::DrawerSlide);
            return true;

        case SDL_SCANCODE_UP:
            if (totalFiltered > 0)
            {
                m_selectedRow = (m_selectedRow - 1 + totalFiltered) % totalFiltered;
                syncScrollWindow();
                sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonHover);
            }
            return true;

        case SDL_SCANCODE_DOWN:
            if (totalFiltered > 0)
            {
                m_selectedRow = (m_selectedRow + 1) % totalFiltered;
                syncScrollWindow();
                sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonHover);
            }
            return true;

        case SDL_SCANCODE_TAB:
            if (totalFiltered > 0)
            {
                const int delta = shiftHeld ? -1 : 1;
                m_selectedRow = (m_selectedRow + delta + totalFiltered) % totalFiltered;
                syncScrollWindow();
                sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonHover);
            }
            return true;

        case SDL_SCANCODE_PAGEUP:
            if (totalFiltered > 0)
            {
                m_selectedRow = std::max(0, m_selectedRow - kMaxVisibleRows);
                syncScrollWindow();
            }
            return true;

        case SDL_SCANCODE_PAGEDOWN:
            if (totalFiltered > 0)
            {
                m_selectedRow = std::min(totalFiltered - 1, m_selectedRow + kMaxVisibleRows);
                syncScrollWindow();
            }
            return true;

        case SDL_SCANCODE_HOME:
            if (totalFiltered > 0)
            {
                m_selectedRow = 0;
                syncScrollWindow();
            }
            return true;

        case SDL_SCANCODE_END:
            if (totalFiltered > 0)
            {
                m_selectedRow = totalFiltered - 1;
                syncScrollWindow();
            }
            return true;

        case SDL_SCANCODE_BACKSPACE:
            if (!m_query.empty())
            {
                if (ctrlHeld)
                {
                    m_query.clear();
                }
                else
                {
                    EraseLastUtf8Codepoint(m_query);
                }
                m_selectedRow  = 0;
                m_scrollOffset = 0;
                RefreshFiltered();
            }
            return true;

        case SDL_SCANCODE_V:
            if (ctrlHeld && SDL_HasClipboardText())
            {
                if (char* clip = SDL_GetClipboardText())
                {
                    AppendSanitizedUtf8(m_query, clip);
                    SDL_free(clip);
                    m_selectedRow  = 0;
                    m_scrollOffset = 0;
                    RefreshFiltered();
                }
            }
            return true;

        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER:
            ExecuteSelected();
            return true;

        default:
            return true;
        }
    }

    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_TEXT_EDITING:
        return true;

    case SDL_EVENT_TEXT_INPUT:
        if (event.text.text != nullptr && event.text.text[0] != '\0')
        {
            const std::size_t prevLen = m_query.size();
            AppendSanitizedUtf8(m_query, event.text.text);
            if (m_query.size() != prevLen)
            {
                m_selectedRow  = 0;
                m_scrollOffset = 0;
                RefreshFiltered();
            }
        }
        return true;

    case SDL_EVENT_MOUSE_WHEEL:
        if (totalFiltered > 0 && event.wheel.y != 0.0f)
        {
            const int delta = (event.wheel.y > 0.0f) ? -1 : 1;
            const int next  = std::clamp(m_selectedRow + delta, 0, totalFiltered - 1);
            if (next != m_selectedRow)
            {
                m_selectedRow = next;
                syncScrollWindow();
                sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonHover);
            }
        }
        return true;

    case SDL_EVENT_MOUSE_MOTION:
    {
        const auto pt = sakura::core::LogicalEventToNorm(
            event.motion.x, event.motion.y, sakura::core::Input::GetDpiMetrics());
        for (int vis = 0; vis < visibleRows; ++vis)
        {
            if (HitNormRect(ComputeRowRect(vis, 0.0f, hasScrollbar), pt.x, pt.y))
            {
                const int targetIdx = m_scrollOffset + vis;
                if (targetIdx >= 0 && targetIdx < totalFiltered && m_selectedRow != targetIdx)
                {
                    m_selectedRow = targetIdx;
                }
                break;
            }
        }
        return true;
    }

    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    {
        const auto pt = sakura::core::LogicalEventToNorm(
            event.button.x, event.button.y, sakura::core::Input::GetDpiMetrics());
        if (event.button.button == SDL_BUTTON_LEFT)
        {
            for (int vis = 0; vis < visibleRows; ++vis)
            {
                if (HitNormRect(ComputeRowRect(vis, 0.0f, hasScrollbar), pt.x, pt.y))
                {
                    m_selectedRow = m_scrollOffset + vis;
                    ExecuteSelected();
                    return true;
                }
            }
            if (!HitNormRect(modalRect, pt.x, pt.y))
            {
                Close();
                sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::DrawerSlide);
                return true;
            }
        }
        else if (event.button.button == SDL_BUTTON_RIGHT && !HitNormRect(modalRect, pt.x, pt.y))
        {
            Close();
            sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::DrawerSlide);
            return true;
        }
        return true;
    }

    case SDL_EVENT_MOUSE_BUTTON_UP:
        return true;

    default:
        return false;
    }
}

void CommandPalette::Render(sakura::core::Renderer& renderer)
{
    if (!m_open)
    {
        return;
    }

    const auto font = sakura::core::ResourceManager::GetInstance().GetDefaultFontHandle();
    const bool reducedMotion = sakura::core::Config::GetInstance().Get<bool>("graphics.reduced_motion", false);
    const float anim         = reducedMotion ? 1.0f : EaseOutCubic(m_openAnim > 0.0f ? m_openAnim : 1.0f);
    const float yOffset      = reducedMotion ? 0.0f : (1.0f - anim) * -0.016f;

    const int totalFiltered = static_cast<int>(m_filteredIndices.size());
    const int maxScroll     = std::max(0, totalFiltered - kMaxVisibleRows);
    const int scrollBase    = std::clamp(m_scrollOffset, 0, maxScroll);
    const int visibleRows   = std::min(kMaxVisibleRows, std::max(0, totalFiltered - scrollBase));
    const bool hasScrollbar = totalFiltered > kMaxVisibleRows;

    // 1. 全屏暗化遮罩
    VisualStyle::DrawScrim(renderer, 0.60f * anim);

    // 2. 顶部居中月夜琉璃主模态卡片
    const auto modalRect = ComputeModalRect(visibleRows, yOffset);
    VisualStyle::DrawGlassCard(
        renderer,
        modalRect,
        ScaleColorAlpha({ 18, 22, 42, 242 }, anim),
        ScaleColorAlpha({ 11, 14, 28, 248 }, anim),
        ScaleColorAlpha({ 250, 216, 157, 196 }, anim),
        ScaleColorAlpha({ 246, 178, 206, 98 }, anim),
        0.016f,
        0.52f * anim);

    // 顶部鎏金流光细线
    const float gleamInset = 0.016f;
    const float gleamHalfW = std::max(0.0f, (modalRect.width - gleamInset * 2.0f) * 0.5f);
    if (gleamHalfW > 0.004f)
    {
        const auto gleamEdge = sakura::core::Color{ 250, 216, 157, 0 };
        const auto gleamMid  = ScaleColorAlpha({ 250, 216, 157, 210 }, anim);
        const float gleamY   = modalRect.y + 0.0022f;
        const float midX     = modalRect.x + modalRect.width * 0.5f;
        renderer.DrawGradientRect({ modalRect.x + gleamInset, gleamY, gleamHalfW, 0.0026f },
                                  gleamEdge, gleamMid, gleamEdge, gleamMid);
        renderer.DrawGradientRect({ midX, gleamY, gleamHalfW, 0.0026f },
                                  gleamMid, gleamEdge, gleamMid, gleamEdge);
    }

    // 3. 搜索凹槽输入框 + Search 图标 + 查询文本 + 计数胶囊
    const sakura::core::NormRect searchBox{
        modalRect.x + kModalPadX,
        modalRect.y + kSearchTopOffset,
        modalRect.width - kModalPadX * 2.0f,
        kSearchHeight
    };
    renderer.DrawRoundedGradientRect(
        searchBox, 0.012f,
        ScaleColorAlpha({ 10, 13, 26, 232 }, anim),
        ScaleColorAlpha({ 12, 16, 30, 232 }, anim),
        ScaleColorAlpha({ 14, 18, 34, 238 }, anim),
        ScaleColorAlpha({ 14, 18, 34, 238 }, anim),
        12, true);
    renderer.DrawRoundedRectOutlineGradient(
        searchBox, 0.012f,
        ScaleColorAlpha({ 246, 178, 206, 195 }, anim),
        ScaleColorAlpha({ 250, 216, 157, 110 }, anim),
        0.0014f, 12);

    const auto searchIconSq = UIIcon::ComputeSquareDestRect(renderer, searchBox, 0.50f);
    const sakura::core::NormRect searchIconSlot{
        searchBox.x + 0.012f,
        searchIconSq.y,
        searchIconSq.width,
        searchIconSq.height
    };
    UIIcon::Draw(
        renderer,
        IconId::Search,
        searchIconSlot,
        ScaleColorAlpha({ 250, 216, 157, 245 }, anim),
        1.0f);

    const float fontScale  = sakura::core::Layout::ShortSideRatio(renderer) * sakura::core::Layout::UiScale();
    const float queryFont  = 0.0205f * fontScale;
    const float titleFont  = 0.0185f * fontScale;
    const float subFont    = 0.0135f * fontScale;
    const float badgeFont  = 0.0126f * fontScale;
    const float footerFont = 0.0128f * fontScale;

    const sakura::core::NormRect countPill{
        searchBox.x + searchBox.width - 0.074f,
        searchBox.y + (searchBox.height - 0.030f) * 0.5f,
        0.062f,
        0.030f
    };
    VisualStyle::DrawBadgePill(
        renderer,
        countPill,
        std::to_string(totalFiltered) + " 项",
        font,
        badgeFont,
        ScaleColorAlpha({ 36, 28, 58, 220 }, anim),
        ScaleColorAlpha({ 246, 178, 206, 150 }, anim),
        ScaleColorAlpha({ 248, 236, 244, 240 }, anim));

    if (font != sakura::core::INVALID_HANDLE)
    {
        const float queryX    = searchIconSlot.x + searchIconSlot.width + 0.010f;
        const float queryMaxW = std::max(0.04f, countPill.x - queryX - 0.012f);
        const float lineH     = renderer.MeasureText(font, "Ag", queryFont).height;
        const float queryY    = searchBox.y + (searchBox.height - lineH) * 0.5f;

        if (m_query.empty())
        {
            VisualStyle::DrawTextEllipsis(
                renderer,
                font,
                "搜索场景、快捷操作或本地曲目 (输入关键字筛选)...",
                queryX,
                queryY,
                queryFont * 0.92f,
                queryMaxW,
                ScaleColorAlpha({ 156, 166, 196, 195 }, anim));
        }
        else
        {
            VisualStyle::DrawTextEllipsis(
                renderer,
                font,
                m_query,
                queryX,
                queryY,
                queryFont,
                queryMaxW,
                ScaleColorAlpha({ 250, 246, 252, 255 }, anim));
        }

        const bool caretOn = ((SDL_GetTicksNS() / 500000000ULL) % 2ULL) == 0ULL;
        if (caretOn)
        {
            const float textW  = m_query.empty()
                ? 0.0f
                : std::min(queryMaxW, renderer.MeasureTextWidth(font, m_query, queryFont));
            const float caretX = queryX + textW + 0.002f;
            renderer.DrawLine(
                caretX,
                searchBox.y + searchBox.height * 0.22f,
                caretX,
                searchBox.y + searchBox.height * 0.78f,
                ScaleColorAlpha({ 250, 216, 157, 235 }, anim),
                0.0018f);
        }
    }

    VisualStyle::DrawGildedDivider(
        renderer,
        modalRect.x + kModalPadX,
        modalRect.x + modalRect.width - kModalPadX,
        modalRect.y + kDividerOffset,
        0.58f * anim);

    // 4. 结果列表（最多渲染 8 行：UIIcon + Title + Subtitle + Badge）
    if (visibleRows <= 0)
    {
        if (font != sakura::core::INVALID_HANDLE)
        {
            const float emptyCenterY = modalRect.y + kRowStartOffset + kEmptyBodyHeight * 0.42f;
            renderer.DrawText(
                font,
                "未找到匹配的命令、场景或曲目",
                modalRect.x + modalRect.width * 0.5f,
                emptyCenterY,
                titleFont,
                ScaleColorAlpha({ 186, 194, 220, 220 }, anim),
                sakura::core::TextAlign::Center);
        }
    }
    else
    {
        for (int vis = 0; vis < visibleRows; ++vis)
        {
            const int filteredPos = scrollBase + vis;
            const int catalogIdx  = m_filteredIndices[static_cast<std::size_t>(filteredPos)];
            if (catalogIdx < 0 || catalogIdx >= static_cast<int>(m_catalog.size()))
            {
                continue;
            }
            const auto& item      = m_catalog[static_cast<std::size_t>(catalogIdx)];
            const bool isSelected = (filteredPos == m_selectedRow);
            const auto rowRect    = ComputeRowRect(vis, yOffset, hasScrollbar);

            if (isSelected)
            {
                renderer.DrawRoundedGradientRect(
                    rowRect, 0.011f,
                    ScaleColorAlpha({ 64, 42, 88, 236 }, anim),
                    ScaleColorAlpha({ 46, 34, 72, 236 }, anim),
                    ScaleColorAlpha({ 42, 30, 66, 228 }, anim),
                    ScaleColorAlpha({ 30, 24, 52, 228 }, anim),
                    10, true);
                renderer.DrawRoundedRectOutlineGradient(
                    rowRect, 0.011f,
                    ScaleColorAlpha({ 250, 216, 157, 220 }, anim),
                    ScaleColorAlpha({ 246, 178, 206, 130 }, anim),
                    0.0014f, 10);
                renderer.DrawRoundedRect(
                    { rowRect.x + 0.004f, rowRect.y + rowRect.height * 0.18f, 0.0032f, rowRect.height * 0.64f },
                    0.0016f,
                    ScaleColorAlpha({ 250, 216, 157, 255 }, anim),
                    true);
            }
            else
            {
                renderer.DrawRoundedGradientRect(
                    rowRect, 0.010f,
                    ScaleColorAlpha({ 24, 30, 54, 152 }, anim),
                    ScaleColorAlpha({ 20, 26, 48, 152 }, anim),
                    ScaleColorAlpha({ 18, 22, 42, 168 }, anim),
                    ScaleColorAlpha({ 16, 20, 38, 168 }, anim),
                    10, true);
            }

            // 行首语义矢量/SDF 图标
            const auto iconSq = UIIcon::ComputeSquareDestRect(renderer, rowRect, 0.52f);
            const sakura::core::NormRect iconSlot{
                rowRect.x + 0.013f,
                iconSq.y,
                iconSq.width,
                iconSq.height
            };
            const auto iconTint = isSelected
                ? ScaleColorAlpha({ 250, 216, 157, 255 }, anim)
                : ScaleColorAlpha({ 246, 186, 212, 225 }, anim);
            UIIcon::Draw(renderer, item.icon, iconSlot, iconTint, 1.0f);

            // 行尾分类/等级徽章
            float badgeLeftX = rowRect.x + rowRect.width - 0.012f;
            if (!item.badge.empty())
            {
                const float measuredBadgeW = (font != sakura::core::INVALID_HANDLE)
                    ? renderer.MeasureTextWidth(font, item.badge, badgeFont)
                    : 0.056f;
                const float badgeW = std::clamp(measuredBadgeW + 0.022f, 0.054f, 0.128f);
                const float badgeH = 0.028f;
                const sakura::core::NormRect badgeRect{
                    rowRect.x + rowRect.width - 0.012f - badgeW,
                    rowRect.y + (rowRect.height - badgeH) * 0.5f,
                    badgeW,
                    badgeH
                };
                badgeLeftX = badgeRect.x - 0.010f;

                const auto badgeFill = isSelected
                    ? ScaleColorAlpha({ 86, 54, 108, 232 }, anim)
                    : ScaleColorAlpha({ 30, 36, 64, 210 }, anim);
                const auto badgeBorder = isSelected
                    ? ScaleColorAlpha({ 250, 216, 157, 205 }, anim)
                    : ScaleColorAlpha({ 168, 178, 214, 110 }, anim);
                const auto badgeTextCol = isSelected
                    ? ScaleColorAlpha({ 252, 228, 184, 255 }, anim)
                    : ScaleColorAlpha({ 214, 220, 240, 230 }, anim);

                VisualStyle::DrawBadgePill(
                    renderer, badgeRect, item.badge, font, badgeFont, badgeFill, badgeBorder, badgeTextCol);
            }

            // 主标题 + 副标题
            if (font != sakura::core::INVALID_HANDLE)
            {
                const float textX    = iconSlot.x + iconSlot.width + 0.011f;
                const float textMaxW = std::max(0.04f, badgeLeftX - textX);
                const auto titleCol  = isSelected
                    ? ScaleColorAlpha({ 252, 248, 255, 255 }, anim)
                    : ScaleColorAlpha({ 238, 242, 252, 242 }, anim);
                const auto subCol    = isSelected
                    ? ScaleColorAlpha({ 226, 206, 232, 235 }, anim)
                    : ScaleColorAlpha({ 162, 172, 202, 210 }, anim);

                if (!item.subtitle.empty())
                {
                    VisualStyle::DrawTextEllipsis(
                        renderer, font, item.title,
                        textX, rowRect.y + rowRect.height * 0.14f,
                        titleFont, textMaxW, titleCol);
                    VisualStyle::DrawTextEllipsis(
                        renderer, font, item.subtitle,
                        textX, rowRect.y + rowRect.height * 0.57f,
                        subFont, textMaxW, subCol);
                }
                else
                {
                    const float h = renderer.MeasureText(font, "Ag", titleFont).height;
                    VisualStyle::DrawTextEllipsis(
                        renderer, font, item.title,
                        textX, rowRect.y + (rowRect.height - h) * 0.5f,
                        titleFont, textMaxW, titleCol);
                }
            }
        }

        // 滚动指示条（当结果超过 8 行时显示）
        if (hasScrollbar)
        {
            const float listTop = modalRect.y + kRowStartOffset;
            const float listH   = static_cast<float>(kMaxVisibleRows) * kRowStride - kRowGap;
            const float trackX  = modalRect.x + modalRect.width - kModalPadX - 0.004f;
            renderer.DrawRoundedRect(
                { trackX, listTop, 0.0036f, listH },
                0.0018f,
                ScaleColorAlpha({ 26, 32, 58, 180 }, anim),
                true);

            const float ratio  = static_cast<float>(kMaxVisibleRows) / static_cast<float>(totalFiltered);
            const float thumbH = std::max(0.028f, listH * ratio);
            const float tPos   = (maxScroll > 0)
                ? (static_cast<float>(scrollBase) / static_cast<float>(maxScroll))
                : 0.0f;
            const float thumbY = listTop + (listH - thumbH) * tPos;
            renderer.DrawRoundedRect(
                { trackX, thumbY, 0.0036f, thumbH },
                0.0018f,
                ScaleColorAlpha({ 246, 178, 206, 215 }, anim),
                true);
        }
    }

    // 5. 底部快捷键提示栏
    if (font != sakura::core::INVALID_HANDLE)
    {
        const float footerTopY = modalRect.y + modalRect.height - kFooterHeight;
        VisualStyle::DrawGildedDivider(
            renderer,
            modalRect.x + kModalPadX,
            modalRect.x + modalRect.width - kModalPadX,
            footerTopY,
            0.35f * anim);

        const float footerLineH = renderer.MeasureText(font, "Ag", footerFont).height;
        renderer.DrawText(
            font,
            "↑/↓ 选择   ·   Enter 执行/跳转   ·   Backspace 退格   ·   Ctrl+K / Esc 关闭",
            modalRect.x + modalRect.width * 0.5f,
            footerTopY + (kFooterHeight - footerLineH) * 0.5f,
            footerFont,
            ScaleColorAlpha({ 168, 178, 208, 210 }, anim),
            sakura::core::TextAlign::Center);
    }
}

} // namespace sakura::ui
