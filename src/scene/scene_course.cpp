// scene_course.cpp — 樱华道场 · 段位认定场景实现 (v1.4.0)

#include "scene_course.h"
#include "scene_game.h"
#include "scene_menu.h"
#include "audio/audio_manager.h"
#include "core/config.h"
#include "core/input.h"
#include "core/paths.h"
#include "data/database.h"
#include "game/chart_loader.h"
#include "game/chart_utils.h"
#include "ui/scroll_layout_math.h"
#include "ui/toast.h"
#include "ui/ui_icon.h"
#include "ui/visual_style.h"
#include "utils/logger.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <string>
#include <utility>

namespace sakura::scene
{

using namespace sakura::core;
using namespace sakura::ui;
using namespace sakura::game;

namespace
{
constexpr Color kPink { 246, 178, 206, 255 };
constexpr Color kGold { 250, 216, 157, 255 };
constexpr Color kCyan { 138, 218, 248, 255 };
constexpr Color kMint { 152, 236, 194, 255 };
constexpr Color kCoral{ 255, 134, 150, 255 };
constexpr Color kDim  { 168, 178, 204, 255 };
constexpr Color kWhite{ 248, 242, 248, 255 };

constexpr int   VISIBLE_COURSE_ROWS = 6;
constexpr float COURSE_CARD_X       = 0.04f;
constexpr float COURSE_CARD_Y0      = 0.20f;
constexpr float COURSE_CARD_W       = 0.42f;
constexpr float COURSE_CARD_H       = 0.098f;
constexpr float COURSE_CARD_STRIDE  = 0.112f;

int g_courseScreenW = 1600;
int g_courseScreenH = 900;

struct SafeBand
{
    LayoutRect vp{ 0.0f, 0.0f, 1.0f, 1.0f };

    constexpr float X(float lx) const noexcept { return vp.x + lx * vp.width; }
    constexpr float Y(float ly) const noexcept { return vp.y + ly * vp.height; }
    constexpr float W(float lw) const noexcept { return lw * vp.width; }
    constexpr float H(float lh) const noexcept { return lh * vp.height; }

    constexpr NormRect Rect(float x, float y, float w, float h) const noexcept
    {
        return { X(x), Y(y), W(w), H(h) };
    }
};

void RefreshCourseWindowSize() noexcept
{
    if (SDL_Window* win = SDL_GetKeyboardFocus())
    {
        int ww = 0;
        int wh = 0;
        SDL_GetWindowSize(win, &ww, &wh);
        if (ww > 0 && wh > 0)
        {
            g_courseScreenW = ww;
            g_courseScreenH = wh;
            return;
        }
    }
    auto& cfg = Config::GetInstance();
    g_courseScreenW = std::max(1, cfg.Get<int>(ConfigKeys::kWindowWidth, 1600));
    g_courseScreenH = std::max(1, cfg.Get<int>(ConfigKeys::kWindowHeight, 900));
}

SafeBand MakeCourseSafeBand(int screenW, int screenH) noexcept
{
    LayoutRect vp = ComputeSafeAspectViewport(screenW, screenH);
    if (vp.IsEmpty())
        vp = LayoutRect{ 0.0f, 0.0f, 1.0f, 1.0f };
    return SafeBand{ vp };
}

void SyncCourseButtons(const SafeBand& band,
                       Button* btnBack,
                       Button* btnStart,
                       Button* btnCloseSummary)
{
    if (btnBack)
        btnBack->SetBounds(band.Rect(0.04f, 0.908f, 0.13f, 0.056f));
    if (btnStart)
        btnStart->SetBounds(band.Rect(0.73f, 0.908f, 0.23f, 0.056f));
    if (btnCloseSummary)
        btnCloseSummary->SetBounds(band.Rect(0.42f, 0.68f, 0.16f, 0.050f));
}

void DrawRoundedGlassLifeGauge(Renderer& renderer,
                               NormRect trackRect,
                               float ratio,
                               Color fillStart,
                               Color fillEnd,
                               Color borderTop)
{
    if (trackRect.width <= 0.0f || trackRect.height <= 0.0f)
        return;

    const float radius   = trackRect.height * 0.5f;
    const float clampedR = std::clamp(ratio, 0.0f, 1.0f);

    renderer.DrawRoundedGradientRect(
        trackRect, radius,
        { 12, 16, 32, 226 }, { 16, 22, 42, 226 },
        {  8, 11, 24, 238 }, { 12, 15, 30, 238 }, 8, true);

    if (clampedR > 0.004f)
    {
        const float fillW = std::max(trackRect.height, trackRect.width * clampedR);
        const NormRect fillRect{ trackRect.x, trackRect.y, std::min(trackRect.width, fillW), trackRect.height };
        renderer.DrawRoundedGradientRect(
            fillRect, radius,
            fillStart, fillEnd,
            fillStart.WithAlpha(215), fillEnd.WithAlpha(225), 8, true);

        const float specH = trackRect.height * 0.42f;
        if (fillRect.width > radius * 1.2f)
        {
            renderer.DrawRoundedGradientRect(
                { fillRect.x + 0.0012f, fillRect.y + 0.0010f, std::max(0.0f, fillRect.width - 0.0024f), specH },
                specH * 0.5f,
                { 255, 250, 252, 68 }, { 255, 244, 226, 48 },
                { 255, 250, 252,  0 }, { 255, 244, 226,  0 }, 6, false);
        }
    }

    renderer.DrawRoundedRectOutlineGradient(
        trackRect, radius,
        borderTop, { 128, 140, 188, 52 }, 0.0011f, 8);
}

std::string FmtFloat(double val, int prec = 1)
{
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(prec) << val;
    return oss.str();
}

std::string FormatScore(int score)
{
    const bool neg = score < 0;
    const long long absVal = neg ? -static_cast<long long>(score) : static_cast<long long>(score);
    const std::string raw = std::to_string(absVal);
    std::string out;
    out.reserve(raw.size() + raw.size() / 3 + 1);
    int count = 0;
    for (auto it = raw.rbegin(); it != raw.rend(); ++it)
    {
        if (count > 0 && count % 3 == 0)
            out.push_back(',');
        out.push_back(*it);
        ++count;
    }
    if (neg)
        out.push_back('-');
    std::reverse(out.begin(), out.end());
    return out;
}

const ChartInfo* FindChartById(const std::vector<ChartInfo>& charts, std::string_view chartId)
{
    for (const auto& c : charts)
    {
        if (c.id == chartId)
            return &c;
    }
    return nullptr;
}
} // namespace

SceneCourse::SceneCourse(SceneManager& mgr,
                         std::optional<CourseRecord> finishedSummary)
    : m_manager(mgr)
    , m_finishedSummary(std::move(finishedSummary))
    , m_showSummaryModal(m_finishedSummary.has_value())
{
    if (m_finishedSummary.has_value() && !m_finishedSummary->courseId.empty())
    {
        const auto& courses = GetOfficialCourses();
        for (int i = 0; i < static_cast<int>(courses.size()); ++i)
        {
            if (courses[i].id == m_finishedSummary->courseId)
            {
                m_selected = i;
                break;
            }
        }
    }
}

void SceneCourse::OnEnter()
{
    LOG_INFO("[SceneCourse] 进入樱华道场 · 段位认定");

    m_font = ResourceManager::GetInstance().GetDefaultFontHandle();
    m_time = 0.0f;
    m_topBar = std::make_unique<TopBar>("DAN DOJO  ·  樱华道场", m_font,
        [this]()
        {
            CourseSession::GetInstance().Abort();
            m_manager.SwitchScene(std::make_unique<SceneMenu>(m_manager), TransitionType::SilkShutter, 0.38f);
        });
    sakura::audio::AudioManager::GetInstance().EnsureMenuBgm();

    m_particles.Clear();
    m_petalEmitter = m_particles.EmitContinuous(
        0.5f, 0.0f, 2.8f, sakura::effects::ParticlePresets::SakuraPetal());

    ChartLoader loader;
    m_allCharts = loader.ScanCharts("resources/charts");
    auto userCharts = loader.ScanCharts(Paths::User("charts"));
    for (auto& c : userCharts)
    {
        auto existing = std::find_if(m_allCharts.begin(), m_allCharts.end(),
            [&](const ChartInfo& other) { return !c.id.empty() && other.id == c.id; });
        if (existing == m_allCharts.end())
            m_allCharts.push_back(std::move(c));
        else
            *existing = std::move(c);
    }

    RefreshRecords();

    const int totalCourses = static_cast<int>(GetOfficialCourses().size());
    if (totalCourses > 0)
    {
        m_selected = std::clamp(m_selected, 0, totalCourses - 1);
        if (m_selected < m_scroll)
            m_scroll = m_selected;
        if (m_selected >= m_scroll + VISIBLE_COURSE_ROWS)
            m_scroll = m_selected - (VISIBLE_COURSE_ROWS - 1);
        m_scroll = std::clamp(m_scroll, 0, std::max(0, totalCourses - VISIBLE_COURSE_ROWS));
    }
    else
    {
        m_selected = 0;
        m_scroll   = 0;
    }

    m_btnBack = std::make_unique<Button>(
        NormRect{ 0.04f, 0.908f, 0.13f, 0.056f },
        "返回主页", m_font, 0.021f, 0.010f);
    m_btnBack->SetIcon(IconId::Back);
    m_btnBack->SetTextAlign(TextAlign::Center);
    VisualStyle::ApplyButton(m_btnBack.get(), ButtonVariant::Secondary);
    m_btnBack->SetOnClick([this]()
    {
        CourseSession::GetInstance().Abort();
        m_manager.SwitchScene(std::make_unique<SceneMenu>(m_manager), TransitionType::SilkShutter, 0.38f);
    });

    m_btnStart = std::make_unique<Button>(
        NormRect{ 0.73f, 0.908f, 0.23f, 0.056f },
        "开始段位考核", m_font, 0.022f, 0.010f);
    m_btnStart->SetIcon(IconId::Play);
    m_btnStart->SetTextAlign(TextAlign::Center);
    VisualStyle::ApplyButton(m_btnStart.get(), ButtonVariant::Primary);
    m_btnStart->SetOnClick([this]() { StartSelectedCourse(); });

    m_btnCloseSummary = std::make_unique<Button>(
        NormRect{ 0.42f, 0.68f, 0.16f, 0.050f },
        "确 认", m_font, 0.021f, 0.010f);
    m_btnCloseSummary->SetIcon(IconId::Check);
    m_btnCloseSummary->SetTextAlign(TextAlign::Center);
    VisualStyle::ApplyButton(m_btnCloseSummary.get(), ButtonVariant::Primary);
    m_btnCloseSummary->SetOnClick([this]()
    {
        m_showSummaryModal = false;
        RefreshRecords();
    });

    RefreshCourseWindowSize();
    SyncCourseButtons(MakeCourseSafeBand(g_courseScreenW, g_courseScreenH),
                      m_btnBack.get(), m_btnStart.get(), m_btnCloseSummary.get());
}

void SceneCourse::OnExit()
{
    if (m_petalEmitter >= 0)
    {
        m_particles.StopEmitter(m_petalEmitter);
        m_petalEmitter = -1;
    }
    m_particles.Clear();
    m_btnBack.reset();
    m_btnStart.reset();
    m_btnCloseSummary.reset();
    m_topBar.reset();
}

void SceneCourse::RefreshRecords()
{
    const auto& courses = GetOfficialCourses();
    m_records.clear();
    m_records.reserve(courses.size());
    auto& db = sakura::data::Database::GetInstance();
    for (const auto& c : courses)
    {
        m_records.push_back(db.GetCourseRecord(c.id));
    }
}

void SceneCourse::StartSelectedCourse()
{
    const auto& courses = GetOfficialCourses();
    if (m_selected < 0 || m_selected >= static_cast<int>(courses.size()))
        return;

    const auto& course = courses[m_selected];
    auto& session = CourseSession::GetInstance();
    if (!session.Start(course, m_allCharts))
    {
        LOG_WARN("[SceneCourse] 无法启动段位 {}：缺少课题谱面", course.id);
        ToastManager::Instance().Show("缺少该段位所需的本地课题谱面，无法开始考核", ToastType::Error, 3.5f);
        return;
    }

    ChartInfo stage0Chart;
    int stage0DiffIdx = 0;
    if (!session.GetCurrentStageChart(stage0Chart, stage0DiffIdx))
    {
        session.Abort();
        ToastManager::Instance().Show("段位首曲解析失败，无法开始考核", ToastType::Error, 3.5f);
        return;
    }

    PlayOptions opts;
    opts.mode         = PlayMode::Standard;
    opts.isCourseMode = true;

    LOG_INFO("[SceneCourse] 开始段位考核: {} [{}]", course.title, course.badgeText);
    m_manager.SwitchScene(
        std::make_unique<SceneGame>(m_manager, stage0Chart, stage0DiffIdx, opts),
        TransitionType::SakuraSweep, 0.42f);
}

void SceneCourse::OnUpdate(float dt)
{
    m_time += dt;
    m_particles.Update(dt);

    if (m_showSummaryModal && m_finishedSummary.has_value())
    {
        if (m_btnCloseSummary)
            m_btnCloseSummary->Update(dt);
        return;
    }

    const auto& courses = GetOfficialCourses();
    if (m_btnBack)
        m_btnBack->Update(dt);
    if (m_btnStart)
    {
        m_btnStart->SetEnabled(!courses.empty() && m_selected >= 0 && m_selected < static_cast<int>(courses.size()));
        m_btnStart->Update(dt);
    }
}

void SceneCourse::OnRender(Renderer& renderer)
{
    g_courseScreenW = std::max(1, renderer.GetScreenWidth());
    g_courseScreenH = std::max(1, renderer.GetScreenHeight());
    const SafeBand band     = MakeCourseSafeBand(g_courseScreenW, g_courseScreenH);
    const float invAspect   = static_cast<float>(g_courseScreenH) / static_cast<float>(g_courseScreenW);
    SyncCourseButtons(band, m_btnBack.get(), m_btnStart.get(), m_btnCloseSummary.get());

    VisualStyle::DrawSceneBackground(renderer);
    VisualStyle::DrawSakuraLandscape(renderer, m_time, 0.64f);
    renderer.DrawGradientRect({ 0.0f, 0.0f, 1.0f, 1.0f },
        { 8, 12, 26, 126 }, { 12, 16, 34, 96 },
        { 8, 12, 26, 176 }, { 10, 14, 30, 158 });
    if (m_font == INVALID_HANDLE)
        return;

    // ── 顶部标题区 ────────────────────────────────────────────────────────────
    VisualStyle::DrawBadgePill(renderer,
        band.Rect(0.04f, 0.044f, 0.160f, 0.026f),
        "SAKURA DOJO", m_font, 0.0128f,
        { 48, 36, 70, 212 }, { 250, 216, 157, 165 }, kGold, IconId::DanCrest);
    VisualStyle::DrawTextEllipsis(renderer, m_font, "DOJO / 樱华道场 · 段位认定",
        band.X(0.04f), 0.073f, 0.036f, band.W(0.66f), kWhite);
    VisualStyle::DrawTextEllipsis(renderer, m_font, "多曲连奏继承制生命槽试炼 · 通过考核授予专属段位称号徽章",
        band.X(0.04f), 0.120f, 0.0178f, band.W(0.66f), kDim);

    const auto highestCleared = sakura::data::Database::GetInstance().GetHighestClearedCourse();
    {   // 右上最高认定称号铭牌
        const NormRect topBadgeCard = band.Rect(0.72f, 0.048f, 0.24f, 0.064f);
        VisualStyle::DrawGlassCard(renderer, topBadgeCard,
            { 32, 28, 58, 216 }, { 18, 18, 38, 230 },
            { 250, 216, 157, 176 }, { 246, 178, 206, 88 }, 0.013f, 0.42f);
        VisualStyle::DrawTextEllipsis(renderer, m_font, "HIGHEST DAN / 最高段位",
            band.X(0.738f), 0.057f, 0.0122f, band.W(0.204f), kDim);
        const bool hasClearedDan = (highestCleared && highestCleared->cleared && !highestCleared->badgeText.empty());
        const Color highestCol   = hasClearedDan ? kGold : kDim;
        const float iconH        = 0.020f;
        const float iconW        = iconH * invAspect;
        UIIcon::Draw(renderer, hasClearedDan ? IconId::Crown : IconId::OfflineRing,
            { band.X(0.738f), 0.079f, iconW, iconH }, highestCol);
        const std::string highestText = hasClearedDan
            ? ("[" + highestCleared->badgeText + "] 已认定")
            : "尚未取得段位称号";
        const float textX = band.X(0.738f) + iconW + 0.005f;
        const float maxW  = std::max(0.04f, (topBadgeCard.x + topBadgeCard.width - band.W(0.014f)) - textX);
        VisualStyle::DrawTextEllipsis(renderer, m_font, highestText, textX, 0.078f, 0.0178f, maxW, highestCol);
    }

    const auto& courses = GetOfficialCourses();
    const int totalCourses = static_cast<int>(courses.size());
    const auto [mx, my] = Input::GetMousePosition();

    // ── 左侧段位卷轴卡片列表 (x = 0.04 .. 0.46) ───────────────────────────────
    for (int row = 0; row < VISIBLE_COURSE_ROWS && (row + m_scroll) < totalCourses; ++row)
    {
        const int idx       = row + m_scroll;
        const auto& c       = courses[idx];
        const float y       = COURSE_CARD_Y0 + static_cast<float>(row) * COURSE_CARD_STRIDE;
        const NormRect card = band.Rect(COURSE_CARD_X, y, COURSE_CARD_W, COURSE_CARD_H);
        const bool sel      = (idx == m_selected);
        const bool hov      = !m_showSummaryModal &&
                              (mx >= card.x && mx <= card.x + card.width &&
                               my >= card.y && my < card.y + card.height);

        if (sel)
        {
            VisualStyle::DrawGlassCard(renderer, card,
                { 84, 50, 90, 240 }, { 44, 32, 68, 244 },
                { 250, 216, 157, 232 }, { 246, 178, 206, 142 }, 0.013f, 0.56f);
            renderer.DrawRoundedGradientRect(
                { card.x + band.W(0.005f), y + 0.016f, band.W(0.0036f), COURSE_CARD_H - 0.032f },
                0.0018f, kGold, kPink, kGold, kPink);
        }
        else
        {
            VisualStyle::DrawGlassCard(renderer, card,
                hov ? Color{ 38, 46, 78, 226 } : Color{ 22, 28, 52, 208 },
                hov ? Color{ 24, 30, 54, 234 } : Color{ 14, 18, 36, 220 },
                hov ? Color{ 246, 178, 206, 145 } : Color{ 166, 176, 214, 70 },
                { 112, 122, 168, 38 }, 0.012f, 0.36f);
        }

        const std::optional<CourseRecord> rec = (idx < static_cast<int>(m_records.size()))
            ? m_records[idx]
            : std::nullopt;
        const bool cleared  = rec.has_value() && rec->cleared;
        const bool isKaiden = (c.danRank >= 6);

        const NormRect danPill = band.Rect(COURSE_CARD_X + 0.015f, y + 0.016f, 0.088f, 0.030f);
        VisualStyle::DrawBadgePill(renderer,
            danPill,
            "[" + c.badgeText + "]", m_font, 0.0142f,
            isKaiden ? Color{ 98, 44, 72, 232 } : (sel ? Color{ 72, 48, 86, 228 } : Color{ 38, 34, 64, 214 }),
            kGold, kGold,
            cleared ? (isKaiden ? IconId::Crown : IconId::DanCrest) : IconId::Sparkle);

        const float rightEdge  = card.x + card.width - band.W(0.015f);
        const std::string statusLabel = cleared ? "已认定" : "未认定";
        const Color statusColor       = cleared ? (isKaiden ? kGold : kMint) : kDim;
        const float statusW           = renderer.MeasureTextWidth(m_font, statusLabel, 0.0158f);
        const float stIconH           = 0.018f;
        const float stIconW           = stIconH * invAspect;
        const float stIconX           = rightEdge - statusW - 0.004f - stIconW;

        renderer.DrawText(m_font, statusLabel, rightEdge, y + 0.017f, 0.0158f, statusColor, TextAlign::Right);
        UIIcon::Draw(renderer,
            cleared ? (isKaiden ? IconId::Crown : IconId::Check) : IconId::OfflineRing,
            { stIconX, y + 0.017f, stIconW, stIconH }, statusColor);

        const std::string subStat = cleared
            ? FormatScore(rec->totalScore)
            : (rec.has_value() ? ("最高 " + FormatScore(rec->totalScore)) : (std::to_string(c.stages.size()) + " 曲连奏"));
        const Color subStatCol = cleared ? kGold : kDim;
        const float subStatW   = renderer.MeasureTextWidth(m_font, subStat, 0.0148f);
        renderer.DrawText(m_font, subStat, rightEdge, y + 0.056f, 0.0148f, subStatCol, TextAlign::Right);

        const float textX     = danPill.x + danPill.width + band.W(0.010f);
        const float maxTitleW = std::max(0.04f, stIconX - textX - band.W(0.008f));
        const float maxSubW   = std::max(0.04f, (rightEdge - subStatW) - textX - band.W(0.010f));
        VisualStyle::DrawTextEllipsis(renderer, m_font, c.title,
            textX, y + 0.013f, 0.023f, maxTitleW, kWhite);
        VisualStyle::DrawTextEllipsis(renderer, m_font, c.subtitle,
            textX, y + 0.055f, 0.0148f, maxSubW,
            sel ? Color{ 226, 214, 236, 242 } : kDim);
    }

    VisualStyle::DrawTextEllipsis(renderer, m_font,
        "↑ ↓ 选择段位   ·   Enter 开始段位考核   ·   Esc 返回主页",
        band.X(0.04f), 0.870f, 0.0155f, band.W(0.42f), kDim);

    // ── 右侧段位课题详情卡片 ({0.49, 0.16, 0.47, 0.72}) ──────────────────────
    VisualStyle::DrawGlassCard(renderer,
        band.Rect(0.49f, 0.16f, 0.47f, 0.72f),
        { 24, 30, 56, 224 }, { 14, 18, 36, 238 },
        { 250, 216, 157, 182 }, { 168, 158, 214, 74 },
        0.018f, 0.56f);

    if (m_selected >= 0 && m_selected < totalCourses)
    {
        const auto& course = courses[m_selected];
        const std::optional<CourseRecord> rec = (m_selected < static_cast<int>(m_records.size()))
            ? m_records[m_selected]
            : std::nullopt;
        const bool cleared  = rec.has_value() && rec->cleared;
        const bool isKaiden = (course.danRank >= 6);

        VisualStyle::DrawBadgePill(renderer,
            band.Rect(0.515f, 0.176f, 0.142f, 0.028f),
            "[" + course.badgeText + "]  DAN " + std::to_string(course.danRank),
            m_font, 0.0132f,
            { 58, 40, 82, 224 }, kGold, kGold,
            isKaiden ? IconId::Crown : IconId::DanCrest);

        const std::string courseStateText = cleared
            ? "已获段位认定"
            : (std::to_string(course.stages.size()) + " 曲继承血槽考核");
        const Color courseStateCol = cleared ? kMint : kPink;
        const float courseStateW   = renderer.MeasureTextWidth(m_font, courseStateText, 0.0152f);
        const float csIconH        = 0.018f;
        const float csIconW        = csIconH * invAspect;
        const float rightInnerX    = band.X(0.935f);
        renderer.DrawText(m_font, courseStateText,
            rightInnerX, 0.180f, 0.0152f, courseStateCol, TextAlign::Right);
        UIIcon::Draw(renderer, cleared ? IconId::Check : IconId::Sparkle,
            { rightInnerX - courseStateW - 0.0045f - csIconW, 0.180f, csIconW, csIconH }, courseStateCol);

        VisualStyle::DrawTextEllipsis(renderer, m_font, course.title,
            band.X(0.515f), 0.210f, 0.030f, band.W(0.420f), kWhite);
        VisualStyle::DrawTextEllipsis(renderer, m_font, course.subtitle,
            band.X(0.515f), 0.248f, 0.0165f, band.W(0.420f), kDim);
        VisualStyle::DrawGildedDivider(renderer, band.X(0.515f), rightInnerX, 0.278f, 0.72f);

        // ── 圆角琉璃继承制血槽与法则卡片 ──────────────────────────────────────
        renderer.DrawText(m_font, "GAUGE RULES / 继承制血槽法则", band.X(0.515f), 0.288f, 0.0132f, kDim);
        const std::string dmgSummary =
            "Good -" + FmtFloat(course.goodDamage, 1) + "%  ·  Bad -" + FmtFloat(course.badDamage, 1) + "%";
        renderer.DrawText(m_font, dmgSummary, rightInnerX, 0.288f, 0.0128f, kDim, TextAlign::Right);

        DrawRoundedGlassLifeGauge(
            renderer,
            band.Rect(0.515f, 0.308f, 0.420f, 0.012f),
            std::clamp(course.initialLife / 100.0f, 0.0f, 1.0f),
            kGold, kMint, kGold.WithAlpha(168));

        const char* ruleLabels[4] = { "初始血量", "Perfect 回复", "Miss 扣血", "曲间回复" };
        const std::string ruleVals[4] = {
            FmtFloat(course.initialLife, 0) + "%",
            "+" + FmtFloat(course.perfectHeal, 2) + "%",
            "-" + FmtFloat(course.missDamage, 1) + "%",
            "+" + FmtFloat(course.stageClearHeal, 0) + "%"
        };
        const Color ruleColors[4] = { kGold, kMint, kCoral, kCyan };

        for (int i = 0; i < 4; ++i)
        {
            const float rx          = 0.515f + static_cast<float>(i) * 0.107f;
            const NormRect ruleCard = band.Rect(rx, 0.326f, 0.099f, 0.056f);
            VisualStyle::DrawGlassCard(renderer, ruleCard,
                { 22, 28, 52, 208 }, { 13, 17, 34, 224 },
                ruleColors[i].WithAlpha(135), { 130, 142, 188, 46 },
                0.009f, 0.22f);
            VisualStyle::DrawTextEllipsis(renderer, m_font, ruleLabels[i],
                ruleCard.x + ruleCard.width * 0.5f, 0.332f, 0.0125f, ruleCard.width - band.W(0.010f),
                kDim, TextAlign::Center);
            VisualStyle::DrawTextEllipsis(renderer, m_font, ruleVals[i],
                ruleCard.x + ruleCard.width * 0.5f, 0.352f, 0.0180f, ruleCard.width - band.W(0.008f),
                ruleColors[i], TextAlign::Center);
        }

        // ── 圆角琉璃课题曲目卡片 (3 ~ 4 首) ───────────────────────────────────
        renderer.DrawText(m_font, "COURSE STAGES / 考核课题曲目", band.X(0.515f), 0.392f, 0.0132f, kDim);
        const int stageCount = std::min(4, static_cast<int>(course.stages.size()));
        for (int s = 0; s < stageCount; ++s)
        {
            const auto& stage        = course.stages[s];
            const float sy           = 0.414f + static_cast<float>(s) * 0.068f;
            const NormRect stageCard = band.Rect(0.515f, sy, 0.420f, 0.060f);

            VisualStyle::DrawGlassCard(renderer, stageCard,
                { 24, 30, 56, 214 }, { 14, 18, 36, 228 },
                { 246, 178, 206, 132 }, { 140, 150, 196, 48 },
                0.011f, 0.26f);

            const NormRect stagePill = band.Rect(0.525f, sy + 0.014f, 0.074f, 0.032f);
            VisualStyle::DrawBadgePill(renderer,
                stagePill,
                "STAGE " + std::to_string(s + 1), m_font, 0.0122f,
                { 48, 36, 72, 224 }, { 250, 216, 157, 155 }, kGold, IconId::MusicNote);

            const ChartInfo* resolved = FindChartById(m_allCharts, stage.chartId);
            const std::string songTitle = (resolved && !resolved->title.empty())
                ? resolved->title
                : stage.chartId;
            const std::string songMeta = resolved
                ? ((resolved->artist.empty() ? "Unknown Artist" : resolved->artist) +
                   "  ·  " + FmtFloat(resolved->bpm, 0) + " BPM")
                : ("谱面 ID: " + stage.chartId);

            const NormRect diffPill = band.Rect(0.796f, sy + 0.014f, 0.129f, 0.032f);
            const float songTextX   = stagePill.x + stagePill.width + band.W(0.010f);
            const float songMaxW    = std::max(0.04f, diffPill.x - songTextX - band.W(0.010f));

            VisualStyle::DrawTextEllipsis(renderer, m_font, songTitle,
                songTextX, sy + 0.008f, 0.0195f, songMaxW, kWhite);
            VisualStyle::DrawTextEllipsis(renderer, m_font, songMeta,
                songTextX, sy + 0.034f, 0.0132f, songMaxW, resolved ? kDim : kCoral);

            const std::string diffBadge = FormatDifficultyBadge(stage.difficultyName, stage.expectedLevel);
            VisualStyle::DrawBadgePill(renderer,
                diffPill,
                diffBadge, m_font, 0.0126f,
                { 38, 44, 74, 218 }, { 246, 178, 206, 160 }, kPink,
                resolved ? IconId::Sparkle : IconId::Warning);
        }

        // ── 个人最佳段位记录卡片 ──────────────────────────────────────────────
        renderer.DrawText(m_font, "PERSONAL BEST / 个人最佳认定记录", band.X(0.515f), 0.694f, 0.0132f, kDim);
        const NormRect bestCard = band.Rect(0.515f, 0.714f, 0.420f, 0.146f);
        VisualStyle::DrawGlassCard(renderer, bestCard,
            cleared ? Color{ 32, 52, 62, 222 } : Color{ 20, 26, 48, 216 },
            { 14, 18, 36, 232 },
            cleared ? kMint : Color{ 250, 216, 157, 132 },
            { 138, 148, 194, 56 }, 0.012f, 0.38f);

        if (rec.has_value())
        {
            const std::string badgeLabel = !rec->badgeText.empty() ? rec->badgeText : course.badgeText;
            const Color recHeaderCol     = rec->cleared ? kMint : kPink;
            const float recIconH         = 0.019f;
            const float recIconW         = recIconH * invAspect;
            const float recLeftX         = band.X(0.532f);
            UIIcon::Draw(renderer, rec->cleared ? IconId::DanCrest : IconId::OfflineRing,
                { recLeftX, 0.728f, recIconW, recIconH }, recHeaderCol);
            const std::string recHeader = rec->cleared
                ? ("段位认定合格  ·  已授称号 [" + badgeLabel + "]")
                : "历史最佳尝试（尚未达成合格）";
            const float hdrTextX = recLeftX + recIconW + 0.005f;
            VisualStyle::DrawTextEllipsis(renderer, m_font, recHeader,
                hdrTextX, 0.727f, 0.0160f, std::max(0.05f, band.X(0.918f) - hdrTextX), recHeaderCol);

            renderer.DrawText(m_font, "总成绩", band.X(0.532f), 0.760f, 0.0128f, kDim);
            renderer.DrawText(m_font, FormatScore(rec->totalScore), band.X(0.532f), 0.782f, 0.0235f, kWhite);

            renderer.DrawText(m_font, "平均准确率", band.X(0.695f), 0.760f, 0.0128f, kDim);
            renderer.DrawText(m_font, FmtFloat(rec->avgAccuracy, 2) + "%", band.X(0.695f), 0.782f, 0.0235f, kGold);

            renderer.DrawText(m_font, "剩余生命", band.X(0.835f), 0.760f, 0.0128f, kDim);
            renderer.DrawText(m_font, FmtFloat(rec->remainingLife, 1) + "%", band.X(0.835f), 0.782f, 0.0235f,
                rec->cleared ? kMint : kCoral);

            DrawRoundedGlassLifeGauge(
                renderer,
                band.Rect(0.532f, 0.832f, 0.386f, 0.012f),
                std::clamp(rec->remainingLife / 100.0f, 0.0f, 1.0f),
                rec->cleared ? kMint : kCoral,
                rec->cleared ? kGold : kPink,
                (rec->cleared ? kMint : kCoral).WithAlpha(165));
        }
        else
        {
            VisualStyle::DrawTextEllipsis(renderer, m_font, "尚未留下该段位考核记录",
                band.X(0.725f), 0.754f, 0.0195f, band.W(0.390f), kWhite, TextAlign::Center);
            VisualStyle::DrawTextEllipsis(renderer, m_font,
                "完奏全部课题曲目且生命槽保持大于 0% 即可获授 [" + course.badgeText + "] 称号",
                band.X(0.725f), 0.796f, 0.0142f, band.W(0.390f), kDim, TextAlign::Center);
        }
    }
    else
    {
        renderer.DrawText(m_font, "暂无可用段位课题",
            band.X(0.725f), 0.50f, 0.024f, kDim, TextAlign::Center);
    }

    if (m_btnBack)  m_btnBack->Render(renderer);
    if (m_btnStart) m_btnStart->Render(renderer);

    m_particles.Render(renderer);

    // ── 段位考核结算弹窗 ({0.26, 0.24, 0.48, 0.52}) ───────────────────────────
    if (m_showSummaryModal && m_finishedSummary.has_value())
    {
        const auto& sum = *m_finishedSummary;
        const CourseDefinition* def = FindOfficialCourse(sum.courseId);
        const std::string badgeText = !sum.badgeText.empty()
            ? sum.badgeText
            : (def ? def->badgeText : "");

        VisualStyle::DrawScrim(renderer, 0.72f);
        VisualStyle::DrawGlassCard(renderer,
            band.Rect(0.26f, 0.24f, 0.48f, 0.52f),
            sum.cleared ? Color{ 38, 44, 74, 244 } : Color{ 44, 28, 54, 244 },
            { 14, 18, 36, 248 },
            sum.cleared ? kGold : kCoral,
            sum.cleared ? kMint : kPink,
            0.018f, 0.66f);

        VisualStyle::DrawBadgePill(renderer,
            band.Rect(0.41f, 0.266f, 0.18f, 0.028f),
            sum.cleared ? "DAN CERTIFIED" : "DAN CHALLENGE",
            m_font, 0.013f,
            { 52, 38, 76, 220 }, sum.cleared ? kGold : kCoral,
            sum.cleared ? kGold : kPink,
            sum.cleared ? IconId::Crown : IconId::OfflineRing);

        const std::string sealText = sum.cleared
            ? ("段位认定合格 · 授予称号 [" + badgeText + "]")
            : "段位考核未达成";
        const Color sealCol = sum.cleared ? kGold : kCoral;
        if (sum.cleared)
        {
            const float iconH  = 0.028f;
            const float iconW  = iconH * invAspect;
            const float maxTxt = band.W(0.41f) - iconW - 0.006f;
            const float sealW  = std::min(maxTxt, renderer.MeasureTextWidth(m_font, sealText, 0.027f));
            const float startX = band.X(0.50f) - (iconW + 0.006f + sealW) * 0.5f;
            UIIcon::Draw(renderer, IconId::DanCrest, { startX, 0.313f, iconW, iconH }, sealCol);
            VisualStyle::DrawTextEllipsis(renderer, m_font, sealText,
                startX + iconW + 0.006f, 0.312f, 0.027f, maxTxt, sealCol, TextAlign::Left);
        }
        else
        {
            VisualStyle::DrawTextEllipsis(renderer, m_font, sealText,
                band.X(0.50f), 0.312f, 0.028f, band.W(0.42f), sealCol, TextAlign::Center);
        }

        if (def)
        {
            VisualStyle::DrawTextEllipsis(renderer, m_font, def->title + "  ·  " + def->subtitle,
                band.X(0.50f), 0.362f, 0.0172f, band.W(0.42f), kDim, TextAlign::Center);
        }

        VisualStyle::DrawGildedDivider(renderer, band.X(0.30f), band.X(0.70f), 0.402f, 0.76f);

        renderer.DrawText(m_font, "总成绩  /  TOTAL SCORE",
            band.X(0.50f), 0.426f, 0.0145f, kDim, TextAlign::Center);
        renderer.DrawText(m_font, FormatScore(sum.totalScore),
            band.X(0.50f), 0.454f, 0.042f, kWhite, TextAlign::Center);

        const NormRect accBox  = band.Rect(0.305f, 0.530f, 0.180f, 0.112f);
        const NormRect lifeBox = band.Rect(0.515f, 0.530f, 0.180f, 0.112f);
        VisualStyle::DrawGlassCard(renderer, accBox,
            { 22, 28, 52, 212 }, { 14, 18, 36, 226 },
            { 250, 216, 157, 128 }, { 140, 150, 196, 48 }, 0.011f, 0.25f);
        VisualStyle::DrawGlassCard(renderer, lifeBox,
            { 22, 28, 52, 212 }, { 14, 18, 36, 226 },
            (sum.cleared ? kMint : kCoral).WithAlpha(138), { 140, 150, 196, 48 }, 0.011f, 0.25f);

        renderer.DrawText(m_font, "平均准确率", band.X(0.395f), 0.544f, 0.0138f, kDim, TextAlign::Center);
        renderer.DrawText(m_font, FmtFloat(sum.avgAccuracy, 2) + "%", band.X(0.395f), 0.574f, 0.027f, kGold, TextAlign::Center);

        renderer.DrawText(m_font, "剩余生命", band.X(0.605f), 0.544f, 0.0138f, kDim, TextAlign::Center);
        renderer.DrawText(m_font, FmtFloat(sum.remainingLife, 1) + "%", band.X(0.605f), 0.570f, 0.026f,
            sum.cleared ? kMint : kCoral, TextAlign::Center);
        DrawRoundedGlassLifeGauge(
            renderer,
            band.Rect(0.529f, 0.616f, 0.152f, 0.011f),
            std::clamp(sum.remainingLife / 100.0f, 0.0f, 1.0f),
            sum.cleared ? kMint : kCoral,
            sum.cleared ? kGold : kPink,
            (sum.cleared ? kMint : kCoral).WithAlpha(165));

        if (m_btnCloseSummary)
            m_btnCloseSummary->Render(renderer);
    }

    if (m_topBar)
    {
        m_topBar->Render(renderer);
        m_topBar->RenderDrawer(renderer);
    }
}

void SceneCourse::OnEvent(const SDL_Event& event)
{
    if (event.type == SDL_EVENT_WINDOW_RESIZED || event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
    {
        if (event.window.data1 > 0 && event.window.data2 > 0)
        {
            g_courseScreenW = event.window.data1;
            g_courseScreenH = event.window.data2;
            SyncCourseButtons(MakeCourseSafeBand(g_courseScreenW, g_courseScreenH),
                              m_btnBack.get(), m_btnStart.get(), m_btnCloseSummary.get());
        }
    }

    if (m_topBar && m_topBar->HandleEvent(event))
        return;
    if (m_showSummaryModal && m_finishedSummary.has_value())
    {
        if (m_btnCloseSummary && m_btnCloseSummary->HandleEvent(event))
            return;
        if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat)
        {
            if (event.key.scancode == SDL_SCANCODE_ESCAPE ||
                event.key.scancode == SDL_SCANCODE_RETURN ||
                event.key.scancode == SDL_SCANCODE_KP_ENTER ||
                event.key.scancode == SDL_SCANCODE_SPACE)
            {
                sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
                m_showSummaryModal = false;
                RefreshRecords();
            }
        }
        return;
    }

    if (m_btnBack && m_btnBack->HandleEvent(event))
        return;
    if (m_btnStart && m_btnStart->HandleEvent(event))
        return;

    const auto& courses = GetOfficialCourses();
    const int totalCourses = static_cast<int>(courses.size());

    auto ensureVisible = [&]()
    {
        if (totalCourses <= 0)
            return;
        m_selected = std::clamp(m_selected, 0, totalCourses - 1);
        if (m_selected < m_scroll)
            m_scroll = m_selected;
        if (m_selected >= m_scroll + VISIBLE_COURSE_ROWS)
            m_scroll = m_selected - (VISIBLE_COURSE_ROWS - 1);
        m_scroll = std::clamp(m_scroll, 0, std::max(0, totalCourses - VISIBLE_COURSE_ROWS));
    };

    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat)
    {
        if (event.key.scancode == SDL_SCANCODE_ESCAPE)
        {
            sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
            CourseSession::GetInstance().Abort();
            m_manager.SwitchScene(std::make_unique<SceneMenu>(m_manager), TransitionType::SilkShutter, 0.38f);
            return;
        }
        if (totalCourses > 0)
        {
            if (event.key.scancode == SDL_SCANCODE_UP)
            {
                m_selected = (m_selected + totalCourses - 1) % totalCourses;
                ensureVisible();
                sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonHover);
                return;
            }
            if (event.key.scancode == SDL_SCANCODE_DOWN)
            {
                m_selected = (m_selected + 1) % totalCourses;
                ensureVisible();
                sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonHover);
                return;
            }
            if (event.key.scancode == SDL_SCANCODE_HOME)
            {
                m_selected = 0;
                ensureVisible();
                return;
            }
            if (event.key.scancode == SDL_SCANCODE_END)
            {
                m_selected = totalCourses - 1;
                ensureVisible();
                return;
            }
            if (event.key.scancode == SDL_SCANCODE_RETURN ||
                event.key.scancode == SDL_SCANCODE_KP_ENTER)
            {
                sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
                StartSelectedCourse();
                return;
            }
        }
    }

    if (event.type == SDL_EVENT_MOUSE_WHEEL && totalCourses > 0)
    {
        const int delta = (event.wheel.y > 0.0f) ? -1 : ((event.wheel.y < 0.0f) ? 1 : 0);
        if (delta != 0)
        {
            if (totalCourses > VISIBLE_COURSE_ROWS)
            {
                m_scroll = std::clamp(m_scroll + delta, 0, totalCourses - VISIBLE_COURSE_ROWS);
            }
            else
            {
                const int next = std::clamp(m_selected + delta, 0, totalCourses - 1);
                if (next != m_selected)
                {
                    m_selected = next;
                    sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonHover);
                }
            }
        }
        return;
    }

    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT && totalCourses > 0)
    {
        const auto [mx, my] = Input::GetMousePosition();
        const SafeBand band = MakeCourseSafeBand(g_courseScreenW, g_courseScreenH);
        const float cardX0  = band.X(COURSE_CARD_X);
        const float cardX1  = cardX0 + band.W(COURSE_CARD_W);
        if (mx >= cardX0 && mx <= cardX1)
        {
            for (int row = 0; row < VISIBLE_COURSE_ROWS && (row + m_scroll) < totalCourses; ++row)
            {
                const float y = COURSE_CARD_Y0 + static_cast<float>(row) * COURSE_CARD_STRIDE;
                if (my >= y && my < y + COURSE_CARD_H)
                {
                    const int idx = row + m_scroll;
                    const bool wasSelected = (idx == m_selected);
                    m_selected = idx;
                    sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
                    if (wasSelected && event.button.clicks >= 2)
                        StartSelectedCourse();
                    return;
                }
            }
        }
    }
}

} // namespace sakura::scene
