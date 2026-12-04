// scene_market.cpp — 在线谱面市场场景实现（0.0~1.0 归一化琉璃卡片布局）

#include "scene_market.h"
#include "scene_menu.h"
#include "scene_select.h"
#include "audio/audio_manager.h"
#include "audio/audio_visualizer.h"
#include "core/config.h"
#include "core/input.h"
#include "core/paths.h"
#include "core/resource_manager.h"
#include "game/chart_loader.h"
#include "game/chart_utils.h"
#include "game/select_context.h"
#include "ui/toast.h"
#include "ui/ui_icon.h"
#include "ui/visual_style.h"
#include "utils/logger.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <sstream>

namespace sakura::scene
{

using namespace sakura::core;
using namespace sakura::ui;
using namespace sakura::net;

namespace
{
constexpr Color kPink{ 246, 178, 206, 255 };
constexpr Color kGold{ 250, 216, 157, 255 };
constexpr Color kCyan{ 138, 218, 248, 255 };
constexpr Color kMint{ 152, 236, 194, 255 };
constexpr Color kDim { 168, 178, 204, 255 };
constexpr Color kWhite{ 248, 242, 248, 255 };

std::string FmtFloat(double val, int prec = 1)
{
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(prec) << val;
    return oss.str();
}

std::string FmtBytes(std::size_t bytes)
{
    if (bytes >= 1024ULL * 1024ULL)
        return FmtFloat(static_cast<double>(bytes) / (1024.0 * 1024.0), 2) + " MB";
    if (bytes >= 1024ULL)
        return FmtFloat(static_cast<double>(bytes) / 1024.0, 1) + " KB";
    return std::to_string(bytes) + " B";
}

std::unique_ptr<Button> MakeBtn(NormRect rect, const std::string& label, FontHandle font,
                                std::function<void()> onClick,
                                ButtonVariant variant = ButtonVariant::Secondary,
                                float fontSize = 0.020f)
{
    auto btn = std::make_unique<Button>(rect, label, font, fontSize, 0.008f);
    btn->SetTextAlign(TextAlign::Center);
    VisualStyle::ApplyButton(btn.get(), variant);
    btn->SetOnClick(std::move(onClick));
    return btn;
}

constexpr NormRect MapVP(const LayoutRect& vp, NormRect r) noexcept
{
    return NormRect{
        vp.x + r.x * vp.width,
        vp.y + r.y * vp.height,
        r.width * vp.width,
        r.height * vp.height
    };
}

constexpr float MapVPX(const LayoutRect& vp, float x) noexcept { return vp.x + x * vp.width; }
constexpr float MapVPY(const LayoutRect& vp, float y) noexcept { return vp.y + y * vp.height; }
constexpr float MapVPW(const LayoutRect& vp, float w) noexcept { return w * vp.width; }
constexpr float MapVPH(const LayoutRect& vp, float h) noexcept { return h * vp.height; }

void DrawSkeletonShimmer(Renderer& r, NormRect rect, float cornerRadius, float animTime, float noteScale = 0.46f)
{
    const bool reducedMotion = Config::GetInstance().Get<bool>("graphics.reduced_motion", false);
    const float t    = reducedMotion ? 0.0f : animTime;
    const float wave = 0.5f + 0.5f * std::sin(t * 4.2f);
    const auto  shA  = static_cast<uint8_t>(std::clamp(static_cast<int>(38.0f + wave * 30.0f), 0, 255));
    const auto  shB  = static_cast<uint8_t>(std::clamp(static_cast<int>(28.0f + wave * 24.0f), 0, 255));
    r.DrawRoundedGradientRect(
        rect, cornerRadius,
        { shA, 36, 70, 242 }, { 26, shB, 66, 242 },
        { 20, 26, 50, 246 }, { shA, 32, 62, 242 }, 8, true);

    if (!reducedMotion && rect.width > 0.004f && rect.height > 0.004f)
    {
        const float sweepPhase = std::fmod(t * 0.88f, 1.50f) - 0.25f;
        const float bandW      = rect.width * 0.46f;
        const float bandX      = rect.x + sweepPhase * rect.width - bandW * 0.5f;
        r.PushClipRect(rect);
        r.DrawGradientRect(
            { bandX, rect.y, bandW * 0.5f, rect.height },
            { 250, 216, 157, 0 }, { 250, 224, 186, 46 },
            { 246, 178, 206, 0 }, { 246, 196, 220, 34 });
        r.DrawGradientRect(
            { bandX + bandW * 0.5f, rect.y, bandW * 0.5f, rect.height },
            { 250, 224, 186, 46 }, { 250, 216, 157, 0 },
            { 246, 196, 220, 34 }, { 246, 178, 206, 0 });
        r.PopClipRect();
    }

    UIIcon::Draw(r, IconId::MusicNote, rect,
        { 246, 178, 206, static_cast<uint8_t>(118 + static_cast<int>(wave * 92.0f)) }, noteScale);
}

void DrawCoverFrame(Renderer& r, FontHandle font, NormRect rect, float cornerRadius,
                    TextureHandle coverTex, float coverAlpha, bool isLoading, bool highlighted,
                    bool previewActive, float animTime)
{
    (void)font;
    r.DrawSoftShadow(rect, cornerRadius, 0.010f, { 4, 6, 14, 155 }, 0.003f, 8);
    const float clampedAlpha = std::clamp(coverAlpha, 0.0f, 1.0f);
    if (coverTex != INVALID_HANDLE)
    {
        if (clampedAlpha < 0.995f)
            DrawSkeletonShimmer(r, rect, cornerRadius, animTime, 0.44f);
        r.DrawSprite(coverTex, rect, 0.0f, Color::White, clampedAlpha);
    }
    else if (isLoading)
    {
        DrawSkeletonShimmer(r, rect, cornerRadius, animTime, 0.46f);
    }
    else
    {
        const TextureHandle defTex = VisualStyle::GetDefaultCoverTexture();
        if (defTex != INVALID_HANDLE)
        {
            r.DrawSprite(defTex, rect, 0.0f, Color::White, 0.78f);
        }
        else
        {
            r.DrawRoundedGradientRect(
                rect, cornerRadius,
                { 92, 54, 78, 242 }, { 36, 46, 74, 242 },
                { 22, 28, 48, 245 }, { 56, 42, 70, 242 }, 8, true);
        }
        UIIcon::Draw(r, IconId::MusicNote, rect, { 246, 178, 206, 220 }, 0.46f);
    }

    if (previewActive)
    {
        r.DrawGradientRect(
            { rect.x, rect.y + rect.height * 0.62f, rect.width, rect.height * 0.38f },
            { 10, 14, 28, 0 }, { 10, 14, 28, 0 },
            { 10, 14, 28, 195 }, { 10, 14, 28, 195 });
    }

    const Color topBorder = previewActive ? kMint : (highlighted ? kGold : Color{ 246, 178, 206, 150 });
    const Color botBorder = previewActive ? kCyan : Color{ 132, 144, 192, 85 };
    r.DrawRoundedRectOutlineGradient(rect, cornerRadius, topBorder, botBorder, 0.0016f, 8);
}

void DrawMiniPreviewEqualizer(Renderer& r, NormRect area, float animTime)
{
    if (area.width <= 0.001f || area.height <= 0.001f)
        return;

    const bool reducedMotion = Config::GetInstance().Get<bool>("graphics.reduced_motion", false);
    const auto& bands = sakura::audio::AudioVisualizer::GetInstance().GetBands();
    constexpr std::array<std::size_t, 5> kBandIdx{ 1, 5, 10, 16, 22 };
    constexpr std::array<float, 5>       kPhase{ 0.0f, 1.15f, 2.30f, 3.45f, 4.60f };
    constexpr std::array<float, 5>       kStaticLv{ 0.45f, 0.82f, 0.64f, 0.92f, 0.54f };

    const float gap  = area.width * 0.11f;
    const float barW = std::max(0.0012f, (area.width - gap * 4.0f) / 5.0f);
    for (std::size_t i = 0; i < 5; ++i)
    {
        float level = kStaticLv[i];
        if (!reducedMotion)
        {
            const float bandEnergy = std::clamp(bands[kBandIdx[i]], 0.0f, 1.0f);
            const float synthWave  = 0.28f + 0.54f * (0.5f + 0.5f * std::sin(animTime * (6.4f + static_cast<float>(i) * 1.15f) + kPhase[i]));
            level = std::clamp(std::max(synthWave, bandEnergy * 0.95f + 0.18f), 0.22f, 1.0f);
        }
        const float barH = area.height * level;
        const float bx   = area.x + static_cast<float>(i) * (barW + gap);
        const float by   = area.y + (area.height - barH);
        const Color topC = (i % 2 == 0) ? kMint : kGold;
        const Color botC = (i % 2 == 0) ? kCyan : kPink;
        r.DrawRoundedGradientRect(
            { bx, by, barW, barH },
            barW * 0.5f,
            topC, topC, botC, botC, 4, true);
    }
}
} // namespace

SceneMarket::SceneMarket(SceneManager& manager)
    : m_manager(manager)
{
}

void SceneMarket::OnEnter()
{
    *m_alive = true;
    m_font   = ResourceManager::GetInstance().GetDefaultFontHandle();
    m_time   = 0.0f;

    ReleaseCoverTextures();
    m_coverCancelToken     = std::make_shared<CancelToken>();
    m_previewDebounceTimer = -1.0f;
    m_previewTargetId.clear();
    m_playingPreviewId.clear();
    m_previewLoading = false;
    if (m_previewCancelToken)
    {
        m_previewCancelToken->Cancel();
        m_previewCancelToken.reset();
    }
    m_batchUpdateQueue.clear();
    m_batchTotal         = 0;
    m_batchCompleted     = 0;
    m_batchFailed        = 0;
    m_batchUpdating      = false;
    m_downloading        = false;
    m_hoveredStar        = 0;
    m_downloadElapsedSec = 0.0f;
    m_downloadSpeedBps   = 0.0f;
    m_downloadTotalBytes = 0;

    m_topBar = std::make_unique<TopBar>("ATELIER MARKET  ·  在线谱面市场", m_font,
        [this]() { m_manager.SwitchScene(std::make_unique<SceneMenu>(m_manager), TransitionType::SilkShutter, 0.36f); });
    sakura::audio::AudioManager::GetInstance().EnsureMenuBgm();

    m_particles.Clear();
    m_petalEmitter = m_particles.EmitContinuous(0.5f, -0.02f, 2.8f, sakura::effects::ParticlePresets::SakuraPetal());

    m_searchInput = std::make_unique<TextInput>(NormRect{ 0.04f, 0.160f, 0.242f, 0.048f }, m_font, 0.021f, 64);
    m_searchInput->SetLeadingIcon(IconId::Search);
    m_searchInput->SetPlaceholder("搜索曲名、谱师、标签  /  Ctrl+F");
    m_searchInput->SetOnSubmit([this](const std::string&) { RefreshMarket(); });

    const char* sortLabels[3] = { "最新", "热门", "高分" };
    const char* sortKeys[3]   = { "newest", "popular", "rating" };
    for (int i = 0; i < 3; ++i)
    {
        const std::string key = sortKeys[i];
        m_sortButtons[static_cast<std::size_t>(i)] = MakeBtn(
            { 0.290f + static_cast<float>(i) * 0.058f, 0.160f, 0.054f, 0.048f },
            sortLabels[i], m_font,
            [this, key]() {
                if (m_batchUpdating) return;
                m_sortMode = key;
                UpdateSortButtonStyles();
                RefreshMarket();
            });
    }
    UpdateSortButtonStyles();

    m_minLevelSlider = std::make_unique<Slider>(NormRect{ 0.555f, 0.178f, 0.102f, 0.032f }, 0.0f, 20.0f, 0.0f, 0.5f, m_font, 0.0165f);
    m_maxLevelSlider = std::make_unique<Slider>(NormRect{ 0.722f, 0.178f, 0.102f, 0.032f }, 0.0f, 20.0f, 20.0f, 0.5f, m_font, 0.0165f);
    m_minLevelSlider->SetValueFormatter([](float v) { return FmtFloat(v, 1); });
    m_maxLevelSlider->SetValueFormatter([](float v) { return FmtFloat(v, 1); });

    m_btnApplyFilter = MakeBtn({ 0.878f, 0.174f, 0.062f, 0.038f }, "筛选", m_font,
        [this]() {
            if (m_batchUpdating) return;
            if (m_minLevelSlider->GetValue() > m_maxLevelSlider->GetValue())
                m_maxLevelSlider->SetValue(m_minLevelSlider->GetValue());
            RefreshMarket();
        }, ButtonVariant::Accent, 0.017f);
    m_btnApplyFilter->SetIcon(IconId::Filter, 0.44f);

    m_btnBatchUpdate = MakeBtn({ 0.435f, 0.064f, 0.162f, 0.044f }, "已装谱面均为最新", m_font,
        [this]() { StartBatchUpdate(); }, ButtonVariant::Secondary, 0.0175f);
    m_btnBatchUpdate->SetIcon(IconId::Check, 0.44f);
    m_btnBatchUpdate->SetEnabled(false);

    m_btnUploadPackage = MakeBtn({ 0.605f, 0.064f, 0.147f, 0.044f }, "上传 .sakura 谱面包", m_font,
        [this]() { OpenUploadFileDialog(); }, ButtonVariant::Accent, 0.0175f);
    m_btnUploadPackage->SetIcon(IconId::Upload, 0.44f);
    m_btnRefresh = MakeBtn({ 0.760f, 0.064f, 0.095f, 0.044f }, "刷新 / F5", m_font,
        [this]() { RefreshMarket(); }, ButtonVariant::Secondary, 0.0185f);
    m_btnGoLibrary = MakeBtn({ 0.863f, 0.064f, 0.097f, 0.044f }, "本地曲库", m_font,
        [this]() { m_manager.SwitchScene(std::make_unique<SceneSelect>(m_manager), TransitionType::SilkShutter, 0.36f); },
        ButtonVariant::Secondary, 0.0185f);
    m_btnBack = MakeBtn({ 0.04f, 0.909f, 0.145f, 0.055f }, "返回主页 / Esc", m_font,
        [this]() { m_manager.SwitchScene(std::make_unique<SceneMenu>(m_manager), TransitionType::SilkShutter, 0.36f); },
        ButtonVariant::Secondary, 0.020f);
    m_btnBack->SetIcon(IconId::Back);

    m_btnPreviewToggle = MakeBtn({ 0.642f, 0.374f, 0.138f, 0.038f }, "试听预览", m_font,
        [this]() { TogglePreviewSelected(); }, ButtonVariant::Secondary, 0.017f);
    m_btnPreviewToggle->SetIcon(IconId::Play);

    for (int i = 0; i < 5; ++i)
    {
        const int stars = i + 1;
        m_starButtons[static_cast<std::size_t>(i)] = MakeBtn(
            { 0.515f + static_cast<float>(i) * 0.034f, 0.644f, 0.026f, 0.042f },
            "", m_font,
            [this, stars]() { SubmitRating(stars); }, ButtonVariant::Secondary, 0.016f);
        m_starButtons[static_cast<std::size_t>(i)]->SetIcon(IconId::StarOutline, 0.52f);
    }

    m_downloadBar = std::make_unique<ProgressBar>(NormRect{ 0.554f, 0.728f, 0.386f, 0.032f }, 0.008f);
    m_downloadBar->SetShowPercentage(true, m_font, 0.016f);
    m_downloadBar->SetValueImmediate(0.0f);

    m_btnDownload = MakeBtn({ 0.515f, 0.785f, 0.210f, 0.054f }, "一键下载并安装", m_font,
        [this]() { StartDownloadSelected(); }, ButtonVariant::Primary, 0.020f);
    m_btnDownload->SetIcon(IconId::Download);
    m_btnPlayInstalled = MakeBtn({ 0.735f, 0.785f, 0.205f, 0.054f }, "前往曲库演奏", m_font,
        [this]() { PlaySelectedInLibrary(); }, ButtonVariant::Accent, 0.020f);
    m_btnPlayInstalled->SetIcon(IconId::Play);

    int initW = 1920;
    int initH = 1080;
    if (SDL_Window* win = SDL_GetKeyboardFocus())
        SDL_GetWindowSizeInPixels(win, &initW, &initH);
    ApplyLayout(initW, initH);

    UpdateDetailButtons();
    RefreshMarket();
}

void SceneMarket::ApplyLayout(int screenW, int screenH)
{
    m_layoutW      = std::max(1, screenW);
    m_layoutH      = std::max(1, screenH);
    m_safeViewport = ComputeSafeAspectViewport(m_layoutW, m_layoutH);
    const auto& vp = m_safeViewport;
    const float invAspect = static_cast<float>(m_layoutH) / static_cast<float>(m_layoutW);

    if (m_searchInput)      m_searchInput->SetBounds(MapVP(vp, { 0.040f, 0.160f, 0.242f, 0.048f }));
    for (int i = 0; i < 3; ++i)
    {
        if (auto& btn = m_sortButtons[static_cast<std::size_t>(i)])
            btn->SetBounds(MapVP(vp, { 0.290f + static_cast<float>(i) * 0.058f, 0.160f, 0.054f, 0.048f }));
    }
    if (m_minLevelSlider)   m_minLevelSlider->SetBounds(MapVP(vp, { 0.555f, 0.178f, 0.102f, 0.032f }));
    if (m_maxLevelSlider)   m_maxLevelSlider->SetBounds(MapVP(vp, { 0.722f, 0.178f, 0.102f, 0.032f }));
    if (m_btnApplyFilter)   m_btnApplyFilter->SetBounds(MapVP(vp, { 0.878f, 0.174f, 0.062f, 0.038f }));

    if (m_btnBatchUpdate)   m_btnBatchUpdate->SetBounds(MapVP(vp, { 0.435f, 0.064f, 0.162f, 0.044f }));
    if (m_btnUploadPackage) m_btnUploadPackage->SetBounds(MapVP(vp, { 0.605f, 0.064f, 0.147f, 0.044f }));
    if (m_btnRefresh)       m_btnRefresh->SetBounds(MapVP(vp, { 0.760f, 0.064f, 0.095f, 0.044f }));
    if (m_btnGoLibrary)     m_btnGoLibrary->SetBounds(MapVP(vp, { 0.863f, 0.064f, 0.097f, 0.044f }));
    if (m_btnBack)          m_btnBack->SetBounds(MapVP(vp, { 0.040f, 0.909f, 0.145f, 0.055f }));

    if (m_btnPreviewToggle) m_btnPreviewToggle->SetBounds(MapVP(vp, { 0.642f, 0.374f, 0.132f, 0.038f }));

    const float starH   = MapVPH(vp, 0.042f);
    const float starW   = std::clamp(starH * invAspect, 0.014f, MapVPW(vp, 0.046f));
    const float starGap = MapVPW(vp, 0.008f);
    const float starX0  = MapVPX(vp, 0.515f);
    const float starY   = MapVPY(vp, 0.644f);
    for (int i = 0; i < 5; ++i)
    {
        if (auto& sb = m_starButtons[static_cast<std::size_t>(i)])
            sb->SetBounds({ starX0 + static_cast<float>(i) * (starW + starGap), starY, starW, starH });
    }

    if (m_downloadBar)      m_downloadBar->SetBounds(MapVP(vp, { 0.554f, 0.728f, 0.386f, 0.032f }));
    if (m_btnDownload)      m_btnDownload->SetBounds(MapVP(vp, { 0.515f, 0.785f, 0.210f, 0.054f }));
    if (m_btnPlayInstalled) m_btnPlayInstalled->SetBounds(MapVP(vp, { 0.735f, 0.785f, 0.205f, 0.054f }));
}

void SceneMarket::OnExit()
{
    *m_alive = false;
    if (m_previewCancelToken)
    {
        m_previewCancelToken->Cancel();
        m_previewCancelToken.reset();
    }
    m_previewDebounceTimer = -1.0f;
    m_previewLoading       = false;
    m_previewTargetId.clear();
    m_playingPreviewId.clear();

    if (m_coverCancelToken)
    {
        m_coverCancelToken->Cancel();
        m_coverCancelToken.reset();
    }
    ReleaseCoverTextures();
    sakura::audio::AudioManager::GetInstance().EnsureMenuBgm();

    m_batchUpdateQueue.clear();
    m_batchUpdating = false;
    m_downloading   = false;

    if (m_petalEmitter >= 0)
        m_particles.StopEmitter(m_petalEmitter);
    m_particles.Clear();
    if (m_searchInput)
        m_searchInput->SetFocused(false);
    m_topBar.reset();
}

void SceneMarket::ReleaseCoverTextures()
{
    auto& rm = ResourceManager::GetInstance();
    for (const auto& [chartId, handle] : m_coverTextures)
    {
        (void)chartId;
        if (handle != INVALID_HANDLE)
            rm.UnloadTexture(handle);
    }
    m_coverTextures.clear();
    m_coverFadeAlpha.clear();
    m_coverPending.clear();
    m_coverFailed.clear();
}

void SceneMarket::RequestCoverIfNeeded(const MarketChartItem& item)
{
    if (item.id.empty() || !item.hasCover)
        return;
    if (m_coverTextures.contains(item.id) ||
        m_coverPending.contains(item.id) ||
        m_coverFailed.contains(item.id))
    {
        return;
    }

    if (!m_coverCancelToken)
        m_coverCancelToken = std::make_shared<CancelToken>();

    const std::string chartId = item.id;
    auto alive = m_alive;
    auto token = m_coverCancelToken;
    m_coverPending.insert(chartId);

    APIClient::GetInstance().FetchMarketChartCoverAsync(
        chartId,
        [this, alive, token, chartId](const CachedMediaResult& res)
        {
            if (!*alive || (token && token->IsCancelled()))
                return;
            m_coverPending.erase(chartId);
            if (res.success && !res.localPath.empty())
            {
                if (auto loaded = ResourceManager::GetInstance().LoadTexture(res.localPath);
                    loaded.has_value() && *loaded != INVALID_HANDLE)
                {
                    if (auto prev = m_coverTextures.find(chartId);
                        prev != m_coverTextures.end() && prev->second != INVALID_HANDLE && prev->second != *loaded)
                    {
                        ResourceManager::GetInstance().UnloadTexture(prev->second);
                    }
                    const bool instantFade = Config::GetInstance().Get<bool>("graphics.reduced_motion", false);
                    m_coverTextures[chartId]  = *loaded;
                    m_coverFadeAlpha[chartId] = instantFade ? 1.0f : 0.0f;
                    m_coverFailed.erase(chartId);
                    return;
                }
            }
            m_coverFailed.insert(chartId);
        },
        token);
}

void SceneMarket::RequestVisibleCovers()
{
    if (m_items.empty())
        return;

    const int count = static_cast<int>(m_items.size());
    const int start = std::clamp(m_scroll, 0, std::max(0, count - 1));
    for (int row = 0; row < 6 && (start + row) < count; ++row)
    {
        RequestCoverIfNeeded(m_items[static_cast<std::size_t>(start + row)]);
    }
    if (m_selected >= 0 && m_selected < count)
    {
        RequestCoverIfNeeded(m_items[static_cast<std::size_t>(m_selected)]);
    }
}

void SceneMarket::StartPreviewForTarget(const std::string& chartId)
{
    if (chartId.empty())
        return;

    const MarketChartItem* matched = nullptr;
    for (const auto& candidate : m_items)
    {
        if (candidate.id == chartId)
        {
            matched = &candidate;
            break;
        }
    }
    if (!matched || !matched->hasPreview)
    {
        m_previewLoading = false;
        UpdateDetailButtons();
        return;
    }

    if (m_previewCancelToken)
        m_previewCancelToken->Cancel();

    auto token              = std::make_shared<CancelToken>();
    m_previewCancelToken    = token;
    m_previewTargetId       = chartId;
    m_previewDebounceTimer  = -1.0f;
    m_previewLoading        = true;
    const int previewStartMs = matched->previewStartMs;
    UpdateDetailButtons();

    auto alive = m_alive;
    APIClient::GetInstance().FetchMarketChartPreviewAsync(
        chartId,
        [this, alive, token, chartId, previewStartMs](const CachedMediaResult& res)
        {
            if (!*alive || token->IsCancelled() || m_previewCancelToken != token)
                return;
            m_previewLoading = false;
            if (!res.success || res.localPath.empty())
            {
                if (m_playingPreviewId == chartId)
                    m_playingPreviewId.clear();
                UpdateDetailButtons();
                if (!res.errorMessage.empty())
                    ToastManager::Instance().Show("云端试听加载失败：" + res.errorMessage, ToastType::Warning, 2.8f);
                return;
            }

            const float startSec = std::max(0.0f, static_cast<float>(previewStartMs) / 1000.0f);
            const double startSecD = static_cast<double>(startSec);
            auto& audio = sakura::audio::AudioManager::GetInstance();
            audio.SetPlaybackSpeed(1.0f);
            if (audio.CrossfadeMusic(res.localPath, startSecD, startSecD, startSecD + 22.0, 280))
            {
                sakura::audio::AudioVisualizer::GetInstance().SetSourceFile(res.localPath);
                m_playingPreviewId = chartId;
            }
            else
            {
                m_playingPreviewId.clear();
                ToastManager::Instance().Show("云端试听解码不可用", ToastType::Warning, 2.8f);
            }
            UpdateDetailButtons();
        },
        token);
}

void SceneMarket::StopPreviewPlayback(bool resumeMenuBgm)
{
    if (m_previewCancelToken)
    {
        m_previewCancelToken->Cancel();
        m_previewCancelToken.reset();
    }
    m_previewDebounceTimer = -1.0f;
    m_previewLoading       = false;
    m_previewTargetId.clear();
    m_playingPreviewId.clear();
    if (resumeMenuBgm)
        sakura::audio::AudioManager::GetInstance().EnsureMenuBgm();
    UpdateDetailButtons();
}

void SceneMarket::TogglePreviewSelected()
{
    if (m_selected < 0 || m_selected >= static_cast<int>(m_items.size()))
        return;
    const auto& item = m_items[static_cast<std::size_t>(m_selected)];
    const bool isActiveForSelected =
        (!m_playingPreviewId.empty() && m_playingPreviewId == item.id) ||
        (m_previewLoading && m_previewTargetId == item.id);
    if (isActiveForSelected)
    {
        StopPreviewPlayback(true);
        return;
    }
    if (!item.hasPreview)
        return;
    StartPreviewForTarget(item.id);
}

void SceneMarket::UpdateSortButtonStyles()
{
    const char* keys[3] = { "newest", "popular", "rating" };
    for (int i = 0; i < 3; ++i)
    {
        auto& btn = m_sortButtons[static_cast<std::size_t>(i)];
        if (!btn) continue;
        VisualStyle::ApplyButton(btn.get(),
            m_sortMode == keys[i] ? ButtonVariant::Primary : ButtonVariant::Secondary);
    }
}

void SceneMarket::UpdateBatchUpdateButton()
{
    if (!m_btnBatchUpdate)
        return;

    int updateCount = 0;
    for (const auto st : m_installStates)
    {
        if (st == MarketInstallState::UpdateAvailable)
            ++updateCount;
    }
    m_btnBatchUpdate->SetText(updateCount > 0
        ? ("一键更新已装谱面 (" + std::to_string(updateCount) + ")")
        : "已装谱面均为最新");
    m_btnBatchUpdate->SetIcon(updateCount > 0 ? IconId::SyncSpin : IconId::Check, 0.44f);
    VisualStyle::ApplyButton(m_btnBatchUpdate.get(),
        updateCount > 0 ? ButtonVariant::Primary : ButtonVariant::Secondary);
    m_btnBatchUpdate->SetEnabled(updateCount > 0 && !m_downloading && !m_batchUpdating);
}

void SceneMarket::RefreshInstallStates()
{
    m_installStates.assign(m_items.size(), MarketInstallState::NotInstalled);
    m_installedChartIds.assign(m_items.size(), {});
    int updateCount = 0;
    for (std::size_t i = 0; i < m_items.size(); ++i)
    {
        std::string localId;
        m_installStates[i] = APIClient::GetInstalledMarketState(m_items[i], {}, &localId);
        m_installedChartIds[i] = std::move(localId);
        if (m_installStates[i] == MarketInstallState::UpdateAvailable)
            ++updateCount;
    }
    if (m_btnBatchUpdate)
    {
        m_btnBatchUpdate->SetText(updateCount > 0
            ? ("一键更新已装谱面 (" + std::to_string(updateCount) + ")")
            : "已装谱面均为最新");
        m_btnBatchUpdate->SetIcon(updateCount > 0 ? IconId::SyncSpin : IconId::Check, 0.44f);
        VisualStyle::ApplyButton(m_btnBatchUpdate.get(),
            updateCount > 0 ? ButtonVariant::Primary : ButtonVariant::Secondary);
        m_btnBatchUpdate->SetEnabled(updateCount > 0 && !m_downloading && !m_batchUpdating);
    }
    UpdateDetailButtons();
}

void SceneMarket::SelectItem(int index)
{
    if (m_items.empty())
    {
        m_selected = -1;
        if (!m_playingPreviewId.empty() || m_previewLoading || m_previewDebounceTimer >= 0.0f)
            StopPreviewPlayback(true);
        else
            UpdateDetailButtons();
        return;
    }
    m_selected = std::clamp(index, 0, static_cast<int>(m_items.size()) - 1);
    if (m_selected < m_scroll) m_scroll = m_selected;
    if (m_selected >= m_scroll + 6) m_scroll = m_selected - 5;
    const auto selIdx = static_cast<std::size_t>(m_selected);
    if (!m_downloading && !m_batchUpdating && m_downloadBar && selIdx < m_installStates.size())
    {
        const bool installed = (m_installStates[selIdx] == MarketInstallState::Installed);
        m_downloadBar->SetValueImmediate(installed ? 1.0f : 0.0f);
    }

    const auto& item = m_items[selIdx];
    const bool alreadyPlayingSame =
        (!m_playingPreviewId.empty() && m_playingPreviewId == item.id &&
         sakura::audio::AudioManager::GetInstance().IsPlaying());
    if (!alreadyPlayingSame)
    {
        if (m_previewCancelToken)
        {
            m_previewCancelToken->Cancel();
            m_previewCancelToken.reset();
        }
        m_previewLoading = false;
        if (item.hasPreview)
        {
            m_previewTargetId      = item.id;
            m_previewDebounceTimer = 0.35f;
        }
        else
        {
            m_previewTargetId.clear();
            m_previewDebounceTimer = -1.0f;
            if (!m_playingPreviewId.empty())
            {
                m_playingPreviewId.clear();
                sakura::audio::AudioManager::GetInstance().EnsureMenuBgm();
            }
        }
    }

    RequestVisibleCovers();
    UpdateDetailButtons();
}

void SceneMarket::UpdateDetailButtons()
{
    UpdateBatchUpdateButton();
    const bool busy  = (m_downloading || m_batchUpdating);
    const bool valid = (m_selected >= 0 && m_selected < static_cast<int>(m_items.size()));

    if (m_btnRefresh)     m_btnRefresh->SetEnabled(!m_batchUpdating);
    if (m_btnApplyFilter) m_btnApplyFilter->SetEnabled(!m_batchUpdating);
    for (auto& b : m_sortButtons)
    {
        if (b) b->SetEnabled(!m_batchUpdating);
    }

    if (!valid || busy)
        m_hoveredStar = 0;
    UpdateStarButtonStyles();

    if (m_btnPreviewToggle)
    {
        if (!valid)
        {
            m_btnPreviewToggle->SetText("试听预览");
            m_btnPreviewToggle->SetIcon(IconId::Play);
            VisualStyle::ApplyButton(m_btnPreviewToggle.get(), ButtonVariant::Secondary);
            m_btnPreviewToggle->SetEnabled(false);
        }
        else
        {
            const auto& item = m_items[static_cast<std::size_t>(m_selected)];
            const bool activeForSelected =
                (!m_playingPreviewId.empty() && m_playingPreviewId == item.id) ||
                (m_previewLoading && m_previewTargetId == item.id);
            m_btnPreviewToggle->SetText(activeForSelected ? "停止试听" : "试听预览");
            m_btnPreviewToggle->SetIcon(activeForSelected ? IconId::Stop : IconId::Play);
            VisualStyle::ApplyButton(m_btnPreviewToggle.get(),
                activeForSelected ? ButtonVariant::Accent : ButtonVariant::Secondary);
            m_btnPreviewToggle->SetEnabled(item.hasPreview || activeForSelected);
        }
    }

    if (!m_btnDownload || !m_btnPlayInstalled) return;

    if (!valid)
    {
        m_btnDownload->SetIcon(IconId::Download);
        m_btnDownload->SetEnabled(false);
        m_btnPlayInstalled->SetEnabled(false);
        return;
    }

    const auto state = m_installStates[static_cast<std::size_t>(m_selected)];
    m_btnDownload->SetEnabled(!busy);
    if (m_batchUpdating)
    {
        m_btnDownload->SetText("批量队列更新中...");
        m_btnDownload->SetIcon(IconId::SyncSpin);
    }
    else if (m_downloading)
    {
        m_btnDownload->SetText("正在下载校验...");
        m_btnDownload->SetIcon(IconId::Download);
    }
    else if (state == MarketInstallState::Installed)
    {
        m_btnDownload->SetText("已安装 · 重新校验");
        m_btnDownload->SetIcon(IconId::Check);
    }
    else if (state == MarketInstallState::UpdateAvailable)
    {
        m_btnDownload->SetText("发现更新 · 一键升级");
        m_btnDownload->SetIcon(IconId::SyncSpin);
    }
    else
    {
        m_btnDownload->SetText("一键下载并安装");
        m_btnDownload->SetIcon(IconId::Download);
    }

    m_btnPlayInstalled->SetEnabled(!busy && state != MarketInstallState::NotInstalled);
}

void SceneMarket::UpdateStarButtonStyles()
{
    const bool busy  = (m_downloading || m_batchUpdating);
    const bool valid = (m_selected >= 0 && m_selected < static_cast<int>(m_items.size()));
    const int myR    = valid ? m_items[static_cast<std::size_t>(m_selected)].myRating : 0;
    const int activeStars = (valid && !busy && m_hoveredStar > 0) ? m_hoveredStar : myR;

    for (int i = 0; i < 5; ++i)
    {
        auto& sb = m_starButtons[static_cast<std::size_t>(i)];
        if (!sb) continue;
        sb->SetText("");
        sb->SetEnabled(valid && !busy);

        const bool lit = valid && (i < activeStars);
        sb->SetIcon(lit ? IconId::StarFilled : IconId::StarOutline, lit ? 0.54f : 0.50f);
        if (lit)
        {
            ButtonColors goldCols = VisualStyle::ButtonColorsFor(ButtonVariant::Accent);
            if (m_hoveredStar > 0)
            {
                goldCols.normal  = { 96, 70, 34, 236 };
                goldCols.hover   = { 118, 88, 40, 246 };
                goldCols.pressed = { 78, 56, 28, 240 };
                goldCols.text    = { 255, 228, 132, 255 };
                goldCols.border  = { 255, 230, 148, 238 };
            }
            else
            {
                goldCols.normal  = { 76, 56, 34, 224 };
                goldCols.hover   = { 102, 76, 38, 240 };
                goldCols.pressed = { 62, 46, 28, 232 };
                goldCols.text    = kGold;
                goldCols.border  = { 250, 216, 157, 208 };
            }
            sb->SetColors(goldCols);
        }
        else
        {
            ButtonColors dimCols = VisualStyle::ButtonColorsFor(ButtonVariant::Secondary);
            dimCols.normal = { 24, 30, 54, 196 };
            dimCols.hover  = { 44, 50, 82, 224 };
            dimCols.text   = { 174, 182, 214, 186 };
            dimCols.border = { 150, 160, 204, 88 };
            sb->SetColors(dimCols);
        }
    }
}

void SceneMarket::RefreshMarket()
{
    if (m_batchUpdating)
        return;

    m_loading = true;
    m_coverFailed.clear();
    m_statusMessage = "正在连接在线谱面市场...";
    MarketQuery q;
    q.q        = m_searchInput ? m_searchInput->GetText() : "";
    q.sort     = m_sortMode;
    q.minLevel = m_minLevelSlider ? m_minLevelSlider->GetValue() : 0.0f;
    q.maxLevel = m_maxLevelSlider ? m_maxLevelSlider->GetValue() : 20.0f;
    q.page     = 1;
    q.pageSize = 30;

    auto alive = m_alive;
    APIClient::GetInstance().FetchMarketChartsAsync(q, [this, alive](MarketListResult res)
    {
        if (!*alive) return;
        m_loading = false;
        if (!res.ok)
        {
            m_items.clear();
            m_installStates.clear();
            m_installedChartIds.clear();
            m_selected = -1;
            m_total    = 0;
            m_statusMessage = "离线或暂不可用：" + res.error;
            StopPreviewPlayback(true);
            return;
        }
        m_total = res.total;
        m_items = std::move(res.charts);
        RefreshInstallStates();
        if (m_items.empty())
        {
            m_selected = -1;
            m_statusMessage = "市场暂无匹配谱面 · 可在工房点击「发布市场」上传首张作品";
            StopPreviewPlayback(true);
        }
        else
        {
            m_statusMessage.clear();
            SelectItem(std::clamp(m_selected < 0 ? 0 : m_selected, 0, static_cast<int>(m_items.size()) - 1));
        }
    });
}

void SceneMarket::StartDownloadSelected()
{
    if (m_downloading || m_batchUpdating || m_selected < 0 || m_selected >= static_cast<int>(m_items.size()))
        return;

    const int targetIdx = m_selected;
    const auto item     = m_items[static_cast<std::size_t>(targetIdx)];
    m_downloading        = true;
    m_downloadElapsedSec = 0.0f;
    m_downloadSpeedBps   = 0.0f;
    m_downloadTotalBytes = item.packageSize;
    m_statusMessage.clear();
    if (m_downloadBar) m_downloadBar->SetValueImmediate(0.02f);
    UpdateDetailButtons();

    auto alive = m_alive;
    APIClient::GetInstance().DownloadAndInstallChartAsync(
        item, {},
        [this, alive](float progress)
        {
            if (!*alive) return;
            const float clamped = std::clamp(progress, 0.0f, 1.0f);
            if (m_downloadBar) m_downloadBar->SetValue(clamped);
            if (m_downloadTotalBytes > 0 && m_downloadElapsedSec > 0.04f)
            {
                const float instBps = (static_cast<float>(m_downloadTotalBytes) * clamped) / m_downloadElapsedSec;
                m_downloadSpeedBps  = (m_downloadSpeedBps <= 1.0f)
                    ? instBps
                    : (m_downloadSpeedBps * 0.65f + instBps * 0.35f);
            }
        },
        [this, alive, targetIdx, title = item.title](MarketDownloadResult res)
        {
            if (!*alive) return;
            m_downloading      = false;
            m_downloadSpeedBps = 0.0f;
            if (res.ok)
            {
                if (m_downloadBar) m_downloadBar->SetValueImmediate(1.0f);
                if (targetIdx >= 0 && targetIdx < static_cast<int>(m_items.size()))
                    m_items[static_cast<std::size_t>(targetIdx)].downloads += 1;
                RefreshInstallStates();
                ToastManager::Instance().Show("已校验 SHA-256 并安装至曲库：" + title, ToastType::Success, 3.8f);
            }
            else
            {
                if (m_downloadBar) m_downloadBar->SetValueImmediate(0.0f);
                UpdateDetailButtons();
                ToastManager::Instance().Show("下载安装失败：" + res.error, ToastType::Error, 4.2f);
            }
        });
}

void SceneMarket::StartBatchUpdate()
{
    if (m_downloading || m_batchUpdating)
        return;

    m_batchUpdateQueue.clear();
    for (std::size_t i = 0; i < m_installStates.size() && i < m_items.size(); ++i)
    {
        if (m_installStates[i] == MarketInstallState::UpdateAvailable)
            m_batchUpdateQueue.push_back(static_cast<int>(i));
    }
    if (m_batchUpdateQueue.empty())
    {
        RefreshInstallStates();
        return;
    }

    m_batchTotal     = static_cast<int>(m_batchUpdateQueue.size());
    m_batchCompleted = 0;
    m_batchFailed    = 0;
    m_batchUpdating  = true;
    m_downloading    = true;
    if (m_downloadBar)
        m_downloadBar->SetValueImmediate(0.0f);
    m_statusMessage = "正在更新 1 / " + std::to_string(m_batchTotal) + " · 0%";
    UpdateDetailButtons();
    ProcessNextBatchUpdate();
}

void SceneMarket::ProcessNextBatchUpdate()
{
    if (m_batchUpdateQueue.empty())
    {
        m_batchUpdating = false;
        m_downloading   = false;
        const int succeeded = m_batchCompleted;
        const int total     = m_batchTotal;
        const int failed    = m_batchFailed;
        if (m_downloadBar)
            m_downloadBar->SetValueImmediate(failed == 0 && total > 0 ? 1.0f : 0.0f);
        RefreshInstallStates();
        if (failed == 0)
        {
            m_statusMessage = "已完成全部 " + std::to_string(succeeded) + " 张已装谱面更新";
            ToastManager::Instance().Show(
                "已装谱面批量更新完成（共更新 " + std::to_string(succeeded) + " 张）",
                ToastType::Success, 4.0f);
        }
        else
        {
            m_statusMessage = "批量更新完成：成功 " + std::to_string(succeeded)
                            + " / " + std::to_string(total)
                            + "（失败 " + std::to_string(failed) + "）";
            ToastManager::Instance().Show(m_statusMessage, ToastType::Warning, 4.5f);
        }
        return;
    }

    const int itemIndex = m_batchUpdateQueue.front();
    m_batchUpdateQueue.erase(m_batchUpdateQueue.begin());
    if (itemIndex < 0 || itemIndex >= static_cast<int>(m_items.size()))
    {
        ++m_batchFailed;
        ProcessNextBatchUpdate();
        return;
    }

    const int currentStep = m_batchTotal - static_cast<int>(m_batchUpdateQueue.size());
    const auto item       = m_items[static_cast<std::size_t>(itemIndex)];
    const float baseOverall = (m_batchTotal > 0)
        ? (static_cast<float>(currentStep - 1) / static_cast<float>(m_batchTotal))
        : 0.0f;
    const int basePct = static_cast<int>(std::lround(baseOverall * 100.0f));
    m_statusMessage = "正在更新 " + std::to_string(currentStep) + " / "
                    + std::to_string(m_batchTotal) + " · " + std::to_string(basePct) + "%";
    if (m_downloadBar)
        m_downloadBar->SetValue(baseOverall);

    auto alive = m_alive;
    APIClient::GetInstance().DownloadAndInstallChartAsync(
        item, {},
        [this, alive, currentStep](float progress)
        {
            if (!*alive) return;
            const float clamped = std::clamp(progress, 0.0f, 1.0f);
            const float overall = (m_batchTotal > 0)
                ? ((static_cast<float>(currentStep - 1) + clamped) / static_cast<float>(m_batchTotal))
                : clamped;
            const int pct = static_cast<int>(std::lround(overall * 100.0f));
            if (m_downloadBar)
                m_downloadBar->SetValue(overall);
            m_statusMessage = "正在更新 " + std::to_string(currentStep) + " / "
                            + std::to_string(m_batchTotal) + " · " + std::to_string(pct) + "%";
        },
        [this, alive, itemIndex](MarketDownloadResult res)
        {
            if (!*alive) return;
            if (res.ok)
            {
                ++m_batchCompleted;
                if (itemIndex >= 0 && itemIndex < static_cast<int>(m_items.size()))
                    m_items[static_cast<std::size_t>(itemIndex)].downloads += 1;
            }
            else
            {
                ++m_batchFailed;
                LOG_WARN("SceneMarket: 批量更新谱面失败 (idx={}): {}", itemIndex, res.error);
            }
            RefreshInstallStates();
            ProcessNextBatchUpdate();
        });
}

void SceneMarket::SubmitRating(int stars)
{
    if (m_selected < 0 || m_selected >= static_cast<int>(m_items.size()))
        return;
    auto& api = APIClient::GetInstance();
    if (!api.IsAuthenticated())
    {
        ToastManager::Instance().Show("请先在主菜单右上角登录账号或启用访客模式后再评分", ToastType::Info, 3.5f);
        return;
    }
    const std::string id = m_items[static_cast<std::size_t>(m_selected)].id;
    auto alive = m_alive;
    api.RateMarketChartAsync(id, stars, {}, [this, alive, id](MarketRateResult res)
    {
        if (!*alive) return;
        if (!res.ok)
        {
            ToastManager::Instance().Show("评分提交失败：" + res.error, ToastType::Warning, 3.2f);
            return;
        }
        for (auto& item : m_items)
        {
            if (item.id == id)
            {
                item.ratingAvg   = res.ratingAvg;
                item.ratingCount = res.ratingCount;
                item.myRating    = res.myRating;
                break;
            }
        }
        UpdateDetailButtons();
        ToastManager::Instance().Show("已提交 " + std::to_string(res.myRating) + " 星评价", ToastType::Success, 2.5f);
    });
}

void SceneMarket::OpenUploadFileDialog()
{
    if (m_uploading) return;
    if (!APIClient::GetInstance().IsAuthenticated())
    {
        ToastManager::Instance().Show("请先在主菜单右上角登录在线账号后再上传谱面", ToastType::Info, 3.6f);
        return;
    }
    static const SDL_DialogFileFilter kFilters[] = {
        { "Sakura Chart Package (.sakura)", "sakura;zip" }
    };
    auto* ctx = new std::shared_ptr<UploadDialogState>(m_dialog);
    SDL_ShowOpenFileDialog([](void* userdata, const char* const* filelist, int)
    {
        std::unique_ptr<std::shared_ptr<UploadDialogState>> holder(
            static_cast<std::shared_ptr<UploadDialogState>*>(userdata));
        std::lock_guard lock((*holder)->mutex);
        (*holder)->path  = (filelist && filelist[0]) ? filelist[0] : "";
        (*holder)->ready = true;
    }, ctx, SDL_GetKeyboardFocus(), kFilters, 1, nullptr, false);
}

void SceneMarket::UploadPackageFile(const std::string& filePath)
{
    if (filePath.empty() || m_uploading) return;
    m_uploading = true;
    ToastManager::Instance().Show("正在校验并上传谱面包至市场...", ToastType::Info, 2.5f);
    auto alive = m_alive;
    APIClient::GetInstance().PublishChartPackageAsync(filePath, {}, [this, alive](MarketPublishResult res)
    {
        if (!*alive) return;
        m_uploading = false;
        if (res.ok)
        {
            ToastManager::Instance().Show("发布成功：" + res.chart.title, ToastType::Success, 4.0f);
            RefreshMarket();
        }
        else
        {
            ToastManager::Instance().Show("发布未通过校验：" + res.error, ToastType::Error, 4.5f);
        }
    });
}

void SceneMarket::PlaySelectedInLibrary()
{
    if (m_selected < 0 || m_selected >= static_cast<int>(m_items.size()))
        return;
    const auto selIdx = static_cast<std::size_t>(m_selected);
    const std::string targetId = (selIdx < m_installedChartIds.size() && !m_installedChartIds[selIdx].empty())
        ? m_installedChartIds[selIdx]
        : m_items[selIdx].chartSlug;
    sakura::game::SelectMemoryState st = sakura::game::SelectContextManager::Load(Config::GetInstance());
    st.chartId         = targetId;
    st.difficultyIndex = 0;
    st.difficultyName.clear();
    sakura::game::SelectContextManager::Save(Config::GetInstance(), st, true);
    m_manager.SwitchScene(std::make_unique<SceneSelect>(m_manager), TransitionType::SakuraSweep, 0.40f);
}

void SceneMarket::OnUpdate(float dt)
{
    m_time += dt;
    if (m_downloading)
        m_downloadElapsedSec += dt;
    if (m_topBar) m_topBar->Update(dt);
    m_particles.Update(dt);

    const bool reducedMotion = Config::GetInstance().Get<bool>("graphics.reduced_motion", false);
    for (auto& [chartId, alpha] : m_coverFadeAlpha)
    {
        (void)chartId;
        if (alpha < 1.0f)
            alpha = reducedMotion ? 1.0f : std::min(1.0f, alpha + dt * 3.8f);
    }

    int nextHoveredStar = 0;
    if (!m_downloading && !m_batchUpdating && m_selected >= 0 && m_selected < static_cast<int>(m_items.size()))
    {
        const auto [mx, my] = Input::GetMousePosition();
        for (int i = 0; i < 5; ++i)
        {
            const auto& sb = m_starButtons[static_cast<std::size_t>(i)];
            if (sb && sb->IsEnabled() && sb->HitTest(mx, my))
            {
                nextHoveredStar = i + 1;
                break;
            }
        }
    }
    if (nextHoveredStar != m_hoveredStar)
    {
        m_hoveredStar = nextHoveredStar;
        UpdateStarButtonStyles();
    }

    if (m_previewDebounceTimer >= 0.0f)
    {
        m_previewDebounceTimer -= dt;
        if (m_previewDebounceTimer <= 0.0f)
        {
            m_previewDebounceTimer = -1.0f;
            const std::string targetId = m_previewTargetId;
            StartPreviewForTarget(targetId);
        }
    }

    if (!m_playingPreviewId.empty())
    {
        auto& audio = sakura::audio::AudioManager::GetInstance();
        sakura::audio::AudioVisualizer::GetInstance().Update(
            dt, audio.GetMusicPosition(), audio.IsPlaying());
    }

    RequestVisibleCovers();

    std::string chosenUpload;
    {
        std::lock_guard lock(m_dialog->mutex);
        if (m_dialog->ready)
        {
            chosenUpload    = std::move(m_dialog->path);
            m_dialog->ready = false;
        }
    }
    if (!chosenUpload.empty())
        UploadPackageFile(chosenUpload);

    if (m_searchInput)       m_searchInput->Update(dt);
    for (auto& b : m_sortButtons) if (b) b->Update(dt);
    if (m_minLevelSlider)    m_minLevelSlider->Update(dt);
    if (m_maxLevelSlider)    m_maxLevelSlider->Update(dt);
    if (m_btnApplyFilter)    m_btnApplyFilter->Update(dt);
    if (m_btnBatchUpdate)    m_btnBatchUpdate->Update(dt);
    if (m_btnUploadPackage)  m_btnUploadPackage->Update(dt);
    if (m_btnRefresh)        m_btnRefresh->Update(dt);
    if (m_btnGoLibrary)      m_btnGoLibrary->Update(dt);
    if (m_btnBack)           m_btnBack->Update(dt);
    if (m_btnPreviewToggle)  m_btnPreviewToggle->Update(dt);
    for (auto& b : m_starButtons) if (b) b->Update(dt);
    if (m_downloadBar)       m_downloadBar->Update(dt);
    if (m_btnDownload)       m_btnDownload->Update(dt);
    if (m_btnPlayInstalled)  m_btnPlayInstalled->Update(dt);
}

void SceneMarket::OnRender(Renderer& r)
{
    const int sw = std::max(1, r.GetScreenWidth());
    const int sh = std::max(1, r.GetScreenHeight());
    if (sw != m_layoutW || sh != m_layoutH)
        ApplyLayout(sw, sh);

    const auto& vp = m_safeViewport;
    const float invAspect = static_cast<float>(sh) / static_cast<float>(sw);

    VisualStyle::DrawSceneBackground(r);
    VisualStyle::DrawSakuraLandscape(r, m_time, 0.62f);
    r.DrawGradientRect({ 0.0f, 0.0f, 1.0f, 1.0f },
        { 8, 12, 26, 130 }, { 12, 16, 34, 100 }, { 8, 12, 26, 178 }, { 10, 14, 30, 160 });

    VisualStyle::DrawBadgePill(r, MapVP(vp, { 0.04f, 0.050f, 0.150f, 0.024f }), "ATELIER MARKET",
        m_font, 0.0125f, { 48, 36, 70, 205 }, { 250, 216, 157, 155 }, kGold);
    VisualStyle::DrawTextEllipsis(r, m_font, "MARKET / 在线谱面市场",
        MapVPX(vp, 0.04f), MapVPY(vp, 0.077f), 0.033f, MapVPW(vp, 0.380f), kWhite);
    VisualStyle::DrawTextEllipsis(r, m_font, "探索社区创作者谱面 · 云端封面试听 · 断点续传与一键升级",
        MapVPX(vp, 0.04f), MapVPY(vp, 0.120f), 0.0170f, MapVPW(vp, 0.380f), kDim);

    if (m_searchInput)      m_searchInput->Render(r);
    for (auto& b : m_sortButtons) if (b) b->Render(r);
    if (m_btnBatchUpdate)   m_btnBatchUpdate->Render(r);
    if (m_btnUploadPackage) m_btnUploadPackage->Render(r);
    if (m_btnRefresh)       m_btnRefresh->Render(r);
    if (m_btnGoLibrary)     m_btnGoLibrary->Render(r);

    // 左侧谱面市场卡片列表（含脉冲骨架屏、平滑淡入封面、省略号防越界与状态徽章）
    const auto [mx, my] = Input::GetMousePosition();
    const float thumbH  = MapVPH(vp, 0.070f);
    const float thumbW  = std::clamp(thumbH * invAspect, MapVPW(vp, 0.030f), MapVPW(vp, 0.054f));

    for (int row = 0; row < 6 && row + m_scroll < static_cast<int>(m_items.size()); ++row)
    {
        const int idx   = row + m_scroll;
        const auto uIdx = static_cast<std::size_t>(idx);
        const auto& c   = m_items[uIdx];
        const float unitY = 0.228f + static_cast<float>(row) * 0.105f;
        const NormRect hitArea = MapVP(vp, { 0.04f, unitY, 0.42f, 0.092f });
        const bool sel  = (idx == m_selected);
        const bool hov  = (mx >= hitArea.x && mx <= hitArea.x + hitArea.width &&
                           my >= hitArea.y && my < hitArea.y + hitArea.height);
        const float ind = sel ? 0.008f : (hov ? 0.004f : 0.0f);
        const NormRect card = MapVP(vp, { 0.04f + ind, unitY, 0.42f - ind, 0.092f });

        if (sel)
        {
            VisualStyle::DrawGlassCard(r, card,
                { 82, 52, 88, 238 }, { 44, 34, 68, 242 },
                { 250, 216, 157, 225 }, { 246, 178, 206, 135 }, 0.012f, 0.55f);
            r.DrawRoundedGradientRect({ card.x + MapVPW(vp, 0.005f), card.y + MapVPH(vp, 0.015f),
                MapVPW(vp, 0.0035f), MapVPH(vp, 0.062f) },
                0.0017f, kGold, kPink, kGold, kPink, 6, true);
        }
        else
        {
            VisualStyle::DrawGlassCard(r, card,
                hov ? Color{ 36, 44, 74, 224 } : Color{ 22, 28, 52, 208 },
                hov ? Color{ 24, 30, 54, 232 } : Color{ 14, 18, 36, 220 },
                hov ? Color{ 246, 178, 206, 135 } : Color{ 166, 176, 214, 68 },
                { 112, 122, 168, 36 }, 0.011f, 0.34f);
        }

        const auto covIt  = m_coverTextures.find(c.id);
        const auto fadeIt = m_coverFadeAlpha.find(c.id);
        const TextureHandle rowCover = (covIt != m_coverTextures.end()) ? covIt->second : INVALID_HANDLE;
        const float rowCoverAlpha    = (fadeIt != m_coverFadeAlpha.end()) ? fadeIt->second : 1.0f;
        const bool rowLoading = (rowCover == INVALID_HANDLE && c.hasCover && m_coverPending.contains(c.id));
        const bool rowPreview = (!m_playingPreviewId.empty() && m_playingPreviewId == c.id);
        const NormRect thumbRect{ card.x + MapVPW(vp, 0.013f), card.y + MapVPH(vp, 0.011f), thumbW, thumbH };
        DrawCoverFrame(r, m_font, thumbRect, 0.006f, rowCover, rowCoverAlpha, rowLoading, sel, rowPreview, m_time);
        if (rowPreview)
        {
            DrawMiniPreviewEqualizer(r,
                { thumbRect.x + thumbRect.width * 0.16f, thumbRect.y + thumbRect.height * 0.62f,
                  thumbRect.width * 0.68f, thumbRect.height * 0.30f }, m_time);
        }

        const float textX      = thumbRect.x + thumbRect.width + MapVPW(vp, 0.011f);
        const NormRect lvPill  = { card.x + card.width - MapVPW(vp, 0.102f), card.y + MapVPH(vp, 0.012f),
                                   MapVPW(vp, 0.090f), MapVPH(vp, 0.026f) };
        const float titleMaxW  = std::max(0.05f, (lvPill.x - MapVPW(vp, 0.008f)) - textX);
        VisualStyle::DrawTextEllipsis(r, m_font, c.title, textX, card.y + MapVPH(vp, 0.011f), 0.0235f, titleMaxW, kWhite);

        auto fmtLv = [](float lv) {
            const int t = static_cast<int>(std::lround(lv * 10.0f));
            return (t % 10 == 0) ? std::to_string(t / 10) : (std::to_string(t / 10) + "." + std::to_string(t % 10));
        };
        const std::string lvStr = (std::abs(c.maxLevel - c.minLevel) < 0.05f)
            ? ("Lv." + fmtLv(c.maxLevel))
            : ("Lv." + fmtLv(c.minLevel) + "~" + fmtLv(c.maxLevel));
        VisualStyle::DrawBadgePill(r, lvPill,
            lvStr, m_font, 0.0130f,
            sel ? Color{ 104, 64, 98, 220 } : Color{ 36, 44, 74, 195 },
            sel ? kGold : Color{ 174, 184, 218, 95 }, sel ? kGold : kPink);

        const auto st = (uIdx < m_installStates.size()) ? m_installStates[uIdx] : MarketInstallState::NotInstalled;
        float curRight = card.x + card.width - MapVPW(vp, 0.012f);

        // 右下角状态与大小徽章：清晰区分 [已安装 Check]、[有更新 SyncSpin] 与下载包大小
        if (st == MarketInstallState::Installed)
        {
            const float pillW = MapVPW(vp, 0.074f);
            VisualStyle::DrawBadgePill(r,
                { curRight - pillW, card.y + MapVPH(vp, 0.050f), pillW, MapVPH(vp, 0.026f) },
                "已安装", m_font, 0.0118f,
                { 22, 46, 44, 224 }, kMint, kMint, IconId::Check);
            curRight -= pillW + MapVPW(vp, 0.006f);
        }
        else if (st == MarketInstallState::UpdateAvailable)
        {
            const float pillW = MapVPW(vp, 0.074f);
            VisualStyle::DrawBadgePill(r,
                { curRight - pillW, card.y + MapVPH(vp, 0.050f), pillW, MapVPH(vp, 0.026f) },
                "有更新", m_font, 0.0118f,
                { 58, 44, 28, 228 }, kGold, kGold, IconId::SyncSpin);
            curRight -= pillW + MapVPW(vp, 0.006f);
        }

        if (c.packageSize > 0)
        {
            const std::string sizeStr = FmtBytes(c.packageSize);
            const float sizePillW = MapVPW(vp, 0.068f);
            VisualStyle::DrawBadgePill(r,
                { curRight - sizePillW, card.y + MapVPH(vp, 0.050f), sizePillW, MapVPH(vp, 0.026f) },
                sizeStr, m_font, 0.0112f,
                { 26, 34, 58, 206 }, { 138, 218, 248, 125 }, kCyan,
                st == MarketInstallState::NotInstalled ? IconId::Download : IconId::None);
            curRight -= sizePillW + MapVPW(vp, 0.006f);
        }

        const std::string rateStr = (c.ratingCount > 0) ? FmtFloat(c.ratingAvg, 1) : std::string("新");
        const float rateW = r.MeasureTextWidth(m_font, rateStr, 0.0135f);
        r.DrawText(m_font, rateStr, curRight, card.y + MapVPH(vp, 0.054f), 0.0135f, kGold, TextAlign::Right);
        curRight -= rateW + MapVPW(vp, 0.003f);
        UIIcon::Draw(r, IconId::StarFilled,
            { curRight - MapVPW(vp, 0.012f), card.y + MapVPH(vp, 0.0545f), MapVPW(vp, 0.012f), MapVPH(vp, 0.016f) }, kGold);
        curRight -= MapVPW(vp, 0.016f);

        const float subMaxW = std::max(0.04f, (curRight - MapVPW(vp, 0.005f)) - textX);
        VisualStyle::DrawTextEllipsis(r, m_font,
            c.artist + " · 谱师 " + c.charter + " · " + FmtFloat(c.bpm, 0) + " BPM",
            textX, card.y + MapVPH(vp, 0.053f), 0.0148f, subMaxW, kDim);
    }

    if (m_items.empty())
    {
        VisualStyle::DrawGlassCard(r, MapVP(vp, { 0.04f, 0.36f, 0.42f, 0.22f }),
            { 24, 30, 56, 215 }, { 14, 18, 36, 228 }, { 250, 216, 157, 130 }, { 140, 150, 192, 48 }, 0.014f, 0.42f);
        UIIcon::Draw(r, m_loading ? IconId::SyncSpin : IconId::MusicNote,
            MapVP(vp, { 0.226f, 0.378f, 0.048f, 0.048f }), kGold);
        VisualStyle::DrawTextEllipsis(r, m_font,
            m_loading ? "正在同步在线曲库..." : "暂无符合筛选条件的市场谱面",
            MapVPX(vp, 0.25f), MapVPY(vp, 0.438f), 0.023f, MapVPW(vp, 0.38f), kWhite, TextAlign::Center);
        VisualStyle::DrawTextEllipsis(r, m_font, m_statusMessage,
            MapVPX(vp, 0.25f), MapVPY(vp, 0.492f), 0.0158f, MapVPW(vp, 0.38f), kDim, TextAlign::Center);
    }

    const std::string footerLine = m_batchUpdating
        ? m_statusMessage
        : ("共 " + std::to_string(m_total) + " 张在线谱面  ·  ↑ ↓ 浏览  /  Enter 一键安装  /  拖拽 .sakura 直接上传");
    VisualStyle::DrawTextEllipsis(r, m_font, footerLine,
        MapVPX(vp, 0.04f), MapVPY(vp, 0.868f), 0.0150f, MapVPW(vp, 0.42f),
        m_batchUpdating ? kGold : kDim);

    // 右侧难度过滤与谱面详情卡片
    VisualStyle::DrawGlassCard(r, MapVP(vp, { 0.49f, 0.160f, 0.47f, 0.715f }),
        { 24, 30, 56, 220 }, { 14, 18, 36, 236 }, { 250, 216, 157, 175 }, { 168, 158, 214, 70 }, 0.018f, 0.56f);

    r.DrawText(m_font, "下限", MapVPX(vp, 0.512f), MapVPY(vp, 0.182f), 0.0155f, kDim);
    r.DrawText(m_font, "上限", MapVPX(vp, 0.688f), MapVPY(vp, 0.182f), 0.0155f, kDim);
    if (m_minLevelSlider) m_minLevelSlider->Render(r);
    if (m_maxLevelSlider) m_maxLevelSlider->Render(r);
    if (m_btnApplyFilter) m_btnApplyFilter->Render(r);
    VisualStyle::DrawGildedDivider(r, MapVPX(vp, 0.512f), MapVPX(vp, 0.940f), MapVPY(vp, 0.222f), 0.65f);

    if (m_selected >= 0 && m_selected < static_cast<int>(m_items.size()))
    {
        const auto selIdx = static_cast<std::size_t>(m_selected);
        const auto& c     = m_items[selIdx];
        const auto st     = (selIdx < m_installStates.size()) ? m_installStates[selIdx] : MarketInstallState::NotInstalled;

        const float detailCoverH = MapVPH(vp, 0.174f);
        const float detailCoverW = std::clamp(detailCoverH * invAspect, MapVPW(vp, 0.080f), MapVPW(vp, 0.112f));
        const NormRect detailCoverRect{ MapVPX(vp, 0.515f), MapVPY(vp, 0.238f), detailCoverW, detailCoverH };
        const auto detCovIt  = m_coverTextures.find(c.id);
        const auto detFadeIt = m_coverFadeAlpha.find(c.id);
        const TextureHandle detCover = (detCovIt != m_coverTextures.end()) ? detCovIt->second : INVALID_HANDLE;
        const float detCoverAlpha    = (detFadeIt != m_coverFadeAlpha.end()) ? detFadeIt->second : 1.0f;
        const bool detCoverLoading   = (detCover == INVALID_HANDLE && c.hasCover && m_coverPending.contains(c.id));
        const bool detPreviewPlaying = (!m_playingPreviewId.empty() && m_playingPreviewId == c.id);

        DrawCoverFrame(r, m_font, detailCoverRect, 0.010f, detCover, detCoverAlpha, detCoverLoading, true, detPreviewPlaying, m_time);
        if (detPreviewPlaying)
        {
            sakura::audio::AudioVisualizer::GetInstance().RenderBars(
                r,
                { detailCoverRect.x + MapVPW(vp, 0.006f), detailCoverRect.y + detailCoverRect.height - MapVPH(vp, 0.032f),
                  std::max(0.02f, detailCoverRect.width - MapVPW(vp, 0.012f)), MapVPH(vp, 0.024f) },
                kPink, kMint, 0.88f);
        }

        const float metaX = MapVPX(vp, 0.642f);
        const float metaW = MapVPX(vp, 0.940f) - metaX;

        const std::string stBadge = st == MarketInstallState::Installed ? "INSTALLED / 已安装"
            : (st == MarketInstallState::UpdateAvailable ? "UPDATE / 有更新" : "CLOUD PACKAGE");
        const IconId stBadgeIcon = st == MarketInstallState::Installed ? IconId::Check
            : (st == MarketInstallState::UpdateAvailable ? IconId::SyncSpin : IconId::MusicNote);
        VisualStyle::DrawBadgePill(r, { metaX, MapVPY(vp, 0.238f), MapVPW(vp, 0.146f), MapVPH(vp, 0.025f) },
            stBadge, m_font, 0.0118f,
            { 44, 34, 68, 210 }, st == MarketInstallState::Installed ? kMint : kGold,
            st == MarketInstallState::Installed ? kMint : kGold, stBadgeIcon);

        const std::string shaShort = c.packageSha256.substr(0, std::min<std::size_t>(8, c.packageSha256.size()));
        VisualStyle::DrawTextEllipsis(r, m_font, FmtBytes(c.packageSize) + " · SHA " + shaShort,
            MapVPX(vp, 0.940f), MapVPY(vp, 0.241f), 0.0132f, MapVPW(vp, 0.144f), kDim, TextAlign::Right);

        VisualStyle::DrawTextEllipsis(r, m_font, c.title, metaX, MapVPY(vp, 0.270f), 0.0285f, metaW, kWhite);
        VisualStyle::DrawTextEllipsis(r, m_font,
            c.artist + "  ·  谱师 " + c.charter + " (@" + c.uploaderName + ")",
            metaX, MapVPY(vp, 0.312f), 0.0170f, metaW, kDim);

        const std::string ratingText = (c.ratingCount > 0)
            ? (FmtFloat(c.ratingAvg, 2) + " (" + std::to_string(c.ratingCount) + ")")
            : "暂无评分";
        UIIcon::Draw(r, IconId::StarFilled, MapVP(vp, { 0.642f, 0.343f, 0.014f, 0.019f }), kGold);
        VisualStyle::DrawTextEllipsis(r, m_font,
            ratingText + "  ·  " + FmtFloat(c.bpm, 0) + " BPM  ·  累计下载 " + std::to_string(c.downloads),
            metaX + MapVPW(vp, 0.017f), MapVPY(vp, 0.342f), 0.0160f, metaW - MapVPW(vp, 0.017f), kGold);

        if (m_btnPreviewToggle)
            m_btnPreviewToggle->Render(r);

        std::string previewHint = "支持云端流式试听";
        Color previewHintCol    = kDim;
        if (!c.hasPreview)
        {
            previewHint    = "包内无试听流";
            previewHintCol = kDim;
        }
        else if (m_previewLoading && m_previewTargetId == c.id)
        {
            previewHint    = "正在缓冲云端试听...";
            previewHintCol = kCyan;
        }
        else if (detPreviewPlaying)
        {
            previewHint    = "22s 高潮循环试听中";
            previewHintCol = kMint;
        }
        else if (m_previewDebounceTimer >= 0.0f && m_previewTargetId == c.id)
        {
            previewHint    = "即将自动播放试听...";
            previewHintCol = kGold;
        }

        if (!m_playingPreviewId.empty())
        {
            // 试听激活时在按钮右侧实时渲染 5 柱动态音频跃动条
            DrawMiniPreviewEqualizer(r, MapVP(vp, { 0.782f, 0.377f, 0.028f, 0.031f }), m_time);
            VisualStyle::DrawTextEllipsis(r, m_font, previewHint,
                MapVPX(vp, 0.816f), MapVPY(vp, 0.384f), 0.0142f, MapVPW(vp, 0.124f), previewHintCol);
        }
        else
        {
            VisualStyle::DrawTextEllipsis(r, m_font, previewHint,
                MapVPX(vp, 0.784f), MapVPY(vp, 0.384f), 0.0142f, MapVPW(vp, 0.156f), previewHintCol);
        }

        // 难度胶囊预览
        r.DrawText(m_font, "INCLUDED DIFFICULTIES / 包含难度", MapVPX(vp, 0.515f), MapVPY(vp, 0.426f), 0.0145f, kDim);
        const int showDiffs = std::min(4, static_cast<int>(c.difficulties.size()));
        for (int i = 0; i < showDiffs; ++i)
        {
            const auto& d = c.difficulties[static_cast<std::size_t>(i)];
            VisualStyle::DrawBadgePill(r,
                MapVP(vp, { 0.515f + static_cast<float>(i) * 0.108f, 0.452f, 0.102f, 0.034f }),
                d.name + " Lv." + sakura::game::FormatDifficultyLevel(d.level), m_font, 0.0140f,
                { 36, 42, 72, 210 }, { 246, 178, 206, 145 }, kPink);
        }

        // 简介与标签
        r.DrawRoundedRect(MapVP(vp, { 0.515f, 0.502f, 0.425f, 0.104f }), 0.010f, { 16, 20, 38, 175 }, true, 8);
        const std::string desc = c.description.empty() ? "创作者未填写额外谱面说明。" : c.description;
        VisualStyle::DrawTextEllipsis(r, m_font, desc,
            MapVPX(vp, 0.528f), MapVPY(vp, 0.516f), 0.0170f, MapVPW(vp, 0.398f), kWhite);
        if (!c.tags.empty())
        {
            std::string tagLine = "标签：";
            for (std::size_t i = 0; i < c.tags.size(); ++i)
                tagLine += (i > 0 ? "  #" : "#") + c.tags[i];
            VisualStyle::DrawTextEllipsis(r, m_font, tagLine,
                MapVPX(vp, 0.528f), MapVPY(vp, 0.564f), 0.0150f, MapVPW(vp, 0.398f), kCyan);
        }

        // 金色连排星标评分组件（悬停高亮前 N 颗星）
        r.DrawText(m_font, "RATE THIS CHART / 为谱面打分", MapVPX(vp, 0.515f), MapVPY(vp, 0.618f), 0.0142f, kDim);
        float starRightEdge = MapVPX(vp, 0.515f);
        for (auto& sb : m_starButtons)
        {
            if (!sb) continue;
            sb->Render(r);
            const auto b = sb->GetBounds();
            starRightEdge = std::max(starRightEdge, b.x + b.width);
        }
        std::string starSummary;
        Color starSummaryCol = kDim;
        if (m_hoveredStar > 0 && !m_downloading && !m_batchUpdating)
        {
            starSummary    = "点击提交 " + std::to_string(m_hoveredStar) + " 星评价";
            starSummaryCol = kGold;
        }
        else if (c.myRating > 0)
        {
            starSummary    = "我的评分：" + std::to_string(c.myRating) + " / 5 星";
            starSummaryCol = kGold;
        }
        else
        {
            starSummary    = "悬停点亮 1~5 星标打分";
            starSummaryCol = kDim;
        }
        const float starSumX = starRightEdge + MapVPW(vp, 0.014f);
        const float starSumW = std::max(0.04f, MapVPX(vp, 0.940f) - starSumX);
        VisualStyle::DrawTextEllipsis(r, m_font, starSummary,
            starSumX, MapVPY(vp, 0.654f), 0.0150f, starSumW, starSummaryCol);

        std::string dlLabel = "PACKAGE INTEGRITY / HTTP Range 断点续传与 SHA-256 校验就绪";
        Color dlLabelColor  = kDim;
        if (m_batchUpdating)
        {
            dlLabel      = m_statusMessage;
            dlLabelColor = kGold;
        }
        else if (m_downloading)
        {
            const std::string speedTag = (m_downloadSpeedBps > 1.0f)
                ? (" · " + FmtBytes(static_cast<std::size_t>(m_downloadSpeedBps)) + "/s")
                : "";
            dlLabel      = "DOWNLOADING / 断点续传与 SHA-256 核验中" + speedTag;
            dlLabelColor = kGold;
        }
        else if (!m_statusMessage.empty())
        {
            dlLabel      = m_statusMessage;
            dlLabelColor = kCyan;
        }
        VisualStyle::DrawTextEllipsis(r, m_font, dlLabel,
            MapVPX(vp, 0.515f), MapVPY(vp, 0.700f), 0.0138f, MapVPW(vp, 0.425f), dlLabelColor);

        // 平滑环形 + 条形双进度指示
        const float ringProg = m_downloadBar ? std::clamp(m_downloadBar->GetDisplayedValue(), 0.0f, 1.0f) : 0.0f;
        const float ringCx   = MapVPX(vp, 0.530f);
        const float ringCy   = MapVPY(vp, 0.744f);
        const float ringRad  = 0.0145f;
        r.DrawCircleOutline(ringCx, ringCy, ringRad, { 128, 138, 182, 72 }, 0.0022f, 36);
        if (ringProg > 0.005f)
        {
            const Color arcCol = (st == MarketInstallState::Installed && !m_downloading) ? kMint : kGold;
            r.DrawArc(ringCx, ringCy, ringRad, -90.0f, -90.0f + 360.0f * ringProg, arcCol, 0.0024f, 48);
        }
        const IconId ringIcon = m_downloading ? IconId::SyncSpin
            : (st == MarketInstallState::Installed ? IconId::Check : IconId::Download);
        const Color ringIconCol = m_downloading ? kGold
            : (st == MarketInstallState::Installed ? kMint : kDim);
        UIIcon::Draw(r, ringIcon,
            { ringCx - ringRad * invAspect * 0.9f, ringCy - ringRad * 0.9f,
              ringRad * invAspect * 1.8f, ringRad * 1.8f },
            ringIconCol, 0.72f);

        if (m_downloadBar)      m_downloadBar->Render(r);
        if (m_btnDownload)      m_btnDownload->Render(r);
        if (m_btnPlayInstalled) m_btnPlayInstalled->Render(r);
    }
    else
    {
        VisualStyle::DrawTextEllipsis(r, m_font, "从左侧选择一张谱面查看详情与下载",
            MapVPX(vp, 0.725f), MapVPY(vp, 0.48f), 0.022f, MapVPW(vp, 0.42f), kDim, TextAlign::Center);
    }

    if (m_btnBack) m_btnBack->Render(r);
    m_particles.Render(r);
    if (m_topBar)
    {
        m_topBar->Render(r);
        m_topBar->RenderDrawer(r);
    }
}

void SceneMarket::OnEvent(const SDL_Event& e)
{
    if (m_topBar && m_topBar->HandleEvent(e))
        return;
    if (e.type == SDL_EVENT_DROP_FILE && e.drop.data)
    {
        UploadPackageFile(e.drop.data);
        return;
    }

    if (m_searchInput && m_searchInput->HandleEvent(e))
    {
        if (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_TEXT_INPUT)
            return;
    }
    const bool typing = m_searchInput && m_searchInput->IsFocused();

    if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && !typing)
    {
        if (e.key.scancode == SDL_SCANCODE_ESCAPE)
        {
            m_manager.SwitchScene(std::make_unique<SceneMenu>(m_manager), TransitionType::SilkShutter, 0.36f);
            return;
        }
        if (e.key.scancode == SDL_SCANCODE_F5)
        {
            RefreshMarket();
            return;
        }
        if (e.key.scancode == SDL_SCANCODE_F && (e.key.mod & SDL_KMOD_CTRL))
        {
            if (m_searchInput) m_searchInput->SetFocused(true);
            return;
        }
        if (e.key.scancode == SDL_SCANCODE_UP && !m_items.empty())
        {
            SelectItem(m_selected - 1);
            return;
        }
        if (e.key.scancode == SDL_SCANCODE_DOWN && !m_items.empty())
        {
            SelectItem(m_selected + 1);
            return;
        }
        if (e.key.scancode == SDL_SCANCODE_RETURN && m_selected >= 0 && m_selected < static_cast<int>(m_items.size()))
        {
            const auto selIdx = static_cast<std::size_t>(m_selected);
            if (selIdx < m_installStates.size() && m_installStates[selIdx] == MarketInstallState::Installed)
                PlaySelectedInLibrary();
            else
                StartDownloadSelected();
            return;
        }
    }

    const auto mouse = Input::GetMousePosition();
    const auto& vp   = m_safeViewport;
    const NormRect listBounds = MapVP(vp, { 0.04f, 0.228f, 0.42f, 0.630f });
    if (e.type == SDL_EVENT_MOUSE_WHEEL && mouse.x <= MapVPX(vp, 0.47f))
    {
        m_scroll = std::clamp(m_scroll - static_cast<int>(e.wheel.y), 0,
                              std::max(0, static_cast<int>(m_items.size()) - 6));
        RequestVisibleCovers();
    }
    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT &&
        mouse.x >= listBounds.x && mouse.x <= listBounds.x + listBounds.width &&
        mouse.y >= listBounds.y && mouse.y < listBounds.y + listBounds.height)
    {
        const float rowStride = MapVPH(vp, 0.105f);
        const int row = (rowStride > 1e-5f)
            ? (static_cast<int>((mouse.y - listBounds.y) / rowStride) + m_scroll)
            : m_scroll;
        if (row >= 0 && row < static_cast<int>(m_items.size()))
        {
            SelectItem(row);
            return;
        }
    }

    for (auto& b : m_sortButtons) if (b && b->HandleEvent(e)) return;
    if (m_minLevelSlider   && m_minLevelSlider->HandleEvent(e))   return;
    if (m_maxLevelSlider   && m_maxLevelSlider->HandleEvent(e))   return;
    if (m_btnApplyFilter   && m_btnApplyFilter->HandleEvent(e))   return;
    if (m_btnBatchUpdate   && m_btnBatchUpdate->HandleEvent(e))   return;
    if (m_btnUploadPackage && m_btnUploadPackage->HandleEvent(e)) return;
    if (m_btnRefresh       && m_btnRefresh->HandleEvent(e))       return;
    if (m_btnGoLibrary     && m_btnGoLibrary->HandleEvent(e))     return;
    if (m_btnBack          && m_btnBack->HandleEvent(e))          return;

    if (m_selected >= 0 && m_selected < static_cast<int>(m_items.size()))
    {
        if (m_btnPreviewToggle && m_btnPreviewToggle->HandleEvent(e)) return;
        for (auto& sb : m_starButtons) if (sb && sb->HandleEvent(e))  return;
        if (m_btnDownload      && m_btnDownload->HandleEvent(e))      return;
        if (m_btnPlayInstalled && m_btnPlayInstalled->HandleEvent(e)) return;
    }
}

} // namespace sakura::scene
