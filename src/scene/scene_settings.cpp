#include "scene_settings.h"
#include "scene_menu.h"
#include "scene_select.h"
#include "scene_calibration.h"
#include "audio/audio_manager.h"
#include "core/config.h"
#include "core/input.h"
#include "core/paths.h"
#include "core/skin_manager.h"
#include "core/theme.h"
#include "data/database.h"
#include "game/gameplay_mods.h"
#include "ui/command_palette.h"
#include "ui/scroll_layout_math.h"
#include "ui/tooltip.h"
#include "ui/ui_icon.h"
#include "ui/visual_style.h"
#include "ui/slider.h"
#include "ui/toggle.h"
#include "ui/dropdown.h"
#include "ui/toast.h"
#include "utils/encoding.h"
#include "utils/file_io.h"
#include "utils/utf8_path.h"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <ctime>
#include <iomanip>
#include <cmath>
#include <sstream>

namespace sakura::scene
{
using namespace sakura::core;
using namespace sakura::ui;
namespace
{
const char* titles[] = {"游玩", "声音", "操作", "显示", "视觉", "数据"};
const char* subtitles[] = {"找到属于你的节奏", "让每一次击打准确回应", "左手节奏，右手旋律", "让画面跟上你的反应", "樱花与光，恰到好处", "每一次进步，都值得保留"};
const char* keyNames[] = {"input.key_lane_0", "input.key_lane_1", "input.key_lane_2", "input.key_lane_3", "input.key_thumb", "input.key_pause", "input.key_retry"};
constexpr int defaultKeys[] = {4, 22, 7, 9, 44, 41, 21};

constexpr NormRect kRightPanelRect{ 0.220f, 0.118f, 0.748f, 0.762f };
constexpr NormRect kSearchInputRect{ 0.635f, 0.130f, 0.290f, 0.044f };
constexpr NormRect kClearSearchRect{ 0.930f, 0.130f, 0.030f, 0.044f };
constexpr NormRect kPreviewStripRect{ 0.238f, 0.180f, 0.722f, 0.038f };
constexpr NormRect kScrollViewportRect{ 0.225f, 0.225f, 0.735f, 0.640f };

constexpr float kRowCardX        = 0.238f;
constexpr float kRowCardWidth    = 0.706f;
constexpr float kRowTextLeftX    = 0.254f;
constexpr float kRowLeftColWidth = kRowCardWidth * SceneSettings::kRowLeftColumnRatio;
constexpr float kRowHeight       = 0.068f;
constexpr float kRowGap          = 0.014f;
constexpr float kRowStride       = kRowHeight + kRowGap; // 0.082f
constexpr float kRowTopPad       = 0.004f;
constexpr float kControlX        = 0.692f;
constexpr float kControlWidth    = 0.240f;
constexpr float kControlHeight   = 0.042f;
constexpr float kToggleWidth     = 0.057f;
constexpr float kToggleX         = kControlX + kControlWidth - kToggleWidth;

NormRect ControlBounds(std::size_t row)
{
    const float cardY = kScrollViewportRect.y + kRowTopPad + static_cast<float>(row) * kRowStride;
    return { kControlX, cardY + (kRowHeight - kControlHeight) * 0.5f, kControlWidth, kControlHeight };
}

constexpr LayoutRect ToLayoutRect(const NormRect& r) noexcept
{
    return { r.x, r.y, r.width, r.height };
}

constexpr NormRect ToNormRect(const LayoutRect& r) noexcept
{
    return { r.x, r.y, r.width, r.height };
}

struct SettingTooltipEntry
{
    std::string_view rowTitle;
    std::string_view tipTitle;
    std::string_view tipDetail;
    std::string_view badge;
    IconId           icon;
};

constexpr SettingTooltipEntry kSettingTooltips[] = {
    { "窗口模式", "窗口模式 · Per-Monitor V2 高 DPI", "无边框桌面全屏直通原生桌面分辨率（推荐 4K 与多屏零黑边秒切）；独占全屏绕过合成器进一步压低呈现延迟", "F11", IconId::Display },
    { "窗口分辨率", "渲染分辨率预设 (HD → 4K UHD)", "全界面基于相对归一化布局与整像素文字吸附，在 16:9 / 16:10 / 21:9 超宽屏与 3840×2160 下保持锐利对齐", "4K Ready", IconId::Display },
    { "UI 字体清晰缩放", "Per-Monitor V2 高分屏 UI 缩放", "在系统 DPI 缩放基础上微调界面字号与阅读比例（85%~130%），2K / 4K 高像素密度屏幕推荐 105%~115%", "HiDPI", IconId::Display },
    { "垂直同步", "垂直同步 (VSync) 与输入延迟", "开启可消除画面横向撕裂；高刷竞技游玩建议关闭并将帧率上限设为 240~480 FPS 以降低帧排队延迟", "", IconId::Display },
    { "帧率上限", "可变帧率渲染与高精度采样", "主循环每帧直接对齐硬件音频时钟判定；提高帧率上限可令下落音符与光标轨迹更顺滑（最小化自动降频省电）", "", IconId::Display },
    { "显示帧率", "实时帧率与 F3 性能诊断", "在右上角常驻轻量 FPS 指示；按 F3 可随时展开包含 CPU P95、音频漂移与粒子数的诊断浮层", "F3", IconId::Doctor },
    { "舞台皮肤主题", "舞台视觉主题与联动音色", "实时切换四轨晶石、鼠标接近圈与滑条流光配色，并自动同步对应推荐打击音包", "", IconId::Palette },
    { "樱花与命中粒子", "GPU 合批樱瓣与命中星芒", "控制多层景深飘落樱瓣及击打碎光粒子；核显或高负载环境关闭可显著降低透明混合开销", "", IconId::Sparkle },
    { "柔光", "流光泛光渲染 (Additive Glow)", "为音符晶石、判定线与琉璃卡片边缘叠加柔和辉光；追求极简高对比读谱可按需关闭", "", IconId::Sparkle },
    { "减少动态效果", "无障碍低动态保护模式", "停用菜单微视差、断连屏幕震动、弹性平滑滚动与转场动画，降低高强度游玩视觉疲劳", "A11y", IconId::Eye },
    { "特效强度", "舞台光效与粒子密度倍率", "按比例缩放判定爆发辉光亮度与同屏粒子上限，在高密度谱面中兼顾演出氛围与读谱清晰度", "", IconId::Palette },
    { "背景视频舞台", "硬件加速 BGA 视频舞台", "异步硬解谱面内置 MP4 / WebM 动态背景视频，不阻塞主渲染与高精度音频判定线程", "", IconId::Play },
    { "全局音频偏移 / ms", "全局音画同步偏移校准", "补偿音频驱动与显示延迟：若总出现 LATE（听音偏晚）请调为正值，总出现 EARLY 请调为负值", "±1ms", IconId::Volume },
    { "音频缓冲延迟档位", "48kHz 低延迟混音缓冲档位", "超低延迟 (128f ≈ 2.7ms) 适合有线声卡/耳机竞技；蓝牙或后台高负载偶发爆音建议切至均衡 (256f) 或安全 (512f)", "48kHz", IconId::Volume },
    { "音频输出设备", "播放设备热切换与断线自愈", "实时枚举系统音频终端，插拔有线耳机或重连蓝牙设备时支持混音流无缝迁移", "", IconId::Volume },
    { "双区立体声像定位", "48kHz 双区空间声像定位", "左手 4K 轨道微偏左、空格横梁居中、右手点击与滑条随光标 X 坐标自然平移声像", "Stereo", IconId::Volume },
    { "全曲库响度自动均衡", "LoudnessAnalyzer 自动响度均衡", "按 -14 dBFS 标准自动平衡官方曲目与外部导入谱面音量差，内置 ±6 dB 限幅与峰值防爆保护", "-14 dBFS", IconId::Volume },
    { "打击音效与微调", "12 路软限幅打击音池与微变调", "启用物理建模打击音与 ±1.5% 防疲劳随机微变调，减轻高速纵连时的听觉机械感", "", IconId::MusicNote },
    { "变速锁定音高", "WSOLA 变速不变调算法", "在练习或回放剧场使用 0.25x~2.0x 倍速时保持歌曲原始音高与和声听感", "WSOLA", IconId::MusicNote }
};

void RequestSettingRowTooltip(NormRect targetBounds, std::string_view title, std::string_view fallbackHint, bool textClipped)
{
    for (const auto& entry : kSettingTooltips)
    {
        if (entry.rowTitle == title)
        {
            TooltipManager::Instance().Request(targetBounds, entry.tipTitle, entry.tipDetail, entry.badge, entry.icon);
            return;
        }
    }
    if (textClipped)
        TooltipManager::Instance().Request(targetBounds, title, fallbackHint);
}

bool HasNonWhitespace(std::string_view sv) noexcept
{
    for (unsigned char ch : sv)
    {
        if (ch > 0x20U && ch != 0x7FU)
            return true;
    }
    return false;
}

uint8_t ClampByte(float v) noexcept
{
    const long rounded = std::lround(std::clamp(v, 0.0f, 255.0f));
    return static_cast<uint8_t>(std::clamp(rounded, 0L, 255L));
}

Color SkinToColor(const SkinColor& sc, float alphaScale = 1.0f) noexcept
{
    return Color{
        sc.r,
        sc.g,
        sc.b,
        ClampByte(static_cast<float>(sc.a) * std::clamp(alphaScale, 0.0f, 1.0f))
    };
}

template <typename LayoutT>
NormPoint ExtractHudAnchorComboNorm(const LayoutT& lay, sakura::game::HudAnchorPreset preset) noexcept
{
    if constexpr (requires { static_cast<float>(lay.comboX); static_cast<float>(lay.comboY); })
    {
        return { static_cast<float>(lay.comboX), static_cast<float>(lay.comboY) };
    }
    else if constexpr (requires { static_cast<float>(lay.comboAnchorX); static_cast<float>(lay.comboAnchorY); })
    {
        return { static_cast<float>(lay.comboAnchorX), static_cast<float>(lay.comboAnchorY) };
    }
    else if constexpr (requires { static_cast<float>(lay.anchorX); static_cast<float>(lay.anchorY); })
    {
        return { static_cast<float>(lay.anchorX), static_cast<float>(lay.anchorY) };
    }
    else
    {
        switch (preset)
        {
        case sakura::game::HudAnchorPreset::AboveKeyboard: return { 0.225f, 0.53f };
        case sakura::game::HudAnchorPreset::MouseCenter:   return { 0.700f, 0.46f };
        case sakura::game::HudAnchorPreset::Minimal:       return { 0.425f, 0.085f };
        case sakura::game::HudAnchorPreset::CenterStage:
        default:                                           return { 0.425f, 0.42f };
        }
    }
}

const char* HudAnchorShortLabel(sakura::game::HudAnchorPreset preset) noexcept
{
    switch (preset)
    {
    case sakura::game::HudAnchorPreset::AboveKeyboard: return "键盘上方";
    case sakura::game::HudAnchorPreset::MouseCenter:   return "鼠标中心";
    case sakura::game::HudAnchorPreset::Minimal:       return "顶栏极简";
    case sakura::game::HudAnchorPreset::CenterStage:
    default:                                           return "舞台中轴";
    }
}

const char* PaceTargetShortLabel(sakura::game::PaceTargetMode mode) noexcept
{
    switch (mode)
    {
    case sakura::game::PaceTargetMode::S:  return "S";
    case sakura::game::PaceTargetMode::SS: return "SS";
    case sakura::game::PaceTargetMode::PB: return "PB";
    case sakura::game::PaceTargetMode::Off:
    default:                               return "关";
    }
}

std::string FormatAudioPipelineSummary()
{
    auto& am = sakura::audio::AudioManager::GetInstance();
    const int sr = am.GetActualSampleRate() > 0 ? am.GetActualSampleRate() : 48000;
    const int pf = am.GetPeriodFrames() > 0 ? am.GetPeriodFrames() : 256;
    float latMs = am.GetEstimatedOutputLatencyMs();
    if (!std::isfinite(latMs) || latMs <= 0.0f)
        latMs = static_cast<float>(pf) * 1000.0f / static_cast<float>(sr);
    std::ostringstream oss;
    oss << sr << " Hz · " << pf << "f · ~" << std::fixed << std::setprecision(1) << latMs << " ms";
    return oss.str();
}

NormPoint ResolvePointerNorm(const SDL_Event& event) noexcept
{
    const auto [ix, iy] = Input::GetMousePosition();
    if (ix != 0.0f || iy != 0.0f)
        return { ix, iy };

    float rawX = 0.0f;
    float rawY = 0.0f;
    bool hasRaw = false;
    if (event.type == SDL_EVENT_MOUSE_MOTION)
    {
        rawX = event.motion.x;
        rawY = event.motion.y;
        hasRaw = true;
    }
    else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP)
    {
        rawX = event.button.x;
        rawY = event.button.y;
        hasRaw = true;
    }
    else if (event.type == SDL_EVENT_MOUSE_WHEEL)
    {
        rawX = event.wheel.mouse_x;
        rawY = event.wheel.mouse_y;
        hasRaw = true;
    }

    if (hasRaw)
    {
        if (SDL_Window* win = SDL_GetWindowFromEvent(&event))
        {
            int winW = 0;
            int winH = 0;
            if (SDL_GetWindowSize(win, &winW, &winH) && winW > 0 && winH > 0)
                return { rawX / static_cast<float>(winW), rawY / static_cast<float>(winH) };
        }
        if (rawX >= 0.0f && rawX <= 1.0f && rawY >= 0.0f && rawY <= 1.0f)
            return { rawX, rawY };
    }
    return { ix, iy };
}

std::unique_ptr<Button> MakeButton(NormRect bounds, const std::string& text, FontHandle font, std::function<void()> action)
{
    auto button = std::make_unique<Button>(bounds, text, font, 0.023f, 0.009f);
    button->SetTextAlign(TextAlign::Center);
    VisualStyle::ApplyButton(button.get(), ButtonVariant::Secondary);
    button->SetOnClick(std::move(action));
    return button;
}

nlohmann::json StripLegacyOnlineCredentials(nlohmann::json root)
{
    if (root.is_object() && root.contains("online") && root["online"].is_object())
    {
        auto& online = root["online"];
        for (const char* key : {
            "auth_token", "refresh_token", "access_token",
            "user_id", "username", "is_guest",
            "total_pp", "sakura_rating", "dan_badge", "expires_at" })
        {
            online.erase(key);
        }
    }
    return root;
}

void PurgeLegacyOnlineKeysFromLiveConfig()
{
    auto& cfg = Config::GetInstance();
    for (const char* key : {
        "online.auth_token", "online.refresh_token", "online.access_token",
        "online.user_id", "online.username", "online.is_guest",
        "online.total_pp", "online.sakura_rating", "online.dan_badge", "online.expires_at" })
    {
        if (cfg.Has(key))
            cfg.Remove(key);
    }
}

void PreserveActiveAuthEndpointInConfig()
{
    PurgeLegacyOnlineKeysFromLiveConfig();
    auto& api = sakura::net::APIClient::GetInstance();
    if (api.GetAuthState() != sakura::net::AuthState::Unauthenticated || api.IsAuthenticated())
    {
        const std::string activeUrl = api.GetServerUrl();
        if (!activeUrl.empty())
            Config::GetInstance().Set("online.server_url", activeUrl);
    }
}

void RestoreConfigPreservingAuth(const nlohmann::json& snapshot)
{
    // 仅恢复常规设置，绝不触碰 AuthStore / auth_session.json 与 APIClient 登录态
    Config::GetInstance().Restore(StripLegacyOnlineCredentials(snapshot));
    PreserveActiveAuthEndpointInConfig();
}

void ResetConfigToDefaultsPreservingAuth()
{
    // 重置常规设置默认值，完整保留 APIClient / AuthStore 登录会话与服务端地址
    Config::GetInstance().ResetToDefaults();
    PreserveActiveAuthEndpointInConfig();
}

std::string ResolveWindowModeString(const Config& cfg)
{
    if (cfg.Has(ConfigKeys::kWindowMode))
    {
        const std::string mode = cfg.Get<std::string>(ConfigKeys::kWindowMode, "");
        if (mode == "windowed" || mode == "borderless" || mode == "fullscreen")
            return mode;
    }
    return cfg.Get<bool>(ConfigKeys::kFullscreen, false) ? "borderless" : "windowed";
}
}

IconId SceneSettings::CategoryIcon(int pageIndex) noexcept
{
    static constexpr std::array<IconId, kCategoryCount> kCategoryIcons = {
        IconId::Sparkle,   // 0: 游玩
        IconId::Volume,    // 1: 声音
        IconId::Controls,  // 2: 操作
        IconId::Display,   // 3: 显示
        IconId::Palette,   // 4: 视觉
        IconId::Data       // 5: 数据
    };
    if (pageIndex < 0 || pageIndex >= kCategoryCount)
        return IconId::Settings;
    return kCategoryIcons[static_cast<std::size_t>(pageIndex)];
}

void SceneSettings::OnEnter()
{
    m_font = ResourceManager::GetInstance().GetDefaultFontHandle();
    m_topBar = std::make_unique<TopBar>("PREFERENCES  ·  偏好设置", m_font, [this] { Back(); });
    m_saved = StripLegacyOnlineCredentials(Config::GetInstance().GetRoot());
    m_dirty = false;
    m_modal = 0;
    m_listening = -1;
    m_focusedVisibleIndex = -1;
    m_draggingSlider = nullptr;
    m_windowModeDropdown = nullptr;
    m_previewTime = 0.0f;
    m_audioPreviewPulse = 0.0f;
    m_lastAudioPulseMs = 0;
    m_searchQuery.clear();
    m_isSearching = false;
    m_tabScrollOffsets.fill(0.0f);

    m_scrollPanel = std::make_unique<ScrollPanel>(kScrollViewportRect);
    m_scrollPanel->SetWheelStep(kRowStride);
    m_scrollPanel->SetBottomSafePadding(kBottomSafePadding);
    m_scrollPanel->SetReducedMotion(Config::GetInstance().Get<bool>("graphics.reduced_motion", false));

    m_searchInput = std::make_unique<TextInput>(kSearchInputRect, m_font, 0.0185f, 96);
    m_searchInput->SetLeadingIcon(IconId::Search);
    m_searchInput->SetPlaceholder("搜索设置项...");
    m_searchInput->SetOnChange([this](const std::string& text) { ApplySearchQuery(text); });

    m_clearSearchBtn = MakeButton(kClearSearchRect, "", m_font, [this] { ClearSearch(); });
    m_clearSearchBtn->SetText("");
    m_clearSearchBtn->SetIcon(IconId::Close, 0.44f);
    m_clearSearchBtn->SetFontSize(0.022f);

    for (int i = 0; i < kCategoryCount; ++i)
    {
        const auto idx = static_cast<std::size_t>(i);
        m_tabs[idx] = MakeButton(
            { 0.042f, 0.225f + static_cast<float>(i) * 0.093f, 0.148f, 0.066f },
            titles[i],
            m_font,
            [this, i] { SwitchToTab(i); });
        m_tabs[idx]->SetTextAlign(TextAlign::Left);
        m_tabs[idx]->SetTextPadding(0.018f);
        m_tabs[idx]->SetIcon(CategoryIcon(i), 0.44f);
    }

    m_footer.clear();
    m_footer.push_back(MakeButton({0.04f, 0.914f, 0.15f, 0.052f}, "返回", m_font, [this] { Back(); }));
    m_footer.back()->SetIcon(IconId::Back, 0.42f);
    m_footer.push_back(MakeButton({0.68f, 0.914f, 0.12f, 0.052f}, "恢复默认", m_font, [this] { ShowModal(2); }));
    m_footer.back()->SetIcon(IconId::Replay, 0.42f);
    m_footer.push_back(MakeButton({0.82f, 0.914f, 0.14f, 0.052f}, "保存设置", m_font, [this] { Save(); }));
    m_footer.back()->SetIcon(IconId::Check, 0.42f);
    VisualStyle::ApplyButton(m_footer.back().get(), ButtonVariant::Primary);
    BuildPages();
    SyncCategoryFocusNodes();
    m_focusNav.SetFocusedId(m_page, false);
}

void SceneSettings::SwitchToTab(int pageIndex)
{
    const int clampedPage = std::clamp(pageIndex, 0, 5);
    const bool tabChanged = (clampedPage != m_page) || m_isSearching;
    if (!m_isSearching && m_scrollPanel)
    {
        m_tabScrollOffsets[static_cast<std::size_t>(m_page)] = m_scrollPanel->GetScrollTarget();
    }
    if (m_isSearching || !m_searchQuery.empty())
    {
        m_searchQuery.clear();
        m_isSearching = false;
        if (m_searchInput)
        {
            m_searchInput->SetText("");
            m_searchInput->SetFocused(false);
        }
    }
    m_page = clampedPage;
    m_listening = -1;
    m_focusedVisibleIndex = -1;
    m_draggingSlider = nullptr;
    CloseAllDropdowns();
    RebuildVisibleRows();
    if (m_scrollPanel)
    {
        m_scrollPanel->SetScrollTarget(m_tabScrollOffsets[static_cast<std::size_t>(m_page)], true);
    }
    SyncVisibleLayout();
    SyncCategoryFocusNodes();
    m_focusNav.SetFocusedId(m_page, m_focusNav.IsKeyboardFocusVisible());
    if (tabChanged)
    {
        sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::TabSwitch);
    }
}

void SceneSettings::SyncCategoryFocusNodes()
{
    std::array<FocusableNode, kCategoryCount> nodes{};
    for (int i = 0; i < kCategoryCount; ++i)
    {
        const auto idx = static_cast<std::size_t>(i);
        const NormRect tb = m_tabs[idx] ? m_tabs[idx]->GetBounds() : NormRect{};
        nodes[idx] = { i, ToLayoutRect(tb), 0, m_tabs[idx] != nullptr && m_tabs[idx]->IsEnabled() };
    }
    const int  prevId  = m_focusNav.GetFocusedId();
    const bool prevVis = m_focusNav.IsKeyboardFocusVisible();
    m_focusNav.SetNodes(nodes);
    if (prevId >= 0 && prevId < kCategoryCount)
        m_focusNav.SetFocusedId(prevId, prevVis);
    else
        m_focusNav.SetFocusedId(std::clamp(m_page, 0, kCategoryCount - 1), false);
}

void SceneSettings::ApplySearchQuery(const std::string& query)
{
    const bool nowSearching = HasNonWhitespace(query);
    if (!m_isSearching && nowSearching && m_scrollPanel)
    {
        m_tabScrollOffsets[static_cast<std::size_t>(m_page)] = m_scrollPanel->GetScrollTarget();
    }

    const bool wasSearching = m_isSearching;
    m_searchQuery = query;
    m_isSearching = nowSearching;
    m_listening = -1;
    m_focusedVisibleIndex = -1;
    m_draggingSlider = nullptr;
    CloseAllDropdowns();
    RebuildVisibleRows();

    if (m_scrollPanel)
    {
        if (m_isSearching)
        {
            m_scrollPanel->SetScrollTarget(0.0f, true);
        }
        else if (wasSearching)
        {
            m_scrollPanel->SetScrollTarget(m_tabScrollOffsets[static_cast<std::size_t>(m_page)], true);
        }
    }
    SyncVisibleLayout();
}

void SceneSettings::ClearSearch()
{
    if (m_searchInput)
    {
        m_searchInput->SetText("");
        m_searchInput->SetFocused(false);
    }
    if (m_isSearching || !m_searchQuery.empty())
    {
        ApplySearchQuery("");
    }
}

void SceneSettings::RebuildVisibleRows()
{
    m_visibleRows.clear();
    if (m_isSearching)
    {
        for (int p = 0; p < 6; ++p)
        {
            const auto& pageRows = m_pages[static_cast<std::size_t>(p)];
            for (std::size_t r = 0; r < pageRows.size(); ++r)
            {
                const Row& row = pageRows[r];
                if (MatchesSettingsQuery(m_searchQuery, titles[p], row.title, row.hint, row.keywords))
                {
                    m_visibleRows.push_back(VisibleRowRef{ p, r });
                }
            }
        }
    }
    else
    {
        const auto& activeRows = m_pages[static_cast<std::size_t>(m_page)];
        m_visibleRows.reserve(activeRows.size());
        for (std::size_t r = 0; r < activeRows.size(); ++r)
        {
            m_visibleRows.push_back(VisibleRowRef{ m_page, r });
        }
    }

    if (m_focusedVisibleIndex >= static_cast<int>(m_visibleRows.size()))
    {
        m_focusedVisibleIndex = m_visibleRows.empty() ? -1 : static_cast<int>(m_visibleRows.size()) - 1;
    }

    if (m_scrollPanel)
    {
        const float contentHeight = m_visibleRows.empty()
            ? 0.0f
            : (kRowTopPad * 2.0f + static_cast<float>(m_visibleRows.size()) * kRowStride - kRowGap);
        m_scrollPanel->SetContentHeight(contentHeight);
    }
}

void SceneSettings::SyncVisibleLayout()
{
    if (!m_scrollPanel)
        return;

    const NormRect vp = m_scrollPanel->GetViewportBounds();
    const float scrollOffset = m_scrollPanel->GetScrollOffset();
    for (std::size_t i = 0; i < m_visibleRows.size(); ++i)
    {
        const VisibleRowRef ref = m_visibleRows[i];
        Row& row = m_pages[static_cast<std::size_t>(ref.pageIndex)][ref.rowIndex];
        if (!row.control)
            continue;
        const float localY = kRowTopPad + static_cast<float>(i) * kRowStride;
        const float cardY  = vp.y + localY - scrollOffset;
        NormRect cb        = row.control->GetBounds();
        cb.y               = cardY + (kRowHeight - cb.height) * 0.5f;
        row.control->SetBounds(cb);
    }
}

void SceneSettings::EnsureFocusedRowVisible()
{
    if (!m_scrollPanel || m_focusedVisibleIndex < 0 ||
        m_focusedVisibleIndex >= static_cast<int>(m_visibleRows.size()))
    {
        return;
    }
    const float localY = kRowTopPad + static_cast<float>(m_focusedVisibleIndex) * kRowStride;
    m_scrollPanel->EnsureVisible(
        NormRect{ 0.0f, localY, m_scrollPanel->GetViewportBounds().width, kRowHeight },
        0.016f);
}

void SceneSettings::CloseAllDropdowns()
{
    for (auto& page : m_pages)
    {
        for (auto& row : page)
        {
            if (auto* dropdown = dynamic_cast<Dropdown*>(row.control.get()))
                dropdown->Close();
        }
    }
}

Dropdown* SceneSettings::FindExpandedDropdown() const
{
    for (const VisibleRowRef& ref : m_visibleRows)
    {
        const Row& row = m_pages[static_cast<std::size_t>(ref.pageIndex)][ref.rowIndex];
        if (auto* dropdown = dynamic_cast<Dropdown*>(row.control.get()); dropdown && dropdown->IsOpen())
            return dropdown;
    }
    return nullptr;
}

void SceneSettings::TriggerAudioVolumePreviewPulse(std::string_view key)
{
    m_audioPreviewPulse = 1.0f;
    const Uint64 nowMs = SDL_GetTicks();
    if (nowMs >= m_lastAudioPulseMs + 120ULL)
    {
        m_lastAudioPulseMs = nowMs;
        auto& am = sakura::audio::AudioManager::GetInstance();
        if (key == "audio.hitsound_volume" && am.GetUISFXVolume() <= 0.005f)
        {
            am.PlayHitsound(sakura::audio::HitsoundType::Tap);
        }
        else
        {
            am.PlayUISFX(sakura::audio::UISFXType::ButtonHover);
        }
    }
}

void SceneSettings::RefreshAudioPipelineHint()
{
    const std::string summary = "当前管线：" + FormatAudioPipelineSummary();
    for (auto& row : m_pages[1])
    {
        if (row.title == "音频缓冲延迟档位")
        {
            row.hint = summary;
            break;
        }
    }
}

void SceneSettings::SyncWindowModeControl()
{
    auto& cfg = Config::GetInstance();
    std::string curMode = cfg.Get<std::string>(ConfigKeys::kWindowMode, "");
    if (curMode != "windowed" && curMode != "borderless" && curMode != "fullscreen")
    {
        curMode = cfg.Get<bool>(ConfigKeys::kFullscreen, false) ? "borderless" : "windowed";
    }
    const bool curFs = cfg.Get<bool>(ConfigKeys::kFullscreen, curMode != "windowed");

    if (curMode != m_lastObservedWindowMode)
    {
        const bool expectedFs = (curMode != "windowed");
        if (curFs != expectedFs)
            cfg.Set(ConfigKeys::kFullscreen, expectedFs);
        m_lastObservedWindowMode = curMode;
        m_lastObservedFullscreen = expectedFs;
    }
    else if (curFs != m_lastObservedFullscreen)
    {
        curMode = curFs ? "borderless" : "windowed";
        cfg.Set(ConfigKeys::kWindowMode, curMode);
        m_lastObservedWindowMode = curMode;
        m_lastObservedFullscreen = curFs;
    }

    if (m_windowModeDropdown && !m_windowModeDropdown->IsOpen())
    {
        const int targetIdx = (curMode == "borderless") ? 1 : ((curMode == "fullscreen") ? 2 : 0);
        m_windowModeDropdown->SetSelectedIndex(targetIdx);
    }
}

void SceneSettings::AddSlider(int page, const std::string& title, const std::string& hint,
    const std::string& key, float low, float high, float step, bool integral, const std::string& keywords)
{
    auto& cfg = Config::GetInstance();
    const float defaultVal = (key == sakura::core::ConfigKeys::kUiScale) ? 1.00f : low;
    const float initVal = std::clamp(cfg.Get<float>(key, defaultVal), low, high);
    auto slider = std::make_unique<Slider>(ControlBounds(m_pages[static_cast<std::size_t>(page)].size()), low, high,
        initVal, step, m_font, 0.020f);
    const bool isPercent = !integral && (high <= 1.0f || key == sakura::core::ConfigKeys::kUiScale);
    slider->SetValueFormatter([isPercent, integral](float value)
    {
        if (isPercent) return std::to_string(static_cast<int>(std::lround(value * 100.0f))) + "%";
        if (integral) return std::to_string(static_cast<int>(std::lround(value)));
        std::ostringstream text; text << std::fixed << std::setprecision(1) << value;
        return text.str(); 
    });
    slider->SetOnChange([this, key, integral](float value)
    {
        if (integral)
        {
            Config::GetInstance().Set(key, static_cast<int>(std::lround(value)));
        }
        else if (key == sakura::core::ConfigKeys::kUiScale)
        {
            const float snapped = std::clamp(std::round(value * 100.0f) / 100.0f, 0.85f, 1.30f);
            Config::GetInstance().Set(key, snapped);
        }
        else
        {
            Config::GetInstance().Set(key, value);
        }
        m_dirty = true;
        if (key.starts_with("audio."))
        {
            SyncAudio();
            if (key.ends_with("_volume"))
                TriggerAudioVolumePreviewPulse(key);
        }
    });
    m_pages[static_cast<std::size_t>(page)].push_back({title, hint, keywords, std::move(slider)});
}

void SceneSettings::AddToggle(int page, const std::string& title, const std::string& hint,
    const std::string& key, const std::string& keywords)
{
    auto bounds = ControlBounds(m_pages[static_cast<std::size_t>(page)].size());
    bounds.x = kToggleX;
    bounds.width = kToggleWidth;
    const bool defaultBool = (key != sakura::core::ConfigKeys::kHudApAutoRetry && key != "graphics.reduced_motion");
    auto toggle = std::make_unique<Toggle>(bounds, Config::GetInstance().Get<bool>(key, defaultBool), m_font, 0.022f);
    toggle->SetOnChange([this, key](bool value)
    {
        Config::GetInstance().Set(key, value);
        if (key == sakura::core::ConfigKeys::kMenuBgmEnabled)
            sakura::audio::AudioManager::GetInstance().EnsureMenuBgm();
        if (key == sakura::core::ConfigKeys::kSpatialHitsounds && value)
        {
            auto& am = sakura::audio::AudioManager::GetInstance();
            am.PlayHitsoundSpatial(sakura::audio::HitsoundType::Tap, -0.22f);
            am.PlayHitsoundSpatial(sakura::audio::HitsoundType::Circle, 0.26f);
            m_audioPreviewPulse = 1.0f;
        }
        if (key == sakura::core::ConfigKeys::kAutoLoudnessNorm)
            sakura::audio::AudioManager::GetInstance().RefreshLoudnessNormalization();
        if (key == "graphics.reduced_motion" && m_scrollPanel)
            m_scrollPanel->SetReducedMotion(value);
        m_dirty = true;
    });
    m_pages[static_cast<std::size_t>(page)].push_back({title, hint, keywords, std::move(toggle)});
}

void SceneSettings::AddChoice(int page, const std::string& title, const std::string& hint, const std::string& key,
    const std::vector<std::string>& labels, const std::vector<nlohmann::json>& values, const std::string& keywords)
{
    auto choiceLabels = labels;
    auto choiceValues = values;
    int selected = 0;
    nlohmann::json current;
    if (key == "display.resolution")
    {
        current = nlohmann::json::array({
            Config::GetInstance().Get<int>("display.window_width", 1600),
            Config::GetInstance().Get<int>("display.window_height", 900)
        });
    }
    else if (key == sakura::core::ConfigKeys::kWindowMode)
    {
        current = ResolveWindowModeString(Config::GetInstance());
    }
    else if (key == "graphics.skin_path")
    {
        std::string curSkin = Config::GetInstance().Get<std::string>(key, "moonlit_sakura");
        if (curSkin.empty()) curSkin = "moonlit_sakura";
        if (const auto* matched = SkinManager::GetInstance().FindSkin(curSkin))
            curSkin = matched->id;
        current = curSkin;
    }
    else if (key == sakura::core::ConfigKeys::kHudAnchorPreset)
    {
        const auto preset = sakura::game::ParseHudAnchorPreset(
            Config::GetInstance().Get<std::string>(key, "center_stage"));
        current = std::string(sakura::game::HudAnchorPresetToKey(preset));
    }
    else if (key == sakura::core::ConfigKeys::kHudTargetPaceMode)
    {
        const auto paceMode = sakura::game::ParsePaceTargetMode(
            Config::GetInstance().Get<std::string>(key, "off"));
        current = std::string(sakura::game::PaceTargetModeToKey(paceMode));
    }
    else
    {
        current = Config::GetInstance().Get<nlohmann::json>(key);
    }
    for (int i = 0; i < static_cast<int>(values.size()); ++i)
    {
        if (values[static_cast<std::size_t>(i)] == current)
            selected = i;
    }
    if (key == "display.resolution" && std::find(choiceValues.begin(), choiceValues.end(), current) == choiceValues.end())
    {
        selected = static_cast<int>(choiceValues.size());
        choiceValues.push_back(current);
        choiceLabels.push_back(std::to_string(current[0].get<int>()) + " × " + std::to_string(current[1].get<int>()));
    }
    const float dropdownFontSize = (key == sakura::core::ConfigKeys::kWindowMode)
        ? 0.0175f
        : ((key == "display.resolution") ? 0.0185f : 0.022f);
    auto dropdown = std::make_unique<Dropdown>(
        ControlBounds(m_pages[static_cast<std::size_t>(page)].size()),
        choiceLabels,
        selected,
        m_font,
        dropdownFontSize);
    dropdown->SetOnChange([this, key, optValues = std::move(choiceValues)](int index, const std::string&)
    {
        const auto& chosenVal = optValues[static_cast<std::size_t>(index)];
        Config::GetInstance().Set(key, chosenVal);
        if (key == "display.resolution")
        {
            Config::GetInstance().Set("display.window_width", chosenVal[0].get<int>());
            Config::GetInstance().Set("display.window_height", chosenVal[1].get<int>());
        }
        if (key == sakura::core::ConfigKeys::kWindowMode)
        {
            const std::string modeStr = chosenVal.get<std::string>();
            const bool isFs = (modeStr != "windowed");
            Config::GetInstance().Set(sakura::core::ConfigKeys::kWindowMode, modeStr);
            Config::GetInstance().Set(sakura::core::ConfigKeys::kFullscreen, isFs);
            m_lastObservedWindowMode = modeStr;
            m_lastObservedFullscreen = isFs;
        }
        if (key == "audio.hitsound")
        {
            sakura::audio::AudioManager::GetInstance().LoadHitsoundSet(chosenVal.get<std::string>());
            sakura::audio::AudioManager::GetInstance().PlayHitsound(sakura::audio::HitsoundType::Tap);
            m_audioPreviewPulse = 1.0f;
        }
        if (key == "audio.latency_mode")
        {
            sakura::audio::AudioManager::GetInstance().SetLatencyMode(chosenVal.get<std::string>());
            RefreshAudioPipelineHint();
        }
        if (key == "audio.output_device")
        {
            sakura::audio::AudioManager::GetInstance().SetOutputDevice(chosenVal.get<std::string>());
            RefreshAudioPipelineHint();
        }
        if (key == "graphics.skin_path")
        {
            SkinManager::GetInstance().SetActiveSkin(chosenVal.get<std::string>());
            const std::string& hitsoundSet = SkinManager::GetInstance().GetActiveSkin().hitsoundSet;
            Config::GetInstance().Set("audio.hitsound", hitsoundSet);
            sakura::audio::AudioManager::GetInstance().LoadHitsoundSet(hitsoundSet);
            sakura::audio::AudioManager::GetInstance().PlayHitsound(sakura::audio::HitsoundType::Tap);
            static constexpr std::string_view kHitsoundSets[] = {"default", "cyber", "pure", "ukiyo", "soft", "drum"};
            for (auto& row : m_pages[1])
            {
                if (row.title == "打击音色")
                {
                    if (auto* hsDropdown = dynamic_cast<Dropdown*>(row.control.get()))
                    {
                        for (int hsIdx = 0; hsIdx < 6; ++hsIdx)
                        {
                            if (hitsoundSet == kHitsoundSets[hsIdx])
                            {
                                hsDropdown->SetSelectedIndex(hsIdx);
                                break;
                            }
                        }
                    }
                    break;
                }
            }
        }
        m_dirty = true;
    });
    if (key == sakura::core::ConfigKeys::kWindowMode)
        m_windowModeDropdown = dropdown.get();
    m_pages[static_cast<std::size_t>(page)].push_back({title, hint, keywords, std::move(dropdown)});
}

void SceneSettings::AddAction(int page, const std::string& title, const std::string& hint,
    const std::string& label, std::function<void()> action, const std::string& keywords)
{
    m_pages[static_cast<std::size_t>(page)].push_back({
        title,
        hint,
        keywords,
        MakeButton(ControlBounds(m_pages[static_cast<std::size_t>(page)].size()), label, m_font, std::move(action))
    });
}

void SceneSettings::BuildPages()
{
    m_draggingSlider = nullptr;
    m_windowModeDropdown = nullptr;
    for (auto& page : m_pages) page.clear();
    auto& cfg = Config::GetInstance();

    // 0: 游玩
    AddSlider(0, "下落速度", "只改变阅读速度，不影响歌曲速度与判定", "gameplay.note_speed", 0.5f, 15.0f, 0.1f, false,
        "speed approach hi-speed scroll note 流速 阅读速度 下落");
    AddSlider(0, "鼠标预读时间 / ms", "接近圈从出现到命中的时间", "gameplay.mouse_approach_ms", 400.0f, 2000.0f, 50.0f, true,
        "speed approach ar mouse ring 流速 缩圈 预读 接近圈");
    AddSlider(0, "背景压暗", "让谱面始终清晰可读", "gameplay.background_dim", 0.0f, 1.0f, 0.05f, false,
        "dim opacity background stage 背景 压暗 透明度 暗化");
    AddSlider(0, "轨道不透明度", "调整键盘区域与背景的对比", "gameplay.lane_opacity", 0.2f, 1.0f, 0.05f, false,
        "dim opacity lane track alpha 轨道 透明度 不透明度");
    AddToggle(0, "判定偏差", "显示 EARLY / LATE 和实时偏差条", "gameplay.show_hit_error",
        "hit error bar early late timing offset 判定 偏差 误差条");
    AddToggle(0, "连击数字", "在舞台中显示当前连击", "gameplay.show_combo",
        "combo counter stage 连击 数字 计数");
    AddChoice(0, "舞台连击/判定位置", "选择连击与判定主视觉在双区舞台上的悬浮锚点",
        std::string(sakura::core::ConfigKeys::kHudAnchorPreset),
        {"舞台中轴 / Center", "键盘上方 / Keyboard", "鼠标中心 / Mouse", "顶栏极简 / Minimal"},
        {"center_stage", "above_keyboard", "mouse_center", "minimal"},
        "hud anchor combo position 连击 位置 锚点");
    AddToggle(0, "实时 ±ms 毫秒偏差", "具时命中时在判定文字下方显示带符号毫秒差值",
        std::string(sakura::core::ConfigKeys::kHudShowMsDelta),
        "ms delta 毫秒 偏差");
    AddChoice(0, "实时目标配速条", "与 S / SS 评级线或个人最佳 PB 实时比对领先差值",
        std::string(sakura::core::ConfigKeys::kHudTargetPaceMode),
        {"关闭", "目标 S (95%)", "目标 SS (99%)", "挑战个人最佳 PB"},
        {"off", "s", "ss", "pb"},
        "pace target 配速 目标 S SS PB");
    AddToggle(0, "AP 试炼失误秒重开", "开启 All Perfect 试炼模组后出现非完美判定立即无缝重开",
        std::string(sakura::core::ConfigKeys::kHudApAutoRetry),
        "ap retry 全完美 重开");
    AddToggle(0, "双语同步歌词", "在舞台底部展示 Chart v4 时间轴歌词", "gameplay.show_lyrics",
        "lyrics subtitle chart v4 歌词 字幕 双语");
    AddToggle(0, "变速锁定音高", "练习与回放变速时采用 WSOLA 保持原调", "audio.pitch_lock",
        "pitch lock wsola rate speed 音高 原调 变速");
    AddAction(0, "练习与自动演示", "在曲库选择模式、速度与练习区间", "前往曲库", [this]
    { if (Save()) m_manager.SwitchScene(std::make_unique<SceneSelect>(m_manager), TransitionType::Fade, 0.25f); },
        "practice autoplay demo select 练习 自动演示 曲库");

    // 1: 声音
    AddSlider(1, "主音量", "音乐与音效的总音量", "audio.master_volume", 0.0f, 1.0f, 0.01f, false,
        "master volume loudness audio 总音量 主音量 响度");
    AddSlider(1, "音乐音量", "歌曲、选曲交叉试听与夜樱菜单环境音", "audio.music_volume", 0.0f, 1.0f, 0.01f, false,
        "music bgm song volume loudness 音乐 背景乐 音量");
    AddSlider(1, "打击音独立音量", "双区 10 类音符打击音效增益", "audio.hitsound_volume", 0.0f, 1.0f, 0.01f, false,
        "hitsound sfx tap volume loudness 打击音 敲击 音效音量");
    AddSlider(1, "界面音独立音量", "按钮悬停、点击与转场反馈音增益", "audio.ui_sfx_volume", 0.0f, 1.0f, 0.01f, false,
        "ui sfx click hover volume 界面音 按钮音 音效");
    AddSlider(1, "全局音频偏移 / ms", "正值延后判定；建议先进行节拍校准", "audio.global_offset_ms", -500.0f, 500.0f, 1.0f, true,
        "offset latency delay timing sync 延迟 偏移 同步 音频偏移");
    {
        auto& am = sakura::audio::AudioManager::GetInstance();
        AddChoice(1, "音频缓冲延迟档位", "当前管线：" + FormatAudioPipelineSummary(), "audio.latency_mode",
            {"超低延迟 (128f)", "均衡推荐 (256f)", "安全防爆 (512f)"},
            {"ultra_low", "balanced", "safe"},
            "wasapi buffer exclusive latency sample 48000 128 256 512 独占 采样 缓冲 低延迟");
        std::vector<std::string> devLabels;
        std::vector<nlohmann::json> devValues;
        for (const auto& d : am.GetPlaybackDevices())
        {
            devLabels.push_back(d.name);
            devValues.push_back(d.id);
        }
        AddChoice(1, "音频输出设备", "支持耳机与蓝牙设备热插拔无感自动重连", "audio.output_device", devLabels, devValues,
            "output device speaker headphone bluetooth spatial wasapi 输出设备 耳机 蓝牙 扬声器 空间");
    }
    AddChoice(1, "打击音色", "6 套双区 12 复音防爆音包，选择后试听", "audio.hitsound",
        {"墨樱晶石 / Default", "霓虹电音 / Cyber", "竞技极简 / Pure", "浮世竹韵 / Ukiyo", "轻柔 / Soft", "鼓点 / Drum"},
        {"default", "cyber", "pure", "ukiyo", "soft", "drum"},
        "hitsound pack skin default cyber pure ukiyo soft drum 打击音色 音包 鼓点");
    AddToggle(1, "打击音效与微调", "启用双区打击音及 ±1.5% 防疲劳人性化微变调", "audio.hitsounds_enabled",
        "hitsounds humanize pitch sfx 打击音效 微调 防疲劳");
    AddToggle(1, "双区立体声像定位", "左手轨道偏左、拇指居中、右手随光标偏右的自然舞台声场",
        std::string(sakura::core::ConfigKeys::kSpatialHitsounds),
        "spatial pan stereo 立体声 声像 左右");
    AddToggle(1, "全曲库响度自动均衡", "按 -14 dBFS 标准自动平衡曲目响度（±6 dB 防削波保护）",
        std::string(sakura::core::ConfigKeys::kAutoLoudnessNorm),
        "loudness lufs gain 响度 均衡 音量平衡");
    AddToggle(1, "大厅夜樱环境音", "在主菜单、统计、道场与市场无缝播放夜樱背景乐", "audio.menu_bgm_enabled",
        "menu bgm ambient lobby 大厅 环境音 夜樱 背景乐");
    AddAction(1, "节拍校准", "跟随节拍按空格，测量设备与操作延迟", "开始校准", [this]
    { if (Save()) m_manager.SwitchScene(std::make_unique<SceneCalibration>(m_manager), TransitionType::Fade, 0.25f); },
        "calibration offset latency wizard tap 节拍校准 测延迟 偏移校准");

    // 2: 操作
    for (int i = 0; i < 7; ++i)
    {
        m_keys[static_cast<std::size_t>(i)] = cfg.Get<int>(keyNames[i], defaultKeys[i]);
        const std::string rowTitle = i < 4 ? ("轨道 " + std::to_string(i + 1))
            : (i == 4 ? "樱枝横梁" : (i == 5 ? "暂停 / 继续" : "快速重试"));
        const std::string rowHint = i < 4 ? "左手操作，默认 A / S / D / F"
            : (i == 4 ? "左手大拇指，默认 Space；用于横梁与组合技"
            : (i == 5 ? "Esc 始终可用；失去焦点时自动暂停" : "重新进入同一歌曲、难度和模式"));
        const std::string rowKeywords = i < 4 ? "keybind key lane 4k keyboard input asdf 键位 按键 轨道 键盘"
            : (i == 4 ? "keybind key thumb space bar chord 键位 横梁 空格 大拇指"
            : (i == 5 ? "keybind key pause resume escape esc 键位 暂停 继续"
                      : "keybind key retry restart quick r 键位 重试 重开"));
        AddAction(2, rowTitle, rowHint,
            SDL_GetScancodeName(static_cast<SDL_Scancode>(m_keys[static_cast<std::size_t>(i)])),
            [this, i] { m_listening = i; m_listenTime = 0.0f; },
            rowKeywords);
    }
    AddAction(2, "恢复默认键位", "A / S / D / F / Space · Esc 暂停 · R 重试", "重置键位", [this]
    {
        for (int i = 0; i < 7; ++i)
        {
            m_keys[static_cast<std::size_t>(i)] = defaultKeys[i];
            Config::GetInstance().Set(keyNames[i], defaultKeys[i]);
        }
        m_dirty = true;
    }, "reset default keys keybind asdf 默认键位 重置按键");

    // 3: 显示
    m_lastObservedWindowMode = ResolveWindowModeString(cfg);
    m_lastObservedFullscreen = cfg.Get<bool>(sakura::core::ConfigKeys::kFullscreen, m_lastObservedWindowMode != "windowed");
    AddChoice(3, "窗口模式", "F11 随时切换；无边框桌面全屏原生适配 4K 与多显示器",
        std::string(sakura::core::ConfigKeys::kWindowMode),
        {"窗口化 (Windowed)", "无边框桌面 4K 全屏 (Borderless)", "独占全屏 (Exclusive Fullscreen)"},
        {"windowed", "borderless", "fullscreen"},
        "fullscreen window windowed borderless exclusive f11 4k uhd 全屏 窗口 窗口模式 无边框 独占 显示器");
    AddChoice(3, "窗口分辨率", "全屏时自动适配显示器模式；支持 16:9 / 16:10 / 21:9 / 4K", "display.resolution",
        {
            "1280 × 720 (HD)",
            "1600 × 900 (HD+)",
            "1920 × 1080 (FHD)",
            "2560 × 1440 (2K QHD)",
            "2560 × 1600 (16:10 WQXGA)",
            "3440 × 1440 (21:9 UWQHD)",
            "3840 × 2160 (4K UHD)"
        },
        {
            nlohmann::json::array({1280, 720}),
            nlohmann::json::array({1600, 900}),
            nlohmann::json::array({1920, 1080}),
            nlohmann::json::array({2560, 1440}),
            nlohmann::json::array({2560, 1600}),
            nlohmann::json::array({3440, 1440}),
            nlohmann::json::array({3840, 2160})
        },
        "resolution window size width height hd fhd qhd wqxga uwqhd uhd 720p 900p 1080p 1440p 1600p 2160p 2k 4k 16:10 21:9 分辨率 窗口大小");
    AddSlider(3, "UI 字体清晰缩放", "针对 2K / 4K 高分屏微调界面字号与阅读比例 (85% ~ 130%)",
        std::string(sakura::core::ConfigKeys::kUiScale), 0.85f, 1.30f, 0.01f, false,
        "4k uhd hidpi dpi scale font zoom 高分屏 缩放 字号");
    AddToggle(3, "垂直同步", "减少撕裂；关闭可降低输入延迟", "display.vsync",
        "fps vsync tearing refresh hz 垂直同步 帧率 撕裂 刷新率");
    AddChoice(3, "帧率上限", "垂直同步启用时受显示器刷新率限制", "display.fps_limit",
        {"60 FPS", "120 FPS", "144 FPS", "165 FPS", "240 FPS", "360 FPS", "480 FPS", "不限制"},
        {60,120,144,165,240,360,480,0},
        "fps vsync framerate limit cap hz 60 120 144 165 240 360 480 帧率 帧率上限 刷新率");
    AddToggle(3, "显示帧率", "在右上角显示实时 FPS", "graphics.show_fps",
        "fps framerate overlay counter performance 帧率 帧数 性能显示");

    // 4: 视觉
    {
        auto& skinMgr = SkinManager::GetInstance();
        skinMgr.ScanSkins();
        skinMgr.LoadActiveFromConfig();
        std::vector<std::string> skinLabels;
        std::vector<nlohmann::json> skinValues;
        for (const auto& skin : skinMgr.GetAvailableSkins())
        {
            skinLabels.push_back(skin.name.empty() ? skin.id : skin.name);
            skinValues.push_back(skin.id);
        }
        if (skinLabels.empty())
        {
            for (const auto& skin : SkinManager::GetBuiltinPresets())
            {
                skinLabels.push_back(skin.name.empty() ? skin.id : skin.name);
                skinValues.push_back(skin.id);
            }
        }
        AddChoice(4, "舞台皮肤主题", "实时切换音符晶石、滑条配色与专属打击音包", "graphics.skin_path", skinLabels, skinValues,
            "skin theme note palette color 皮肤 主题 晶石 配色");
    }
    AddToggle(4, "樱花与命中粒子", "飘落花瓣、击打碎光与连击庆祝", "graphics.particles",
        "particles sakura petals splash effect 粒子 樱花 花瓣 特效");
    AddToggle(4, "柔光", "音符、轨道和界面的辉光", "graphics.glow",
        "glow bloom luminous aura 辉光 柔光 泛光 轨道");
    AddToggle(4, "屏幕震动", "仅在连击中断时提供轻微反馈", "graphics.shake",
        "shake camera vibration feedback 屏幕震动 震动 抖动");
    AddToggle(4, "暗角", "为舞台边缘添加柔和阴影", "graphics.vignette",
        "vignette edge shadow border 暗角 晕影 边缘阴影");
    AddToggle(4, "减少动态效果", "静止背景并关闭震动与转场动画", "graphics.reduced_motion",
        "reduced motion accessibility animation parallax 减少动态 无障碍 静止 动画");
    AddSlider(4, "特效强度", "降低亮度和粒子数量，保持节奏清晰", "graphics.effect_intensity", 0.0f, 1.0f, 0.05f, false,
        "glow effect intensity brightness opacity 特效强度 辉光 亮度");
    AddToggle(4, "鼠标轨迹", "在鼠标区域显示短暂的光点轨迹", "gameplay.cursor_trail",
        "cursor trail mouse ribbon 鼠标轨迹 光标 拖尾");
    AddToggle(4, "背景柔化", "柔化自定义歌曲背景，让音符更清晰", "graphics.background_blur",
        "blur background frosted cover 背景柔化 模糊 磨砂");
    AddToggle(4, "背景视频舞台", "启用谱面原生硬件加速 MP4 / WebM 动态舞台", "visual.bga_enabled",
        "bga video mp4 webm background stage 背景视频 动态舞台 动画");
    AddSlider(4, "舞台暗化度", "动态视频与夜樱舞台压暗比例 (20% ~ 90%)", "visual.bg_dim", 0.20f, 0.90f, 0.05f, false,
        "dim opacity bga background stage 背景 压暗 舞台暗化 视频压暗");

    // 5: 数据
    AddToggle(5, "保存回放", "正常模式结束后保留输入记录，可在结算观看", "gameplay.save_replays",
        "replay save record skr 回放 录像 保存");
    AddAction(5, "用户数据", "设置、成绩、自制谱面和回放均保存在这里", "打开数据目录", []
    { SDL_OpenURL(("file:///" + Paths::User()).c_str()); },
        "userdata folder directory database path 用户数据 目录 存档文件夹");
    AddAction(5, "存档备份", "包含成绩、设置、回放与自制谱面；创建独立快照", "创建备份", [this] { CreateBackup(); },
        "backup account sync snapshot export sqlite 备份 快照 存档备份");
    AddAction(5, "恢复存档", "选择备份文件夹；恢复前会备份当前存档", "选择备份", [this]
    {
        auto* request = new std::shared_ptr<DialogState>(m_dialog);
        SDL_ShowOpenFolderDialog([](void* data, const char* const* files, int)
        {
            std::unique_ptr<std::shared_ptr<DialogState>> state(static_cast<std::shared_ptr<DialogState>*>(data));
            if (files && files[0])
            { std::lock_guard lock((*state)->mutex); (*state)->directory = files[0]; }
        }, request, nullptr, nullptr, false);
    }, "restore backup import recovery 恢复存档 导入备份 回档");
    AddAction(5, "备份记录", "每个备份包含可独立恢复的 SQLite 快照", "打开备份目录", []
    {
        std::filesystem::create_directories(sakura::utils::Utf8ToPath(Paths::User("backups")));
        SDL_OpenURL(("file:///" + Paths::User("backups")).c_str());
    }, "backup history folder snapshots 备份记录 备份目录");
    AddToggle(5, "自动云端同步", "启动与正式结算后自动幂等合并云端成绩与成就", "online.auto_cloud_sync",
        "backup account sync cloud online auto 云同步 自动同步 账号 备份");
    {
        const long long lastTs = cfg.Get<long long>("online.last_cloud_sync_ts", 0LL);
        std::string syncHint = "合并多设备最高成绩、最早解锁成就与核心键位流速设置";
        if (lastTs > 0)
        {
            const std::time_t tt = static_cast<std::time_t>(lastTs);
            std::tm tmBuf{};
#ifdef _WIN32
            localtime_s(&tmBuf, &tt);
#else
            localtime_r(&tt, &tmBuf);
#endif
            std::ostringstream oss;
            oss << "最近云同步：" << std::put_time(&tmBuf, "%Y-%m-%d %H:%M");
            syncHint = oss.str();
        }
        AddAction(5, "多端云存档", syncHint, "立即云端同步", []
        {
            auto& api = sakura::net::APIClient::GetInstance();
            if (api.GetAuthState() == sakura::net::AuthState::SessionExpired)
            {
                ToastManager::Instance().Show("登录凭据已过期，请先在主菜单右上角验证密码重登", ToastType::Warning, 3.6f);
                return;
            }
            if (!api.IsAuthenticated())
            {
                ToastManager::Instance().Show("请先在主菜单右上角登录在线账号后再进行云同步", ToastType::Info, 3.5f);
                return;
            }
            ToastManager::Instance().Show("正在与云端合并存档...", ToastType::Info, 2.0f);
            api.SyncCloudSaveAsync([](sakura::net::CloudSyncResult res)
            {
                if (!res.ok)
                {
                    ToastManager::Instance().Show("云同步暂不可用：" + res.error, ToastType::Warning, 3.8f);
                    return;
                }
                ToastManager::Instance().Show(
                    "云端同步完成 · 上传更新 " + std::to_string(res.scoresPushed)
                    + " 项 / 拉取恢复 " + std::to_string(res.scoresPulled + res.achievementsPulled) + " 项",
                    ToastType::Success, 4.0f);
            });
        }, "backup account sync cloud save roaming 云存档 云同步 账号 多端");
    }
    AddToggle(5, "自动检查更新", "启动时后台静默检测 GitHub Releases 新版本", "online.auto_check_updates",
        "update check version release auto 自动更新 检查更新 版本");
    AddAction(5, "版本更新", std::string("当前版本 v") + SAKURA_VERSION_STRING + " · 后台核验 SHA-256 并执行原子热更新", "检查并热更新", []
    {
        static std::atomic<bool> s_updateBusy{ false };
        if (s_updateBusy.exchange(true))
        {
            ToastManager::Instance().Show("更新任务正在后台执行中，请稍候...", ToastType::Info, 2.5f);
            return;
        }
        ToastManager::Instance().Show("正在后台检查最新版本...", ToastType::Info, 2.2f);
        Updater::GetInstance().CheckAsync(SAKURA_VERSION_STRING, [](const UpdateCheckResult& res)
        {
            if (!res.ok)
            {
                s_updateBusy.store(false);
                ToastManager::Instance().Show("检查更新不可用：" + res.error, ToastType::Warning, 3.8f);
                return;
            }
            if (!res.hasUpdate)
            {
                s_updateBusy.store(false);
                ToastManager::Instance().Show(std::string("当前已是最新版本 (v") + SAKURA_VERSION_STRING + ")", ToastType::Success, 3.2f);
                return;
            }

            ToastManager::Instance().Show(
                "发现新版本 " + res.latestVer + " · 正在后台流式下载并核验 SHA-256...",
                ToastType::Info, 4.5f);

            const char* basePath = SDL_GetBasePath();
            const std::filesystem::path appDir = (basePath && *basePath)
                ? sakura::utils::Utf8ToPath(basePath)
                : std::filesystem::current_path();
            const auto installMode = Updater::DetectInstallMode(appDir);
            const std::filesystem::path stagingDir = sakura::utils::Utf8ToPath(Paths::User("updates")) / sakura::utils::Utf8ToPath(res.latestVer);

            auto progressNotified = std::make_shared<bool>(false);
            auto onProgress = [progressNotified, ver = res.latestVer](float ratio)
            {
                if (!*progressNotified && ratio >= 0.5f && ratio < 1.0f)
                {
                    *progressNotified = true;
                    ToastManager::Instance().Show(
                        "正在下载更新包 " + ver + " (50%+)...",
                        ToastType::Info, 2.2f);
                }
            };

            auto onComplete = [res](StagedUpdateResult staged)
            {
                s_updateBusy.store(false);
                if (!staged.ok)
                {
                    ToastManager::Instance().Show(
                        "自动热更新未完成（" + staged.error + "），正在打开发布页",
                        ToastType::Warning, 4.5f);
                    SDL_OpenURL(res.releaseUrl.c_str());
                    return;
                }

                ToastManager::Instance().Show(
                    "校验通过，正在原子热替换并重启 Sakura...",
                    ToastType::Success, 4.0f);
                if (Updater::LaunchHotSwapScript(staged.scriptPath))
                {
                    SDL_Event q{};
                    q.type = SDL_EVENT_QUIT;
                    SDL_PushEvent(&q);
                }
                else
                {
                    SDL_OpenURL(res.releaseUrl.c_str());
                }
            };

            Updater::GetInstance().DownloadAndStageUpdateAsync(
                res, installMode, appDir, stagingDir, std::move(onProgress), std::move(onComplete));
        });
    }, "update upgrade version hot-swap sha256 版本更新 热更新 升级");

    if (m_scrollPanel)
    {
        m_scrollPanel->SetBottomSafePadding(kBottomSafePadding);
        m_scrollPanel->SetReducedMotion(cfg.Get<bool>("graphics.reduced_motion", false));
    }
    RebuildVisibleRows();
    SyncVisibleLayout();
}

void SceneSettings::SyncAudio()
{
    auto& cfg = Config::GetInstance();
    auto& audio = sakura::audio::AudioManager::GetInstance();
    audio.SetMasterVolume(cfg.Get<float>("audio.master_volume", 1.0f));
    audio.SetMusicVolume(cfg.Get<float>("audio.music_volume", 0.8f));
    audio.SetSFXVolume(cfg.Get<float>("audio.sfx_volume", 0.8f));
    audio.SetHitsoundVolume(cfg.Get<float>("audio.hitsound_volume", 0.85f));
    audio.SetUISFXVolume(cfg.Get<float>("audio.ui_sfx_volume", 0.75f));
}

bool SceneSettings::Save()
{
    PreserveActiveAuthEndpointInConfig();
    Config::GetInstance().Set("online.settings_updated_at", static_cast<long long>(std::time(nullptr)));
    if (!Config::GetInstance().Save())
    { ToastManager::Instance().Show("设置保存失败，请检查目录权限与剩余空间", ToastType::Error); return false; }
    m_saved = StripLegacyOnlineCredentials(Config::GetInstance().GetRoot());
    m_dirty = false;
    if (Config::GetInstance().Get<bool>("online.auto_cloud_sync", true) &&
        sakura::net::APIClient::GetInstance().IsAuthenticated())
    {
        sakura::net::APIClient::GetInstance().SyncCloudSaveAsync();
    }
    ToastManager::Instance().Show("设置已保存", ToastType::Success);
    return true;
}

void SceneSettings::OnExit()
{
    if (m_searchInput)
        m_searchInput->SetFocused(false);
    CloseAllDropdowns();
    m_draggingSlider = nullptr;
    m_focusNav.Clear();
    TooltipManager::Instance().ClearImmediate();
    if (m_dirty)
    {
        RestoreConfigPreservingAuth(m_saved);
        std::string savedSkin = Config::GetInstance().Get<std::string>("graphics.skin_path", "moonlit_sakura");
        if (savedSkin.empty()) savedSkin = "moonlit_sakura";
        SkinManager::GetInstance().SetActiveSkin(savedSkin);
        SyncAudio();
        sakura::audio::AudioManager::GetInstance().RefreshLoudnessNormalization();
        sakura::audio::AudioManager::GetInstance().LoadHitsoundSet(Config::GetInstance().Get<std::string>("audio.hitsound", "default"));
    }
}

void SceneSettings::Back()
{
    if (m_dirty) { ShowModal(1); return; }
    m_manager.SwitchScene(std::make_unique<SceneMenu>(m_manager), TransitionType::SlideRight, 0.25f);
}

bool SceneSettings::CanClose(){
    if(!m_dirty)return true;
    m_closeRequested=true;ShowModal(1);return false;
}

void SceneSettings::ShowModal(int kind)
{
    CloseAllDropdowns();
    if (m_searchInput)
        m_searchInput->SetFocused(false);
    m_draggingSlider = nullptr;
    m_modal = kind;
    m_modalButtons.clear();
    m_modalButtons.push_back(MakeButton({0.29f,0.59f,0.13f,0.05f}, "取消", m_font, [this] { m_modal = 0; m_closeRequested=false; }));
    if (kind == 1)
        m_modalButtons.push_back(MakeButton({0.44f,0.59f,0.13f,0.05f}, "放弃修改", m_font, [this]
        { if(m_closeRequested){RestoreConfigPreservingAuth(m_saved);std::string savedSkin=Config::GetInstance().Get<std::string>("graphics.skin_path","moonlit_sakura");if(savedSkin.empty())savedSkin="moonlit_sakura";SkinManager::GetInstance().SetActiveSkin(savedSkin);m_dirty=false;SDL_Event quit{};quit.type=SDL_EVENT_QUIT;SDL_PushEvent(&quit);}else m_manager.SwitchScene(std::make_unique<SceneMenu>(m_manager), TransitionType::Fade, 0.25f); }));
    m_modalButtons.push_back(MakeButton({0.59f,0.59f,0.13f,0.05f}, kind == 1 ? "保存并返回" : "确认", m_font, [this, kind]
    {
        if (kind == 1) { if (Save()) { m_modal = 0; if(m_closeRequested){SDL_Event quit{};quit.type=SDL_EVENT_QUIT;SDL_PushEvent(&quit);}else Back(); } }
        if (kind == 2)
        {
            ResetConfigToDefaultsPreservingAuth(); m_dirty = true; m_modal = 0;
            SkinManager::GetInstance().SetActiveSkin(Config::GetInstance().Get<std::string>("graphics.skin_path", "moonlit_sakura"));
            SyncAudio();
            sakura::audio::AudioManager::GetInstance().RefreshLoudnessNormalization();
            sakura::audio::AudioManager::GetInstance().LoadHitsoundSet(Config::GetInstance().Get<std::string>("audio.hitsound", "default"));
            BuildPages();
        }
        if (kind == 3) { RestoreBackup(); m_modal = 0; }
    }));
    VisualStyle::ApplyButton(m_modalButtons.back().get(), ButtonVariant::Primary);
}

bool SceneSettings::CreateBackup()
{
    try
    {
        const std::filesystem::path folder = sakura::utils::Utf8ToPath(
            Paths::User("backups/" + std::to_string(std::time(nullptr)) + "-" + std::to_string(SDL_GetTicks())));
        std::filesystem::create_directories(folder);
        const nlohmann::json sanitizedSettings = StripLegacyOnlineCredentials(Config::GetInstance().GetRoot());
        const bool ok = sakura::data::Database::GetInstance().BackupTo(sakura::utils::PathToUtf8(folder / "sakura.db")) &&
            sakura::utils::AtomicWrite(folder / "settings.json", sanitizedSettings.dump(2));
        const std::filesystem::path replaysDir = sakura::utils::Utf8ToPath(Paths::User("replays"));
        if (std::filesystem::exists(replaysDir))
            std::filesystem::copy(replaysDir, folder / "replays", std::filesystem::copy_options::recursive);
        const std::filesystem::path chartsDir = sakura::utils::Utf8ToPath(Paths::User("charts"));
        if (std::filesystem::exists(chartsDir))
            std::filesystem::copy(chartsDir, folder / "charts", std::filesystem::copy_options::recursive | std::filesystem::copy_options::skip_symlinks);
        if(ok)m_lastBackupDirectory=sakura::utils::PathToUtf8(folder);
        ToastManager::Instance().Show(ok ? "存档备份已创建" : "备份失败", ok ? ToastType::Success : ToastType::Error);
        return ok;
    }
    catch (const std::exception&) { ToastManager::Instance().Show("备份失败，请检查存储空间", ToastType::Error); return false; }
}

void SceneSettings::RestoreBackup()
{
    const auto before = StripLegacyOnlineCredentials(Config::GetInstance().GetRoot());
    bool changedDatabase=false;
    const std::filesystem::path staging=sakura::utils::Utf8ToPath(Paths::User("restore-staging-"+std::to_string(SDL_GetTicksNS())));
    std::vector<std::string> swapped;
    try
    {
        const std::filesystem::path folder = sakura::utils::Utf8ToPath(m_restoreDirectory);
        std::string rawSettings;
        if (!sakura::utils::ReadFileBytes(folder / "settings.json", rawSettings))
            throw std::runtime_error("设置文件读取失败");
        auto settings = nlohmann::json::parse(sakura::utils::NormalizeToUtf8(rawSettings));
        if (!settings.is_object())throw std::runtime_error("设置格式无效");
        if(!CreateBackup())return;
        if (!sakura::data::Database::GetInstance().RestoreFrom(sakura::utils::PathToUtf8(folder / "sakura.db")))
            throw std::runtime_error("备份数据库无效");
        changedDatabase=true;
        std::filesystem::create_directories(staging);
        // Stage complete folders before replacing any active files. Earlier backups
        // may not contain charts; preserve that directory when it is absent.
        for(const std::string name:{"replays","charts"})if(std::filesystem::is_directory(folder/name)){
            std::filesystem::copy(folder/name,staging/name,std::filesystem::copy_options::recursive|std::filesystem::copy_options::skip_symlinks);
            const auto live=sakura::utils::Utf8ToPath(Paths::User(name));
            if(std::filesystem::exists(live))std::filesystem::rename(live,staging/(name+".old"));
            swapped.push_back(name);
            std::filesystem::rename(staging/name,live);
        }
        auto relocate=[&](auto&& self,nlohmann::json& value)->void{
            if(value.is_object())for(auto& item:value.items())self(self,item.value());
            else if(value.is_string()){
                const std::filesystem::path old=sakura::utils::Utf8ToPath(value.get<std::string>());
                if(sakura::utils::PathToUtf8(old.extension())==".skr") {const auto local=sakura::utils::Utf8ToPath(Paths::User("replays"))/old.filename();if(std::filesystem::exists(local))value=sakura::utils::PathToUtf8(local);}
            }
        };
        relocate(relocate,settings);
        RestoreConfigPreservingAuth(settings);
        if(!Config::GetInstance().SaveForce())throw std::runtime_error("设置无法写入");
        m_saved = StripLegacyOnlineCredentials(Config::GetInstance().GetRoot()); m_dirty = false;
        std::string restoredSkin = Config::GetInstance().Get<std::string>("graphics.skin_path", "moonlit_sakura");
        if (restoredSkin.empty()) restoredSkin = "moonlit_sakura";
        SkinManager::GetInstance().SetActiveSkin(restoredSkin);
        SyncAudio(); BuildPages();
        sakura::audio::AudioManager::GetInstance().LoadHitsoundSet(Config::GetInstance().Get<std::string>("audio.hitsound","default"));
        std::error_code cleanup;std::filesystem::remove_all(staging,cleanup);
        ToastManager::Instance().Show("存档已恢复，原存档与在线登录态已保留", ToastType::Success);
    }
    catch (const std::exception& error) {
        bool filesRecovered=true;
        for(auto it=swapped.rbegin();it!=swapped.rend();++it){
            std::error_code ec;const auto live=sakura::utils::Utf8ToPath(Paths::User(*it));
            if(std::filesystem::exists(live))std::filesystem::remove_all(live,ec);
            if(!ec && std::filesystem::exists(staging/(*it+".old")))std::filesystem::rename(staging/(*it+".old"),live,ec);
            filesRecovered &= !ec;
        }
        const bool recovered=!changedDatabase || sakura::data::Database::GetInstance().RestoreFrom(sakura::utils::PathToUtf8(sakura::utils::Utf8ToPath(m_lastBackupDirectory)/"sakura.db"));
        RestoreConfigPreservingAuth(before);Config::GetInstance().SaveForce();SyncAudio();
        if(filesRecovered){std::error_code ec;std::filesystem::remove_all(staging,ec);}
        ToastManager::Instance().Show(recovered && filesRecovered ? std::string("恢复未完成，原记录已保留：")+error.what() : "恢复失败，请从备份目录恢复原存档",ToastType::Error,6);
    }
}

void SceneSettings::OnUpdate(float dt)
{
    if (m_topBar) m_topBar->Update(dt);
    {
        std::lock_guard lock(m_dialog->mutex);
        if (!m_dialog->directory.empty())
        {
            m_restoreDirectory = std::move(m_dialog->directory);
            m_dialog->directory.clear();
            ShowModal(3);
        }
    }

    const float safeDt = (std::isfinite(dt) && dt > 0.0f) ? dt : 0.0f;
    const bool reducedMotion = Config::GetInstance().Get<bool>("graphics.reduced_motion", false);
    if (!reducedMotion)
    {
        m_previewTime += safeDt;
        if (m_previewTime > 3600.0f)
            m_previewTime = std::fmod(m_previewTime, 60.0f);
    }
    m_audioPreviewPulse = std::max(0.0f, m_audioPreviewPulse - safeDt * 3.2f);

    if (m_listening >= 0 && (m_listenTime += safeDt) > 6.0f)
        m_listening = -1;

    for (int i = 0; i < 6; ++i)
    {
        const bool activeTab = (!m_isSearching && i == m_page);
        VisualStyle::ApplyButton(m_tabs[static_cast<std::size_t>(i)].get(), activeTab ? ButtonVariant::Primary : ButtonVariant::Secondary);
        m_tabs[static_cast<std::size_t>(i)]->Update(safeDt);
    }

    SyncWindowModeControl();
    for (int i = 0; i < 7 && static_cast<std::size_t>(i) < m_pages[2].size(); ++i)
    {
        if (auto* keyBtn = dynamic_cast<Button*>(m_pages[2][static_cast<std::size_t>(i)].control.get()))
        {
            keyBtn->SetText(m_listening == i
                ? "请按键…"
                : SDL_GetScancodeName(static_cast<SDL_Scancode>(m_keys[static_cast<std::size_t>(i)])));
        }
    }

    if (m_searchInput)
        m_searchInput->Update(safeDt);
    if (m_clearSearchBtn)
    {
        m_clearSearchBtn->SetOpacity((!m_searchQuery.empty() || (m_searchInput && m_searchInput->IsFocused())) ? 1.0f : 0.55f);
        m_clearSearchBtn->Update(safeDt);
    }

    if (m_scrollPanel)
    {
        m_scrollPanel->SetReducedMotion(reducedMotion);
        m_scrollPanel->Update(safeDt);
        if (!m_isSearching)
            m_tabScrollOffsets[static_cast<std::size_t>(m_page)] = m_scrollPanel->GetScrollTarget();
    }
    SyncVisibleLayout();

    for (const VisibleRowRef& ref : m_visibleRows)
    {
        Row& row = m_pages[static_cast<std::size_t>(ref.pageIndex)][ref.rowIndex];
        if (row.control)
            row.control->Update(safeDt);
    }
    for (auto& button : m_footer) button->Update(safeDt);
    for (auto& button : m_modalButtons) button->Update(safeDt);
}

void SceneSettings::OnEvent(const SDL_Event& event)
{
    if (event.type == SDL_EVENT_MOUSE_MOTION)
        m_focusNav.OnPointerMoved();

    if (CommandPalette::Instance().IsOpen())
        return;

    if (!m_modal && m_listening < 0 && m_topBar && m_topBar->HandleEvent(event))
        return;

    if (m_modal)
    {
        if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_ESCAPE)
        {
            m_modal = 0;
            m_closeRequested = false;
        }
        else
        {
            for (auto& button : m_modalButtons)
            {
                if (button->HandleEvent(event))
                    break;
            }
        }
        return;
    }

    // Key rebinding capture takes top priority before shortcuts/search
    if (m_listening >= 0)
    {
        if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat)
        {
            const int code = event.key.scancode;
            if (code == SDL_SCANCODE_ESCAPE && m_listening != 5)
            {
                m_listening = -1;
                return;
            }
            const int curListeningKey = m_keys[static_cast<std::size_t>(m_listening)];
            const bool conflict = code == SDL_SCANCODE_F11 || code == SDL_SCANCODE_UNKNOWN ||
                (code == SDL_SCANCODE_ESCAPE && m_listening != 5) ||
                std::any_of(m_keys.begin(), m_keys.end(), [curListeningKey, code](int value) {
                    return value == code && value != curListeningKey;
                });
            if (conflict)
            {
                ToastManager::Instance().Show("此按键已使用或为系统保留，请换一个", ToastType::Warning);
            }
            else
            {
                m_keys[static_cast<std::size_t>(m_listening)] = code;
                Config::GetInstance().Set(keyNames[m_listening], code);
                m_dirty = true;
                m_listening = -1;
            }
        }
        return;
    }

    SyncVisibleLayout();

    // 1. Expanded Dropdown overlay priority (even when popup extends below ScrollPanel viewport)
    if (Dropdown* openDropdown = FindExpandedDropdown())
    {
        const bool isPointerOrWheel =
            event.type == SDL_EVENT_MOUSE_MOTION ||
            event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
            event.type == SDL_EVENT_MOUSE_BUTTON_UP ||
            event.type == SDL_EVENT_MOUSE_WHEEL;

        if (openDropdown->HandleEvent(event))
            return;

        if (event.type == SDL_EVENT_MOUSE_WHEEL)
        {
            openDropdown->Close();
            return;
        }

        if (isPointerOrWheel)
            return;
    }

    // 2. Global Ctrl+S / Ctrl+F shortcuts before TextInput
    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat)
    {
        const int code = event.key.scancode;
        const bool ctrl = (event.key.mod & SDL_KMOD_CTRL) != 0;
        if (ctrl && code == SDL_SCANCODE_S)
        {
            Save();
            return;
        }
        if (ctrl && code == SDL_SCANCODE_F)
        {
            CloseAllDropdowns();
            if (m_searchInput)
                m_searchInput->SetFocused(true);
            return;
        }
    }

    // 3. Active ScrollPanel scrollbar drag or active Slider drag capture
    if (m_scrollPanel && m_scrollPanel->IsScrollbarDragging())
    {
        if (m_scrollPanel->HandleEvent(event))
        {
            SyncVisibleLayout();
            return;
        }
    }
    if (m_draggingSlider)
    {
        if (event.type == SDL_EVENT_MOUSE_MOTION)
        {
            m_draggingSlider->HandleEvent(event);
            return;
        }
        if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT)
        {
            m_draggingSlider->HandleEvent(event);
            m_draggingSlider = nullptr;
            return;
        }
    }

    // 4. Search input & clear button
    if (m_clearSearchBtn && (!m_searchQuery.empty() || (m_searchInput && m_searchInput->IsFocused())))
    {
        if (m_clearSearchBtn->HandleEvent(event))
            return;
    }
    if (m_searchInput && m_searchInput->HandleEvent(event))
        return;

    // 5. Keyboard navigation & scene shortcuts
    if (event.type == SDL_EVENT_KEY_DOWN)
    {
        const int code = event.key.scancode;
        const bool searchFocused = (m_searchInput && m_searchInput->IsFocused());
        const bool hasCtrlAlt = (event.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) != 0;
        if (!event.key.repeat && !hasCtrlAlt)
        {
            if (code == SDL_SCANCODE_ESCAPE)
            {
                if (m_isSearching)
                {
                    ClearSearch();
                    return;
                }
                Back();
                return;
            }
            if (!searchFocused && code == SDL_SCANCODE_TAB)
            {
                const bool reverse = (event.key.mod & SDL_KMOD_SHIFT) != 0;
                SyncCategoryFocusNodes();
                if (m_focusNav.GetFocusedId() < 0 || (!m_isSearching && m_focusNav.GetFocusedId() != m_page))
                    m_focusNav.SetFocusedId(m_page, true);
                int nextTab = m_focusNav.StepTab(reverse);
                if (nextTab < 0 || nextTab >= kCategoryCount || (!m_isSearching && nextTab == m_page))
                    nextTab = (m_page + (reverse ? (kCategoryCount - 1) : 1)) % kCategoryCount;
                m_focusNav.SetFocusedId(nextTab, true);
                SwitchToTab(nextTab);
                return;
            }
            if (!searchFocused && m_focusNav.IsKeyboardFocusVisible() &&
                (code == SDL_SCANCODE_RETURN || code == SDL_SCANCODE_KP_ENTER || code == SDL_SCANCODE_SPACE))
            {
                const int fid = m_focusNav.GetFocusedId();
                if (fid >= 0 && fid < kCategoryCount && m_tabs[static_cast<std::size_t>(fid)])
                    m_tabs[static_cast<std::size_t>(fid)]->Activate();
                return;
            }
        }

        const int visCount = static_cast<int>(m_visibleRows.size());
        if (!searchFocused && !hasCtrlAlt)
        {
            if (!m_isSearching && (m_focusedVisibleIndex < 0 || m_focusNav.IsKeyboardFocusVisible()) &&
                (code == SDL_SCANCODE_UP || code == SDL_SCANCODE_DOWN))
            {
                SyncCategoryFocusNodes();
                if (m_focusNav.GetFocusedId() < 0 || m_focusNav.GetFocusedId() != m_page)
                    m_focusNav.SetFocusedId(m_page, true);
                const FocusDirection dir = (code == SDL_SCANCODE_UP) ? FocusDirection::Up : FocusDirection::Down;
                int nextTab = m_focusNav.StepDirection(dir);
                if (nextTab >= 0 && nextTab < kCategoryCount)
                {
                    m_focusNav.SetFocusedId(nextTab, true);
                    SwitchToTab(nextTab);
                }
                return;
            }
            if (code == SDL_SCANCODE_RIGHT && visCount > 0 && m_focusedVisibleIndex < 0)
            {
                m_focusedVisibleIndex = 0;
                m_focusNav.OnPointerMoved();
                EnsureFocusedRowVisible();
                return;
            }
            if (code == SDL_SCANCODE_LEFT && m_focusedVisibleIndex >= 0)
            {
                m_focusedVisibleIndex = -1;
                m_focusNav.SetFocusedId(m_page, true);
                return;
            }
        }

        if (visCount > 0)
        {
            if (code == SDL_SCANCODE_UP)
            {
                m_focusedVisibleIndex = (m_focusedVisibleIndex <= 0) ? 0 : (m_focusedVisibleIndex - 1);
                EnsureFocusedRowVisible();
                return;
            }
            if (code == SDL_SCANCODE_DOWN)
            {
                m_focusedVisibleIndex = (m_focusedVisibleIndex < 0) ? 0 : std::min(visCount - 1, m_focusedVisibleIndex + 1);
                EnsureFocusedRowVisible();
                return;
            }
            if (code == SDL_SCANCODE_PAGEUP)
            {
                const int base = (m_focusedVisibleIndex < 0) ? 0 : m_focusedVisibleIndex;
                m_focusedVisibleIndex = std::max(0, base - 6);
                EnsureFocusedRowVisible();
                return;
            }
            if (code == SDL_SCANCODE_PAGEDOWN)
            {
                const int base = (m_focusedVisibleIndex < 0) ? 0 : m_focusedVisibleIndex;
                m_focusedVisibleIndex = std::min(visCount - 1, base + 6);
                EnsureFocusedRowVisible();
                return;
            }
            if (!searchFocused && code == SDL_SCANCODE_HOME)
            {
                m_focusedVisibleIndex = 0;
                EnsureFocusedRowVisible();
                return;
            }
            if (!searchFocused && code == SDL_SCANCODE_END)
            {
                m_focusedVisibleIndex = visCount - 1;
                EnsureFocusedRowVisible();
                return;
            }
        }
    }

    // 6. Left tabs & bottom footer buttons
    for (auto& button : m_tabs)
    {
        if (button && button->HandleEvent(event))
            return;
    }
    for (auto& button : m_footer)
    {
        if (button && button->HandleEvent(event))
            return;
    }

    // 7. ScrollPanel wheel & scrollbar interaction + viewport-clipped row controls
    const NormPoint pt = ResolvePointerNorm(event);
    const bool insideViewport = m_scrollPanel && m_scrollPanel->IsPointInsideViewport(pt.x, pt.y);

    if (event.type == SDL_EVENT_MOUSE_WHEEL)
    {
        if (m_scrollPanel && m_scrollPanel->HandleEvent(event))
        {
            SyncVisibleLayout();
            return;
        }
        return;
    }

    // Let ScrollPanel claim scrollbar track/thumb clicks & hover first
    if (m_scrollPanel && m_scrollPanel->HandleEvent(event))
    {
        SyncVisibleLayout();
        return;
    }

    const bool isPointerEvent =
        event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
        event.type == SDL_EVENT_MOUSE_BUTTON_UP ||
        event.type == SDL_EVENT_MOUSE_MOTION;

    if (isPointerEvent && !insideViewport)
    {
        // Clear stale hover/press states safely on controls whose bounds do not contain pt
        if (event.type == SDL_EVENT_MOUSE_MOTION || event.type == SDL_EVENT_MOUSE_BUTTON_UP)
        {
            for (const VisibleRowRef& ref : m_visibleRows)
            {
                Row& row = m_pages[static_cast<std::size_t>(ref.pageIndex)][ref.rowIndex];
                if (row.control && !row.control->HitTest(pt.x, pt.y))
                    row.control->HandleEvent(event);
            }
        }
        return;
    }

    for (std::size_t i = 0; i < m_visibleRows.size(); ++i)
    {
        const VisibleRowRef ref = m_visibleRows[i];
        Row& row = m_pages[static_cast<std::size_t>(ref.pageIndex)][ref.rowIndex];
        if (!row.control)
            continue;
        if (row.control->HandleEvent(event))
        {
            m_focusedVisibleIndex = static_cast<int>(i);
            if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT)
            {
                if (auto* slider = dynamic_cast<Slider*>(row.control.get()))
                    m_draggingSlider = slider;
            }
            return;
        }
    }
}

void SceneSettings::RenderLivePreviewStrip(Renderer& renderer) const
{
    const auto& palette = Theme::GetInstance().Colors();
    const auto& cfg = Config::GetInstance();
    const bool reducedMotion = cfg.Get<bool>("graphics.reduced_motion", false);

    int previewPage = m_page;
    if (m_isSearching && !m_visibleRows.empty())
    {
        const int focusIdx = (m_focusedVisibleIndex >= 0 &&
                              m_focusedVisibleIndex < static_cast<int>(m_visibleRows.size()))
            ? m_focusedVisibleIndex
            : 0;
        previewPage = m_visibleRows[static_cast<std::size_t>(focusIdx)].pageIndex;
    }

    const auto& activeSkin = SkinManager::GetInstance().GetActiveSkin();
    const bool isSkinStageSection = (previewPage == 3 || previewPage == 4);
    VisualStyle::DrawGlassCard(
        renderer,
        kPreviewStripRect,
        isSkinStageSection ? Color{ 20, 24, 46, 222 } : Color{ 16, 20, 38, 214 },
        Color{ 11, 15, 29, 232 },
        isSkinStageSection ? SkinToColor(activeSkin.judgeLine, 0.58f) : Color{ 216, 196, 232, 96 },
        Color{ 126, 138, 182, 52 },
        0.009f,
        0.28f);

    const float stripMidY = kPreviewStripRect.y + kPreviewStripRect.height * 0.5f;

    if (previewPage == 1)
    {
        // Audio low-latency pipeline badge + animated L/R stereo output level bars
        const std::string pipeText = FormatAudioPipelineSummary();
        VisualStyle::DrawBadgePill(
            renderer,
            { kPreviewStripRect.x + 0.008f, kPreviewStripRect.y + 0.005f, 0.242f, 0.028f },
            pipeText,
            m_font,
            0.0142f,
            Color{ 30, 24, 52, 220 },
            palette.gildedHairline,
            palette.accent);

        auto& am = sakura::audio::AudioManager::GetInstance();
        const float masterVol = std::clamp(cfg.Get<float>("audio.master_volume", 1.0f), 0.0f, 1.0f);
        const float musicVol  = std::clamp(cfg.Get<float>("audio.music_volume", 0.8f), 0.0f, 1.0f);
        const float hsVol     = std::clamp(cfg.Get<float>("audio.hitsound_volume", 0.85f), 0.0f, 1.0f);
        const float uiVol     = std::clamp(cfg.Get<float>("audio.ui_sfx_volume", 0.75f), 0.0f, 1.0f);
        const bool bgmActive  = am.IsPlaying() && !am.IsPaused();

        const float baseSignal = bgmActive ? (0.28f + 0.52f * musicVol) : (0.14f + 0.34f * std::max(hsVol, uiVol));
        const float waveL = reducedMotion ? 0.76f : (0.68f + 0.32f * std::sin(m_previewTime * 7.4f) * std::cos(m_previewTime * 2.9f));
        const float waveR = reducedMotion ? 0.72f : (0.68f + 0.32f * std::sin(m_previewTime * 6.7f + 0.85f) * std::cos(m_previewTime * 3.3f));
        const float levelL = std::clamp(masterVol * std::max(baseSignal * waveL, m_audioPreviewPulse * 0.96f), 0.0f, 1.0f);
        const float levelR = std::clamp(masterVol * std::max(baseSignal * waveR, m_audioPreviewPulse * 0.90f), 0.0f, 1.0f);

        const float meterX = kPreviewStripRect.x + 0.274f;
        const float meterW = 0.275f;
        const float barH   = 0.0085f;
        const float topBarY = kPreviewStripRect.y + 0.0085f;
        const float botBarY = kPreviewStripRect.y + 0.0210f;

        renderer.DrawText(m_font, "L", meterX - 0.015f, topBarY - 0.003f, 0.013f, palette.textDim);
        renderer.DrawText(m_font, "R", meterX - 0.015f, botBarY - 0.003f, 0.013f, palette.textDim);

        renderer.DrawRoundedRect({ meterX, topBarY, meterW, barH }, 0.004f, Color{ 18, 24, 42, 210 }, true, 6);
        renderer.DrawRoundedRect({ meterX, botBarY, meterW, barH }, 0.004f, Color{ 18, 24, 42, 210 }, true, 6);

        if (levelL > 0.005f)
        {
            renderer.DrawRoundedGradientRect(
                { meterX, topBarY, std::max(0.008f, meterW * levelL), barH },
                0.004f,
                Color{ 132, 224, 248, 235 },
                Color{ 246, 172, 204, 245 },
                Color{ 112, 198, 238, 235 },
                Color{ 250, 216, 157, 245 },
                6,
                true);
        }
        if (levelR > 0.005f)
        {
            renderer.DrawRoundedGradientRect(
                { meterX, botBarY, std::max(0.008f, meterW * levelR), barH },
                0.004f,
                Color{ 132, 224, 248, 235 },
                Color{ 246, 172, 204, 245 },
                Color{ 112, 198, 238, 235 },
                Color{ 250, 216, 157, 245 },
                6,
                true);
        }

        const int offsetMs = cfg.Get<int>("audio.global_offset_ms", 0);
        std::ostringstream rightInfo;
        rightInfo << "主音量 " << static_cast<int>(std::round(masterVol * 100.0f))
                  << "% · 偏移 " << (offsetMs >= 0 ? "+" : "") << offsetMs << " ms";
        renderer.DrawText(
            m_font,
            rightInfo.str(),
            kPreviewStripRect.x + kPreviewStripRect.width - 0.012f,
            stripMidY - 0.0085f,
            0.0150f,
            palette.textDim,
            TextAlign::Right);
        return;
    }

    if (previewPage == 0)
    {
        // Gameplay: falling mini-note + pulsing mouse approach ring + HUD anchor schematic
        const auto& skin = SkinManager::GetInstance().GetActiveSkin();
        const float noteSpeed     = std::clamp(cfg.Get<float>("gameplay.note_speed", 5.0f), 0.5f, 15.0f);
        const int   approachMs    = std::clamp(cfg.Get<int>("gameplay.mouse_approach_ms", 900), 400, 2000);
        const float bgDim         = std::clamp(cfg.Get<float>("gameplay.background_dim", 0.65f), 0.0f, 1.0f);
        const float laneOpacity   = std::clamp(cfg.Get<float>("gameplay.lane_opacity", 0.85f), 0.2f, 1.0f);
        const bool  glowOn        = cfg.Get<bool>("graphics.glow", true);
        const float fxIntensity   = std::clamp(cfg.Get<float>("graphics.effect_intensity", 1.0f), 0.0f, 1.0f);
        const float effectiveGlow = glowOn ? fxIntensity : 0.0f;

        // 1. Mini stage lane & falling/gliding note toward judge line
        const NormRect miniLane{ kPreviewStripRect.x + 0.008f, kPreviewStripRect.y + 0.005f, 0.138f, 0.028f };
        const uint8_t stageLit = ClampByte((1.0f - bgDim) * 95.0f + 14.0f);
        renderer.DrawRoundedRect(miniLane, 0.005f, Color{ stageLit, ClampByte(stageLit * 0.78f), ClampByte(stageLit * 1.28f), 235 }, true, 6);
        renderer.DrawRoundedRect(
            { miniLane.x + 0.004f, miniLane.y + 0.003f, miniLane.width - 0.008f, miniLane.height - 0.006f },
            0.004f,
            Color{ 22, 28, 52, ClampByte(laneOpacity * 225.0f) },
            true,
            6);

        const float judgeX = miniLane.x + miniLane.width - 0.018f;
        renderer.DrawLine(
            judgeX,
            miniLane.y + 0.003f,
            judgeX,
            miniLane.y + miniLane.height - 0.003f,
            SkinToColor(skin.judgeLine),
            0.0018f);

        const float notePhase = reducedMotion
            ? 0.66f
            : std::fmod(m_previewTime * (0.42f + noteSpeed * 0.16f), 1.0f);
        const float noteX = (miniLane.x + 0.012f) + notePhase * (judgeX - (miniLane.x + 0.018f));
        if (effectiveGlow > 0.02f)
        {
            renderer.SetBlendMode(BlendMode::Additive);
            renderer.DrawRadialGradient(
                noteX + 0.004f,
                stripMidY,
                0.014f * (0.6f + 0.6f * effectiveGlow),
                0.011f * (0.6f + 0.6f * effectiveGlow),
                SkinToColor(skin.outerGemTop, 0.45f * effectiveGlow),
                Color{ skin.outerGemTop.r, skin.outerGemTop.g, skin.outerGemTop.b, 0 },
                24);
            renderer.SetBlendMode(BlendMode::Alpha);
        }
        renderer.DrawRoundedGradientRect(
            { noteX, stripMidY - 0.0075f, 0.0085f, 0.015f },
            0.003f,
            SkinToColor(skin.outerGemTop),
            SkinToColor(skin.outerGemTop),
            SkinToColor(skin.outerGemBot),
            SkinToColor(skin.outerGemBot),
            6,
            true);

        std::ostringstream spdText;
        spdText << "流速 " << std::fixed << std::setprecision(1) << noteSpeed;
        renderer.DrawText(m_font, spdText.str(), miniLane.x + miniLane.width + 0.008f, stripMidY - 0.0085f, 0.0145f, palette.text);

        // 2. Pulsing mouse approach ring
        const float ringCX = kPreviewStripRect.x + 0.252f;
        const float approachPeriod = std::clamp(static_cast<float>(approachMs) / 1000.0f, 0.40f, 2.00f);
        const float ringPhase = reducedMotion ? 0.45f : std::fmod(m_previewTime / approachPeriod, 1.0f);
        const float baseR = 0.0065f;
        const float approachR = baseR + (1.0f - ringPhase) * 0.0095f;
        const Color ringCol{
            ClampByte(static_cast<float>(skin.approachStart.r) + (static_cast<float>(skin.approachEnd.r) - static_cast<float>(skin.approachStart.r)) * ringPhase),
            ClampByte(static_cast<float>(skin.approachStart.g) + (static_cast<float>(skin.approachEnd.g) - static_cast<float>(skin.approachStart.g)) * ringPhase),
            ClampByte(static_cast<float>(skin.approachStart.b) + (static_cast<float>(skin.approachEnd.b) - static_cast<float>(skin.approachStart.b)) * ringPhase),
            ClampByte(150.0f + 95.0f * ringPhase)
        };
        renderer.DrawCircleFilled(ringCX, stripMidY, baseR, SkinToColor(skin.circleColor, 0.85f), 28);
        renderer.DrawCircleOutline(ringCX, stripMidY, approachR, ringCol, 0.0014f, 32);
        renderer.DrawText(
            m_font,
            "缩圈 " + std::to_string(approachMs) + "ms",
            ringCX + 0.020f,
            stripMidY - 0.0085f,
            0.0145f,
            palette.text);

        {
            // 3. Mini Dual-Zone Stage HUD Anchor Live Preview Schematic
            const auto anchorPreset = sakura::game::ParseHudAnchorPreset(
                cfg.Get<std::string>(sakura::core::ConfigKeys::kHudAnchorPreset, "center_stage"));
            const auto anchorLayout = sakura::game::ComputeHudAnchorLayout(anchorPreset);
            const NormPoint comboNorm = ExtractHudAnchorComboNorm(anchorLayout, anchorPreset);
            const auto paceMode = sakura::game::ParsePaceTargetMode(
                cfg.Get<std::string>(sakura::core::ConfigKeys::kHudTargetPaceMode, "off"));
            const bool showMsDelta = cfg.Get<bool>(sakura::core::ConfigKeys::kHudShowMsDelta, true);

            const NormRect stageRect{ kPreviewStripRect.x + 0.376f, kPreviewStripRect.y + 0.004f, 0.090f, 0.030f };
            renderer.DrawRoundedRect(stageRect, 0.0045f, Color{ 16, 20, 38, 232 }, true, 6);
            renderer.DrawRoundedRect(
                { stageRect.x + stageRect.width * 0.06f, stageRect.y + 0.003f, stageRect.width * 0.34f, stageRect.height - 0.006f },
                0.0025f, Color{ 28, 36, 66, ClampByte(laneOpacity * 220.0f) }, true, 4);
            renderer.DrawRoundedRect(
                { stageRect.x + stageRect.width * 0.45f, stageRect.y + 0.004f, stageRect.width * 0.49f, stageRect.height - 0.008f },
                0.0025f, Color{ 44, 30, 58, 175 }, true, 4);
            renderer.DrawLine(
                stageRect.x + stageRect.width * 0.06f,
                stageRect.y + stageRect.height * 0.82f,
                stageRect.x + stageRect.width * 0.40f,
                stageRect.y + stageRect.height * 0.82f,
                SkinToColor(skin.judgeLine),
                0.0012f);
            if (paceMode != sakura::game::PaceTargetMode::Off)
            {
                renderer.DrawLine(
                    stageRect.x + stageRect.width * 0.34f,
                    stageRect.y + 0.004f,
                    stageRect.x + stageRect.width * 0.66f,
                    stageRect.y + 0.004f,
                    Color{ 110, 242, 197, 235 },
                    0.0016f);
            }
            renderer.DrawRoundedRectOutlineGradient(stageRect, 0.0045f, palette.gildedHairline, palette.surfaceBorder, 0.0010f, 6);

            const float clampedAx = std::clamp(comboNorm.x, 0.08f, 0.92f);
            const float clampedAy = std::clamp(comboNorm.y, 0.14f, 0.86f);
            const float markerX   = stageRect.x + clampedAx * stageRect.width;
            const float markerY   = stageRect.y + clampedAy * stageRect.height;
            const float pulseR    = reducedMotion
                ? 0.0045f
                : (0.0038f + 0.0014f * (0.5f + 0.5f * std::sin(m_previewTime * 5.2f)));
            renderer.DrawCircleFilled(markerX, markerY, 0.0026f, palette.accent, 16);
            renderer.DrawCircleOutline(markerX, markerY, pulseR, palette.primary, 0.0011f, 20);

            std::ostringstream hudSummary;
            hudSummary << "锚点:" << HudAnchorShortLabel(anchorPreset)
                       << (showMsDelta ? " · ±ms" : "")
                       << " · 配速:" << PaceTargetShortLabel(paceMode)
                       << " · 压暗 " << static_cast<int>(std::round(bgDim * 100.0f)) << "%";
            renderer.DrawText(
                m_font,
                hudSummary.str(),
                kPreviewStripRect.x + kPreviewStripRect.width - 0.012f,
                stripMidY - 0.0085f,
                0.0138f,
                palette.accent,
                TextAlign::Right);
            return;
        }
    }

    if (previewPage == 3 || previewPage == 4)
    {
        const auto& skin = activeSkin;
        const float noteSpeed     = std::clamp(cfg.Get<float>("gameplay.note_speed", 5.0f), 0.5f, 15.0f);
        const int   approachMs    = std::clamp(cfg.Get<int>("gameplay.mouse_approach_ms", 900), 400, 2000);
        const float bgDim         = std::clamp(
            previewPage == 4 ? cfg.Get<float>("visual.bg_dim", 0.55f) : cfg.Get<float>("gameplay.background_dim", 0.65f),
            0.0f, 1.0f);
        const float laneOpacity   = std::clamp(cfg.Get<float>("gameplay.lane_opacity", 0.85f), 0.2f, 1.0f);
        const float effectiveGlow = cfg.Get<bool>("graphics.glow", true)
            ? std::clamp(cfg.Get<float>("graphics.effect_intensity", 1.0f), 0.0f, 1.0f)
            : 0.0f;
        const Uint64 ticksMs = SDL_GetTicks();
        const float animSec  = reducedMotion ? 1.35f : static_cast<float>(ticksMs % 60000ULL) * 0.001f;

        const NormRect stageBox{ kPreviewStripRect.x + 0.007f, kPreviewStripRect.y + 0.004f, 0.286f, 0.030f };
        const uint8_t stageLit = ClampByte((1.0f - bgDim) * 88.0f + 14.0f);
        renderer.DrawRoundedRect(stageBox, 0.0055f,
            Color{ stageLit, ClampByte(stageLit * 0.78f), ClampByte(stageLit * 1.26f), 238 }, true, 6);
        renderer.DrawRoundedRectOutlineGradient(stageBox, 0.0055f,
            SkinToColor(skin.judgeLine, 0.54f), palette.surfaceBorder, 0.0010f, 6);
        renderer.PushClipRect(stageBox);

        // Left Zone: 4K falling tap/hold notes + gilded judgement beam
        const NormRect kbBox{ stageBox.x + 0.004f, stageBox.y + 0.002f, 0.108f, 0.026f };
        renderer.DrawRoundedRect(kbBox, 0.0035f, Color{ 18, 24, 46, ClampByte(laneOpacity * 232.0f) }, true, 4);
        const float laneW  = kbBox.width * 0.25f;
        const float judgeY = kbBox.y + kbBox.height - 0.0045f;
        for (int l = 1; l < 4; ++l)
        {
            const float lx = kbBox.x + laneW * static_cast<float>(l);
            renderer.DrawLine(lx, kbBox.y + 0.002f, lx, judgeY, Color{ 168, 176, 214, 52 }, 0.0009f);
        }
        const float fallRate   = 0.48f + noteSpeed * 0.13f;
        const float holdPhase  = reducedMotion ? 0.52f : std::fmod(animSec * fallRate + 0.34f, 1.0f);
        const float holdHeadY  = (kbBox.y + 0.003f) + holdPhase * (judgeY - (kbBox.y + 0.0065f));
        const float holdTailY  = std::max(kbBox.y + 0.001f, holdHeadY - 0.0115f);
        const float noteW      = laneW - 0.005f;
        renderer.DrawRoundedGradientRect(
            { kbBox.x + laneW + 0.0025f, holdTailY, noteW, std::max(0.003f, holdHeadY - holdTailY) }, 0.002f,
            SkinToColor(skin.innerGemTop, 0.42f), SkinToColor(skin.innerGemTop, 0.42f),
            SkinToColor(skin.innerGemBot, 0.78f), SkinToColor(skin.innerGemBot, 0.78f), 4, true);
        renderer.DrawRoundedGradientRect(
            { kbBox.x + laneW + 0.0020f, holdHeadY - 0.0022f, noteW + 0.001f, 0.0046f }, 0.002f,
            SkinToColor(skin.innerGemTop), SkinToColor(skin.innerGemTop),
            SkinToColor(skin.innerGemBot), SkinToColor(skin.innerGemBot), 4, true);

        const float tapPhase0 = reducedMotion ? 0.74f : std::fmod(animSec * (fallRate * 1.08f), 1.0f);
        const float tapPhase3 = reducedMotion ? 0.26f : std::fmod(animSec * (fallRate * 1.08f) + 0.54f, 1.0f);
        const float tapY0     = (kbBox.y + 0.0025f) + tapPhase0 * (judgeY - (kbBox.y + 0.006f));
        const float tapY3     = (kbBox.y + 0.0025f) + tapPhase3 * (judgeY - (kbBox.y + 0.006f));
        renderer.DrawRoundedGradientRect({ kbBox.x + 0.0025f, tapY0, noteW, 0.0046f }, 0.002f,
            SkinToColor(skin.outerGemTop), SkinToColor(skin.outerGemTop),
            SkinToColor(skin.outerGemBot), SkinToColor(skin.outerGemBot), 4, true);
        renderer.DrawRoundedGradientRect({ kbBox.x + laneW * 3.0f + 0.0025f, tapY3, noteW, 0.0046f }, 0.002f,
            SkinToColor(skin.outerGemTop), SkinToColor(skin.outerGemTop),
            SkinToColor(skin.outerGemBot), SkinToColor(skin.outerGemBot), 4, true);
        if (effectiveGlow > 0.02f)
        {
            renderer.SetBlendMode(BlendMode::Additive);
            renderer.DrawRadialGradient(kbBox.x + kbBox.width * 0.5f, judgeY,
                kbBox.width * 0.52f, 0.006f * (0.6f + 0.6f * effectiveGlow),
                SkinToColor(skin.judgeLine, 0.42f * effectiveGlow),
                Color{ skin.judgeLine.r, skin.judgeLine.g, skin.judgeLine.b, 0 }, 20);
            renderer.SetBlendMode(BlendMode::Alpha);
        }
        renderer.DrawLine(kbBox.x + 0.002f, judgeY, kbBox.x + kbBox.width - 0.002f, judgeY, SkinToColor(skin.judgeLine), 0.0020f);
        renderer.DrawLine(kbBox.x + laneW * 0.8f, judgeY, kbBox.x + laneW * 3.2f, judgeY, SkinToColor(skin.thumbGemTop, 0.90f), 0.0012f);

        // Right Zone: mini silk slider curve + mouse circle & shrinking approach ring
        const float divX = kbBox.x + kbBox.width + 0.005f;
        renderer.DrawLine(divX, stageBox.y + 0.004f, divX, stageBox.y + stageBox.height - 0.004f, palette.gildedHairline, 0.0010f);
        const NormRect msBox{ divX + 0.005f, stageBox.y + 0.002f, 0.160f, 0.026f };
        const std::array<NormPoint, 4> sliderPts = {{
            { msBox.x + 0.007f, stripMidY + 0.0052f },
            { msBox.x + 0.033f, stripMidY - 0.0058f },
            { msBox.x + 0.061f, stripMidY + 0.0058f },
            { msBox.x + 0.087f, stripMidY - 0.0046f }
        }};
        renderer.DrawCatmullRomRibbon(sliderPts.data(), 4, 0.0052f, 0.0042f,
            SkinToColor(skin.sliderCore, 0.94f), SkinToColor(skin.sliderCore, 0.80f),
            SkinToColor(skin.sliderEdge, 0.56f), SkinToColor(skin.sliderEdge, 0.34f), 6, true);
        const float sliderT   = reducedMotion ? 0.55f : (0.5f - 0.5f * std::cos(animSec * 3.1f));
        const float segPos    = std::clamp(sliderT, 0.0f, 0.999f) * 3.0f;
        const std::size_t sId = std::min<std::size_t>(2U, static_cast<std::size_t>(segPos));
        const float segF      = segPos - static_cast<float>(sId);
        renderer.DrawCircleFilled(
            sliderPts[sId].x + (sliderPts[sId + 1U].x - sliderPts[sId].x) * segF,
            sliderPts[sId].y + (sliderPts[sId + 1U].y - sliderPts[sId].y) * segF,
            0.0034f, SkinToColor(skin.sliderCore), 20);

        const float ringCX     = msBox.x + 0.130f;
        const float appPeriod  = std::clamp(static_cast<float>(approachMs) / 1000.0f, 0.40f, 2.00f);
        const float ringPhase  = reducedMotion ? 0.42f : std::fmod(animSec / appPeriod, 1.0f);
        const float approachR  = 0.0056f + (1.0f - ringPhase) * 0.0058f;
        const Color ringCol{
            ClampByte(static_cast<float>(skin.approachStart.r) + (static_cast<float>(skin.approachEnd.r) - static_cast<float>(skin.approachStart.r)) * ringPhase),
            ClampByte(static_cast<float>(skin.approachStart.g) + (static_cast<float>(skin.approachEnd.g) - static_cast<float>(skin.approachStart.g)) * ringPhase),
            ClampByte(static_cast<float>(skin.approachStart.b) + (static_cast<float>(skin.approachEnd.b) - static_cast<float>(skin.approachStart.b)) * ringPhase),
            ClampByte(155.0f + 95.0f * ringPhase)
        };
        renderer.DrawCircleFilled(ringCX, stripMidY, 0.0056f, SkinToColor(skin.circleColor, 0.90f), 28);
        renderer.DrawCircleOutline(ringCX, stripMidY, 0.0056f, Color{ 255, 248, 252, 215 }, 0.0010f, 28);
        renderer.DrawCircleOutline(ringCX, stripMidY, approachR, ringCol, 0.0014f, 32);
        renderer.PopClipRect();

        const Color perfCol = SkinToColor(skin.judgeColors[0]);
        VisualStyle::DrawBadgePill(renderer,
            { stageBox.x + stageBox.width + 0.009f, kPreviewStripRect.y + 0.006f, 0.082f, 0.026f },
            "PERFECT", m_font, 0.0124f, Color{ 36, 28, 54, 228 }, perfCol, perfCol);

        std::ostringstream swatchLabel;
        if (previewPage == 3)
        {
            const int winW = cfg.Get<int>(sakura::core::ConfigKeys::kWindowWidth, 1600);
            const int winH = cfg.Get<int>(sakura::core::ConfigKeys::kWindowHeight, 900);
            const std::string modeStr = ResolveWindowModeString(cfg);
            const char* modeTag = (modeStr == "borderless") ? "无边框" : ((modeStr == "fullscreen") ? "独占全屏" : "窗口");
            const int uiPct = static_cast<int>(std::lround(
                std::clamp(cfg.Get<float>(sakura::core::ConfigKeys::kUiScale, 1.0f), 0.85f, 1.30f) * 100.0f));
            const bool vsync = cfg.Get<bool>("display.vsync", true);
            const int fpsCap = cfg.Get<int>("display.fps_limit", 240);
            swatchLabel << winW << "×" << winH << " · " << modeTag << " · UI " << uiPct << "% · "
                        << (vsync ? "VSync" : (fpsCap <= 0 ? "MAX" : (std::to_string(fpsCap) + "FPS")));
        }
        else
        {
            swatchLabel << (skin.name.empty() ? skin.id : skin.name)
                        << " · 流速 " << std::fixed << std::setprecision(1) << noteSpeed
                        << " · 辉光 " << static_cast<int>(std::round(effectiveGlow * 100.0f)) << "%";
        }
        VisualStyle::DrawTextEllipsis(renderer, m_font, swatchLabel.str(),
            kPreviewStripRect.x + kPreviewStripRect.width - 0.012f, stripMidY - 0.0085f,
            0.0136f, 0.316f, palette.accent, TextAlign::Right);
        return;
    }

    if (previewPage == 2)
    {
        // Controls live key state strip
        for (int k = 0; k < 5; ++k)
        {
            const auto sc = static_cast<SDL_Scancode>(m_keys[static_cast<std::size_t>(k)]);
            const bool held = Input::IsKeyHeld(sc);
            const float pillW = (k == 4) ? 0.078f : 0.046f;
            const float pillX = kPreviewStripRect.x + 0.010f + static_cast<float>(k) * 0.052f;
            VisualStyle::DrawBadgePill(
                renderer,
                { pillX, kPreviewStripRect.y + 0.006f, pillW, 0.026f },
                SDL_GetScancodeName(sc),
                m_font,
                0.0135f,
                held ? Color{ 92, 48, 96, 235 } : Color{ 24, 30, 52, 205 },
                held ? palette.accent : palette.surfaceBorder,
                held ? palette.accent : palette.text);
        }
        renderer.DrawText(
            m_font,
            m_listening >= 0 ? "正在等待按键输入 · 按 Esc 取消绑定" : "实时按键状态测试 · 按下对应键位即可点亮",
            kPreviewStripRect.x + kPreviewStripRect.width - 0.012f,
            stripMidY - 0.0085f,
            0.0145f,
            m_listening >= 0 ? palette.accent : palette.textDim,
            TextAlign::Right);
        return;
    }

    // Data & cloud status strip
    const bool cloudAuthed = sakura::net::APIClient::GetInstance().IsAuthenticated();
    const bool autoSync    = cfg.Get<bool>("online.auto_cloud_sync", true);
    VisualStyle::DrawBadgePill(
        renderer,
        { kPreviewStripRect.x + 0.008f, kPreviewStripRect.y + 0.005f, 0.145f, 0.028f },
        std::string("Sakura v") + SAKURA_VERSION_STRING,
        m_font,
        0.0140f,
        Color{ 30, 24, 52, 215 },
        palette.gildedHairline,
        palette.accent);
    renderer.DrawText(
        m_font,
        cloudAuthed
            ? (autoSync ? "云存档已连接 · 自动幂等同步开启" : "云存档已连接 · 手动同步模式")
            : "本地离线存档受 SQLite 快照保护 · 登录账号可开启多端漫游",
        kPreviewStripRect.x + kPreviewStripRect.width - 0.012f,
        stripMidY - 0.0085f,
        0.0145f,
        palette.textDim,
        TextAlign::Right);
}

void SceneSettings::OnRender(Renderer& renderer)
{
    SyncVisibleLayout();

    const auto& palette = Theme::GetInstance().Colors();
    VisualStyle::DrawSceneBackground(renderer);

    VisualStyle::DrawBadgePill(renderer, {0.04f, 0.036f, 0.12f, 0.028f}, "SYSTEM CONFIG",
        m_font, 0.014f, {36, 28, 56, 195}, palette.gildedHairline, palette.accent);
    renderer.DrawText(m_font, "设置 · PREFERENCES", 0.04f, 0.070f, 0.038f, palette.text);
    renderer.DrawText(m_font, "调整手感，让节奏成为本能。", 0.04f, 0.116f, 0.020f, palette.textDim);

    // 左侧分类导航底座与选中流光竖条指示
    VisualStyle::DrawGlassCard(renderer, {0.030f, 0.205f, 0.170f, 0.585f},
        {20, 24, 42, 168}, {12, 15, 28, 192}, palette.surfaceBorder, {110, 120, 160, 36}, 0.014f, 0.32f);
    for (int t = 0; t < kCategoryCount; ++t)
    {
        if (!m_tabs[static_cast<std::size_t>(t)]) continue;
        if (!m_isSearching && t == m_page)
        {
            const NormRect tb = m_tabs[static_cast<std::size_t>(t)]->GetBounds();
            renderer.DrawSoftShadow(tb, 0.010f, 0.011f, { palette.primary.r, palette.primary.g, palette.primary.b, 68 }, 0.0f);
            m_tabs[static_cast<std::size_t>(t)]->Render(renderer);

            const NormRect accentBar{ tb.x - 0.0068f, tb.y + 0.010f, 0.0046f, tb.height - 0.020f };
            renderer.DrawSoftShadow(accentBar, 0.0023f, 0.0065f, { palette.accent.r, palette.accent.g, palette.accent.b, 125 }, 0.0f, 8);
            renderer.DrawRoundedGradientRect(
                accentBar, 0.0023f,
                palette.accent, palette.accent,
                palette.primary, palette.primary,
                8, true);
        }
        else
        {
            m_tabs[static_cast<std::size_t>(t)]->Render(renderer);
        }
    }

    const bool overlayBlocked = (m_modal != 0) || (m_listening >= 0) ||
                                (m_topBar && m_topBar->IsDrawerOpen()) ||
                                CommandPalette::Instance().IsOpen();
    const bool allowHoverTips = !overlayBlocked && (FindExpandedDropdown() == nullptr);
    if (!overlayBlocked && m_focusNav.IsKeyboardFocusVisible())
    {
        const int tabFocusId = m_focusNav.GetFocusedId();
        if (tabFocusId >= 0 && tabFocusId < kCategoryCount && m_tabs[static_cast<std::size_t>(tabFocusId)])
        {
            VisualStyle::DrawFocusRing(
                renderer,
                m_tabs[static_cast<std::size_t>(tabFocusId)]->GetBounds(),
                0.010f,
                m_previewTime);
        }
    }
    if (allowHoverTips)
    {
        for (int t = 0; t < kCategoryCount; ++t)
        {
            const auto idx = static_cast<std::size_t>(t);
            if (m_tabs[idx])
            {
                TooltipManager::Instance().Request(
                    m_tabs[idx]->GetBounds(),
                    std::string(titles[idx]) + "分类设置",
                    subtitles[idx],
                    "Tab / ↑↓",
                    CategoryIcon(t));
            }
        }
        TooltipManager::Instance().Request(
            kSearchInputRect,
            "跨分类实时搜索",
            "输入中英文关键词（如 4K / HiDPI / VSync / WASAPI / 偏移）即时筛选全部设置",
            "Ctrl+F",
            IconId::Search);
    }

    // 右侧主琉璃面板
    VisualStyle::DrawPanel(renderer, kRightPanelRect, false, true);
    constexpr float kHeaderTextMaxW = 0.382f;
    if (m_isSearching)
    {
        VisualStyle::DrawTextEllipsis(renderer, m_font, "跨分类搜索结果", 0.242f, 0.126f, 0.026f, kHeaderTextMaxW, palette.text);
        const std::string matchSub = "共匹配 " + std::to_string(m_visibleRows.size()) + " 项设置 · 支持原地直接修改";
        VisualStyle::DrawTextEllipsis(renderer, m_font, matchSub, 0.242f, 0.155f, 0.0152f, kHeaderTextMaxW, palette.accent);
    }
    else
    {
        VisualStyle::DrawTextEllipsis(renderer, m_font, titles[m_page], 0.242f, 0.126f, 0.028f, kHeaderTextMaxW, palette.text);
        VisualStyle::DrawTextEllipsis(renderer, m_font, subtitles[m_page], 0.242f, 0.155f, 0.0158f, kHeaderTextMaxW, palette.accent);
    }

    if (m_searchInput)
        m_searchInput->Render(renderer);
    if (m_clearSearchBtn)
        m_clearSearchBtn->Render(renderer);

    // 顶部实时视听微缩预览条 (y ~ 0.180f, h ~ 0.038f)
    RenderLivePreviewStrip(renderer);
    VisualStyle::DrawGildedDivider(renderer, 0.238f, 0.958f, 0.221f, 0.78f);

    Dropdown* expandedDropdown = nullptr;
    if (m_scrollPanel)
    {
        const NormRect vp = m_scrollPanel->GetViewportBounds();
        const float scrollOffset = m_scrollPanel->GetScrollOffset();

        m_scrollPanel->BeginClippedContent(renderer);

        if (m_visibleRows.empty())
        {
            const NormRect emptyCard{ 0.330f, 0.425f, 0.520f, 0.185f };
            VisualStyle::DrawGlassCard(
                renderer,
                emptyCard,
                Color{ 26, 32, 54, 175 },
                Color{ 16, 20, 36, 195 },
                palette.surfaceBorder,
                Color{ 110, 120, 160, 42 },
                0.014f,
                0.28f);
            renderer.DrawText(m_font, "未找到匹配的设置项", 0.590f, 0.468f, 0.024f, palette.text, TextAlign::Center);
            renderer.DrawText(
                m_font,
                "可尝试中文或英文同义词（如 fps / offset / wasapi / bga / 云同步）",
                0.590f,
                0.514f,
                0.0160f,
                palette.textDim,
                TextAlign::Center);
            renderer.DrawText(
                m_font,
                "点击右上角 × 或按 Esc 清空搜索并恢复原分类位置",
                0.590f,
                0.552f,
                0.0152f,
                palette.accent,
                TextAlign::Center);
        }
        else
        {
            const std::size_t visCount = m_visibleRows.size();
            for (std::size_t idx = 0; idx < visCount; ++idx)
            {
                const VisibleRowRef ref = m_visibleRows[idx];
                Row& row = m_pages[static_cast<std::size_t>(ref.pageIndex)][ref.rowIndex];
                const float localY = kRowTopPad + static_cast<float>(idx) * kRowStride;
                const float cardY  = vp.y + localY - scrollOffset;

                // Track expanded dropdown even if row card scrolled near edge
                if (auto* dd = dynamic_cast<Dropdown*>(row.control.get()); dd && dd->IsOpen())
                    expandedDropdown = dd;

                // Cull offscreen rows cleanly outside viewport
                if (cardY + kRowHeight < vp.y - 0.01f || cardY > vp.y + vp.height + 0.01f)
                    continue;

                const bool isListeningRow = (ref.pageIndex == 2 && m_listening >= 0 &&
                                             static_cast<std::size_t>(m_listening) == ref.rowIndex);
                const bool isFocusedRow   = (static_cast<int>(idx) == m_focusedVisibleIndex);

                const Color rowTop = isListeningRow
                    ? Color{64, 38, 72, 145}
                    : ((idx % 2 == 0) ? Color{28, 33, 56, 82} : Color{20, 24, 42, 48});
                const Color rowBot = isListeningRow
                    ? Color{46, 28, 56, 125}
                    : ((idx % 2 == 0) ? Color{22, 26, 46, 62} : Color{16, 20, 36, 34});

                const NormRect cardRect{ kRowCardX, cardY, kRowCardWidth, kRowHeight };
                renderer.DrawRoundedGradientRect(cardRect, 0.009f, rowTop, rowTop, rowBot, rowBot);
                if (isListeningRow)
                {
                    renderer.DrawRoundedRectOutlineGradient(
                        cardRect, 0.009f, palette.accent, palette.primary, 0.0015f);
                }
                else if (isFocusedRow)
                {
                    renderer.DrawRoundedRectOutlineGradient(
                        cardRect,
                        0.009f,
                        Color{ palette.accent.r, palette.accent.g, palette.accent.b, 155 },
                        Color{ palette.primary.r, palette.primary.g, palette.primary.b, 95 },
                        0.0012f);
                }

                float titleX = kRowTextLeftX;
                if (m_isSearching)
                {
                    const std::string catBadge = std::string("[") + titles[ref.pageIndex] + "]";
                    VisualStyle::DrawBadgePill(
                        renderer,
                        { 0.252f, cardY + 0.009f, 0.054f, 0.023f },
                        catBadge,
                        m_font,
                        0.0138f,
                        Color{ 40, 32, 66, 210 },
                        palette.gildedHairline,
                        palette.accent);
                    titleX = 0.314f;
                }

                const float leftColRightX = kRowTextLeftX + kRowLeftColWidth;
                VisualStyle::DrawTextEllipsis(
                    renderer,
                    m_font,
                    row.title,
                    titleX,
                    cardY + 0.008f,
                    0.0225f,
                    std::max(0.0f, leftColRightX - titleX),
                    palette.text,
                    TextAlign::Left);
                VisualStyle::DrawTextEllipsis(
                    renderer,
                    m_font,
                    row.hint,
                    kRowTextLeftX,
                    cardY + 0.039f,
                    0.0160f,
                    kRowLeftColWidth,
                    palette.textDim,
                    TextAlign::Left);

                if (idx + 1U < visCount)
                {
                    const float divY = cardY + kRowHeight + kRowGap * 0.5f;
                    renderer.DrawLine(kRowTextLeftX, divY, 0.932f, divY, {160, 152, 196, 26}, 0.001f);
                }

                if (auto* dropdown = dynamic_cast<Dropdown*>(row.control.get()); !dropdown || !dropdown->IsOpen())
                {
                    if (row.control)
                        row.control->Render(renderer);
                }

                if (allowHoverTips)
                {
                    const LayoutRect clippedRow = IntersectLayoutRect(ToLayoutRect(cardRect), ToLayoutRect(vp));
                    if (clippedRow.height >= 0.018f)
                    {
                        const bool textClipped =
                            renderer.MeasureTextWidth(m_font, row.hint, 0.0160f) > kRowLeftColWidth ||
                            renderer.MeasureTextWidth(m_font, row.title, 0.0225f) > std::max(0.0f, leftColRightX - titleX);
                        RequestSettingRowTooltip(ToNormRect(clippedRow), row.title, row.hint, textClipped);
                    }
                }
            }
        }

        m_scrollPanel->EndClippedContent(renderer);
        m_scrollPanel->RenderScrollbar(renderer);
    }

    for (auto& button : m_footer) button->Render(renderer);
    if (allowHoverTips && m_footer.size() >= 3U)
    {
        if (m_footer[0])
            TooltipManager::Instance().Request(m_footer[0]->GetBounds(), "返回主菜单", "若有未保存的修改将先弹出确认提示", "Esc", IconId::Back);
        if (m_footer[1])
            TooltipManager::Instance().Request(m_footer[1]->GetBounds(), "恢复全部默认设置", "重置常规配置项为推荐默认值，完整保留成绩记录与登录会话", {}, IconId::Replay);
        if (m_footer[2])
            TooltipManager::Instance().Request(m_footer[2]->GetBounds(), "保存并应用设置", "立即写入本地配置文件并在登录状态下自动同步云端偏好", "Ctrl+S", IconId::Check);
    }
    {
        constexpr NormRect syncBarRect{ 0.22f, 0.919f, 0.36f, 0.042f };
        const Color syncFill   = m_dirty ? Color{ 58, 30, 52, 195 } : Color{ 22, 28, 48, 175 };
        const Color syncBorder = m_dirty ? palette.primary : palette.surfaceBorder;
        const Color syncCol    = m_dirty ? palette.accent : palette.textDim;
        VisualStyle::DrawBadgePill(renderer, syncBarRect, "", m_font, 0.0170f, syncFill, syncBorder, syncCol);
        const std::string_view syncText = m_dirty
            ? "有未保存的修改 · Ctrl+S 立即保存"
            : "设置已同步 · Ctrl+F 搜索 · Tab 切换分类";
        const auto syncTextSize = renderer.MeasureText(m_font, syncText, 0.0170f);
        constexpr float iconSlotW = 0.015f;
        constexpr float iconGap   = 0.006f;
        const float totalW = iconSlotW + iconGap + syncTextSize.width;
        const float startX = syncBarRect.x + (syncBarRect.width - totalW) * 0.5f;
        UIIcon::Draw(renderer, m_dirty ? IconId::OnlineDot : IconId::Check,
            { startX, syncBarRect.y + 0.010f, iconSlotW, syncBarRect.height - 0.020f }, syncCol);
        renderer.DrawText(m_font, syncText,
            startX + iconSlotW + iconGap,
            syncBarRect.y + (syncBarRect.height - syncTextSize.height) * 0.5f,
            0.0170f, syncCol, TextAlign::Left);
    }

    // 延迟无裁剪浮层通道：确保展开态 Dropdown 悬浮于面板与底部栏之上永不被截断
    if (m_scrollPanel && expandedDropdown)
    {
        m_scrollPanel->RenderOverlays(renderer, [expandedDropdown](Renderer& overlayRenderer)
        {
            expandedDropdown->Render(overlayRenderer);
        });
    }

    if (m_modal)
    {
        VisualStyle::DrawScrim(renderer, 0.64f);
        VisualStyle::DrawPanel(renderer, {0.25f, 0.32f, 0.50f, 0.37f}, true, true);
        renderer.DrawText(m_font,
            m_modal == 1 ? "保存本次调整？" : (m_modal == 2 ? "恢复全部默认设置？" : "恢复选中的存档？"),
            0.5f, 0.372f, 0.033f, palette.text, TextAlign::Center);
        VisualStyle::DrawGildedDivider(renderer, 0.31f, 0.69f, 0.428f, 0.72f);
        renderer.DrawText(m_font, m_modal == 1 ? "放弃修改会恢复进入此页面时的设置。" :
            (m_modal == 2 ? "成绩和谱面会保留，设置恢复后仍可取消。" : "当前存档会先备份，再替换成绩与设置。"),
            0.5f, 0.456f, 0.021f, palette.textDim, TextAlign::Center);
        for (auto& button : m_modalButtons) button->Render(renderer);
    }
    if (m_topBar)
    {
        m_topBar->Render(renderer);
        m_topBar->RenderDrawer(renderer);
    }
}
} // namespace sakura::scene
