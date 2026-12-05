#include "scene_select.h"
#include "scene_menu.h"
#include "scene_arena.h"
#include "scene_course.h"
#include "scene_market.h"
#include "scene_game.h"
#include "scene_settings.h"
#include "scene_editor.h"
#include "scene_chart_wizard.h"
#include "core/cover_cache.h"
#include "core/input.h"
#include "core/config.h"
#include "core/paths.h"
#include "core/skin_manager.h"
#include "core/theme.h"
#include "audio/audio_manager.h"
#include "audio/audio_visualizer.h"
#include "game/chart_converter.h"
#include "game/chart_loader.h"
#include "game/chart_utils.h"
#include "game/gameplay_mods.h"
#include "game/pp_calculator.h"
#include "game/replay.h"
#include "data/database.h"
#include "ui/ui_icon.h"
#include "ui/visual_style.h"
#include "ui/toast.h"
#include "utils/archive.h"
#include "utils/encoding.h"
#include "utils/utf8_path.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <concepts>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <type_traits>
#include <utility>

namespace sakura::scene {
using namespace sakura::core;
using namespace sakura::ui;
using namespace sakura::game;
namespace {
constexpr float kSongRowHeight = 0.088f;
constexpr float kSongRowGap    = 0.010f;
constexpr float kSongRowStep   = kSongRowHeight + kSongRowGap;

constexpr float kLbRowHeight   = 0.044f;
constexpr float kLbRowGap      = 0.006f;
constexpr float kLbRowStep     = kLbRowHeight + kLbRowGap;

constexpr float kReplayRowHeight = 0.042f;
constexpr float kReplayRowGap    = 0.006f;
constexpr float kReplayRowStep   = kReplayRowHeight + kReplayRowGap;

constexpr std::pair<float, float> kLevelPresets[5] = {
    { 1.0f, 15.0f }, { 1.0f, 6.5f }, { 7.0f, 10.0f }, { 10.5f, 13.0f }, { 13.0f, 15.0f }
};
constexpr const char* kLampLabels[5]     = { "灯态:全", "未游玩", "CLR+", "FC+", "AP" };
constexpr const char* kRightTabLabels[3] = { "曲目详情", "排行天梯", "练习与回放" };
constexpr const char* kLbScopeLabels[3]  = { "本地记录", "全球天梯", "劲敌对决" };
constexpr const char* kPlayModeLabels[3] = { "常规", "练习", "自动演示" };
constexpr const char* kPresetColNames[3] = { "热身曲单", "右手特训", "高难冲分" };

std::string Number(float v, int precision = 1) {
    std::ostringstream s;
    s << std::fixed << std::setprecision(precision) << v;
    return s.str();
}

std::string Lower(std::string s) {
    for (auto& ch : s) {
        if (static_cast<unsigned char>(ch) < 128)
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

std::filesystem::path ResolveInputPath(const std::string& rawPath) {
    if (rawPath.empty()) return {};
    std::error_code ec;
    std::filesystem::path u8Path = sakura::utils::Utf8ToPath(rawPath);
    if (std::filesystem::exists(u8Path, ec) && !ec) return u8Path;
    if (!sakura::utils::IsValidUtf8(rawPath)) {
        ec.clear();
        std::filesystem::path normalizedPath = sakura::utils::Utf8ToPath(sakura::utils::NormalizeToUtf8(rawPath));
        if (std::filesystem::exists(normalizedPath, ec) && !ec) return normalizedPath;
    }
    return u8Path;
}

std::string PathExtLower(const std::filesystem::path& p) {
    return Lower(sakura::utils::PathToUtf8(p.extension()));
}

struct SelectPendingDropBatch {
    bool active = false;
    std::vector<std::string> paths;
};
std::unordered_map<const SceneSelect*, SelectPendingDropBatch> g_selectDropBatches;

std::vector<std::string> SplitPackedImportPaths(const std::string& packed) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= packed.size()) {
        const std::size_t nl = packed.find('\n', start);
        std::string item = (nl == std::string::npos) ? packed.substr(start) : packed.substr(start, nl - start);
        while (!item.empty() && (item.back() == '\r' || item.back() == ' ' || item.back() == '\t'))
            item.pop_back();
        if (!item.empty())
            out.push_back(std::move(item));
        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    return out;
}

std::string Duration(int ms) {
    const int sec = std::max(0, ms) / 1000;
    return std::to_string(sec / 60) + ":" + (sec % 60 < 10 ? "0" : "") + std::to_string(sec % 60);
}

bool ReplayFileExists(const std::string& path) {
    if (path.empty()) return false;
    std::error_code ec;
    const std::filesystem::path u8Path = sakura::utils::Utf8ToPath(path);
    if (std::filesystem::is_regular_file(u8Path, ec) && !ec) return true;
    if (!sakura::utils::IsValidUtf8(path)) {
        ec.clear();
        const std::filesystem::path normalizedPath = sakura::utils::Utf8ToPath(sakura::utils::NormalizeToUtf8(path));
        return std::filesystem::is_regular_file(normalizedPath, ec) && !ec;
    }
    return false;
}

const char* GradeLabel(Grade g) {
    switch (g) {
        case Grade::SS: return "SS";
        case Grade::S:  return "S";
        case Grade::A:  return "A";
        case Grade::B:  return "B";
        case Grade::C:  return "C";
        case Grade::D:
        default:        return "D";
    }
}

const char* GhostModeLabel(GhostMode mode) {
    switch (mode) {
        case GhostMode::PersonalBest: return "幽灵：个人最佳 PB";
        case GhostMode::OnlineRival:  return "幽灵：线上对手";
        case GhostMode::Off:
        default:                      return "幽灵：关";
    }
}

constexpr NormRect ToNorm(const LayoutRect& r) noexcept {
    return { r.x, r.y, r.width, r.height };
}

constexpr LayoutRect ToLayout(const NormRect& r) noexcept {
    return { r.x, r.y, r.width, r.height };
}

constexpr NormRect SubRect(const LayoutRect& p, float rx, float ry, float rw, float rh) noexcept {
    return {
        p.x + p.width * rx,
        p.y + p.height * ry,
        p.width * rw,
        p.height * rh
    };
}

constexpr NormRect SubNorm(const NormRect& p, float rx, float ry, float rw, float rh) noexcept {
    return {
        p.x + p.width * rx,
        p.y + p.height * ry,
        p.width * rw,
        p.height * rh
    };
}

bool HitNormRect(const NormRect& r, float px, float py) noexcept {
    return px >= r.x && px <= r.x + r.width && py >= r.y && py <= r.y + r.height;
}

constexpr NormRect SongCardStarRect(const NormRect& cardRect) noexcept {
    constexpr float kStarW = 0.025f;
    constexpr float kStarH = 0.028f;
    return {
        cardRect.x + cardRect.width - kStarW - 0.008f,
        cardRect.y + (cardRect.height - kStarH) * 0.5f,
        kStarW,
        kStarH
    };
}

constexpr NormRect SecondaryDockSlotRect(const LayoutRect& dock, int slot) noexcept {
    constexpr float kGapRx  = 0.012f;
    constexpr float kPillRw = (1.0f - 5.0f * kGapRx) / 6.0f;
    const float rx = static_cast<float>(slot) * (kPillRw + kGapRx);
    return SubRect(dock, rx, 0.04f, kPillRw, 0.92f);
}

std::pair<int, int> QueryWindowDimensions() noexcept {
    int w = 0;
    int h = 0;
    if (SDL_Window* win = SDL_GetKeyboardFocus()) {
        SDL_GetWindowSize(win, &w, &h);
    }
    if (w <= 0 || h <= 0) {
        auto& cfg = Config::GetInstance();
        w = cfg.Get<int>(ConfigKeys::kWindowWidth, 1600);
        h = cfg.Get<int>(ConfigKeys::kWindowHeight, 900);
    }
    return { std::max(1, w), std::max(1, h) };
}

template <typename Rend>
void PushRendererClip(Rend& r, NormRect rect) {
    if constexpr (requires { r.PushClipRect(rect); }) {
        r.PushClipRect(rect);
    } else if constexpr (requires { r.PushClipRect(ToLayout(rect)); }) {
        r.PushClipRect(ToLayout(rect));
    }
}

template <typename Rend>
void PopRendererClip(Rend& r) {
    if constexpr (requires { r.PopClipRect(); }) {
        r.PopClipRect();
    }
}

template <typename SP>
void SetPanelViewport(SP& sp, NormRect rect) {
    if constexpr (requires { sp.SetViewportBounds(rect); }) {
        sp.SetViewportBounds(rect);
    } else if constexpr (requires { sp.SetViewportBounds(ToLayout(rect)); }) {
        sp.SetViewportBounds(ToLayout(rect));
    } else if constexpr (requires { sp.SetViewportBounds(rect.x, rect.y, rect.width, rect.height); }) {
        sp.SetViewportBounds(rect.x, rect.y, rect.width, rect.height);
    } else if constexpr (requires { sp.SetBounds(rect); }) {
        sp.SetBounds(rect);
    }
}

template <typename SP = ScrollPanel>
std::unique_ptr<SP> CreateScrollPanel(NormRect rect) {
    if constexpr (std::is_constructible_v<SP, NormRect>) {
        auto sp = std::make_unique<SP>(rect);
        SetPanelViewport(*sp, rect);
        return sp;
    } else if constexpr (std::is_constructible_v<SP, LayoutRect>) {
        auto sp = std::make_unique<SP>(ToLayout(rect));
        SetPanelViewport(*sp, rect);
        return sp;
    } else {
        auto sp = std::make_unique<SP>();
        SetPanelViewport(*sp, rect);
        return sp;
    }
}

template <typename SP>
void SetPanelScrollTarget(SP& sp, float target, bool immediate = false) {
    if constexpr (requires { sp.SetScrollTarget(target, immediate); }) {
        sp.SetScrollTarget(target, immediate);
    } else {
        sp.SetScrollTarget(target);
        if (immediate) {
            if constexpr (requires { sp.SetScrollOffset(target); }) {
                sp.SetScrollOffset(target);
            } else if constexpr (requires { sp.Update(10.0f); }) {
                sp.Update(10.0f);
            }
        }
    }
}

template <typename SP>
void EnsurePanelItemVisible(SP& sp, NormRect localRect, float viewportH, float pad = 0.010f) {
    if constexpr (requires { sp.EnsureVisible(localRect, pad); }) {
        sp.EnsureVisible(localRect, pad);
    } else if constexpr (requires { sp.EnsureVisible(ToLayout(localRect), pad); }) {
        sp.EnsureVisible(ToLayout(localRect), pad);
    } else if constexpr (requires { sp.EnsureVisible(localRect.y, localRect.height, pad); }) {
        sp.EnsureVisible(localRect.y, localRect.height, pad);
    } else {
        float cur = sp.GetScrollOffset();
        if constexpr (requires { sp.GetScrollTarget(); }) {
            cur = sp.GetScrollTarget();
        }
        if (localRect.y - pad < cur) {
            sp.SetScrollTarget(std::max(0.0f, localRect.y - pad));
        } else if (localRect.y + localRect.height + pad > cur + viewportH) {
            sp.SetScrollTarget(std::max(0.0f, localRect.y + localRect.height + pad - viewportH));
        }
    }
}

template <typename SP, typename Rend>
void BeginPanelClipped(SP& sp, Rend& r, NormRect fallbackViewport) {
    if constexpr (requires { sp.BeginClippedContent(r); }) {
        sp.BeginClippedContent(r);
    } else {
        PushRendererClip(r, fallbackViewport);
    }
}

template <typename SP, typename Rend>
void EndPanelClipped(SP& sp, Rend& r) {
    if constexpr (requires { sp.EndClippedContent(r); }) {
        sp.EndClippedContent(r);
    } else {
        PopRendererClip(r);
    }
}

template <typename SP, typename Rend>
void DrawPanelScrollbar(SP& sp, Rend& r) {
    if constexpr (requires { sp.RenderScrollbar(r); }) {
        sp.RenderScrollbar(r);
    }
}

template <typename SP>
bool IsInsidePanelViewport(const SP& sp, float px, float py, NormRect fallbackViewport) {
    if constexpr (requires { sp.IsPointInsideViewport(px, py); }) {
        return sp.IsPointInsideViewport(px, py);
    } else {
        return HitNormRect(fallbackViewport, px, py);
    }
}

template <typename SP>
bool DispatchPanelEvent(SP& sp, const SDL_Event& e) {
    if constexpr (requires { { sp.HandleEvent(e) } -> std::convertible_to<bool>; }) {
        return sp.HandleEvent(e);
    } else if constexpr (requires { sp.HandleEvent(e); }) {
        sp.HandleEvent(e);
        return false;
    } else {
        return false;
    }
}

constexpr Color pink{ 246, 178, 206, 255 };
constexpr Color gold{ 250, 216, 157, 255 };
constexpr Color mint{ 152, 236, 194, 255 };
constexpr Color cyan{ 142, 232, 255, 255 };
constexpr Color dim{ 168, 178, 204, 255 };
constexpr Color white{ 248, 242, 248, 255 };

constexpr NormRect kModDrawerRect{ 0.18f, 0.20f, 0.64f, 0.56f };
constexpr NormRect kModApRetryRowRect{ 0.620f, 0.556f, 0.168f, 0.058f };

uint8_t SelectClampByte(float v) noexcept {
    const long rounded = std::lround(std::clamp(v, 0.0f, 255.0f));
    return static_cast<uint8_t>(std::clamp(rounded, 0L, 255L));
}

Color SelectSkinColor(const SkinColor& sc, float alphaScale = 1.0f) noexcept {
    return Color{
        sc.r, sc.g, sc.b,
        SelectClampByte(static_cast<float>(sc.a) * std::clamp(alphaScale, 0.0f, 1.0f))
    };
}

void RenderSelectSkinSpeedStrip(Renderer& r, FontHandle font, NormRect strip,
                                float playbackRate, std::uint32_t modFlags) {
    if (strip.width <= 0.02f || strip.height <= 0.01f) return;
    const auto& cfg          = Config::GetInstance();
    const auto& skin         = SkinManager::GetInstance().GetActiveSkin();
    const bool reducedMotion = cfg.Get<bool>("graphics.reduced_motion", false);
    const float noteSpeed    = std::clamp(cfg.Get<float>(ConfigKeys::kNoteSpeed, 5.0f), 0.5f, 15.0f);
    const float effSpeed     = std::clamp(noteSpeed * std::clamp(playbackRate, 0.25f, 2.0f), 0.5f, 20.0f);
    const int approachMs     = std::clamp(cfg.Get<int>("gameplay.mouse_approach_ms", 900), 400, 2000);
    const Uint64 ticksMs     = SDL_GetTicks();
    const float animSec      = reducedMotion ? 1.25f : static_cast<float>(ticksMs % 60000ULL) * 0.001f;
    const bool hasMR         = HasMod(modFlags, ModFlags::Mirror);
    const bool hasHD         = HasMod(modFlags, ModFlags::Hidden);
    const bool hasFI         = HasMod(modFlags, ModFlags::FadeIn);

    VisualStyle::DrawGlassCard(r, strip,
        { 20, 25, 48, 218 }, { 12, 16, 32, 232 },
        SelectSkinColor(skin.judgeLine, 0.62f), { 142, 152, 198, 52 }, 0.008f, 0.26f);

    const bool compact  = (strip.width < 0.24f);
    const float padX    = strip.width * (compact ? 0.035f : 0.018f);
    const float padY    = strip.height * 0.12f;
    const float stageW  = strip.width * (compact ? 0.60f : 0.45f);
    const NormRect stageBox{ strip.x + padX, strip.y + padY, stageW, strip.height - 2.0f * padY };
    const float midY    = stageBox.y + stageBox.height * 0.5f;

    r.DrawRoundedRect(stageBox, 0.0045f, { 14, 18, 36, 234 }, true, 6);
    PushRendererClip(r, stageBox);

    const NormRect kbBox{ stageBox.x + 0.003f, stageBox.y + 0.002f, stageBox.width * 0.46f, stageBox.height - 0.004f };
    r.DrawRoundedRect(kbBox, 0.003f, { 22, 28, 52, 224 }, true, 4);
    const float laneW    = kbBox.width * 0.25f;
    const float judgeY   = kbBox.y + kbBox.height - 0.004f;
    const float fallRate = 0.46f + effSpeed * 0.13f;
    const int holdLane   = hasMR ? 2 : 1;
    const int tapLaneA   = hasMR ? 3 : 0;
    const float holdP    = reducedMotion ? 0.48f : std::fmod(animSec * fallRate + 0.30f, 1.0f);
    const float tapPA    = reducedMotion ? 0.74f : std::fmod(animSec * (fallRate * 1.06f), 1.0f);
    float holdVis        = 1.0f;
    if (hasFI && holdP < 0.32f) holdVis *= std::clamp(holdP / 0.32f, 0.08f, 1.0f);
    if (hasHD && holdP > 0.66f) holdVis *= std::clamp((1.0f - holdP) / 0.34f, 0.08f, 1.0f);
    float tapVis         = 1.0f;
    if (hasFI && tapPA < 0.32f) tapVis *= std::clamp(tapPA / 0.32f, 0.08f, 1.0f);
    if (hasHD && tapPA > 0.66f) tapVis *= std::clamp((1.0f - tapPA) / 0.34f, 0.08f, 1.0f);
    const float holdHY   = (kbBox.y + 0.002f) + holdP * (judgeY - (kbBox.y + 0.0055f));
    const float holdTY   = std::max(kbBox.y + 0.001f, holdHY - kbBox.height * 0.42f);
    const float noteW    = std::max(0.004f, laneW - 0.003f);
    r.DrawRoundedGradientRect(
        { kbBox.x + laneW * static_cast<float>(holdLane) + 0.0015f, holdTY, noteW, std::max(0.0025f, holdHY - holdTY) },
        0.002f, SelectSkinColor(skin.innerGemTop, 0.45f * holdVis), SelectSkinColor(skin.innerGemTop, 0.45f * holdVis),
        SelectSkinColor(skin.innerGemBot, 0.85f * holdVis), SelectSkinColor(skin.innerGemBot, 0.85f * holdVis), 4, true);
    r.DrawRoundedGradientRect(
        { kbBox.x + laneW * static_cast<float>(tapLaneA) + 0.0015f, (kbBox.y + 0.002f) + tapPA * (judgeY - (kbBox.y + 0.0055f)), noteW, 0.0042f },
        0.002f, SelectSkinColor(skin.outerGemTop, tapVis), SelectSkinColor(skin.outerGemTop, tapVis),
        SelectSkinColor(skin.outerGemBot, tapVis), SelectSkinColor(skin.outerGemBot, tapVis), 4, true);
    r.DrawLine(kbBox.x + 0.0015f, judgeY, kbBox.x + kbBox.width - 0.0015f, judgeY, SelectSkinColor(skin.judgeLine), 0.0018f);

    const float msX = kbBox.x + kbBox.width + 0.005f;
    const float msW = std::max(0.02f, (stageBox.x + stageBox.width - 0.003f) - msX);
    const std::array<NormPoint, 4> sPts = {{
        { msX + msW * 0.06f, midY + stageBox.height * 0.18f },
        { msX + msW * 0.24f, midY - stageBox.height * 0.20f },
        { msX + msW * 0.42f, midY + stageBox.height * 0.20f },
        { msX + msW * 0.58f, midY - stageBox.height * 0.14f }
    }};
    r.DrawCatmullRomRibbon(sPts.data(), 4, 0.0044f, 0.0036f,
        SelectSkinColor(skin.sliderCore, 0.92f), SelectSkinColor(skin.sliderCore, 0.76f),
        SelectSkinColor(skin.sliderEdge, 0.52f), SelectSkinColor(skin.sliderEdge, 0.30f), 5, true);
    const float sT      = reducedMotion ? 0.55f : (0.5f - 0.5f * std::cos(animSec * 3.1f));
    const float sSegPos = std::clamp(sT, 0.0f, 0.999f) * 3.0f;
    const std::size_t sIdx = std::min<std::size_t>(2U, static_cast<std::size_t>(sSegPos));
    const float sFrac   = sSegPos - static_cast<float>(sIdx);
    r.DrawCircleFilled(
        sPts[sIdx].x + (sPts[sIdx + 1U].x - sPts[sIdx].x) * sFrac,
        sPts[sIdx].y + (sPts[sIdx + 1U].y - sPts[sIdx].y) * sFrac,
        std::min(0.0030f, stageBox.height * 0.13f), SelectSkinColor(skin.sliderCore), 18);
    const float ringCX    = msX + msW * 0.80f;
    const float appPeriod = std::clamp(static_cast<float>(approachMs) / 1000.0f, 0.40f, 2.00f);
    const float ringPhase = reducedMotion ? 0.42f : std::fmod(animSec / appPeriod, 1.0f);
    const float baseR     = std::min(0.0050f, stageBox.height * 0.20f);
    const float appR      = baseR + (1.0f - ringPhase) * std::min(0.0052f, stageBox.height * 0.21f);
    const Color ringCol{
        SelectClampByte(static_cast<float>(skin.approachStart.r) + (static_cast<float>(skin.approachEnd.r) - static_cast<float>(skin.approachStart.r)) * ringPhase),
        SelectClampByte(static_cast<float>(skin.approachStart.g) + (static_cast<float>(skin.approachEnd.g) - static_cast<float>(skin.approachStart.g)) * ringPhase),
        SelectClampByte(static_cast<float>(skin.approachStart.b) + (static_cast<float>(skin.approachEnd.b) - static_cast<float>(skin.approachStart.b)) * ringPhase),
        SelectClampByte(150.0f + 95.0f * ringPhase)
    };
    r.DrawCircleFilled(ringCX, midY, baseR, SelectSkinColor(skin.circleColor, 0.90f), 24);
    r.DrawCircleOutline(ringCX, midY, appR, ringCol, 0.0013f, 28);
    PopRendererClip(r);

    const Color perfCol = SelectSkinColor(skin.judgeColors[0]);
    if (compact) {
        VisualStyle::DrawTextFit(r, font, "流速 " + Number(effSpeed, 1),
            stageBox.x + stageBox.width + strip.width * 0.03f, strip.y + strip.height * 0.24f,
            0.0118f, strip.width * 0.31f, perfCol);
    } else {
        const NormRect spdPill{ stageBox.x + stageBox.width + strip.width * 0.018f, strip.y + strip.height * 0.16f,
                                strip.width * 0.195f, strip.height * 0.68f };
        VisualStyle::DrawBadgePill(r, spdPill, "流速 " + Number(effSpeed, 1), font, 0.0118f,
                                   { 34, 28, 54, 226 }, perfCol, perfCol);
        const std::string skinLabel = skin.name.empty() ? skin.id : skin.name;
        VisualStyle::DrawTextEllipsis(r, font, skinLabel,
            strip.x + strip.width - padX, strip.y + strip.height * 0.25f,
            0.0124f, strip.width * 0.28f, SelectSkinColor(skin.outerGemTop), TextAlign::Right);
    }
}

std::uint32_t NextModEntropyHint(std::uint32_t salt) noexcept {
    const std::uint64_t ns = SDL_GetTicksNS();
    const std::uint32_t folded = static_cast<std::uint32_t>((ns ^ (ns >> 32)) & 0xFFFFFFFFULL);
    return folded ^ (salt * 0x9E3779B9u + 0x7F4A7C15u);
}

template <typename SeedT = std::uint32_t>
std::uint32_t SafeEnsureNonZeroModSeed(SeedT seed, std::uint32_t hint) noexcept {
    if constexpr (requires(SeedT s, std::uint32_t h) { sakura::game::EnsureNonZeroModSeed(s, h); }) {
        return sakura::game::EnsureNonZeroModSeed(seed, hint);
    } else {
        const std::uint32_t mixed = static_cast<std::uint32_t>(seed) ^ hint;
        return mixed != 0u ? mixed : 0x9E3779B9u;
    }
}

template <typename FlagsT = std::uint32_t>
std::uint32_t SafeSanitizeModFlags(FlagsT rawFlags, bool forFixedLaneMatch) noexcept {
    if constexpr (requires(FlagsT f, bool s) { sakura::game::SanitizeModFlags(f, s); }) {
        return sakura::game::SanitizeModFlags(rawFlags, forFixedLaneMatch);
    } else {
        return static_cast<std::uint32_t>(rawFlags) & static_cast<std::uint32_t>(ModFlags::AllKnownMask);
    }
}

template <typename FlagsT = std::uint32_t>
std::string SafeFormatModBadge(FlagsT modFlags, const char* sep = "+") {
    if constexpr (requires(FlagsT f, const char* s) { sakura::game::FormatModBadge(f, s); }) {
        return sakura::game::FormatModBadge(modFlags, sep);
    } else {
        return sakura::game::FormatModBadge(modFlags);
    }
}

template <typename FlagsT = std::uint32_t>
auto QueryModEligibility(FlagsT modFlags, float playbackRate, bool assisted, bool failedByMod = false) {
    if constexpr (requires(FlagsT f, float r, bool a, bool fm) {
        sakura::game::EvaluateModEligibility(f, r, a, fm);
    }) {
        return sakura::game::EvaluateModEligibility(modFlags, playbackRate, assisted, failedByMod);
    } else {
        return sakura::game::EvaluateModEligibility(modFlags, playbackRate, assisted);
    }
}

template <typename Elig>
bool IsRankedEligibleVal(const Elig& e) noexcept {
    if constexpr (requires { static_cast<bool>(e.rankedEligible); }) {
        return static_cast<bool>(e.rankedEligible);
    } else {
        return true;
    }
}

template <typename Elig>
bool HasRandomBadgeVal(const Elig& e) noexcept {
    if constexpr (requires { static_cast<bool>(e.hasRandomBadge); }) {
        return static_cast<bool>(e.hasRandomBadge);
    } else {
        return false;
    }
}

std::string FormatSeedHex(std::uint32_t seed) {
    std::ostringstream oss;
    oss << std::uppercase << std::hex << std::setw(8) << std::setfill('0') << seed;
    return oss.str();
}
} // namespace

std::unique_ptr<Button> SceneSelect::Button(NormRect rect, const std::string& label,
                                            std::function<void()> action, bool primary, float fontSize) {
    auto b = std::make_unique<sakura::ui::Button>(rect, label, m_font, fontSize, 0.008f);
    b->SetTextAlign(TextAlign::Center);
    b->SetOnClick(std::move(action));
    VisualStyle::ApplyButton(b.get(), primary ? ButtonVariant::Primary : ButtonVariant::Secondary);
    return b;
}

NormRect SceneSelect::SongListViewport() const noexcept {
    return SubRect(m_layout.songListPanel, 0.018f, 0.056f, 0.964f, 0.892f);
}

NormRect SceneSelect::LeaderboardViewport() const noexcept {
    return SubRect(m_layout.rightTabContent, 0.0f, 0.215f, 1.0f, 0.775f);
}

NormRect SceneSelect::ReplayListViewport() const noexcept {
    return SubRect(m_layout.rightTabContent, 0.0f, 0.685f, 1.0f, 0.305f);
}

NormRect SceneSelect::PracticeNpsRect() const noexcept {
    return SubRect(m_layout.rightTabContent, 0.0f, 0.252f, 1.0f, 0.232f);
}

NormRect SceneSelect::SpeedTrackRect() const noexcept {
    return SubRect(m_layout.rightTabContent, 0.095f, 0.132f, 0.320f, 0.105f);
}

void SceneSelect::SyncSongScrollMetrics() {
    if (!m_songScrollPanel) return;
    const NormRect vp = SongListViewport();
    SetPanelViewport(*m_songScrollPanel, vp);
    const float contentH = m_visible.empty()
        ? vp.height
        : std::max(vp.height, static_cast<float>(m_visible.size()) * kSongRowStep - kSongRowGap + 0.008f);
    m_songScrollPanel->SetContentHeight(contentH);
}

void SceneSelect::SyncLeaderboardScrollMetrics() {
    if (!m_leaderboardScrollPanel) return;
    const NormRect vp = LeaderboardViewport();
    SetPanelViewport(*m_leaderboardScrollPanel, vp);
    const int rowCount = (m_leaderboardViewMode == 0)
        ? std::min(50, static_cast<int>(m_localScores.size()))
        : std::min(50, static_cast<int>(m_globalEntries.size()));
    const float contentH = (rowCount <= 0)
        ? vp.height
        : std::max(vp.height, static_cast<float>(rowCount) * kLbRowStep - kLbRowGap + 0.006f);
    m_leaderboardScrollPanel->SetContentHeight(contentH);
}

void SceneSelect::SyncReplayScrollMetrics() {
    if (!m_replayScrollPanel) return;
    const NormRect vp = ReplayListViewport();
    SetPanelViewport(*m_replayScrollPanel, vp);
    const int rowCount = static_cast<int>(m_localReplays.size());
    const float contentH = (rowCount <= 0)
        ? vp.height
        : std::max(vp.height, static_cast<float>(rowCount) * kReplayRowStep - kReplayRowGap + 0.006f);
    m_replayScrollPanel->SetContentHeight(contentH);
}

void SceneSelect::ApplyLayout(int screenW, int screenH) {
    const int sw = std::max(1, screenW);
    const int sh = std::max(1, screenH);
    m_layoutW = sw;
    m_layoutH = sh;
    m_layout  = ComputeSelectScreenLayout(sw, sh);

    const auto& sr = m_layout.sourceRow;
    const auto& qr = m_layout.searchRow;
    const auto& sl = m_layout.songListPanel;
    const auto& tc = m_layout.rightTabContent;
    const NormRect chipBar = SubRect(sl, 0.018f, 0.010f, 0.964f, 0.036f);

    if (m_search) {
        m_search->SetBounds(SubRect(qr, 0.000f, 0.03f, 0.612f, 0.94f));
    }
    if (m_startInput) {
        m_startInput->SetBounds(SubRect(tc, 0.135f, 0.504f, 0.220f, 0.102f));
    }
    if (m_endInput) {
        m_endInput->SetBounds(SubRect(tc, 0.505f, 0.504f, 0.220f, 0.102f));
    }

    if (m_buttons.size() >= 12) {
        // Row 1: Source segmented capsules + Collection selector
        m_buttons[0]->SetBounds(SubRect(sr, 0.000f, 0.03f, 0.145f, 0.94f)); // 全部
        m_buttons[1]->SetBounds(SubRect(sr, 0.153f, 0.03f, 0.195f, 0.94f)); // 官方曲库
        m_buttons[2]->SetBounds(SubRect(sr, 0.356f, 0.03f, 0.195f, 0.94f)); // 社区导入
        m_buttons[3]->SetBounds(SubRect(sr, 0.559f, 0.03f, 0.205f, 0.94f)); // 在线市场 ↗
        m_buttons[4]->SetBounds(SubRect(sr, 0.772f, 0.03f, 0.228f, 0.94f)); // 曲单: 全部 ▼

        // Row 2: Sort capsule + Random Roulette dice button
        m_buttons[5]->SetBounds(SubRect(qr, 0.624f, 0.03f, 0.206f, 0.94f)); // 排序
        m_buttons[6]->SetBounds(SubRect(qr, 0.840f, 0.03f, 0.160f, 0.94f)); // 随机 F2

        // Song list top lightweight chip strip
        m_buttons[7]->SetBounds(SubNorm(chipBar, 0.000f, 0.0f, 0.220f, 1.0f));  // 定数区间
        m_buttons[8]->SetBounds(SubNorm(chipBar, 0.230f, 0.0f, 0.195f, 1.0f));  // 通关灯
        m_buttons[9]->SetBounds(SubNorm(chipBar, 0.435f, 0.0f, 0.175f, 1.0f));  // +曲单
        m_buttons[10]->SetBounds(SubNorm(chipBar, 0.620f, 0.0f, 0.200f, 1.0f)); // 今日课题
        m_buttons[11]->SetBounds(SubNorm(chipBar, 0.830f, 0.0f, 0.170f, 1.0f)); // 制谱向导
    }

    if (m_dockButtons.size() >= 5) {
        for (int s = 0; s < 5; ++s) {
            m_dockButtons[static_cast<size_t>(s)]->SetBounds(SecondaryDockSlotRect(m_layout.secondaryDock, s));
        }
    }
    if (m_modsButton) {
        m_modsButton->SetBounds(SecondaryDockSlotRect(m_layout.secondaryDock, 5));
    }
    if (m_startButton) {
        m_startButton->SetBounds(ToNorm(m_layout.heroStartButton));
    }
    if (m_modDrawerOpen) {
        BuildModDrawerControls();
    }

    SyncSongScrollMetrics();
    SyncLeaderboardScrollMetrics();
    SyncReplayScrollMetrics();
    m_rebuild = true;
}

void SceneSelect::RefreshFilterButtons() {
    if (m_buttons.size() < 12) return;

    for (int src = 0; src < 3; ++src) {
        VisualStyle::ApplyButton(m_buttons[static_cast<size_t>(src)].get(),
                                 m_sourceFilter == src ? ButtonVariant::Primary : ButtonVariant::Secondary);
    }

    if (m_collectionFilter == 0) {
        m_buttons[4]->SetText("曲单:全部 ▼");
        m_buttons[4]->SetIcon(IconId::None);
        m_buttons[4]->SetFontSize(0.0138f);
    } else if (m_collectionFilter == 1) {
        m_buttons[4]->SetText("收藏夹 ▼");
        m_buttons[4]->SetIcon(IconId::StarFilled, 0.42f);
        m_buttons[4]->SetFontSize(0.0138f);
    } else {
        m_buttons[4]->SetText(m_collections[static_cast<size_t>(m_collectionFilter - 2)].name + " ▼");
        m_buttons[4]->SetIcon(IconId::Folder, 0.42f);
        m_buttons[4]->SetFontSize(0.0132f);
    }
    VisualStyle::ApplyButton(m_buttons[4].get(),
                             m_collectionFilter > 0 ? ButtonVariant::Primary : ButtonVariant::Secondary);

    m_buttons[5]->SetText(m_sort == 0 ? "排序:曲名" : (m_sort == 1 ? "排序:BPM" : "排序:定数"));
    m_buttons[5]->SetIcon(IconId::Sort, 0.42f);
    VisualStyle::ApplyButton(m_buttons[5].get(), m_sort != 0 ? ButtonVariant::Primary : ButtonVariant::Secondary);

    const bool fullRange = (m_filterMinLevel <= 1.01f && m_filterMaxLevel >= 14.99f);
    m_buttons[7]->SetText(fullRange
        ? std::string("全定数")
        : ("Lv." + FormatDifficultyLevel(m_filterMinLevel) + "~" + FormatDifficultyLevel(m_filterMaxLevel)));
    m_buttons[7]->SetIcon(IconId::Filter, 0.42f);
    VisualStyle::ApplyButton(m_buttons[7].get(), !fullRange ? ButtonVariant::Primary : ButtonVariant::Secondary);

    m_buttons[8]->SetText(kLampLabels[static_cast<int>(m_lampFilter)]);
    m_buttons[8]->SetIcon(m_lampFilter == SelectLampFilter::AllPerfectOnly ? IconId::Sparkle : IconId::None, 0.42f);
    VisualStyle::ApplyButton(m_buttons[8].get(),
                             m_lampFilter != SelectLampFilter::All ? ButtonVariant::Accent : ButtonVariant::Secondary);

    RefreshDockButtons();
}

void SceneSelect::RefreshDockButtons() {
    if (m_dockButtons.size() < 5) return;

    const bool hasSel = (m_selected >= 0 && m_selected < static_cast<int>(m_charts.size()));
    const bool isFav  = hasSel && m_favorites.contains(m_charts[m_selected].id);
    m_dockButtons[0]->SetEnabled(hasSel);
    m_dockButtons[0]->SetText(isFav ? "已收藏" : "收藏");
    m_dockButtons[0]->SetIcon(isFav ? IconId::StarFilled : IconId::StarOutline, 0.44f);
    VisualStyle::ApplyButton(m_dockButtons[0].get(), isFav ? ButtonVariant::Accent : ButtonVariant::Secondary);

    bool inTargetCol = false;
    if (hasSel && !m_collections.empty()) {
        int targetIdx = 0;
        if (m_collectionFilter >= 2 && m_collectionFilter - 2 < static_cast<int>(m_collections.size()))
            targetIdx = m_collectionFilter - 2;
        else if (m_activeCollectionIndex >= 0 && m_activeCollectionIndex < static_cast<int>(m_collections.size()))
            targetIdx = m_activeCollectionIndex;
        inTargetCol = CollectionManager::ContainsChart(
            m_collections[static_cast<size_t>(targetIdx)], m_charts[m_selected].id);
    }
    m_dockButtons[1]->SetEnabled(hasSel);
    m_dockButtons[1]->SetText(inTargetCol ? "已入单" : "加曲单");
    m_dockButtons[1]->SetIcon(inTargetCol ? IconId::Check : IconId::Folder, 0.44f);
    VisualStyle::ApplyButton(m_dockButtons[1].get(), inTargetCol ? ButtonVariant::Primary : ButtonVariant::Secondary);
}

bool SceneSelect::IsFixedLaneModContext() const noexcept {
    const bool dailyFixed = (m_options.mode == PlayMode::Standard && m_playAsDaily && IsSelectedMatchingDaily());
    return m_options.isSeasonMatch || dailyFixed;
}

void SceneSelect::SyncModFlags(bool persistToConfig) {
    const bool fixedLanes = IsFixedLaneModContext();
    const bool hadRandom  = HasMod(m_options.modFlags, ModFlags::Random);
    const std::uint32_t sanitized = SafeSanitizeModFlags(m_options.modFlags, fixedLanes);
    const bool strippedRandom = (fixedLanes && hadRandom && !HasMod(sanitized, ModFlags::Random));
    m_options.modFlags = sanitized;
    if (HasMod(m_options.modFlags, ModFlags::Random)) {
        if (m_options.modSeed == 0u) {
            m_options.modSeed = SafeEnsureNonZeroModSeed(0u, NextModEntropyHint(++m_modSeedRollCounter));
        }
    } else {
        m_options.modSeed = 0u;
    }
    if (persistToConfig) {
        Config::GetInstance().Set(
            ConfigKeys::kGameplayModFlags,
            static_cast<int>(m_options.modFlags & 0x7FFFFFFFu));
    }
    if (strippedRandom && !m_restoringContext) {
        ToastManager::Instance().Show("课题/排位锁定固定轨序，已自动关闭随机轨 [RD]", ToastType::Info, 2.8f);
    }
    RefreshModsButtonLabel();
    if (m_modDrawerOpen) {
        BuildModDrawerControls();
    }
}

void SceneSelect::RefreshModsButtonLabel() {
    if (!m_modsButton) return;
    if (m_options.modFlags == 0u) {
        m_modsButton->SetText("模组");
        m_modsButton->SetIcon(IconId::Controls, 0.44f);
        m_modsButton->SetFontSize(0.0138f);
        VisualStyle::ApplyButton(m_modsButton.get(),
                                 m_modDrawerOpen ? ButtonVariant::Primary : ButtonVariant::Secondary);
        return;
    }
    const std::string badge = SafeFormatModBadge(m_options.modFlags, "+");
    m_modsButton->SetText(badge);
    m_modsButton->SetIcon(IconId::Sparkle, 0.44f);
    m_modsButton->SetFontSize(0.0132f);
    VisualStyle::ApplyButton(m_modsButton.get(), ButtonVariant::Accent);
}

void SceneSelect::OpenModDrawer() {
    if (m_modDrawerOpen) return;
    if (m_search) m_search->SetFocused(false);
    if (m_startInput) m_startInput->SetFocused(false);
    if (m_endInput) m_endInput->SetFocused(false);
    m_modDrawerOpen = true;
    SyncModFlags(false);
    BuildModDrawerControls();
    RefreshModsButtonLabel();
    sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::TabSwitch);
}

void SceneSelect::CloseModDrawer() {
    if (!m_modDrawerOpen) return;
    m_modDrawerOpen = false;
    m_modDrawerButtons.clear();
    m_apAutoRetryToggle.reset();
    RefreshModsButtonLabel();
    sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
}

void SceneSelect::ToggleModDrawer() {
    if (m_modDrawerOpen) CloseModDrawer();
    else OpenModDrawer();
}

void SceneSelect::ResetAllMods() {
    m_options.modFlags = 0u;
    m_options.modSeed  = 0u;
    m_modSeedAutoRoll  = false;
    Config::GetInstance().Set(ConfigKeys::kGameplayModFlags, 0);
    RefreshStartButtonLabel();
    if (m_modDrawerOpen) BuildModDrawerControls();
}

void SceneSelect::RerollModSeed() {
    const std::uint32_t prev = m_options.modSeed;
    std::uint32_t next = SafeEnsureNonZeroModSeed(0u, NextModEntropyHint(++m_modSeedRollCounter));
    if (next == prev) {
        next = SafeEnsureNonZeroModSeed(0u, NextModEntropyHint(++m_modSeedRollCounter ^ 0xA5A55A5Au));
    }
    m_options.modSeed = next;
    m_modSeedAutoRoll = false;
    if (m_modDrawerOpen) BuildModDrawerControls();
}

void SceneSelect::BuildModDrawerControls() {
    m_modDrawerButtons.clear();
    m_apAutoRetryToggle.reset();
    if (!m_modDrawerOpen) return;

    const bool hasMR = HasMod(m_options.modFlags, ModFlags::Mirror);
    const bool hasRD = HasMod(m_options.modFlags, ModFlags::Random);
    const bool hasHD = HasMod(m_options.modFlags, ModFlags::Hidden);
    const bool hasFI = HasMod(m_options.modFlags, ModFlags::FadeIn);
    const bool hasSD = HasMod(m_options.modFlags, ModFlags::SuddenDeath);
    const bool hasAP = HasMod(m_options.modFlags, ModFlags::AllPerfectTrial);
    const bool fixedLanes = IsFixedLaneModContext();

    // Top-right close button
    m_modDrawerButtons.push_back(Button(
        { 0.764f, 0.216f, 0.036f, 0.038f },
        "×",
        [this] { CloseModDrawer(); },
        false, 0.020f));

    // Column 1: 谱面变换 (Mirror vs Random mutually exclusive)
    auto mrBtn = Button(
        { 0.212f, 0.354f, 0.168f, 0.062f },
        "Mirror 镜像 [MR]",
        [this] {
            if (HasMod(m_options.modFlags, ModFlags::Mirror)) {
                m_options.modFlags &= ~ModBit(ModFlags::Mirror);
            } else {
                m_options.modFlags &= ~ModBit(ModFlags::Random);
                m_options.modFlags |= ModBit(ModFlags::Mirror);
            }
            SyncModFlags(true);
            RefreshStartButtonLabel();
        },
        hasMR, 0.0150f);
    mrBtn->SetIcon(hasMR ? IconId::Check : IconId::None);
    if (hasMR) VisualStyle::ApplyButton(mrBtn.get(), ButtonVariant::Accent);
    m_modDrawerButtons.push_back(std::move(mrBtn));

    auto rdBtn = Button(
        { 0.212f, 0.448f, 0.168f, 0.062f },
        fixedLanes ? "Random 随机 4K [锁定]" : "Random 随机 4K [RD]",
        [this] {
            if (IsFixedLaneModContext()) {
                ToastManager::Instance().Show("今日课题与赛季排位锁定固定 4K 轨序，不可启用 Random [RD]", ToastType::Warning, 2.8f);
                return;
            }
            if (HasMod(m_options.modFlags, ModFlags::Random)) {
                m_options.modFlags &= ~ModBit(ModFlags::Random);
                m_options.modSeed = 0u;
            } else {
                m_options.modFlags &= ~ModBit(ModFlags::Mirror);
                m_options.modFlags |= ModBit(ModFlags::Random);
                if (m_options.modSeed == 0u) {
                    m_options.modSeed = SafeEnsureNonZeroModSeed(0u, NextModEntropyHint(++m_modSeedRollCounter));
                }
            }
            SyncModFlags(true);
            RefreshStartButtonLabel();
        },
        hasRD, 0.0145f);
    rdBtn->SetIcon(fixedLanes ? IconId::Lock : (hasRD ? IconId::Check : IconId::None));
    if (hasRD) VisualStyle::ApplyButton(rdBtn.get(), ButtonVariant::Accent);
    m_modDrawerButtons.push_back(std::move(rdBtn));

    if (hasRD && !fixedLanes) {
        m_modDrawerButtons.push_back(Button(
            { 0.212f, 0.592f, 0.081f, 0.044f },
            "重掷种子",
            [this] { RerollModSeed(); },
            false, 0.0138f));
        m_modDrawerButtons.push_back(Button(
            { 0.299f, 0.592f, 0.081f, 0.044f },
            m_modSeedAutoRoll ? "策略:每局" : "策略:锁定",
            [this] {
                m_modSeedAutoRoll = !m_modSeedAutoRoll;
                BuildModDrawerControls();
            },
            m_modSeedAutoRoll, 0.0135f));
    }

    // Column 2: 视觉读谱 (Hidden & FadeIn independent)
    auto hdBtn = Button(
        { 0.416f, 0.354f, 0.168f, 0.062f },
        "Hidden 下隐 [HD]",
        [this] {
            m_options.modFlags ^= ModBit(ModFlags::Hidden);
            SyncModFlags(true);
            RefreshStartButtonLabel();
        },
        hasHD, 0.0150f);
    hdBtn->SetIcon(hasHD ? IconId::Check : IconId::None);
    if (hasHD) VisualStyle::ApplyButton(hdBtn.get(), ButtonVariant::Accent);
    m_modDrawerButtons.push_back(std::move(hdBtn));

    auto fiBtn = Button(
        { 0.416f, 0.448f, 0.168f, 0.062f },
        "FadeIn 上隐 [FI]",
        [this] {
            m_options.modFlags ^= ModBit(ModFlags::FadeIn);
            SyncModFlags(true);
            RefreshStartButtonLabel();
        },
        hasFI, 0.0150f);
    fiBtn->SetIcon(hasFI ? IconId::Check : IconId::None);
    if (hasFI) VisualStyle::ApplyButton(fiBtn.get(), ButtonVariant::Accent);
    m_modDrawerButtons.push_back(std::move(fiBtn));

    // Column 3: 严苛试炼 (SuddenDeath vs AllPerfectTrial mutually exclusive + AP auto retry)
    auto sdBtn = Button(
        { 0.620f, 0.354f, 0.168f, 0.062f },
        "Sudden Death 暴死 [SD]",
        [this] {
            if (HasMod(m_options.modFlags, ModFlags::SuddenDeath)) {
                m_options.modFlags &= ~ModBit(ModFlags::SuddenDeath);
            } else {
                m_options.modFlags &= ~ModBit(ModFlags::AllPerfectTrial);
                m_options.modFlags |= ModBit(ModFlags::SuddenDeath);
            }
            SyncModFlags(true);
            RefreshStartButtonLabel();
        },
        hasSD, 0.0142f);
    sdBtn->SetIcon(hasSD ? IconId::Check : IconId::None);
    if (hasSD) VisualStyle::ApplyButton(sdBtn.get(), ButtonVariant::Accent);
    m_modDrawerButtons.push_back(std::move(sdBtn));

    auto apBtn = Button(
        { 0.620f, 0.448f, 0.168f, 0.062f },
        "All Perfect 试炼 [AP]",
        [this] {
            if (HasMod(m_options.modFlags, ModFlags::AllPerfectTrial)) {
                m_options.modFlags &= ~ModBit(ModFlags::AllPerfectTrial);
            } else {
                m_options.modFlags &= ~ModBit(ModFlags::SuddenDeath);
                m_options.modFlags |= ModBit(ModFlags::AllPerfectTrial);
            }
            SyncModFlags(true);
            RefreshStartButtonLabel();
        },
        hasAP, 0.0142f);
    apBtn->SetIcon(hasAP ? IconId::Check : IconId::None);
    if (hasAP) VisualStyle::ApplyButton(apBtn.get(), ButtonVariant::Accent);
    m_modDrawerButtons.push_back(std::move(apBtn));

    const bool apRetry = Config::GetInstance().Get<bool>(ConfigKeys::kHudApAutoRetry, false);
    m_apAutoRetryToggle = std::make_unique<Toggle>(
        NormRect{ 0.738f, 0.568f, 0.044f, 0.034f }, apRetry, m_font, 0.016f);
    m_apAutoRetryToggle->SetOnChange([](bool val) {
        Config::GetInstance().Set(ConfigKeys::kHudApAutoRetry, val);
    });

    // Footer Reset & Done buttons
    m_modDrawerButtons.push_back(Button(
        { 0.530f, 0.692f, 0.126f, 0.048f },
        "全部重置 [R]",
        [this] { ResetAllMods(); },
        false, 0.0148f));
    m_modDrawerButtons.push_back(Button(
        { 0.666f, 0.692f, 0.132f, 0.048f },
        "完成确认",
        [this] { CloseModDrawer(); },
        true, 0.0152f));
}

void SceneSelect::RefreshStartButtonLabel() {
    RefreshModsButtonLabel();
    RefreshDockButtons();
    if (!m_startButton) return;
    m_startButton->SetIcon(IconId::Play, 0.48f);
    m_startButton->SetCornerRadius(0.012f);
    m_startButton->SetEnabled(m_selected >= 0);

    const bool asDaily  = (m_options.mode == PlayMode::Standard && m_playAsDaily && IsSelectedMatchingDaily());
    const bool asSeason = m_options.isSeasonMatch;

    ButtonColors heroColors;
    if (asDaily) {
        heroColors.normal   = { 156, 98, 42, 242 };
        heroColors.hover    = { 184, 122, 54, 250 };
        heroColors.pressed  = { 126, 78, 32, 245 };
        heroColors.disabled = { 54, 48, 62, 140 };
        heroColors.text     = { 255, 248, 232, 255 };
        heroColors.border   = { 255, 226, 152, 235 };
    } else if (asSeason) {
        heroColors.normal   = { 44, 108, 148, 242 };
        heroColors.hover    = { 58, 134, 178, 250 };
        heroColors.pressed  = { 34, 86, 122, 245 };
        heroColors.disabled = { 48, 54, 68, 140 };
        heroColors.text     = { 244, 252, 255, 255 };
        heroColors.border   = { 156, 238, 255, 235 };
    } else {
        heroColors.normal   = { 182, 64, 114, 244 };
        heroColors.hover    = { 212, 82, 134, 252 };
        heroColors.pressed  = { 148, 48, 92, 246 };
        heroColors.disabled = { 58, 48, 68, 140 };
        heroColors.text     = { 255, 246, 250, 255 };
        heroColors.border   = { 252, 218, 158, 238 };
    }
    m_startButton->SetColors(heroColors);

    if (m_selected < 0) {
        m_startButton->SetText("开始演奏  ENTER");
        return;
    }
    if (asDaily) {
        m_startButton->SetText("开始今日课题挑战  ENTER");
    } else if (asSeason) {
        m_startButton->SetText("开始赛季排位对决  ENTER");
    } else if (m_options.mode == PlayMode::Practice) {
        m_startButton->SetText("开始区间练习 (" + Number(m_options.rate, 2) + "x)  ENTER");
    } else if (m_options.mode == PlayMode::AutoPlay) {
        m_startButton->SetText("开始自动演示 (" + Number(m_options.rate, 2) + "x)  ENTER");
    } else {
        m_startButton->SetText("开始演奏  ENTER");
    }
}

void SceneSelect::SetRightTab(int tab) {
    const int clamped = std::clamp(tab, 0, 2);
    if (m_rightTab == clamped && !m_rebuild) return;
    const bool tabChanged = (m_rightTab != clamped);
    m_rightTab = clamped;
    if (tabChanged && !m_restoringContext) {
        sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::TabSwitch);
    }
    m_showGlobalLeaderboard = (m_rightTab == 1 && m_leaderboardViewMode > 0);
    if (m_rightTab == 1 && m_leaderboardViewMode > 0 && m_selected >= 0) {
        const auto& c = m_charts[m_selected];
        if (m_globalEntries.empty() && !m_leaderboardLoading) {
            ApplyCachedLeaderboard(c.id, c.difficulties[m_difficulty].name);
            FetchGlobalLeaderboard();
        }
    }
    m_rebuild = true;
}

void SceneSelect::PersistSelectContext(bool flushToDisk) {
    if (m_restoringContext) return;
    SelectMemoryState st = SelectContextManager::Load(Config::GetInstance());
    if (m_selected >= 0 && m_selected < static_cast<int>(m_charts.size())) {
        const auto& c = m_charts[m_selected];
        st.chartId = c.id;
        st.difficultyIndex = std::clamp(m_difficulty, 0, std::max(0, static_cast<int>(c.difficulties.size()) - 1));
        if (!c.difficulties.empty()) st.difficultyName = c.difficulties[st.difficultyIndex].name;
    }
    st.collectionFilter = m_collectionFilter;
    st.sortMode         = m_sort;
    if (m_songScrollPanel) {
        m_scrollPos    = m_songScrollPanel->GetScrollOffset() / kSongRowStep;
        m_scrollTarget = m_scrollPos;
    }
    st.scrollPos  = m_scrollTarget;
    st.minLevel   = m_filterMinLevel;
    st.maxLevel   = m_filterMaxLevel;
    st.lampFilter = m_lampFilter;
    SelectContextManager::Save(Config::GetInstance(), st, flushToDisk);
}

void SceneSelect::RefreshChartLamps() {
    m_chartLamps.clear();
    const auto allBest = sakura::data::Database::GetInstance().GetAllBestScores();
    for (const auto& rec : allBest) {
        const SelectLamp lamp = ComputeChartLamp(rec);
        auto it = m_chartLamps.find(rec.chartId);
        if (it == m_chartLamps.end() || static_cast<int>(lamp) > static_cast<int>(it->second))
            m_chartLamps[rec.chartId] = lamp;
    }
}

void SceneSelect::TriggerRandomRoulette() {
    if (m_visible.empty()) return;
    sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
    const int picked = PickRandomVisibleChart(m_visible, m_selected, SDL_GetTicksNS());
    if (picked < 0) return;
    if (m_visible.size() <= 1) { Select(picked); return; }
    m_rouletteActive    = true;
    m_rouletteTimer     = 0.0f;
    m_rouletteStepAccum = 0.0f;
    m_rouletteFinalChart = picked;
}

void SceneSelect::RefreshLocalReplays() {
    m_localReplays.clear();
    if (m_selected < 0 || m_selected >= static_cast<int>(m_charts.size())) {
        SyncReplayScrollMetrics();
        return;
    }
    const auto& c = m_charts[m_selected];
    const std::string& diffName = c.difficulties[m_difficulty].name;
    m_localScores = sakura::data::Database::GetInstance().GetTopScores(c.id, diffName, 50);

    std::set<std::string> seenPaths;
    const std::string pbKey  = "library.replay_" + c.id + "_" + std::to_string(m_difficulty);
    const std::string pbPath = Config::GetInstance().Get<std::string>(pbKey, "");
    if (ReplayFileExists(pbPath)) {
        seenPaths.insert(pbPath);
        std::string sub = diffName + " · 本地保存回放";
        if (m_best.has_value()) {
            sub = std::string(GradeLabel(m_best->grade)) + "  " + std::to_string(m_best->score)
                + "  ·  " + Number(m_best->accuracy, 2) + "%  ·  " + std::to_string(m_best->maxCombo) + "x";
        }
        m_localReplays.push_back({ "个人最佳 PB 回放", sub, pbPath, true });
    }

    for (size_t idx = 0; idx < m_localScores.size(); ++idx) {
        const auto& rec = m_localScores[idx];
        if (rec.replayFile.empty() || seenPaths.contains(rec.replayFile) || !ReplayFileExists(rec.replayFile))
            continue;
        seenPaths.insert(rec.replayFile);
        const std::string title = "#" + std::to_string(idx + 1) + "  "
            + std::string(GradeLabel(rec.grade)) + "  " + std::to_string(rec.score);
        const std::string sub = Number(rec.accuracy, 2) + "%  ·  "
            + std::to_string(rec.maxCombo) + "x  ·  " + Number(rec.playbackRate, 2) + "x";
        m_localReplays.push_back({ title, sub, rec.replayFile, false });
    }

    SyncLeaderboardScrollMetrics();
    SyncReplayScrollMetrics();
}

void SceneSelect::StartReplayFile(const std::string& replayPath) {
    if (m_selected < 0 || m_selected >= static_cast<int>(m_charts.size())) return;
    if (!ReplayFileExists(replayPath)) {
        ToastManager::Instance().Show("未找到该回放文件，可能已被移动或清理", ToastType::Warning, 2.6f);
        return;
    }
    PersistSelectContext(true);
    PlayOptions opts;
    opts.mode       = PlayMode::Replay;
    opts.replayFile = replayPath;
    m_manager.SwitchScene(
        std::make_unique<SceneGame>(m_manager, m_charts[m_selected], m_difficulty, opts),
        TransitionType::SakuraSweep, 0.42f);
}

void SceneSelect::OnEnter() {
    *m_alive = true;
    CoverCache::GetInstance().Initialize(
        sakura::utils::Utf8ToPath(sakura::core::Paths::User("cache/covers")));
    m_font   = ResourceManager::GetInstance().GetDefaultFontHandle();
    m_topBar = std::make_unique<TopBar>("SONG SELECT  ·  曲库选歌", m_font, [this] { Back(); });
    m_profileModal = std::make_unique<ProfileCardModal>(m_font);
    m_profileModal->SetOnRivalChanged([this] {
        if (m_selected >= 0 && m_leaderboardViewMode > 0) FetchGlobalLeaderboard();
        m_rebuild = true;
    });
    m_profileModal->SetOnChallengeGhost([this](const sakura::net::UserProfileScoreItem& item, const std::string& rivalName) {
        for (int i = 0; i < static_cast<int>(m_charts.size()); ++i) {
            if (m_charts[i].id == item.chartId) {
                const int dIdx = ResolveMatchingDifficultyIndex(m_charts[i], item.difficulty, item.difficultyLevel);
                Select(i, dIdx);
                const std::string dest = Paths::User("replays/rivals/rival_" + item.scoreId + ".skr");
                std::error_code ec;
                std::filesystem::create_directories(sakura::utils::Utf8ToPath(dest).parent_path(), ec);
                ToastManager::Instance().Show("正在下载劲敌 " + rivalName + " 的幽灵回放...", ToastType::Info, 2.0f);
                auto alive = m_alive;
                const ChartInfo chartCopy = m_charts[i];
                sakura::net::APIClient::GetInstance().DownloadReplayAsync(
                    item.scoreId, dest,
                    [this, alive, chartCopy, dIdx, rivalName](bool ok, std::string localPath) {
                        if (!*alive || !ok) return;
                        PlayOptions opts;
                        opts.mode            = PlayMode::Standard;
                        opts.ghostMode       = GhostMode::OnlineRival;
                        opts.ghostReplayFile = localPath;
                        opts.ghostRivalName  = rivalName;
                        PersistSelectContext(true);
                        m_manager.SwitchScene(
                            std::make_unique<SceneGame>(m_manager, chartCopy, dIdx, opts),
                            TransitionType::SakuraSweep, 0.42f);
                    });
                return;
            }
        }
        ToastManager::Instance().Show("本地尚未安装该谱面：" + item.chartTitle, ToastType::Warning, 3.0f);
    });

    auto& cfg = Config::GetInstance();
    SkinManager::GetInstance().LoadActiveFromConfig();
    const auto favorites = cfg.Get<std::vector<std::string>>("library.favorites", {});
    m_favorites     = { favorites.begin(), favorites.end() };
    m_collections   = CollectionManager::LoadFromConfig();
    m_modDrawerOpen = false;
    m_modSeedAutoRoll = false;
    m_modDrawerButtons.clear();
    m_apAutoRetryToggle.reset();
    const int savedModFlags = cfg.Get<int>(ConfigKeys::kGameplayModFlags, 0);
    m_options.modFlags = SafeSanitizeModFlags(
        static_cast<std::uint32_t>(std::max(0, savedModFlags)), IsFixedLaneModContext());
    m_options.modSeed = HasMod(m_options.modFlags, ModFlags::Random)
        ? SafeEnsureNonZeroModSeed(m_options.modSeed, NextModEntropyHint(++m_modSeedRollCounter))
        : 0u;
    m_buttons.clear();
    m_detailButtons.clear();
    m_dockButtons.clear();

    const auto [initW, initH] = QueryWindowDimensions();
    m_layoutW = initW;
    m_layoutH = initH;
    m_layout  = ComputeSelectScreenLayout(initW, initH);

    const auto& sr = m_layout.sourceRow;
    const auto& qr = m_layout.searchRow;
    const auto& sl = m_layout.songListPanel;
    const auto& tc = m_layout.rightTabContent;
    const NormRect chipBar = SubRect(sl, 0.018f, 0.010f, 0.964f, 0.036f);

    m_search = std::make_unique<TextInput>(SubRect(qr, 0.000f, 0.03f, 0.612f, 0.94f), m_font, 0.0160f);
    m_search->SetLeadingIcon(IconId::Search);
    m_search->SetPlaceholder("搜索曲名/曲师/标签 (Ctrl+F)");
    m_search->SetOnChange([=, this](const std::string&) { Filter(); PersistSelectContext(false); });

    m_startInput = std::make_unique<TextInput>(SubRect(tc, 0.135f, 0.504f, 0.220f, 0.102f), m_font, 0.019f, 8);
    m_endInput   = std::make_unique<TextInput>(SubRect(tc, 0.505f, 0.504f, 0.220f, 0.102f), m_font, 0.019f, 8);
    m_startInput->SetText("0");
    m_endInput->SetText("0");
    m_startInput->SetVisible(false);
    m_endInput->SetVisible(false);
    m_startInput->SetOnChange([=, this](const std::string&) {
        if (m_options.mode == PlayMode::Standard) {
            m_options.mode = PlayMode::Practice;
            RefreshStartButtonLabel();
            m_rebuild = true;
        }
    });
    m_endInput->SetOnChange([=, this](const std::string&) {
        if (m_options.mode == PlayMode::Standard) {
            m_options.mode = PlayMode::Practice;
            RefreshStartButtonLabel();
            m_rebuild = true;
        }
    });

    m_songScrollPanel        = CreateScrollPanel(SongListViewport());
    m_leaderboardScrollPanel = CreateScrollPanel(LeaderboardViewport());
    m_replayScrollPanel      = CreateScrollPanel(ReplayListViewport());

    // Row 1: Source Segmented Capsule Bar (indices 0..4)
    m_buttons.push_back(Button(SubRect(sr, 0.000f, 0.03f, 0.145f, 0.94f), "全部", [=, this] {
        m_sourceFilter = 0;
        Filter();
    }, true, 0.0142f));

    m_buttons.push_back(Button(SubRect(sr, 0.153f, 0.03f, 0.195f, 0.94f), "官方曲库", [=, this] {
        m_sourceFilter = 1;
        Filter();
    }, false, 0.0140f));

    m_buttons.push_back(Button(SubRect(sr, 0.356f, 0.03f, 0.195f, 0.94f), "社区导入", [=, this] {
        m_sourceFilter = 2;
        Filter();
    }, false, 0.0140f));

    auto marketSegBtn = Button(SubRect(sr, 0.559f, 0.03f, 0.205f, 0.94f), "在线市场", [=, this] {
        PersistSelectContext(true);
        m_manager.SwitchScene(std::make_unique<SceneMarket>(m_manager), TransitionType::SilkShutter, 0.38f);
    }, false, 0.0138f);
    marketSegBtn->SetIcon(IconId::External, 0.40f);
    m_buttons.push_back(std::move(marketSegBtn));

    m_buttons.push_back(Button(SubRect(sr, 0.772f, 0.03f, 0.228f, 0.94f), "曲单:全部 ▼", [=, this] {
        const int totalStates = 2 + static_cast<int>(m_collections.size());
        m_collectionFilter = (m_collectionFilter + 1) % totalStates;
        if (m_collectionFilter >= 2) m_activeCollectionIndex = m_collectionFilter - 2;
        Filter();
        PersistSelectContext(false);
    }, false, 0.0138f));

    // Row 2: Sort Capsule + Random Roulette Dice Button (indices 5..6)
    auto sortBtn = Button(SubRect(qr, 0.624f, 0.03f, 0.206f, 0.94f), "排序:曲名", [=, this] {
        m_sort = (m_sort + 1) % 3;
        Filter();
        PersistSelectContext(false);
    }, false, 0.0138f);
    sortBtn->SetIcon(IconId::Sort, 0.42f);
    m_buttons.push_back(std::move(sortBtn));

    auto randBtn = Button(SubRect(qr, 0.840f, 0.03f, 0.160f, 0.94f), "随机 F2", [=, this] {
        TriggerRandomRoulette();
    }, false, 0.0138f);
    randBtn->SetIcon(IconId::Sparkle, 0.42f);
    m_buttons.push_back(std::move(randBtn));

    // Lightweight Chip Strip at top of songListPanel (indices 7..11)
    auto lvlChip = Button(SubNorm(chipBar, 0.000f, 0.0f, 0.220f, 1.0f), "全定数", [=, this] {
        m_levelPresetIdx = (m_levelPresetIdx + 1) % 5;
        m_filterMinLevel = kLevelPresets[m_levelPresetIdx].first;
        m_filterMaxLevel = kLevelPresets[m_levelPresetIdx].second;
        Filter();
        PersistSelectContext(false);
    }, false, 0.0132f);
    lvlChip->SetIcon(IconId::Filter, 0.42f);
    m_buttons.push_back(std::move(lvlChip));

    m_buttons.push_back(Button(SubNorm(chipBar, 0.230f, 0.0f, 0.195f, 1.0f), "灯态:全", [=, this] {
        m_lampFilter = static_cast<SelectLampFilter>((static_cast<int>(m_lampFilter) + 1) % 5);
        Filter();
        PersistSelectContext(false);
    }, false, 0.0132f));

    auto newColChip = Button(SubNorm(chipBar, 0.435f, 0.0f, 0.175f, 1.0f), "+曲单", [=, this] {
        CreatePresetCollection();
    }, false, 0.0132f);
    newColChip->SetIcon(IconId::Folder, 0.40f);
    m_buttons.push_back(std::move(newColChip));

    auto dailyChip = Button(SubNorm(chipBar, 0.620f, 0.0f, 0.200f, 1.0f), "今日课题", [=, this] {
        ActivateDailyChallenge();
    }, false, 0.0132f);
    dailyChip->SetIcon(IconId::Sparkle, 0.42f);
    VisualStyle::ApplyButton(dailyChip.get(), ButtonVariant::Accent);
    m_buttons.push_back(std::move(dailyChip));

    auto wizardChip = Button(SubNorm(chipBar, 0.830f, 0.0f, 0.170f, 1.0f), "制谱向导", [=, this] {
        PersistSelectContext(true);
        m_manager.SwitchScene(std::make_unique<SceneChartWizard>(m_manager), TransitionType::SilkShutter, 0.38f);
    }, false, 0.0130f);
    wizardChip->SetIcon(IconId::EditPen, 0.40f);
    m_buttons.push_back(std::move(wizardChip));

    // Bottom Secondary Action Dock (6 compact icon pills inside m_layout.secondaryDock)
    auto dockFav = Button(SecondaryDockSlotRect(m_layout.secondaryDock, 0), "收藏", [=, this] {
        Favorite();
    }, false, 0.0138f);
    dockFav->SetIcon(IconId::StarOutline, 0.44f);
    m_dockButtons.push_back(std::move(dockFav));

    auto dockCol = Button(SecondaryDockSlotRect(m_layout.secondaryDock, 1), "加曲单", [=, this] {
        ToggleCurrentInCollection();
    }, false, 0.0138f);
    dockCol->SetIcon(IconId::Folder, 0.44f);
    m_dockButtons.push_back(std::move(dockCol));

    auto dockImport = Button(SecondaryDockSlotRect(m_layout.secondaryDock, 2), "导入", [=, this] {
        ImportFolder();
    }, false, 0.0138f);
    dockImport->SetIcon(IconId::Upload, 0.44f);
    m_dockButtons.push_back(std::move(dockImport));

    auto dockCourse = Button(SecondaryDockSlotRect(m_layout.secondaryDock, 3), "道场", [=, this] {
        PersistSelectContext(true);
        m_manager.SwitchScene(std::make_unique<SceneCourse>(m_manager), TransitionType::SilkShutter, 0.38f);
    }, false, 0.0138f);
    dockCourse->SetIcon(IconId::DanCrest, 0.44f);
    m_dockButtons.push_back(std::move(dockCourse));

    auto dockArena = Button(SecondaryDockSlotRect(m_layout.secondaryDock, 4), "对战", [=, this] {
        PersistSelectContext(true);
        m_manager.SwitchScene(std::make_unique<SceneArena>(m_manager), TransitionType::SilkShutter, 0.38f);
    }, false, 0.0138f);
    dockArena->SetIcon(IconId::RivalSwords, 0.44f);
    m_dockButtons.push_back(std::move(dockArena));

    m_modsButton = Button(SecondaryDockSlotRect(m_layout.secondaryDock, 5),
                          "模组", [=, this] { ToggleModDrawer(); }, false, 0.0138f);
    m_modsButton->SetIcon(IconId::Controls, 0.44f);

    m_startButton = Button(ToNorm(m_layout.heroStartButton),
                           "开始演奏  ENTER", [=, this] { Start(m_options.mode); }, true, 0.021f);
    m_startButton->SetIcon(IconId::Play, 0.48f);
    RefreshStartButtonLabel();

    m_particles.Clear();
    m_petalEmitter = m_particles.EmitContinuous(0.5f, -0.02f, 2.6f, sakura::effects::ParticlePresets::SakuraPetal());
    Scan();
}

void SceneSelect::Scan() {
    // Snapshot remembered chart & view state BEFORE Filter/Select can touch Config!
    const SelectMemoryState desired = SelectContextManager::Load(Config::GetInstance());
    m_restoringContext  = true;
    m_collections       = CollectionManager::LoadFromConfig();
    m_collectionFilter  = desired.collectionFilter;
    m_sort              = desired.sortMode;
    m_filterMinLevel    = desired.minLevel;
    m_filterMaxLevel    = desired.maxLevel;
    m_lampFilter        = desired.lampFilter;
    if (m_filterMinLevel <= 1.01f && m_filterMaxLevel >= 14.99f) m_levelPresetIdx = 0;
    if (m_collectionFilter > 1 + static_cast<int>(m_collections.size())) m_collectionFilter = 0;
    if (m_collectionFilter >= 2) m_activeCollectionIndex = m_collectionFilter - 2;
    if (m_activeCollectionIndex >= static_cast<int>(m_collections.size())) m_activeCollectionIndex = 0;

    ChartLoader loader;
    m_officialChartIds.clear();
    m_charts = loader.ScanCharts("resources/charts");
    for (const auto& oc : m_charts) {
        m_officialChartIds.insert(oc.id);
    }
    auto custom = loader.ScanCharts(Paths::User("charts"));
    for (auto& c : custom) {
        auto existing = std::find_if(m_charts.begin(), m_charts.end(),
                                     [&](const ChartInfo& other) { return other.id == c.id; });
        if (existing == m_charts.end()) {
            m_charts.push_back(std::move(c));
        } else {
            m_officialChartIds.erase(existing->id);
            *existing = std::move(c);
        }
    }
    RefreshChartLamps();
    m_selected = -1;
    Filter(false);

    auto target = SelectContextManager::ResolveRestoredSelection(m_charts, m_visible, desired);
    if (target.clearedObscuringFilters) {
        m_sourceFilter     = 0;
        m_collectionFilter = 0;
        m_filterMinLevel   = 1.0f;
        m_filterMaxLevel   = 15.0f;
        m_levelPresetIdx   = 0;
        m_lampFilter       = SelectLampFilter::All;
        if (m_search) m_search->SetText("");
        Filter(false);
        target = SelectContextManager::ResolveRestoredSelection(m_charts, m_visible, desired);
    }
    if (target.chartIndex >= 0) {
        Select(target.chartIndex, target.difficultyIndex);
        if (desired.scrollPos > 0.01f && m_songScrollPanel) {
            const NormRect vp = SongListViewport();
            const float visibleRows = std::max(1.0f, vp.height / kSongRowStep);
            const float maxRowScroll = std::max(0.0f, static_cast<float>(m_visible.size()) - visibleRows);
            const auto visIt = std::find(m_visible.begin(), m_visible.end(), m_selected);
            if (visIt != m_visible.end()) {
                const float row = static_cast<float>(visIt - m_visible.begin());
                if (desired.scrollPos <= row && row < desired.scrollPos + visibleRows) {
                    m_scrollTarget = std::clamp(desired.scrollPos, 0.0f, maxRowScroll);
                    SetPanelScrollTarget(*m_songScrollPanel, m_scrollTarget * kSongRowStep, true);
                }
            }
        }
        if (m_songScrollPanel) {
            m_scrollPos = m_songScrollPanel->GetScrollOffset() / kSongRowStep;
        }
        m_scroll = static_cast<int>(std::floor(m_scrollPos));
    }
    m_restoringContext = false;
    PersistSelectContext(false);
}

void SceneSelect::Filter(bool allowFallbackSelect) {
    if (m_collectionFilter < 0 || m_collectionFilter > 1 + static_cast<int>(m_collections.size()))
        m_collectionFilter = 0;
    m_visible.clear();
    const auto query = Lower(m_search ? m_search->GetText() : std::string{});
    for (int i = 0; i < static_cast<int>(m_charts.size()); ++i) {
        const auto& c = m_charts[i];
        const bool isOfficial = m_officialChartIds.contains(c.id);
        if (m_sourceFilter == 1 && !isOfficial) continue;
        if (m_sourceFilter == 2 && isOfficial) continue;
        bool matchCol = true;
        if (m_collectionFilter == 1)
            matchCol = m_favorites.contains(c.id);
        else if (m_collectionFilter >= 2)
            matchCol = CollectionManager::ContainsChart(m_collections[static_cast<size_t>(m_collectionFilter - 2)], c.id);
        if (!matchCol) continue;
        const auto lampIt = m_chartLamps.find(c.id);
        const SelectLamp lamp = (lampIt != m_chartLamps.end()) ? lampIt->second : SelectLamp::Unplayed;
        if (!MatchesLampFilter(lamp, m_lampFilter)) continue;
        if (!ChartMatchesLevelRange(c, -1, m_filterMinLevel, m_filterMaxLevel)) continue;
        std::string hay = c.title + " " + c.artist + " " + c.charter;
        for (const auto& tag : c.tags) hay += " " + tag;
        if (Lower(hay).find(query) != std::string::npos) m_visible.push_back(i);
    }
    std::stable_sort(m_visible.begin(), m_visible.end(), [this](int a, int b) {
        if (m_sort == 1 && m_charts[a].bpm != m_charts[b].bpm) return m_charts[a].bpm < m_charts[b].bpm;
        if (m_sort == 2 && m_charts[a].difficulties.back().level != m_charts[b].difficulties.back().level)
            return m_charts[a].difficulties.back().level < m_charts[b].difficulties.back().level;
        return m_charts[a].title < m_charts[b].title;
    });

    SyncSongScrollMetrics();
    if (std::find(m_visible.begin(), m_visible.end(), m_selected) == m_visible.end()) {
        m_selected = -1;
        if (allowFallbackSelect && !m_visible.empty()) Select(m_visible.front());
    } else if (m_songScrollPanel) {
        const auto visIt = std::find(m_visible.begin(), m_visible.end(), m_selected);
        const float row  = static_cast<float>(visIt - m_visible.begin());
        const NormRect vp = SongListViewport();
        EnsurePanelItemVisible(*m_songScrollPanel, { 0.0f, row * kSongRowStep, vp.width, kSongRowHeight }, vp.height, 0.008f);
    }

    RefreshFilterButtons();
    if (m_selected < 0) {
        m_rebuild = true;
        sakura::audio::AudioManager::GetInstance().StopMusic();
    }
    RefreshStartButtonLabel();
}

void SceneSelect::Select(int index, int difficulty) {
    if (index < 0 || index >= static_cast<int>(m_charts.size())) return;
    const bool changed = (index != m_selected);
    std::string prevDiffName;
    float prevDiffLevel = 0.0f;
    const bool hadPrev = (m_selected >= 0 && m_selected < static_cast<int>(m_charts.size()) &&
                          m_difficulty >= 0 && m_difficulty < static_cast<int>(m_charts[m_selected].difficulties.size()));
    if (hadPrev) {
        prevDiffName  = m_charts[m_selected].difficulties[m_difficulty].name;
        prevDiffLevel = m_charts[m_selected].difficulties[m_difficulty].level;
    }
    const int prevDifficulty = m_difficulty;
    m_selected = index;
    const auto& c = m_charts[index];
    int targetDiff = difficulty;
    if (targetDiff < 0) {
        if (!changed) targetDiff = m_difficulty;
        else if (hadPrev) targetDiff = ResolveMatchingDifficultyIndex(c, prevDiffName, prevDiffLevel);
        else targetDiff = 0;
    }
    m_difficulty = std::clamp(targetDiff, 0, static_cast<int>(c.difficulties.size()) - 1);
    const bool diffChanged = (m_difficulty != prevDifficulty);

    if (changed) {
        m_previewTimer   = 0.30f;
        m_marqueeTimer   = 0.0f;
        m_previewPlaying = false;
        ResourceManager::GetInstance().UnloadTexture(m_cover);
        const std::string coverPath = c.coverFile.empty() ? "" : (c.folderPath + "/" + c.coverFile);
        m_cover = coverPath.empty()
            ? INVALID_HANDLE
            : ResourceManager::GetInstance().LoadTexture(coverPath).value_or(INVALID_HANDLE);
        m_bgCover.UnloadImage();
        if (!coverPath.empty() && m_bgCover.LoadImage(coverPath)) {
            m_bgCover.SetDimming(0.68f);
            m_bgCover.SetBlurEnabled(Config::GetInstance().Get<bool>("graphics.background_blur", true));
            m_bgCover.SetBlurStrength(0.84f);
        }
    }

    m_diffBestGrades.assign(c.difficulties.size(), std::nullopt);
    for (size_t di = 0; di < c.difficulties.size(); ++di) {
        const auto topRecs = sakura::data::Database::GetInstance().GetTopScores(c.id, c.difficulties[di].name, 1);
        if (!topRecs.empty()) {
            m_diffBestGrades[di] = topRecs.front().grade;
        }
    }

    const auto& diffInfo = c.difficulties[m_difficulty];
    ChartLoader loader;
    auto chart = loader.LoadChartData(c.folderPath + "/" + diffInfo.chartFile);
    m_best = chart
        ? sakura::data::Database::GetInstance().GetBestScore(c.id, diffInfo.name, Replay::Hash(*chart, c.offset))
        : std::nullopt;
    m_noteCount  = chart ? JudgmentCount(*chart) : 0;
    m_chartEnd   = chart ? ChartEndTime(*chart) : 0;
    m_npsProfile = chart ? ComputeDualZoneNpsCurve(*chart, 48) : DualZoneNpsProfile{};

    if (chart) {
        m_kbNoteCount    = static_cast<int>(chart->keyboardNotes.size());
        m_holdNoteCount  = static_cast<int>(std::count_if(
            chart->keyboardNotes.begin(), chart->keyboardNotes.end(),
            [](const KeyboardNote& kn) { return kn.type == NoteType::Hold; }));
        m_mouseNoteCount = static_cast<int>(chart->mouseNotes.size());
        m_minBpm = c.bpm;
        m_maxBpm = c.bpm;
        for (const auto& tp : chart->timingPoints) {
            if (tp.bpm > 1.0f) {
                m_minBpm = std::min(m_minBpm, tp.bpm);
                m_maxBpm = std::max(m_maxBpm, tp.bpm);
            }
        }
    } else {
        m_kbNoteCount    = diffInfo.noteCount;
        m_holdNoteCount  = diffInfo.holdCount;
        m_mouseNoteCount = diffInfo.mouseNoteCount;
        m_minBpm         = c.bpm;
        m_maxBpm         = c.bpm;
    }

    if (changed && m_startInput && m_endInput && m_chartEnd > 0) {
        try {
            const double curStart = std::stod(m_startInput->GetText());
            const double curEnd   = std::stod(m_endInput->GetText());
            if (curStart * 1000.0 >= static_cast<double>(m_chartEnd) ||
                (curEnd > 0.0 && curEnd * 1000.0 > static_cast<double>(m_chartEnd) + 1000.0)) {
                m_startInput->SetText("0");
                m_endInput->SetText("0");
            }
        } catch (...) {
            m_startInput->SetText("0");
            m_endInput->SetText("0");
        }
    }

    if (changed || diffChanged) {
        m_globalEntries.clear();
        m_globalMyRank.reset();
        m_leaderboardStatus.clear();
        m_leaderboardLoading      = false;
        m_leaderboardPendingFetch = false;
        m_leaderboardDebounce     = 0.0f;
        if (m_leaderboardScrollPanel) SetPanelScrollTarget(*m_leaderboardScrollPanel, 0.0f, true);
        if (m_replayScrollPanel) SetPanelScrollTarget(*m_replayScrollPanel, 0.0f, true);
    }

    RefreshLocalReplays();

    const bool wantOnlineLb = (m_rightTab == 1 && m_leaderboardViewMode > 0)
        || (m_options.ghostMode == GhostMode::OnlineRival && (changed || diffChanged || m_globalEntries.empty()));
    if (wantOnlineLb) {
        if (!ApplyCachedLeaderboard(c.id, diffInfo.name)) {
            m_leaderboardStatus = (m_leaderboardViewMode == 2)
                ? "正在同步劲敌圈排行榜..."
                : "正在加载全球排行榜...";
        }
        SyncLeaderboardScrollMetrics();
        m_leaderboardPendingFetch = true;
        m_leaderboardDebounce     = 0.18f;
    }

    if (IsFixedLaneModContext() && HasMod(m_options.modFlags, ModFlags::Random)) {
        SyncModFlags(true);
    }
    RefreshFilterButtons();
    RefreshStartButtonLabel();
    m_rebuild = true;

    const auto it = std::find(m_visible.begin(), m_visible.end(), index);
    if (it != m_visible.end() && m_songScrollPanel) {
        const float row   = static_cast<float>(it - m_visible.begin());
        const NormRect vp = SongListViewport();
        EnsurePanelItemVisible(*m_songScrollPanel, { 0.0f, row * kSongRowStep, vp.width, kSongRowHeight }, vp.height, 0.008f);
        m_scrollPos    = m_songScrollPanel->GetScrollOffset() / kSongRowStep;
        m_scrollTarget = m_scrollPos;
        m_scroll       = static_cast<int>(std::floor(m_scrollPos));
    }
    if (!m_restoringContext) PersistSelectContext(false);
}

void SceneSelect::SelectRelative(int delta) {
    if (m_visible.empty()) return;
    const auto it  = std::find(m_visible.begin(), m_visible.end(), m_selected);
    const int row  = (it == m_visible.end()) ? 0 : static_cast<int>(it - m_visible.begin());
    const int next = std::clamp(row + delta, 0, static_cast<int>(m_visible.size()) - 1);
    Select(m_visible[next]);
}

bool SceneSelect::SelectChart(const std::string& id, int difficulty) {
    for (int i : m_visible) {
        if (m_charts[i].id == id) {
            Select(i, difficulty);
            return true;
        }
    }
    return false;
}

bool SceneSelect::ApplyCachedLeaderboard(const std::string& chartId, const std::string& diffName) {
    const std::string_view scope = (m_leaderboardViewMode == 2) ? "rivals" : "global";
    auto cached = sakura::net::APIClient::GetInstance().GetCachedLeaderboard(chartId, diffName, scope);
    if (!cached.has_value()) return false;
    m_globalEntries     = std::move(cached->entries);
    m_globalMyRank      = cached->myRank;
    m_leaderboardLoading = false;
    m_leaderboardStatus = m_globalEntries.empty()
        ? ((m_leaderboardViewMode == 2) ? "劲敌圈暂无记录 · 点击全球榜选手可加为劲敌" : "暂无上榜记录 · 完成正式演奏抢占榜首")
        : "";
    SyncLeaderboardScrollMetrics();
    return true;
}

void SceneSelect::FetchGlobalLeaderboard() {
    if (m_selected < 0) return;
    const auto& c            = m_charts[m_selected];
    const std::string chartId  = c.id;
    const std::string diffName = c.difficulties[m_difficulty].name;
    const std::string scope    = (m_leaderboardViewMode == 2) ? "rivals" : "global";
    m_leaderboardPendingFetch = false;
    m_leaderboardDebounce     = 0.0f;
    if (m_globalEntries.empty()) {
        ApplyCachedLeaderboard(chartId, diffName);
    }
    const bool hadCachedEntries = !m_globalEntries.empty();
    m_leaderboardLoading = true;
    if (!hadCachedEntries) {
        m_leaderboardStatus = (scope == "rivals") ? "正在同步劲敌圈排行榜..." : "正在加载全球排行榜...";
    }
    auto alive        = m_alive;
    const int modeSnap = m_leaderboardViewMode;
    sakura::net::APIClient::GetInstance().FetchLeaderboardAsync(
        chartId, diffName, 50,
        [this, alive, chartId, diffName, modeSnap](sakura::net::LeaderboardResult res) {
            if (!*alive) return;
            if (m_selected < 0 || m_charts[m_selected].id != chartId ||
                m_charts[m_selected].difficulties[m_difficulty].name != diffName ||
                m_leaderboardViewMode != modeSnap)
                return;
            m_leaderboardLoading = false;
            if (!res.ok) {
                if (m_globalEntries.empty()) {
                    m_leaderboardStatus = res.error;
                }
                m_rebuild = true;
                return;
            }
            m_globalMyRank      = res.myRank;
            m_globalEntries     = std::move(res.entries);
            m_leaderboardStatus = m_globalEntries.empty()
                ? ((modeSnap == 2) ? "劲敌圈暂无成绩 · 点击任意选手可加为劲敌" : "暂无上榜记录 · 完成正式演奏抢占榜首")
                : "";
            SyncLeaderboardScrollMetrics();
            m_rebuild = true;
        },
        scope);
}

void SceneSelect::WatchOnlineReplay(const sakura::net::LeaderboardRow& row) {
    if (m_selected < 0 || !row.hasReplay || row.scoreId.empty()) return;
    const std::string dest = Paths::User("replays/online_" + row.scoreId + ".skr");
    ToastManager::Instance().Show("正在下载 " + row.username + " 的线上回放...", ToastType::Info, 2.0f);
    auto alive       = m_alive;
    const int selIdx  = m_selected;
    const int diffIdx = m_difficulty;
    sakura::net::APIClient::GetInstance().DownloadReplayAsync(
        row.scoreId, dest,
        [this, alive, selIdx, diffIdx](bool ok, std::string localPath) {
            if (!*alive) return;
            if (!ok || selIdx < 0 || selIdx >= static_cast<int>(m_charts.size())) {
                ToastManager::Instance().Show("下载线上回放失败", ToastType::Error, 3.0f);
                return;
            }
            PlayOptions opts;
            opts.mode       = PlayMode::Replay;
            opts.replayFile = localPath;
            m_manager.SwitchScene(
                std::make_unique<SceneGame>(m_manager, m_charts[selIdx], diffIdx, opts),
                TransitionType::SakuraSweep, 0.42f);
        });
}

void SceneSelect::CreatePresetCollection() {
    auto exists = [=, this](std::string_view name) {
        return std::any_of(m_collections.begin(), m_collections.end(),
                           [&](const SongCollection& col) { return col.name == name; });
    };
    std::string chosen;
    for (const char* preset : kPresetColNames) {
        if (!exists(preset)) { chosen = preset; break; }
    }
    if (chosen.empty()) {
        int n = static_cast<int>(m_collections.size()) + 1;
        chosen = "精选曲单 #" + std::to_string(n);
        while (exists(chosen)) { ++n; chosen = "精选曲单 #" + std::to_string(n); }
    }
    const auto created = CollectionManager::CreateCollection(m_collections, chosen);
    CollectionManager::SaveToConfig(m_collections);
    m_activeCollectionIndex = static_cast<int>(m_collections.size()) - 1;
    ToastManager::Instance().Show("已新建曲单「" + created.name + "」· 点「入单」可收入当前曲目", ToastType::Success, 2.8f);
    RefreshFilterButtons();
    m_rebuild = true;
}

void SceneSelect::ToggleCurrentInCollection() {
    if (m_selected < 0 || m_selected >= static_cast<int>(m_charts.size())) return;
    const auto& c = m_charts[m_selected];
    if (m_collections.empty()) {
        CollectionManager::CreateCollection(m_collections, "精选曲单 1");
        m_activeCollectionIndex = 0;
    }
    int targetIdx = 0;
    if (m_collectionFilter >= 2 && m_collectionFilter - 2 < static_cast<int>(m_collections.size()))
        targetIdx = m_collectionFilter - 2;
    else if (m_activeCollectionIndex >= 0 && m_activeCollectionIndex < static_cast<int>(m_collections.size()))
        targetIdx = m_activeCollectionIndex;
    const std::string colId   = m_collections[static_cast<size_t>(targetIdx)].id;
    const std::string colName = m_collections[static_cast<size_t>(targetIdx)].name;
    CollectionManager::ToggleChartInCollection(m_collections, colId, c.id);
    CollectionManager::SaveToConfig(m_collections);
    const bool inCol = CollectionManager::ContainsChart(m_collections[static_cast<size_t>(targetIdx)], c.id);
    ToastManager::Instance().Show(
        inCol ? ("已加入曲单「" + colName + "」") : ("已从曲单「" + colName + "」移除"),
        inCol ? ToastType::Success : ToastType::Info, 2.4f);
    RefreshFilterButtons();
    m_rebuild = true;
    if (m_collectionFilter >= 2) Filter();
}

bool SceneSelect::IsSelectedMatchingDaily() const {
    if (!m_dailyActiveSpec.has_value() || m_selected < 0 || m_selected >= static_cast<int>(m_charts.size()))
        return false;
    const auto& c = m_charts[m_selected];
    const std::string& wantId = m_dailyResolvedChartId.empty() ? m_dailyActiveSpec->chartId : m_dailyResolvedChartId;
    if (c.id != wantId) return false;
    const int expectedDiff = ResolveMatchingDifficultyIndex(
        c, m_dailyActiveSpec->difficultyName, m_dailyActiveSpec->difficultyLevel);
    return m_difficulty == expectedDiff;
}

void SceneSelect::ActivateDailyChallenge() {
    if (m_charts.empty()) {
        ToastManager::Instance().Show("当前曲库暂无谱面，无法开启今日挑战", ToastType::Warning, 3.0f);
        return;
    }
    const auto todaySpec = ComputeOfflineDailyChallenge(GetCurrentDateUtc8());
    auto resolveChartIndex = [this](const DailyChallengeSpec& spec) -> int {
        for (int i = 0; i < static_cast<int>(m_charts.size()); ++i)
            if (m_charts[i].id == spec.chartId) return i;
        if (!spec.chartTitle.empty()) {
            const std::string want = Lower(spec.chartTitle);
            for (int i = 0; i < static_cast<int>(m_charts.size()); ++i)
                if (Lower(m_charts[i].title) == want) return i;
        }
        return 0;
    };
    const int chartIdx = resolveChartIndex(todaySpec);
    if (std::find(m_visible.begin(), m_visible.end(), chartIdx) == m_visible.end()) {
        if (m_search) m_search->SetText("");
        m_sourceFilter     = 0;
        m_collectionFilter = 0;
        Filter();
    }
    const int diffIdx = ResolveMatchingDifficultyIndex(
        m_charts[chartIdx], todaySpec.difficultyName, todaySpec.difficultyLevel);
    m_dailyActiveSpec      = todaySpec;
    m_dailyResolvedChartId = m_charts[chartIdx].id;
    m_dailyMyRank.reset();
    m_playAsDaily           = true;
    m_options.mode          = PlayMode::Standard;
    m_options.rate          = 1.0f;
    m_rightTab              = 0;
    m_showGlobalLeaderboard = false;
    Select(chartIdx, diffIdx);

    auto alive = m_alive;
    sakura::net::APIClient::GetInstance().FetchDailyChallengeAsync(
        todaySpec.dateUtc8, 10,
        [this, alive, todaySpec](sakura::net::DailyInfoResult res) {
            if (!*alive) return;
            DailyChallengeSpec spec = todaySpec;
            if (res.ok && !res.spec.dateUtc8.empty()) {
                spec = res.spec;
                m_dailyActiveSpec = spec;
                for (int i = 0; i < static_cast<int>(m_charts.size()); ++i) {
                    if (m_charts[i].id == spec.chartId) {
                        m_dailyResolvedChartId = m_charts[i].id;
                        if (m_playAsDaily && m_selected != i) {
                            if (std::find(m_visible.begin(), m_visible.end(), i) == m_visible.end()) {
                                if (m_search) m_search->SetText("");
                                m_sourceFilter     = 0;
                                m_collectionFilter = 0;
                                Filter();
                            }
                            Select(i, ResolveMatchingDifficultyIndex(m_charts[i], spec.difficultyName, spec.difficultyLevel));
                        }
                        break;
                    }
                }
            }
            if (res.ok && !res.offlineFallback) m_dailyMyRank = res.leaderboard.myRank;
            const std::string goalStr = !spec.goalText.empty()
                ? spec.goalText
                : ("目标分数 " + std::to_string(spec.targetScore));
            std::string rankStr = " · 离线轮换挑战";
            if (res.ok && !res.offlineFallback) {
                rankStr = res.leaderboard.myRank.has_value()
                    ? (" · 线上排名 #" + std::to_string(*res.leaderboard.myRank))
                    : " · 线上暂未上榜";
            }
            ToastManager::Instance().Show("今日课题 [" + spec.dateUtc8 + "]：" + goalStr + rankStr, ToastType::Info, 4.0f);
            RefreshStartButtonLabel();
            m_rebuild = true;
        });
}

void SceneSelect::BuildDetail() {
    m_rebuild = false;
    m_detailButtons.clear();
    RefreshStartButtonLabel();

    const bool showPracticeInputs = (m_selected >= 0 && m_rightTab == 2);
    if (m_startInput) {
        m_startInput->SetVisible(showPracticeInputs);
        if (!showPracticeInputs) m_startInput->SetFocused(false);
    }
    if (m_endInput) {
        m_endInput->SetVisible(showPracticeInputs);
        if (!showPracticeInputs) m_endInput->SetFocused(false);
    }

    if (m_selected < 0) return;

    const auto& c  = m_charts[m_selected];
    const auto& ds = m_layout.diffStrip;
    const auto& ts = m_layout.rightTabStrip;
    const auto& tc = m_layout.rightTabContent;

    // 1. Horizontal Difficulty Chip Selector (up to 5 chips across full diffStrip with PB grade badge)
    const int count = static_cast<int>(c.difficulties.size());
    const int pageCap = 5;
    const int first = (m_difficulty / pageCap) * pageCap;
    if (count > pageCap) {
        m_detailButtons.push_back(Button(SubRect(ds, 0.0f, 0.06f, 0.052f, 0.88f), "‹",
            [=, this] { Select(m_selected, (m_difficulty + count - 1) % count); }, false, 0.017f));
    }
    const float diffStartRx = (count > pageCap) ? 0.062f : 0.0f;
    const float diffSpanRw  = (count > pageCap) ? 0.876f : 1.0f;
    const int visDiffs      = std::max(1, std::min(count - first, pageCap));
    const float gapRx       = (visDiffs > 1) ? 0.012f : 0.0f;
    const float pillRw      = (diffSpanRw - static_cast<float>(visDiffs - 1) * gapRx) / static_cast<float>(visDiffs);
    for (int i = first; i < std::min(first + pageCap, count); ++i) {
        const int slot = i - first;
        std::string diffLabel = c.difficulties[i].name + " " + FormatDifficultyLevel(c.difficulties[i].level);
        if (static_cast<size_t>(i) < m_diffBestGrades.size() && m_diffBestGrades[static_cast<size_t>(i)].has_value()) {
            diffLabel += std::string(" · ") + GradeLabel(*m_diffBestGrades[static_cast<size_t>(i)]);
        }
        auto diffBtn = Button(
            SubRect(ds, diffStartRx + static_cast<float>(slot) * (pillRw + gapRx), 0.06f, std::max(0.05f, pillRw), 0.88f),
            diffLabel,
            [=, this] { Select(m_selected, i); },
            i == m_difficulty, visDiffs >= 5 ? 0.0135f : 0.0148f);
        if (i == m_difficulty) {
            VisualStyle::ApplyButton(diffBtn.get(), ButtonVariant::Accent);
        }
        m_detailButtons.push_back(std::move(diffBtn));
    }
    if (count > pageCap) {
        m_detailButtons.push_back(Button(SubRect(ds, 0.948f, 0.06f, 0.052f, 0.88f), "›",
            [=, this] { Select(m_selected, (m_difficulty + 1) % count); }, false, 0.017f));
    }

    // 2. Permanent 3-Tab Moonlit Glass Strip
    for (int t = 0; t < 3; ++t) {
        const float rx = static_cast<float>(t) * 0.338f;
        const float rw = (t == 1) ? 0.324f : 0.323f;
        m_detailButtons.push_back(Button(
            SubRect(ts, rx, 0.06f, rw, 0.88f),
            kRightTabLabels[t],
            [=, this] { SetRightTab(t); },
            m_rightTab == t, 0.0160f));
    }

    // 3. Active Tab Controls inside rightTabContent (keep Practice button centered on y=0.615f for smoke-test)
    if (m_rightTab == 0) {
        const float quickH  = tc.height * 0.108f;
        const float minQY   = tc.y + tc.height * 0.485f;
        const float maxQY   = std::max(minQY, tc.y + tc.height * 0.625f - quickH);
        const float quickY  = std::clamp(0.615f - quickH * 0.5f, minQY, maxQY);

        if (IsSelectedMatchingDaily()) {
            auto dToggle = Button(
                { tc.x, quickY, tc.width * 0.315f, quickH },
                m_playAsDaily ? "今日课题：开" : "今日课题：关",
                [=, this] { m_playAsDaily = !m_playAsDaily; SyncModFlags(true); RefreshStartButtonLabel(); m_rebuild = true; },
                m_playAsDaily, 0.0148f);
            if (m_playAsDaily) VisualStyle::ApplyButton(dToggle.get(), ButtonVariant::Accent);
            m_detailButtons.push_back(std::move(dToggle));
        } else {
            m_detailButtons.push_back(Button(
                { tc.x, quickY, tc.width * 0.315f, quickH },
                "排行天梯 ▸",
                [=, this] {
                    if (m_leaderboardViewMode == 0) m_leaderboardViewMode = 1;
                    SetRightTab(1);
                },
                false, 0.0148f));
        }

        m_detailButtons.push_back(Button(
            { tc.x + tc.width * 0.335f, quickY, tc.width * 0.330f, quickH },
            m_options.mode == PlayMode::Practice ? "区间练习中 ▸" : "区间练习 ▸",
            [=, this] {
                m_options.mode = PlayMode::Practice;
                RefreshStartButtonLabel();
                SetRightTab(2);
            },
            m_options.mode == PlayMode::Practice, 0.0148f));

        auto editBtn = Button(
            { tc.x + tc.width * 0.685f, quickY, tc.width * 0.315f, quickH },
            "在工房中编辑",
            [=, this] {
                PersistSelectContext(true);
                const auto& cur = m_charts[m_selected];
                m_manager.SwitchScene(
                    std::make_unique<SceneEditor>(m_manager, cur.folderPath, cur.difficulties[m_difficulty].chartFile),
                    TransitionType::SilkShutter, 0.38f);
            },
            false, 0.0148f);
        editBtn->SetIcon(IconId::EditPen, 0.42f);
        m_detailButtons.push_back(std::move(editBtn));
    } else if (m_rightTab == 1) {
        for (int s = 0; s < 3; ++s) {
            m_detailButtons.push_back(Button(
                SubRect(tc, static_cast<float>(s) * 0.255f, 0.010f, 0.240f, 0.105f),
                kLbScopeLabels[s],
                [=, this] {
                    m_leaderboardViewMode   = s;
                    m_showGlobalLeaderboard = (s > 0);
                    if (m_leaderboardScrollPanel) SetPanelScrollTarget(*m_leaderboardScrollPanel, 0.0f, true);
                    if (s > 0 && m_selected >= 0) {
                        m_globalEntries.clear();
                        m_globalMyRank.reset();
                        const auto& cur = m_charts[m_selected];
                        ApplyCachedLeaderboard(cur.id, cur.difficulties[m_difficulty].name);
                        FetchGlobalLeaderboard();
                    } else {
                        SyncLeaderboardScrollMetrics();
                    }
                    m_rebuild = true;
                },
                m_leaderboardViewMode == s, 0.0150f));
        }
        m_detailButtons.push_back(Button(
            SubRect(tc, 0.780f, 0.010f, 0.220f, 0.105f),
            "刷新榜单",
            [this] {
                if (m_leaderboardViewMode == 0) RefreshLocalReplays();
                else FetchGlobalLeaderboard();
            },
            false, 0.0150f));
    } else if (m_rightTab == 2) {
        for (int m = 0; m < 3; ++m) {
            m_detailButtons.push_back(Button(
                SubRect(tc, static_cast<float>(m) * 0.238f, 0.008f, 0.224f, 0.104f),
                kPlayModeLabels[m],
                [=, this] {
                    m_options.mode = static_cast<PlayMode>(m);
                    if (m == 0) m_options.rate = 1.0f;
                    RefreshStartButtonLabel();
                    m_rebuild = true;
                },
                static_cast<int>(m_options.mode) == m, 0.0155f));
        }

        if (m_options.mode == PlayMode::Standard && IsSelectedMatchingDaily()) {
            auto dailyOptBtn = Button(
                SubRect(tc, 0.728f, 0.008f, 0.272f, 0.104f),
                m_playAsDaily ? "课题挑战：开" : "课题挑战：关",
                [this] { m_playAsDaily = !m_playAsDaily; SyncModFlags(true); RefreshStartButtonLabel(); m_rebuild = true; },
                m_playAsDaily, 0.0148f);
            if (m_playAsDaily) VisualStyle::ApplyButton(dailyOptBtn.get(), ButtonVariant::Accent);
            m_detailButtons.push_back(std::move(dailyOptBtn));
        } else {
            m_detailButtons.push_back(Button(
                SubRect(tc, 0.728f, 0.008f, 0.272f, 0.104f),
                m_options.loop ? "区间循环：开" : "区间循环：关",
                [this] {
                    m_options.loop = !m_options.loop;
                    if (m_options.loop && m_options.mode == PlayMode::Standard) m_options.mode = PlayMode::Practice;
                    RefreshStartButtonLabel();
                    m_rebuild = true;
                },
                m_options.loop, 0.0148f));
        }

        // Playback speed − / + buttons (0.50x ~ 2.00x)
        m_detailButtons.push_back(Button(
            SubRect(tc, 0.0f, 0.132f, 0.085f, 0.105f),
            "−",
            [this] {
                if (m_options.mode == PlayMode::Standard) m_options.mode = PlayMode::Practice;
                m_options.rate = std::clamp(std::round((m_options.rate - 0.05f) * 20.0f) / 20.0f, 0.50f, 2.00f);
                RefreshStartButtonLabel();
                m_rebuild = true;
            },
            false, 0.019f));

        m_detailButtons.push_back(Button(
            SubRect(tc, 0.425f, 0.132f, 0.085f, 0.105f),
            "+",
            [this] {
                if (m_options.mode == PlayMode::Standard) m_options.mode = PlayMode::Practice;
                m_options.rate = std::clamp(std::round((m_options.rate + 0.05f) * 20.0f) / 20.0f, 0.50f, 2.00f);
                RefreshStartButtonLabel();
                m_rebuild = true;
            },
            false, 0.019f));

        // Ghost opponent mode selector
        m_detailButtons.push_back(Button(
            SubRect(tc, 0.530f, 0.132f, 0.470f, 0.105f),
            GhostModeLabel(m_options.ghostMode),
            [this] {
                const int next = (static_cast<int>(m_options.ghostMode) + 1) % 3;
                m_options.ghostMode = static_cast<GhostMode>(next);
                if (m_options.ghostMode == GhostMode::OnlineRival && m_selected >= 0 &&
                    m_globalEntries.empty() && !m_leaderboardLoading) {
                    const auto& cur = m_charts[m_selected];
                    ApplyCachedLeaderboard(cur.id, cur.difficulties[m_difficulty].name);
                    m_leaderboardPendingFetch = true;
                    m_leaderboardDebounce     = 0.18f;
                }
                m_rebuild = true;
            },
            m_options.ghostMode != GhostMode::Off, 0.0148f));

        // Full-song range reset pill
        m_detailButtons.push_back(Button(
            SubRect(tc, 0.748f, 0.504f, 0.252f, 0.102f),
            "全曲区间",
            [this] {
                if (m_startInput) m_startInput->SetText("0");
                if (m_endInput) m_endInput->SetText("0");
            },
            false, 0.0148f));
    }
}

void SceneSelect::FavoriteById(const std::string& chartId) {
    if (chartId.empty()) return;
    if (m_favorites.contains(chartId)) m_favorites.erase(chartId);
    else m_favorites.insert(chartId);
    Config::GetInstance().Set("library.favorites", std::vector<std::string>(m_favorites.begin(), m_favorites.end()));
    RefreshDockButtons();
    m_rebuild = true;
    Filter();
}

void SceneSelect::Favorite() {
    if (m_selected < 0 || m_selected >= static_cast<int>(m_charts.size())) return;
    FavoriteById(m_charts[m_selected].id);
}

void SceneSelect::Start(PlayMode mode) {
    if (m_selected < 0 || m_ghostDownloading) return;
    PersistSelectContext(true);
    auto options = m_options;
    options.mode = mode;
    options.ghostReplayFile.clear();
    options.ghostRivalName.clear();
    if (mode == PlayMode::Standard && m_playAsDaily && m_dailyActiveSpec.has_value() && IsSelectedMatchingDaily()) {
        options.isDailyChallenge = true;
        options.dailyDate        = m_dailyActiveSpec->dateUtc8;
    } else {
        options.isDailyChallenge = false;
        options.dailyDate.clear();
    }
    if (mode == PlayMode::Replay) {
        options.modFlags = 0u;
        options.modSeed  = 0u;
        const auto key = "library.replay_" + m_charts[m_selected].id + "_" + std::to_string(m_difficulty);
        options.replayFile = Config::GetInstance().Get<std::string>(key, "");
        if (options.replayFile.empty() && !m_localReplays.empty()) {
            options.replayFile = m_localReplays.front().path;
        }
        if (options.replayFile.empty()) {
            ToastManager::Instance().Show("这张谱面还没有回放，完成一次正式演奏后即可保存", ToastType::Info);
            return;
        }
    } else {
        const bool fixedLaneLaunch = options.isSeasonMatch || options.isDailyChallenge;
        options.modFlags = SafeSanitizeModFlags(m_options.modFlags, fixedLaneLaunch);
        if (HasMod(options.modFlags, ModFlags::Random)) {
            if (m_modSeedAutoRoll || m_options.modSeed == 0u) {
                m_options.modSeed = SafeEnsureNonZeroModSeed(0u, NextModEntropyHint(++m_modSeedRollCounter));
            } else {
                m_options.modSeed = SafeEnsureNonZeroModSeed(m_options.modSeed, NextModEntropyHint(++m_modSeedRollCounter));
            }
            options.modSeed = m_options.modSeed;
        } else {
            options.modSeed = 0u;
        }
    }
    if (mode == PlayMode::Practice) {
        try {
            size_t consumedA = 0;
            size_t consumedB = 0;
            const double a = std::stod(m_startInput->GetText(), &consumedA);
            const double b = std::stod(m_endInput->GetText(), &consumedB);
            if (consumedA != m_startInput->GetText().size() ||
                consumedB != m_endInput->GetText().size() ||
                !std::isfinite(a) || !std::isfinite(b) || a < 0.0 || b < 0.0 ||
                a * 1000.0 >= static_cast<double>(m_chartEnd) ||
                (b > 0.0 && (b <= a || b * 1000.0 > static_cast<double>(m_chartEnd) + 1000.0)))
                throw std::invalid_argument("range");
            options.startMs = static_cast<int>(a * 1000.0);
            options.endMs   = static_cast<int>(b * 1000.0);
        } catch (...) {
            ToastManager::Instance().Show("请输入有效练习区间：起点 < 终点，终点 0 表示曲终", ToastType::Warning);
            return;
        }
    } else {
        options.startMs = 0;
        options.endMs   = 0;
        options.loop    = false;
    }
    if (mode == PlayMode::Standard) {
        options.rate = 1.0f;
        const auto& c = m_charts[m_selected];
        const std::string pbKey  = "library.replay_" + c.id + "_" + std::to_string(m_difficulty);
        const std::string pbPath = Config::GetInstance().Get<std::string>(pbKey, "");
        const bool hasPB = ReplayFileExists(pbPath);
        if (options.ghostMode == GhostMode::PersonalBest) {
            if (hasPB) {
                options.ghostReplayFile = pbPath;
                options.ghostRivalName  = "PB 个人最佳";
            } else {
                options.ghostMode = GhostMode::Off;
                ToastManager::Instance().Show("暂无个人最佳回放，本次将以无幽灵模式开局", ToastType::Info, 2.5f);
            }
        } else if (options.ghostMode == GhostMode::OnlineRival) {
            if (!m_globalEntries.empty() && m_globalEntries[0].hasReplay && !m_globalEntries[0].scoreId.empty()) {
                const auto& top = m_globalEntries[0];
                const std::string onlinePath = Paths::User("replays/online_" + top.scoreId + ".skr");
                const std::string rivalName  = "#1 " + top.username;
                if (ReplayFileExists(onlinePath)) {
                    options.ghostReplayFile = onlinePath;
                    options.ghostRivalName  = rivalName;
                } else {
                    std::error_code dirEc;
                    std::filesystem::create_directories(sakura::utils::Utf8ToPath(onlinePath).parent_path(), dirEc);
                    m_ghostDownloading = true;
                    ToastManager::Instance().Show("正在同步 " + rivalName + " 的幽灵回放...", ToastType::Info, 2.0f);
                    auto alive               = m_alive;
                    const ChartInfo chartCopy = c;
                    const int diffIdx         = m_difficulty;
                    PlayOptions launchOpts    = options;
                    const std::string fallbackPb = hasPB ? pbPath : std::string{};
                    sakura::net::APIClient::GetInstance().DownloadReplayAsync(
                        top.scoreId, onlinePath,
                        [this, alive, chartCopy, diffIdx, launchOpts, rivalName, fallbackPb](bool ok, std::string localPath) mutable {
                            if (!*alive) return;
                            m_ghostDownloading = false;
                            if (ok && ReplayFileExists(localPath)) {
                                launchOpts.ghostMode       = GhostMode::OnlineRival;
                                launchOpts.ghostReplayFile = localPath;
                                launchOpts.ghostRivalName  = rivalName;
                            } else if (!fallbackPb.empty()) {
                                launchOpts.ghostMode       = GhostMode::PersonalBest;
                                launchOpts.ghostReplayFile = fallbackPb;
                                launchOpts.ghostRivalName  = "PB 个人最佳";
                                ToastManager::Instance().Show("线上幽灵下载失败，已回退至个人最佳 PB", ToastType::Info, 2.5f);
                            } else {
                                launchOpts.ghostMode = GhostMode::Off;
                                launchOpts.ghostReplayFile.clear();
                                launchOpts.ghostRivalName.clear();
                                ToastManager::Instance().Show("线上幽灵暂不可用，本次将以无幽灵模式开局", ToastType::Info, 2.5f);
                            }
                            m_manager.SwitchScene(
                                std::make_unique<SceneGame>(m_manager, chartCopy, diffIdx, launchOpts),
                                TransitionType::SakuraSweep, 0.42f);
                        });
                    return;
                }
            } else if (hasPB) {
                options.ghostMode       = GhostMode::PersonalBest;
                options.ghostReplayFile = pbPath;
                options.ghostRivalName  = "PB 个人最佳";
                ToastManager::Instance().Show("暂无线上对手回放，已回退至个人最佳 PB", ToastType::Info, 2.5f);
            } else {
                options.ghostMode = GhostMode::Off;
                ToastManager::Instance().Show("暂无可用幽灵回放，本次将以无幽灵模式开局", ToastType::Info, 2.5f);
            }
        }
    } else {
        options.ghostMode = GhostMode::Off;
    }
    m_manager.SwitchScene(
        std::make_unique<SceneGame>(m_manager, m_charts[m_selected], m_difficulty, options),
        TransitionType::SakuraSweep, 0.42f);
}
void SceneSelect::ImportFolder() {
    static const SDL_DialogFileFilter kFilters[] = {
        { "谱面包 (.sakura / Phira .pez / osu! .osz / .sm)", "sakura;pez;osz;sm;osu;zip" }
    };
    auto* context = new std::shared_ptr<DialogState>(m_dialog);
    SDL_ShowOpenFileDialog([](void* raw, const char* const* files, int) {
        std::unique_ptr<std::shared_ptr<DialogState>> state(static_cast<std::shared_ptr<DialogState>*>(raw));
        std::string joined;
        if (files) {
            for (int i = 0; files[i] != nullptr; ++i) {
                if (!joined.empty()) joined.push_back('\n');
                joined += files[i];
            }
        }
        std::lock_guard lock((*state)->mutex);
        (*state)->path  = std::move(joined);
        (*state)->ready = true;
    }, context, SDL_GetKeyboardFocus(), kFilters, 1, nullptr, true);
}
void SceneSelect::AcceptImport(const std::string& path) {
    const auto rawPaths = SplitPackedImportPaths(path);
    if (rawPaths.empty()) return;

    std::vector<std::filesystem::path> srcPaths;
    srcPaths.reserve(rawPaths.size());
    for (const auto& raw : rawPaths) {
        std::filesystem::path resolved = ResolveInputPath(raw);
        if (!resolved.empty()) {
            (void)PathExtLower(resolved);
            srcPaths.push_back(std::move(resolved));
        }
    }
    if (srcPaths.empty()) return;

    const std::filesystem::path destChartsRoot = sakura::utils::Utf8ToPath(Paths::User("charts"));
    std::error_code mkEc;
    std::filesystem::create_directories(destChartsRoot, mkEc);

    const auto batchRes = sakura::game::ChartConverter::ImportExternalBatch(
        srcPaths, destChartsRoot, sakura::game::DuplicatePolicy::OverwriteIfNewer);

    if (batchRes.importedCharts > 0) {
        if (m_sourceFilter == 1) m_sourceFilter = 0;
        Scan();
        for (const auto& item : batchRes.items) {
            if (item.ok && !item.chartInfo.id.empty()) {
                if (!SelectChart(item.chartInfo.id, 0)) {
                    if (m_search) m_search->SetText("");
                    m_sourceFilter     = 0;
                    m_collectionFilter = 0;
                    Filter();
                    SelectChart(item.chartInfo.id, 0);
                }
                break;
            }
        }
        std::string summary = "导入完成：" + std::to_string(batchRes.importedCharts) + " 张谱面 · "
                            + std::to_string(batchRes.convertedDifficulties) + " 难度 · 自动封面 "
                            + std::to_string(batchRes.generatedCovers) + " · 跳过 "
                            + std::to_string(batchRes.skippedDuplicates);
        if (batchRes.failedCount > 0)
            summary += " · 失败 " + std::to_string(batchRes.failedCount);
        ToastManager::Instance().Show(
            summary,
            batchRes.failedCount > 0 ? ToastType::Warning : ToastType::Success,
            4.5f);
        return;
    }

    if (batchRes.skippedDuplicates > 0 && batchRes.failedCount == 0) {
        ToastManager::Instance().Show(
            "导入完成：0 张谱面 · 0 难度 · 自动封面 0 · 跳过 " + std::to_string(batchRes.skippedDuplicates),
            ToastType::Info,
            4.0f);
        return;
    }

    std::string firstErr;
    for (const auto& item : batchRes.items) {
        if (!item.ok && !item.error.empty()) {
            firstErr = item.error;
            break;
        }
    }
    if (batchRes.totalSources <= 1 && batchRes.skippedDuplicates == 0 && !firstErr.empty()) {
        ToastManager::Instance().Show(firstErr, ToastType::Error, 5.0f);
    } else {
        std::string failMsg = "导入失败：0 张谱面 · 0 难度 · 自动封面 0 · 跳过 "
                            + std::to_string(batchRes.skippedDuplicates)
                            + " · 失败 " + std::to_string(batchRes.failedCount);
        if (!firstErr.empty()) failMsg += " (" + firstErr + ")";
        ToastManager::Instance().Show(failMsg, ToastType::Error, 5.0f);
    }
}
void SceneSelect::Back() {
    PersistSelectContext(true);
    m_manager.SwitchScene(std::make_unique<SceneMenu>(m_manager), TransitionType::SilkShutter, 0.36f);
}

void SceneSelect::OnExit() {
    g_selectDropBatches.erase(this);
    PersistSelectContext(true);
    *m_alive = false;
    if (m_petalEmitter >= 0) m_particles.StopEmitter(m_petalEmitter);
    m_particles.Clear();
    m_bgCover.UnloadImage();
    ResourceManager::GetInstance().UnloadTexture(m_cover);
    m_cover = INVALID_HANDLE;
    CoverCache::GetInstance().Shutdown();
    sakura::audio::AudioManager::GetInstance().StopMusic();
    if (m_search) m_search->SetFocused(false);
    if (m_startInput) m_startInput->SetFocused(false);
    if (m_endInput) m_endInput->SetFocused(false);
    m_modDrawerOpen = false;
    m_modDrawerButtons.clear();
    m_apAutoRetryToggle.reset();
    m_songScrollPanel.reset();
    m_leaderboardScrollPanel.reset();
    m_replayScrollPanel.reset();
    m_buttons.clear();
    m_detailButtons.clear();
    m_dockButtons.clear();
    m_modsButton.reset();
    m_startButton.reset();
    m_profileModal.reset();
    m_topBar.reset();
    Config::GetInstance().Save();
}

void SceneSelect::OnUpdate(float dt) {
    m_time += dt;
    m_marqueeTimer += dt;
    if (m_topBar) m_topBar->Update(dt);
    if (m_profileModal) m_profileModal->Update(dt);

    const bool reducedMotion = Config::GetInstance().Get<bool>("graphics.reduced_motion", false);
    if (m_songScrollPanel) {
        m_songScrollPanel->SetReducedMotion(reducedMotion);
        m_songScrollPanel->Update(dt);
        m_scrollPos = m_songScrollPanel->GetScrollOffset() / kSongRowStep;
        m_scroll    = static_cast<int>(std::floor(m_scrollPos));
    }
    if (m_rightTab == 1 && m_leaderboardScrollPanel) {
        m_leaderboardScrollPanel->SetReducedMotion(reducedMotion);
        m_leaderboardScrollPanel->Update(dt);
    }
    if (m_rightTab == 2 && m_replayScrollPanel) {
        m_replayScrollPanel->SetReducedMotion(reducedMotion);
        m_replayScrollPanel->Update(dt);
    }

    if (m_rouletteActive && !m_visible.empty()) {
        m_rouletteTimer += dt;
        const float progress = std::clamp(m_rouletteTimer / 0.55f, 0.0f, 1.0f);
        const float interval = 0.032f + 0.110f * progress * progress;
        m_rouletteStepAccum += dt;
        while (m_rouletteStepAccum >= interval && progress < 1.0f) {
            m_rouletteStepAccum -= interval;
            const auto it = std::find(m_visible.begin(), m_visible.end(), m_selected);
            const int nextRow = (it == m_visible.end())
                ? 0
                : ((static_cast<int>(it - m_visible.begin()) + 1) % static_cast<int>(m_visible.size()));
            Select(m_visible[nextRow]);
            sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::RouletteTick);
        }
        if (progress >= 1.0f) {
            m_rouletteActive = false;
            if (m_rouletteFinalChart >= 0) Select(m_rouletteFinalChart);
            sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
        }
    }

    if (m_leaderboardPendingFetch) {
        m_leaderboardDebounce -= dt;
        if (m_leaderboardDebounce <= 0.0f) {
            m_leaderboardDebounce     = 0.0f;
            m_leaderboardPendingFetch = false;
            if (m_selected >= 0 && ((m_rightTab == 1 && m_leaderboardViewMode > 0) ||
                                    m_options.ghostMode == GhostMode::OnlineRival)) {
                FetchGlobalLeaderboard();
            }
        }
    }

    if (m_rebuild) BuildDetail();

    std::string imported;
    {
        std::lock_guard lock(m_dialog->mutex);
        if (m_dialog->ready) {
            imported        = std::move(m_dialog->path);
            m_dialog->ready = false;
        }
    }
    if (!imported.empty()) AcceptImport(imported);

    if (auto dropIt = g_selectDropBatches.find(this);
        dropIt != g_selectDropBatches.end() && !dropIt->second.active && !dropIt->second.paths.empty()) {
        std::string packed;
        for (const auto& p : dropIt->second.paths) {
            if (!packed.empty()) packed.push_back('\n');
            packed += p;
        }
        dropIt->second.paths.clear();
        AcceptImport(packed);
    }

    if (m_search) m_search->Update(dt);
    if (m_startInput && m_rightTab == 2) m_startInput->Update(dt);
    if (m_endInput && m_rightTab == 2) m_endInput->Update(dt);
    m_bgCover.Update(dt);
    m_particles.Update(dt);
    for (auto& b : m_buttons) b->Update(dt);
    for (auto& b : m_detailButtons) b->Update(dt);
    for (auto& b : m_dockButtons) b->Update(dt);
    if (m_modsButton) m_modsButton->Update(dt);
    if (m_startButton) m_startButton->Update(dt);
    if (m_modDrawerOpen) {
        for (auto& b : m_modDrawerButtons) b->Update(dt);
        if (m_apAutoRetryToggle) {
            m_apAutoRetryToggle->SetOn(Config::GetInstance().Get<bool>(ConfigKeys::kHudApAutoRetry, false), false);
            m_apAutoRetryToggle->Update(dt);
        }
    }

    auto& audio = sakura::audio::AudioManager::GetInstance();
    if (m_selected >= 0) {
        m_previewTimer += dt;
        if (!m_previewPlaying && m_previewTimer > 0.40f) {
            const auto& c = m_charts[m_selected];
            audio.SetPlaybackSpeed(1.0f);
            m_previewPlaying = true;
            const double totalDurSec = std::max(5.0, static_cast<double>(m_chartEnd) / 1000.0);
            const double startSec = (c.previewTime > 0)
                ? (static_cast<double>(c.previewTime) / 1000.0)
                : (totalDurSec * 0.25);
            const double loopEndSec = startSec + 22.0;
            if (!audio.CrossfadeMusic(c.folderPath + "/" + c.musicFile, startSec, startSec, loopEndSec, 280))
                ToastManager::Instance().Show("音乐预览不可用，请检查音频文件", ToastType::Warning);
        }
    }
}

void SceneSelect::OnRender(Renderer& r) {
    const int sw = std::max(1, r.GetScreenWidth());
    const int sh = std::max(1, r.GetScreenHeight());
    if (sw != m_layoutW || sh != m_layoutH) {
        ApplyLayout(sw, sh);
        if (m_rebuild) BuildDetail();
    }

    SDL_Renderer* const sdlRenderer = r.GetSDLRenderer();
    CoverCache::GetInstance().PumpUploads(sdlRenderer, 2);

    VisualStyle::DrawSceneBackground(r);
    if (m_bgCover.HasImage()) {
        m_bgCover.Render(r);
        VisualStyle::DrawSakuraLandscape(r, m_time, 0.28f);
    } else {
        VisualStyle::DrawSakuraLandscape(r, m_time, 0.72f);
    }
    r.DrawGradientRect({ 0.0f, 0.0f, 1.0f, 1.0f },
                       { 8, 12, 26, 130 }, { 12, 16, 34, 100 },
                       { 8, 12, 26, 178 }, { 10, 14, 30, 158 });

    const float invAspect = static_cast<float>(sh) / static_cast<float>(sw);
    const auto [mx, my]   = Input::GetMousePosition();

    // ── 1. Compact 2-Row Left Filter Header (sourceRow + searchRow) ──────────
    VisualStyle::DrawGlassCard(r, ToNorm(m_layout.filterBar),
                               { 22, 28, 52, 212 }, { 14, 18, 36, 228 },
                               { 250, 216, 157, 145 }, { 156, 166, 208, 52 }, 0.012f, 0.38f);
    if (m_search) m_search->Render(r);

    // ── 2. Spacious Song List Panel (ScrollPanel-backed, >= 0.78f height) ────
    const NormRect slPanel = ToNorm(m_layout.songListPanel);
    VisualStyle::DrawGlassCard(r, slPanel,
                               { 18, 24, 46, 202 }, { 12, 16, 32, 220 },
                               { 246, 178, 206, 118 }, { 138, 148, 194, 46 }, 0.015f, 0.44f);
    VisualStyle::DrawGildedDivider(r, slPanel.x + 0.016f, slPanel.x + slPanel.width - 0.016f,
                                   slPanel.y + slPanel.height * 0.050f, 0.48f);

    const NormRect songVp = SongListViewport();
    if (m_songScrollPanel && !m_visible.empty()) {
        const float scrollOff = m_songScrollPanel->GetScrollOffset();
        const float contentH  = static_cast<float>(m_visible.size()) * kSongRowStep - kSongRowGap + 0.008f;
        const bool hasSb      = (contentH > songVp.height + 1e-4f);
        const float availW    = std::max(0.08f, songVp.width - (hasSb ? 0.020f : 0.004f));

        BeginPanelClipped(*m_songScrollPanel, r, songVp);
        const int firstVis = std::max(0, static_cast<int>(std::floor(scrollOff / kSongRowStep)) - 1);
        for (int row = firstVis; row < static_cast<int>(m_visible.size()); ++row) {
            const float y = songVp.y + static_cast<float>(row) * kSongRowStep - scrollOff;
            if (y > songVp.y + songVp.height + 0.002f) break;
            if (y + kSongRowHeight < songVp.y - 0.002f) continue;

            const int chartIdx = m_visible[row];
            const auto& c      = m_charts[chartIdx];
            const bool selected = (chartIdx == m_selected);
            const bool hovered  = IsInsidePanelViewport(*m_songScrollPanel, mx, my, songVp)
                && mx >= songVp.x && mx <= songVp.x + availW
                && my >= y && my <= y + kSongRowHeight;
            const float indent = selected ? 0.008f : (hovered ? 0.004f : 0.0f);
            const NormRect cardRect{ songVp.x + indent, y, std::max(0.05f, availW - indent), kSongRowHeight };

            if (selected) {
                VisualStyle::DrawGlassCard(r, cardRect,
                                           { 88, 54, 94, 240 }, { 46, 34, 70, 246 },
                                           { 250, 216, 157, 232 }, { 246, 178, 206, 148 }, 0.011f, 0.54f);
                r.DrawRoundedGradientRect({ cardRect.x + 0.0045f, y + 0.012f, 0.0040f, kSongRowHeight - 0.024f },
                                          0.0020f, gold, pink, gold, pink, 6, true);
            } else {
                VisualStyle::DrawGlassCard(r, cardRect,
                                           hovered ? Color{ 38, 46, 78, 226 } : Color{ 22, 28, 52, 208 },
                                           hovered ? Color{ 24, 30, 56, 234 } : Color{ 14, 18, 36, 222 },
                                           hovered ? Color{ 246, 178, 206, 144 } : Color{ 166, 176, 214, 70 },
                                           { 112, 122, 168, 38 }, 0.010f, 0.30f);
            }

            // Left cover thumbnail + selected Play indicator
            const float maxThumbH = kSongRowHeight * 0.74f;
            const float thumbW    = std::min(cardRect.width * 0.14f, maxThumbH * invAspect);
            const float thumbH    = std::min(maxThumbH, thumbW / std::max(0.05f, invAspect));
            const NormRect thumbRect{ cardRect.x + 0.013f, y + (kSongRowHeight - thumbH) * 0.5f, thumbW, thumbH };
            SDL_Texture* asyncThumb = nullptr;
            if (!c.coverFile.empty() && sdlRenderer != nullptr) {
                asyncThumb = CoverCache::GetInstance().GetOrRequestThumbnail(
                    sdlRenderer, c.folderPath + "/" + c.coverFile, 256);
            }
            if (asyncThumb != nullptr) {
                r.Flush();
                const SDL_FRect dstPx = thumbRect.ToPixel(sw, sh);
                SDL_SetTextureColorMod(asyncThumb, 255, 255, 255);
                SDL_SetTextureAlphaMod(asyncThumb, 255);
                SDL_RenderTexture(sdlRenderer, asyncThumb, nullptr, &dstPx);
                if (selected) {
                    r.DrawFilledRect(thumbRect, { 12, 14, 28, 76 });
                    UIIcon::Draw(r, IconId::Play, thumbRect, gold, 0.44f);
                    r.DrawRoundedRectOutlineGradient(thumbRect, 0.006f, gold, pink, 0.0015f, 6);
                } else {
                    r.DrawRoundedRectOutlineGradient(
                        thumbRect, 0.006f,
                        hovered ? Color{ 246, 178, 206, 176 } : Color{ 182, 192, 228, 96 },
                        { 118, 128, 174, 58 }, 0.0012f, 6);
                }
            } else if (selected && m_cover != INVALID_HANDLE) {
                r.DrawSprite(m_cover, thumbRect, 0.0f, Color::White, 1.0f);
                r.DrawFilledRect(thumbRect, { 12, 14, 28, 76 });
                UIIcon::Draw(r, IconId::Play, thumbRect, gold, 0.44f);
                r.DrawRoundedRectOutlineGradient(thumbRect, 0.006f, gold, pink, 0.0015f, 6);
            } else {
                r.DrawRoundedGradientRect(thumbRect, 0.007f,
                                          selected ? Color{ 98, 58, 86, 238 } : Color{ 32, 38, 66, 220 },
                                          { 24, 30, 54, 220 }, { 18, 22, 42, 230 }, { 48, 38, 68, 225 }, 6, true);
                UIIcon::Draw(r, selected ? IconId::Play : IconId::MusicNote,
                             thumbRect, selected ? gold : dim, 0.48f);
            }

            // Right-edge clickable StarFilled / StarOutline favorite toggle
            const bool fav           = m_favorites.contains(c.id);
            const NormRect starRect  = SongCardStarRect(cardRect);
            const bool starHover     = hovered && HitNormRect(starRect, mx, my);
            UIIcon::Draw(r, fav ? IconId::StarFilled : IconId::StarOutline,
                         starRect, starHover ? gold : (fav ? pink : dim), 0.82f);

            // Right difficulty level badge & clear lamp plaque (to the left of starRect)
            int dispDiffIdx = static_cast<int>(c.difficulties.size()) - 1;
            if (selected) {
                dispDiffIdx = std::clamp(m_difficulty, 0, static_cast<int>(c.difficulties.size()) - 1);
            } else if (m_selected >= 0 && m_selected < static_cast<int>(m_charts.size())) {
                const auto& curChart = m_charts[m_selected];
                const int curDiffIdx = std::clamp(m_difficulty, 0, static_cast<int>(curChart.difficulties.size()) - 1);
                dispDiffIdx = ResolveMatchingDifficultyIndex(
                    c, curChart.difficulties[curDiffIdx].name, curChart.difficulties[curDiffIdx].level);
            }
            const auto& cardDiff = c.difficulties[dispDiffIdx];
            const float rightEdge = starRect.x - 0.007f;
            const float badgeW    = std::min(0.108f, cardRect.width * 0.27f);
            VisualStyle::DrawBadgePill(
                r, { rightEdge - badgeW, y + 0.011f, badgeW, 0.026f },
                cardDiff.name + " " + FormatDifficultyLevel(cardDiff.level), m_font, 0.0124f,
                selected ? Color{ 108, 66, 102, 228 } : Color{ 36, 44, 74, 200 },
                selected ? gold : Color{ 174, 184, 218, 98 }, selected ? gold : pink);

            const auto lampIt     = m_chartLamps.find(c.id);
            const SelectLamp lamp = (lampIt != m_chartLamps.end()) ? lampIt->second : SelectLamp::Unplayed;
            if (lamp != SelectLamp::Unplayed) {
                const char* lampTxt = (lamp == SelectLamp::AllPerfect ? "AP"
                                     : (lamp == SelectLamp::FullCombo ? "FC" : "CLR"));
                const IconId lampIcon = (lamp == SelectLamp::AllPerfect ? IconId::Sparkle
                                       : (lamp == SelectLamp::FullCombo ? IconId::StarFilled : IconId::OnlineDot));
                const Color lampCol = (lamp == SelectLamp::AllPerfect ? cyan
                                     : (lamp == SelectLamp::FullCombo ? gold : mint));
                VisualStyle::DrawBadgePill(
                    r, { rightEdge - 0.058f, y + 0.049f, 0.058f, 0.024f },
                    lampTxt, m_font, 0.0118f, { 28, 34, 58, 220 }, lampCol, lampCol, lampIcon);
            } else {
                const std::string srcTag = m_officialChartIds.contains(c.id) ? "官方" : "社区";
                r.DrawText(m_font, srcTag + " · " + std::to_string(c.difficulties.size()) + "谱",
                           rightEdge, y + 0.052f, 0.0132f, dim, TextAlign::Right);
            }

            // Title (DrawTextMarquee when selected, DrawTextEllipsis otherwise) + Artist/BPM subtitle
            const float textX    = thumbRect.x + thumbRect.width + 0.010f;
            const float textMaxW = std::max(0.04f, (rightEdge - badgeW - 0.010f) - textX);
            if (selected) {
                VisualStyle::DrawTextMarquee(r, m_font, c.title,
                                             { textX, y + 0.009f, textMaxW, 0.032f },
                                             0.0225f, white, m_marqueeTimer, true);
            } else {
                VisualStyle::DrawTextEllipsis(r, m_font, c.title,
                                              textX, y + 0.012f, 0.0220f, textMaxW, white);
            }
            VisualStyle::DrawTextEllipsis(r, m_font, c.artist + "  ·  " + Number(c.bpm, 0) + " BPM",
                                          textX, y + 0.050f, 0.0145f, textMaxW, selected ? pink : dim);
        }
        EndPanelClipped(*m_songScrollPanel, r);
        DrawPanelScrollbar(*m_songScrollPanel, r);
    } else if (m_visible.empty()) {
        const NormRect emptyCard = SubNorm(songVp, 0.06f, 0.30f, 0.88f, 0.28f);
        VisualStyle::DrawGlassCard(r, emptyCard,
                                   { 26, 32, 58, 210 }, { 16, 20, 40, 224 },
                                   { 250, 216, 157, 120 }, { 140, 150, 192, 48 }, 0.014f, 0.38f);
        r.DrawText(m_font, "没有匹配的曲目",
                   emptyCard.x + emptyCard.width * 0.5f, emptyCard.y + emptyCard.height * 0.26f,
                   0.025f, white, TextAlign::Center);
        r.DrawText(m_font, "切换来源标签、清空搜索，或使用下方「导入」添加新谱面",
                   emptyCard.x + emptyCard.width * 0.5f, emptyCard.y + emptyCard.height * 0.60f,
                   0.0150f, dim, TextAlign::Center);
    }

    const NormRect slFooter = SubRect(m_layout.songListPanel, 0.022f, 0.956f, 0.956f, 0.036f);
    VisualStyle::DrawTextEllipsis(
        r, m_font,
        std::to_string(m_visible.size()) + " 首匹配  ·  ↑↓选曲  ←→难度  Tab切页  F4模组  Enter演奏",
        slFooter.x, slFooter.y + 0.002f, 0.0136f, slFooter.width, dim);

    // ── 3. 3-Tab Moonlit Glass Right Panel ───────────────────────────────────
    VisualStyle::DrawGlassCard(r, ToNorm(m_layout.rightPanel),
                               { 24, 30, 56, 216 }, { 14, 18, 36, 232 },
                               { 250, 216, 157, 170 }, { 168, 158, 214, 68 }, 0.018f, 0.54f);

    if (m_selected >= 0 && m_selected < static_cast<int>(m_charts.size())) {
        const auto& c        = m_charts[m_selected];
        const auto& diffInfo = c.difficulties[m_difficulty];
        const auto& sb       = m_layout.songBanner;
        const auto& ts       = m_layout.rightTabStrip;
        const auto& tc       = m_layout.rightTabContent;
        const NormRect sbNorm = ToNorm(sb);

        // Top permanent Song Banner
        const auto activeCover = (m_cover != INVALID_HANDLE) ? m_cover : VisualStyle::GetDefaultCoverTexture();
        PushRendererClip(r, sbNorm);
        r.DrawRoundedGradientRect(sbNorm, 0.013f,
                                  { 36, 28, 58, 226 }, { 22, 28, 52, 220 },
                                  { 18, 22, 42, 236 }, { 28, 24, 48, 232 }, 10, true);
        if (activeCover != INVALID_HANDLE) {
            r.DrawSpriteEx(activeCover, { 0.0f, 0.20f, 1.0f, 0.60f }, sbNorm, 0.0f, Color::White, 0.30f);
        }
        r.DrawGradientRect(sbNorm,
                           { 12, 16, 32, 182 }, { 16, 20, 40, 218 },
                           { 10, 14, 28, 226 }, { 14, 18, 36, 236 });

        const float coverH = sb.height * 0.80f;
        const float coverW = std::min(sb.width * 0.28f, coverH * invAspect);
        const NormRect coverRect{ sb.x + sb.width * 0.026f, sb.y + (sb.height - coverH) * 0.5f, coverW, coverH };
        const float discCX = coverRect.x + coverRect.width * 0.56f;
        const float discCY = coverRect.y + coverRect.height * 0.50f;
        const float pulse  = m_previewPlaying ? (0.5f + 0.5f * std::sin(m_time * 3.6f)) : 0.0f;
        r.DrawSoftShadow(coverRect, 0.010f, 0.014f + 0.004f * pulse,
                         { 246, 178, 206, static_cast<uint8_t>(52 + 56 * pulse) }, 0.0f, 10);
        if (m_previewPlaying) {
            sakura::audio::AudioVisualizer::GetInstance().RenderCircle(
                r, discCX, discCY, coverH * 0.48f, { 246, 178, 206, 185 }, 0.72f);
        }
        r.DrawSoftShadow(coverRect, 0.010f, 0.011f, { 4, 6, 14, 178 }, 0.004f, 8);
        if (activeCover != INVALID_HANDLE) {
            r.DrawSprite(activeCover, coverRect, 0.0f, Color::White, 1.0f);
        } else {
            r.DrawRoundedGradientRect(coverRect, 0.010f,
                                      { 108, 64, 86, 255 }, { 42, 55, 81, 255 },
                                      { 26, 34, 54, 255 }, { 64, 48, 77, 255 }, 8, true);
            r.DrawText(m_font, "樱", coverRect.x + coverRect.width * 0.5f, coverRect.y + coverRect.height * 0.22f,
                       coverH * 0.46f, pink, TextAlign::Center);
        }
        r.DrawRoundedRectOutlineGradient(coverRect, 0.008f,
                                         { 250, 216, 157, static_cast<uint8_t>(195 + 55 * pulse) },
                                         { 246, 178, 206, static_cast<uint8_t>(115 + 75 * pulse) },
                                         0.0018f + 0.0006f * pulse, 8);

        // 3-Tier Stage Banner Hierarchy: Tier 1 Marquee Title, Tier 2 Artist & Charter, Tier 3 Telemetry Capsules
        const float metaX = coverRect.x + coverRect.width + sb.width * 0.032f;
        const float metaW = std::max(0.05f, (sb.x + sb.width * 0.972f) - metaX);
        VisualStyle::DrawTextMarquee(r, m_font, c.title,
                                     { metaX, sb.y + sb.height * 0.09f, metaW, sb.height * 0.26f },
                                     std::min(0.0285f, sb.height * 0.19f), white, m_marqueeTimer, true);

        const std::string charterName = c.charter.empty() ? std::string("Sakura Studio") : c.charter;
        VisualStyle::DrawTextEllipsis(r, m_font, c.artist + "  ·  谱师 " + charterName,
                                      metaX, sb.y + sb.height * 0.41f,
                                      std::min(0.0172f, sb.height * 0.125f), metaW, pink);

        const std::string bannerBpm = (m_maxBpm - m_minBpm > 0.5f)
            ? (Number(m_minBpm, 0) + "~" + Number(m_maxBpm, 0) + " BPM")
            : (Number(c.bpm, 0) + " BPM");
        const bool showDailyPill = (IsSelectedMatchingDaily() && m_dailyActiveSpec.has_value());
        const int pillCount  = showDailyPill ? 4 : 3;
        const float pillGap  = 0.006f;
        const float pillW    = std::max(0.035f, (metaW - static_cast<float>(pillCount - 1) * pillGap) / static_cast<float>(pillCount));
        const float pillY    = sb.y + sb.height * 0.67f;
        const float pillH    = sb.height * 0.20f;

        VisualStyle::DrawBadgePill(r, { metaX, pillY, pillW, pillH },
                                   bannerBpm, m_font, 0.0124f,
                                   { 30, 36, 62, 224 }, gold, gold);
        VisualStyle::DrawBadgePill(r, { metaX + (pillW + pillGap), pillY, pillW, pillH },
                                   "时长 " + Duration(m_chartEnd), m_font, 0.0124f,
                                   { 26, 36, 60, 224 }, cyan, white);
        VisualStyle::DrawBadgePill(r, { metaX + 2.0f * (pillW + pillGap), pillY, pillW, pillH },
                                   "物量 " + std::to_string(m_noteCount), m_font, 0.0124f,
                                   { 40, 30, 62, 224 }, pink, white);
        if (showDailyPill) {
            VisualStyle::DrawBadgePill(r, { metaX + 3.0f * (pillW + pillGap), pillY, pillW, pillH },
                                       "今日课题", m_font, 0.0120f,
                                       { 68, 48, 34, 232 }, gold, gold, IconId::Sparkle);
        }
        PopRendererClip(r);
        r.DrawRoundedRectOutlineGradient(sbNorm, 0.013f, { 250, 216, 157, 145 }, { 164, 174, 214, 56 }, 0.0014f, 10);

        // Active tab luminous indicator underline
        {
            const float tabRx = static_cast<float>(m_rightTab) * 0.338f;
            const float tabRw = (m_rightTab == 1) ? 0.324f : 0.323f;
            const NormRect ind = SubRect(ts, tabRx + 0.03f, 0.88f, tabRw - 0.06f, 0.08f);
            r.DrawRoundedGradientRect(ind, 0.002f, gold, pink, gold, pink, 4, true);
        }

        // Helper to draw Dual-Zone NPS curve inside any target NormRect
        auto drawNpsCurve = [&](const NormRect& box, bool showPracticeOverlay) {
            r.DrawRoundedRect(box, 0.008f, { 15, 19, 36, 208 }, true, 8);
            r.DrawRoundedRectOutlineGradient(box, 0.008f, { 250, 216, 157, 100 }, { 140, 150, 196, 44 }, 0.0011f, 8);
            r.DrawText(m_font, "NPS 密度  ·  键(金) / 鼠(粉)", box.x + 0.010f, box.y + 0.005f, 0.0125f, dim);
            r.DrawText(m_font,
                       "Avg " + Number(m_npsProfile.avgTotalNps, 1) + "  ·  Peak " + Number(m_npsProfile.peakTotalNps, 1) + " NPS",
                       box.x + box.width - 0.010f, box.y + 0.005f, 0.0125f, gold, TextAlign::Right);
            const float plotX   = box.x + 0.009f;
            const float plotW   = std::max(0.02f, box.width - 0.018f);
            const float plotBot = box.y + box.height - 0.007f;
            const float plotH   = std::max(0.015f, box.height - 0.028f);
            r.DrawLine(plotX, plotBot - plotH * 0.5f, plotX + plotW, plotBot - plotH * 0.5f, { 160, 170, 210, 36 }, 0.0010f);
            if (!m_npsProfile.keyboardNps.empty() && m_npsProfile.peakTotalNps > 0.01f) {
                const int nB     = static_cast<int>(m_npsProfile.keyboardNps.size());
                const float peak = std::max(1.0f, m_npsProfile.peakTotalNps);
                for (int bi = 0; bi + 1 < nB; ++bi) {
                    const float x1 = plotX + (static_cast<float>(bi) / static_cast<float>(nB - 1)) * plotW;
                    const float x2 = plotX + (static_cast<float>(bi + 1) / static_cast<float>(nB - 1)) * plotW;
                    const float kb1  = std::clamp(m_npsProfile.keyboardNps[bi] / peak, 0.0f, 1.0f);
                    const float kb2  = std::clamp(m_npsProfile.keyboardNps[bi + 1] / peak, 0.0f, 1.0f);
                    const float tot1 = std::clamp((m_npsProfile.keyboardNps[bi] + m_npsProfile.mouseNps[bi]) / peak, 0.0f, 1.0f);
                    const float tot2 = std::clamp((m_npsProfile.keyboardNps[bi + 1] + m_npsProfile.mouseNps[bi + 1]) / peak, 0.0f, 1.0f);
                    r.DrawLine(x1, plotBot - tot1 * plotH, x2, plotBot - tot2 * plotH, pink, 0.0018f);
                    r.DrawLine(x1, plotBot - kb1 * plotH, x2, plotBot - kb2 * plotH, gold, 0.0018f);
                }
            }
            if (showPracticeOverlay) {
                const float durSec = std::max(1.0f, static_cast<float>(m_chartEnd) / 1000.0f);
                float sSec = 0.0f;
                float eSec = durSec;
                try { if (m_startInput) sSec = std::clamp(std::stof(m_startInput->GetText()), 0.0f, durSec); } catch (...) {}
                try {
                    if (m_endInput) {
                        const float rawE = std::stof(m_endInput->GetText());
                        eSec = (rawE <= 0.0f) ? durSec : std::clamp(rawE, sSec, durSec);
                    }
                } catch (...) {}
                const float hx1 = plotX + (sSec / durSec) * plotW;
                const float hx2 = plotX + (eSec / durSec) * plotW;
                r.DrawFilledRect({ hx1, box.y + 0.020f, std::max(0.002f, hx2 - hx1), box.height - 0.025f }, { 250, 216, 157, 46 });
                r.DrawLine(hx1, box.y + 0.018f, hx1, box.y + box.height - 0.004f, gold, 0.0025f);
                r.DrawLine(hx2, box.y + 0.018f, hx2, box.y + box.height - 0.004f, pink, 0.0025f);
                r.DrawCircleFilled(hx1, box.y + 0.022f, 0.0055f, gold, 18);
                r.DrawCircleFilled(hx2, box.y + 0.022f, 0.0055f, pink, 18);
            }
        };

        if (m_rightTab == 0) {
            // Tab 0: 曲目详情 (Telemetry + PB Showcase Card + Quick Actions + Dual-Zone NPS)
            const std::string bpmVal = (m_maxBpm - m_minBpm > 0.5f)
                ? (Number(m_minBpm, 0) + "~" + Number(m_maxBpm, 0))
                : Number(c.bpm, 0);
            const std::string statTitles[4] = { "BPM", "曲目时长", "键盘物量", "鼠标物量" };
            const std::string statValues[4] = {
                bpmVal,
                Duration(m_chartEnd),
                std::to_string(m_kbNoteCount) + (m_holdNoteCount > 0 ? (" (长" + std::to_string(m_holdNoteCount) + ")") : ""),
                std::to_string(m_mouseNoteCount) + " (判" + std::to_string(m_noteCount) + ")"
            };
            for (int k = 0; k < 4; ++k) {
                const NormRect tile = SubRect(tc, static_cast<float>(k) * 0.254f, 0.005f, 0.238f, 0.120f);
                r.DrawRoundedGradientRect(tile, 0.007f,
                                          { 30, 36, 64, 195 }, { 20, 26, 48, 205 },
                                          { 22, 28, 52, 210 }, { 16, 20, 38, 215 }, 6, true);
                r.DrawRoundedRectOutlineGradient(tile, 0.007f, { 250, 216, 157, 92 }, { 150, 160, 204, 38 }, 0.0010f, 6);
                r.DrawText(m_font, statTitles[k], tile.x + 0.008f, tile.y + tile.height * 0.10f, 0.0118f, dim);
                VisualStyle::DrawTextEllipsis(r, m_font, statValues[k],
                                              tile.x + 0.008f, tile.y + tile.height * 0.48f,
                                              0.0158f, tile.width - 0.014f, k == 2 ? gold : (k == 3 ? pink : white));
            }

            // Personal Best Showcase Card
            const NormRect pbCard = SubRect(tc, 0.0f, 0.145f, 1.0f, 0.312f);
            VisualStyle::DrawGlassCard(r, pbCard,
                                       { 40, 36, 72, 215 }, { 22, 26, 50, 228 },
                                       { 250, 216, 157, 155 }, { 246, 178, 206, 75 }, 0.011f, 0.34f);
            if (m_best.has_value()) {
                const char* gStr   = GradeLabel(m_best->grade);
                const double ppVal = PPCalculator::CalculatePP(*m_best, diffInfo.level);
                const double rtVal = PPCalculator::CalculateChartRating(*m_best, diffInfo.level);
                const NormRect gradeBox = SubNorm(pbCard, 0.024f, 0.18f, 0.135f, 0.64f);
                VisualStyle::DrawBadgePill(r, gradeBox, gStr, m_font, 0.024f,
                                           { 78, 48, 88, 232 }, gold, gold);

                const float infoX = gradeBox.x + gradeBox.width + pbCard.width * 0.030f;
                r.DrawText(m_font, "个人最佳  " + std::to_string(m_best->score),
                           infoX, pbCard.y + pbCard.height * 0.18f, 0.0205f, white);
                const std::string lampTag = m_best->isAllPerfect ? " · AP"
                    : (m_best->isFullCombo ? " · FC" : " · CLR");
                VisualStyle::DrawTextEllipsis(
                    r, m_font,
                    "准确率 " + Number(m_best->accuracy, 2) + "%   ·   连击 " + std::to_string(m_best->maxCombo) + "x" + lampTag,
                    infoX, pbCard.y + pbCard.height * 0.56f, 0.0148f, pbCard.width * 0.54f, dim);

                r.DrawText(m_font, Number(static_cast<float>(ppVal), 1) + " PP",
                           pbCard.x + pbCard.width - 0.014f, pbCard.y + pbCard.height * 0.18f,
                           0.0195f, gold, TextAlign::Right);
                const std::string rtDisplay = "Rating " + PPCalculator::FormatRating(rtVal);
                const float rtFontSz = 0.0142f;
                const float rtRightX = pbCard.x + pbCard.width - 0.014f;
                const float rtTextY  = pbCard.y + pbCard.height * 0.56f;
                const auto  rtMeas   = r.MeasureText(m_font, rtDisplay, rtFontSz);
                const float rtLineH  = std::max(rtFontSz, rtMeas.height);
                const float rtIconH  = rtFontSz * 1.18f;
                const float rtIconW  = rtIconH * invAspect;
                r.DrawText(m_font, rtDisplay, rtRightX, rtTextY, rtFontSz, pink, TextAlign::Right);
                UIIcon::Draw(r, IconId::StarFilled,
                             { rtRightX - rtMeas.width - rtIconW - 0.004f, rtTextY + (rtLineH - rtIconH) * 0.5f, rtIconW, rtIconH },
                             gold);
            } else {
                r.DrawText(m_font, "个人最佳记录  —  尚未游玩该难度",
                           pbCard.x + 0.018f, pbCard.y + pbCard.height * 0.22f, 0.0190f, pink);
                VisualStyle::DrawTextEllipsis(r, m_font, "完成正式演奏后将自动结算评级、连击灯态与单曲 PP / Rating",
                                              pbCard.x + 0.018f, pbCard.y + pbCard.height * 0.58f,
                                              0.0142f, pbCard.width - 0.036f, dim);
            }

            const float quickH = tc.height * 0.108f;
            const float minQY  = tc.y + tc.height * 0.485f;
            const float maxQY  = std::max(minQY, tc.y + tc.height * 0.625f - quickH);
            const float quickY = std::clamp(0.615f - quickH * 0.5f, minQY, maxQY);
            const float skinStripY = quickY + quickH + tc.height * 0.016f;
            const float skinStripH = tc.height * 0.086f;
            const float effPreviewRate = (m_options.mode == PlayMode::Standard) ? 1.0f : m_options.rate;
            RenderSelectSkinSpeedStrip(r, m_font, { tc.x, skinStripY, tc.width, skinStripH }, effPreviewRate, m_options.modFlags);
            const float npsY   = skinStripY + skinStripH + tc.height * 0.014f;
            const float npsH   = std::max(0.055f, (tc.y + tc.height * 0.992f) - npsY);
            drawNpsCurve({ tc.x, npsY, tc.width, npsH }, false);
        } else if (m_rightTab == 1) {
            // Tab 1: 排行天梯 (本地 / 全球 / 劲敌 + ScrollPanel Top-50)
            const NormRect subBar = SubRect(tc, 0.0f, 0.128f, 1.0f, 0.074f);
            if (m_leaderboardViewMode == 0) {
                r.DrawText(m_font, "本地历史高分榜 (Top " + std::to_string(m_localScores.size()) + ")  ·  含回放记录可直接观战",
                           subBar.x + 0.004f, subBar.y + 0.006f, 0.0148f, gold);
            } else {
                const std::string prefix = (m_leaderboardViewMode == 2) ? "劲敌圈对决  ·  " : "全球高分榜  ·  ";
                const std::string rankPart = m_globalMyRank.has_value()
                    ? ("我的名次 #" + std::to_string(*m_globalMyRank))
                    : "点击选手查看生涯名片与劲敌操作";
                VisualStyle::DrawTextFit(r, m_font, prefix + rankPart,
                                         subBar.x + 0.004f, subBar.y + 0.006f, 0.0148f, subBar.width * 0.62f, gold);

                if (m_best.has_value() && !m_globalEntries.empty()) {
                    const std::string targetRivalId = Config::GetInstance().Get<std::string>(ConfigKeys::kTargetRivalId, "");
                    const auto me = sakura::net::APIClient::GetInstance().GetCurrentUser();
                    const sakura::net::LeaderboardRow* rivalRow = nullptr;
                    for (const auto& er : m_globalEntries) {
                        if (!targetRivalId.empty() && er.userId == targetRivalId) { rivalRow = &er; break; }
                    }
                    if (!rivalRow && m_leaderboardViewMode == 2) {
                        for (const auto& er : m_globalEntries) if (er.userId != me.id) { rivalRow = &er; break; }
                    }
                    if (rivalRow) {
                        const std::string deltaTxt = sakura::net::APIClient::FormatScoreDeltaText(
                            rivalRow->username, m_best->score, rivalRow->score);
                        const bool ahead = (m_best->score >= rivalRow->score);
                        VisualStyle::DrawBadgePill(
                            r, { subBar.x + subBar.width * 0.64f, subBar.y + 0.002f, subBar.width * 0.36f, subBar.height * 0.88f },
                            deltaTxt, m_font, 0.0125f,
                            ahead ? Color{ 26, 56, 50, 225 } : Color{ 72, 34, 54, 225 },
                            ahead ? mint : pink, ahead ? mint : pink);
                    }
                }
            }

            const NormRect lbVp = LeaderboardViewport();
            r.DrawRoundedRect(lbVp, 0.009f, { 14, 18, 34, 188 }, true, 8);
            if (m_leaderboardScrollPanel) {
                const float lbOff = m_leaderboardScrollPanel->GetScrollOffset();
                if (m_leaderboardViewMode == 0) {
                    const int count = std::min(50, static_cast<int>(m_localScores.size()));
                    if (count > 0) {
                        const bool hasSb   = (static_cast<float>(count) * kLbRowStep > lbVp.height + 1e-4f);
                        const float rowW   = std::max(0.08f, lbVp.width - (hasSb ? 0.018f : 0.006f));
                        BeginPanelClipped(*m_leaderboardScrollPanel, r, lbVp);
                        const int firstRow = std::max(0, static_cast<int>(std::floor(lbOff / kLbRowStep)) - 1);
                        for (int i = firstRow; i < count; ++i) {
                            const float ry = lbVp.y + static_cast<float>(i) * kLbRowStep - lbOff;
                            if (ry > lbVp.y + lbVp.height + 0.002f) break;
                            if (ry + kLbRowHeight < lbVp.y - 0.002f) continue;
                            const auto& rec    = m_localScores[static_cast<size_t>(i)];
                            const NormRect rr{ lbVp.x + 0.003f, ry, rowW - 0.003f, kLbRowHeight };
                            r.DrawRoundedRect(rr, 0.006f, i == 0 ? Color{ 62, 42, 74, 205 } : Color{ 24, 30, 54, 190 }, true, 6);
                            r.DrawText(m_font, "#" + std::to_string(i + 1), rr.x + 0.008f, ry + 0.010f, 0.0155f, i == 0 ? gold : pink);
                            VisualStyle::DrawBadgePill(r, { rr.x + 0.044f, ry + 0.008f, 0.036f, kLbRowHeight - 0.016f },
                                                       GradeLabel(rec.grade), m_font, 0.0125f, { 48, 36, 68, 220 }, gold, gold);
                            const double recPP = PPCalculator::CalculatePP(rec, diffInfo.level);
                            r.DrawText(m_font, std::to_string(rec.score) + "  ·  " + Number(rec.accuracy, 2) + "%  ·  " + Number(static_cast<float>(recPP), 1) + "PP",
                                       rr.x + 0.088f, ry + 0.011f, 0.0145f, white);
                            if (ReplayFileExists(rec.replayFile)) {
                                const NormRect btnR{ rr.x + rr.width - 0.062f, ry + 0.007f, 0.055f, kLbRowHeight - 0.014f };
                                VisualStyle::DrawBadgePill(r, btnR, "回放", m_font, 0.0120f,
                                                           { 42, 52, 86, 225 }, pink, white);
                            }
                        }
                        EndPanelClipped(*m_leaderboardScrollPanel, r);
                        DrawPanelScrollbar(*m_leaderboardScrollPanel, r);
                    } else {
                        r.DrawText(m_font, "暂无本地成绩记录  ·  完成一次正式演奏即可上榜",
                                   lbVp.x + lbVp.width * 0.5f, lbVp.y + lbVp.height * 0.44f, 0.0165f, dim, TextAlign::Center);
                    }
                } else {
                    const int count = std::min(50, static_cast<int>(m_globalEntries.size()));
                    if (count > 0) {
                        const std::string targetRivalId = Config::GetInstance().Get<std::string>(ConfigKeys::kTargetRivalId, "");
                        const auto me = sakura::net::APIClient::GetInstance().GetCurrentUser();
                        const bool hasSb = (static_cast<float>(count) * kLbRowStep > lbVp.height + 1e-4f);
                        const float rowW = std::max(0.08f, lbVp.width - (hasSb ? 0.018f : 0.006f));
                        BeginPanelClipped(*m_leaderboardScrollPanel, r, lbVp);
                        const int firstRow = std::max(0, static_cast<int>(std::floor(lbOff / kLbRowStep)) - 1);
                        for (int i = firstRow; i < count; ++i) {
                            const float ry = lbVp.y + static_cast<float>(i) * kLbRowStep - lbOff;
                            if (ry > lbVp.y + lbVp.height + 0.002f) break;
                            if (ry + kLbRowHeight < lbVp.y - 0.002f) continue;
                            const auto& row     = m_globalEntries[static_cast<size_t>(i)];
                            const bool isTarget = (!targetRivalId.empty() && row.userId == targetRivalId);
                            const bool rowHover = IsInsidePanelViewport(*m_leaderboardScrollPanel, mx, my, lbVp)
                                && mx >= lbVp.x && mx <= lbVp.x + rowW && my >= ry && my <= ry + kLbRowHeight;
                            const NormRect rr{ lbVp.x + 0.003f, ry, rowW - 0.003f, kLbRowHeight };
                            r.DrawRoundedRect(rr, 0.006f,
                                              isTarget ? Color{ 56, 38, 72, 220 }
                                                       : (i == 0 ? Color{ 66, 44, 76, 205 }
                                                                 : (rowHover ? Color{ 34, 42, 72, 210 } : Color{ 24, 30, 54, 188 })),
                                              true, 6);
                            r.DrawText(m_font, "#" + std::to_string(row.rank), rr.x + 0.007f, ry + 0.010f,
                                       0.0150f, i == 0 ? gold : (i < 3 ? pink : dim));
                            const std::string userLabel = row.danBadge.empty()
                                ? row.username
                                : ("[" + row.danBadge + "] " + row.username);
                            const float rightReserve = row.hasReplay ? 0.210f : 0.148f;
                            VisualStyle::DrawTextEllipsis(r, m_font, userLabel, rr.x + 0.044f, ry + 0.010f,
                                                          0.0152f, std::max(0.04f, rr.width - rightReserve - 0.052f), white);

                            if (m_best.has_value() && row.userId != me.id && (isTarget || m_leaderboardViewMode == 2)) {
                                const int delta = m_best->score - row.score;
                                const std::string dStr = (delta >= 0 ? "+" : "") + std::to_string(delta);
                                const NormRect dPill{ rr.x + rr.width - rightReserve - 0.058f, ry + 0.008f, 0.054f, kLbRowHeight - 0.016f };
                                VisualStyle::DrawBadgePill(r, dPill, dStr, m_font, 0.0112f,
                                                           delta >= 0 ? Color{ 24, 52, 46, 220 } : Color{ 68, 32, 50, 220 },
                                                           delta >= 0 ? mint : pink, delta >= 0 ? mint : pink);
                            }

                            const float scoreRightX = rr.x + rr.width - (row.hasReplay ? 0.068f : 0.010f);
                            r.DrawText(m_font, std::to_string(row.score) + "  " + Number(row.accuracy, 1) + "%",
                                       scoreRightX, ry + 0.011f, 0.0142f, gold, TextAlign::Right);

                            if (row.hasReplay) {
                                const NormRect watchBtn{ rr.x + rr.width - 0.060f, ry + 0.007f, 0.054f, kLbRowHeight - 0.014f };
                                VisualStyle::DrawBadgePill(r, watchBtn, "观战", m_font, 0.0118f,
                                                           { 46, 54, 88, 228 }, gold, gold);
                            }
                        }
                        EndPanelClipped(*m_leaderboardScrollPanel, r);
                        DrawPanelScrollbar(*m_leaderboardScrollPanel, r);
                    } else {
                        const std::string msg = m_leaderboardStatus.empty()
                            ? (m_leaderboardLoading ? "正在同步排行榜..." : "暂无全球排行数据")
                            : m_leaderboardStatus;
                        VisualStyle::DrawTextFit(r, m_font, msg,
                                                 lbVp.x + 0.020f, lbVp.y + lbVp.height * 0.44f,
                                                 0.0165f, lbVp.width - 0.040f, dim);
                    }
                }
            }
        } else if (m_rightTab == 2) {
            // Tab 2: 练习与回放 (Mode + Speed 0.50x~2.00x + Ghost + Draggable NPS + Replays)
            const NormRect spRect = SpeedTrackRect();
            r.DrawRoundedRect(spRect, 0.007f, { 18, 24, 44, 215 }, true, 6);
            const float rateFrac = std::clamp((m_options.rate - 0.50f) / 1.50f, 0.0f, 1.0f);
            if (rateFrac > 0.005f) {
                r.DrawRoundedGradientRect(
                    { spRect.x + 0.003f, spRect.y + 0.003f, (spRect.width - 0.006f) * rateFrac, spRect.height - 0.006f },
                    0.006f, { 98, 56, 86, 225 }, { 122, 82, 98, 225 }, { 72, 42, 74, 225 }, { 96, 64, 86, 225 }, 6, true);
            }
            r.DrawRoundedRectOutlineGradient(spRect, 0.007f, { 250, 216, 157, 130 }, { 164, 174, 214, 52 }, 0.0011f, 6);
            r.DrawText(m_font, "倍速 " + Number(m_options.rate, 2) + "x",
                       spRect.x + spRect.width * 0.5f, spRect.y + spRect.height * 0.24f,
                       0.0152f, gold, TextAlign::Center);

            drawNpsCurve(PracticeNpsRect(), true);

            const NormRect startLbl = SubRect(tc, 0.0f, 0.525f, 0.130f, 0.075f);
            const NormRect endLbl   = SubRect(tc, 0.370f, 0.525f, 0.130f, 0.075f);
            r.DrawText(m_font, "起点(秒)", startLbl.x + 0.004f, startLbl.y, 0.0148f, dim);
            r.DrawText(m_font, "终点(秒)", endLbl.x + 0.004f, endLbl.y, 0.0148f, dim);
            if (m_startInput) m_startInput->Render(r);
            if (m_endInput) m_endInput->Render(r);

            const NormRect repHdr = SubRect(tc, 0.0f, 0.624f, 1.0f, 0.052f);
            r.DrawText(m_font, "本地回放列表 (" + std::to_string(m_localReplays.size()) + ")  ·  点击条目播放回放",
                       repHdr.x + 0.004f, repHdr.y + 0.003f, 0.0138f, gold);

            const NormRect repVp = ReplayListViewport();
            r.DrawRoundedRect(repVp, 0.008f, { 14, 18, 34, 192 }, true, 6);
            if (m_replayScrollPanel && !m_localReplays.empty()) {
                const float repOff = m_replayScrollPanel->GetScrollOffset();
                const int count    = static_cast<int>(m_localReplays.size());
                const bool hasSb   = (static_cast<float>(count) * kReplayRowStep > repVp.height + 1e-4f);
                const float rowW   = std::max(0.08f, repVp.width - (hasSb ? 0.018f : 0.006f));
                BeginPanelClipped(*m_replayScrollPanel, r, repVp);
                const int firstRow = std::max(0, static_cast<int>(std::floor(repOff / kReplayRowStep)) - 1);
                for (int i = firstRow; i < count; ++i) {
                    const float ry = repVp.y + static_cast<float>(i) * kReplayRowStep - repOff;
                    if (ry > repVp.y + repVp.height + 0.002f) break;
                    if (ry + kReplayRowHeight < repVp.y - 0.002f) continue;
                    const auto& item   = m_localReplays[static_cast<size_t>(i)];
                    const bool rHover  = IsInsidePanelViewport(*m_replayScrollPanel, mx, my, repVp)
                        && mx >= repVp.x && mx <= repVp.x + rowW && my >= ry && my <= ry + kReplayRowHeight;
                    const NormRect rr{ repVp.x + 0.003f, ry, rowW - 0.003f, kReplayRowHeight };
                    r.DrawRoundedRect(rr, 0.006f,
                                      item.isPersonalBest ? Color{ 58, 40, 74, 212 }
                                                          : (rHover ? Color{ 34, 42, 72, 208 } : Color{ 22, 28, 50, 188 }),
                                      true, 6);
                    float itemTextX = rr.x + 0.010f;
                    float itemTextW = std::max(0.04f, rr.width - 0.078f);
                    if (item.isPersonalBest) {
                        const float iconH = 0.018f;
                        const float iconW = iconH * invAspect;
                        UIIcon::Draw(r, IconId::StarFilled,
                                     { itemTextX, ry + (kReplayRowHeight - iconH) * 0.5f, iconW, iconH }, gold);
                        const float adv = iconW + 0.005f;
                        itemTextX += adv;
                        itemTextW = std::max(0.04f, itemTextW - adv);
                    }
                    VisualStyle::DrawTextEllipsis(r, m_font, item.title + "   " + item.subtitle,
                                                  itemTextX, ry + 0.010f, 0.0142f,
                                                  itemTextW, item.isPersonalBest ? gold : white);
                    VisualStyle::DrawBadgePill(
                        r, { rr.x + rr.width - 0.060f, ry + 0.007f, 0.054f, kReplayRowHeight - 0.014f },
                        "播放", m_font, 0.0118f, { 44, 52, 84, 228 }, pink, white);
                }
                EndPanelClipped(*m_replayScrollPanel, r);
                DrawPanelScrollbar(*m_replayScrollPanel, r);
            } else {
                r.DrawText(m_font, "暂无本地回放  ·  完成一次正式演奏后自动收录",
                           repVp.x + repVp.width * 0.5f, repVp.y + repVp.height * 0.36f, 0.0148f, dim, TextAlign::Center);
            }
        }

        for (auto& b : m_detailButtons) b->Render(r);
    }

    for (auto& b : m_buttons) b->Render(r);
    for (auto& b : m_dockButtons) b->Render(r);
    if (m_modsButton) m_modsButton->Render(r);
    if (m_startButton) {
        const NormRect heroRect = ToNorm(m_layout.heroStartButton);
        if (m_selected >= 0) {
            const bool asDaily  = (m_options.mode == PlayMode::Standard && m_playAsDaily && IsSelectedMatchingDaily());
            const bool asSeason = m_options.isSeasonMatch;
            const float glowPulse = 0.5f + 0.5f * std::sin(m_time * 3.0f);
            const Color outerGlow = asDaily ? Color{ 250, 198, 96, static_cast<uint8_t>(68 + 36 * glowPulse) }
                : (asSeason ? Color{ 112, 218, 255, static_cast<uint8_t>(68 + 36 * glowPulse) }
                            : Color{ 246, 128, 178, static_cast<uint8_t>(74 + 40 * glowPulse) });
            const Color innerGlow = asDaily ? Color{ 255, 228, 152, 92 }
                : (asSeason ? Color{ 152, 238, 255, 92 } : Color{ 250, 216, 157, 96 });
            r.DrawSoftShadow(heroRect, 0.012f, 0.018f, outerGlow, 0.002f, 10);
            r.DrawSoftShadow(heroRect, 0.012f, 0.008f, innerGlow, 0.0f, 10);
        }
        m_startButton->Render(r);
    }
    m_particles.Render(r);
    if (m_modDrawerOpen) RenderModDrawer(r);
    if (m_profileModal) m_profileModal->Render(r);
    if (m_topBar) {
        m_topBar->Render(r);
        m_topBar->RenderDrawer(r);
    }
}

void SceneSelect::RenderModDrawer(Renderer& r) {
    VisualStyle::DrawScrim(r, 0.66f);
    VisualStyle::DrawPanel(r, kModDrawerRect, true, true);

    r.DrawText(m_font, "GAMEPLAY MODS  ·  双区模组变奏抽屉",
               0.204f, 0.216f, 0.0235f, white);
    r.DrawText(m_font, "定制 4K+横梁 与 鼠标双区 轨道变换、读谱遮蔽与严苛试炼",
               0.204f, 0.247f, 0.0138f, dim);

    const bool assisted = (m_options.mode != PlayMode::Standard);
    const float effRate = (m_options.mode == PlayMode::Standard) ? 1.0f : m_options.rate;
    const auto elig     = QueryModEligibility(m_options.modFlags, effRate, assisted, false);
    std::string eligTxt = "原谱标准 · Ranked";
    Color eligCol       = mint;
    IconId eligIcon     = IconId::StarFilled;
    if (m_options.modFlags != 0u) {
        if (!IsRankedEligibleVal(elig)) {
            eligTxt  = "练习/演示 · 不计排行";
            eligCol  = dim;
            eligIcon = IconId::Info;
        } else if (HasRandomBadgeVal(elig) || HasMod(m_options.modFlags, ModFlags::Random)) {
            eligTxt  = "Ranked · 附 [RD] 铭牌";
            eligCol  = cyan;
            eligIcon = IconId::StarFilled;
        } else {
            eligTxt  = "100% Ranked 有效";
            eligCol  = mint;
            eligIcon = IconId::StarFilled;
        }
    }
    VisualStyle::DrawBadgePill(
        r, { 0.566f, 0.217f, 0.188f, 0.036f },
        eligTxt, m_font, 0.0132f,
        { 26, 36, 56, 226 }, eligCol, eligCol, eligIcon);

    VisualStyle::DrawGildedDivider(r, 0.202f, 0.798f, 0.274f, 0.76f);

    const NormRect col1{ 0.202f, 0.288f, 0.188f, 0.388f };
    const NormRect col2{ 0.406f, 0.288f, 0.188f, 0.388f };
    const NormRect col3{ 0.610f, 0.288f, 0.188f, 0.388f };
    VisualStyle::DrawGlassCard(r, col1, { 26, 32, 58, 214 }, { 16, 20, 40, 228 },
                               { 250, 216, 157, 130 }, { 150, 160, 204, 48 }, 0.012f, 0.34f);
    VisualStyle::DrawGlassCard(r, col2, { 26, 34, 62, 214 }, { 16, 22, 42, 228 },
                               { 142, 232, 255, 130 }, { 150, 160, 204, 48 }, 0.012f, 0.34f);
    VisualStyle::DrawGlassCard(r, col3, { 34, 28, 58, 214 }, { 20, 16, 40, 228 },
                               { 246, 178, 206, 135 }, { 150, 160, 204, 48 }, 0.012f, 0.34f);

    const bool fixedLanes = IsFixedLaneModContext();
    const bool hasRD      = HasMod(m_options.modFlags, ModFlags::Random);
    const bool hasHD      = HasMod(m_options.modFlags, ModFlags::Hidden);
    const bool hasFI      = HasMod(m_options.modFlags, ModFlags::FadeIn);
    const bool apRetry    = Config::GetInstance().Get<bool>(ConfigKeys::kHudApAutoRetry, false);

    // Column 1 labels
    r.DrawText(m_font, "谱面变换", col1.x + 0.012f, 0.299f, 0.0185f, gold);
    VisualStyle::DrawTextFit(
        r, m_font,
        fixedLanes ? "排位/课题锁定固定轨序" : "互斥单选 · 保留横梁原位",
        col1.x + 0.012f, 0.325f, 0.0128f, col1.width - 0.024f, fixedLanes ? pink : dim);
    VisualStyle::DrawTextFit(r, m_font, "4K 左右镜像 + 鼠标 X 镜像",
                             col1.x + 0.012f, 0.421f, 0.0122f, col1.width - 0.024f, dim);
    VisualStyle::DrawTextFit(r, m_font, "确定性 4K 全排列 · 附 [RD] 标",
                             col1.x + 0.012f, 0.515f, 0.0122f, col1.width - 0.024f, dim);
    if (hasRD && !fixedLanes) {
        const std::string seedText = m_modSeedAutoRoll
            ? ("每局重掷 · #" + FormatSeedHex(m_options.modSeed))
            : ("种子 #" + FormatSeedHex(m_options.modSeed));
        VisualStyle::DrawBadgePill(
            r, { 0.212f, 0.548f, 0.168f, 0.036f },
            seedText, m_font, 0.0124f,
            { 28, 36, 62, 224 }, gold, gold);
    } else {
        VisualStyle::DrawBadgePill(
            r, { 0.212f, 0.562f, 0.168f, 0.040f },
            fixedLanes ? "当前课题/排位锁定固定轨序" : "开启 [RD] 后可重掷种子",
            m_font, 0.0122f,
            { 20, 26, 46, 198 }, { 148, 158, 198, 72 }, fixedLanes ? pink : dim);
    }

    // Column 2 labels
    r.DrawText(m_font, "视觉读谱", col2.x + 0.012f, 0.299f, 0.0185f, cyan);
    const bool narrowWindow = (hasHD && hasFI);
    VisualStyle::DrawTextFit(
        r, m_font,
        narrowWindow ? "中段窄窗读谱已激活" : "可独立开启或双开叠加",
        col2.x + 0.012f, 0.325f, 0.0130f, col2.width - 0.024f, narrowWindow ? gold : dim);
    VisualStyle::DrawTextFit(r, m_font, "音符下半程与缩圈后段渐隐",
                             col2.x + 0.012f, 0.421f, 0.0122f, col2.width - 0.024f, dim);
    VisualStyle::DrawTextFit(r, m_font, "音符上半程隐形，中段渐显",
                             col2.x + 0.012f, 0.515f, 0.0122f, col2.width - 0.024f, dim);

    const NormRect visPreview{ 0.416f, 0.556f, 0.168f, 0.092f };
    r.DrawRoundedRect(visPreview, 0.008f, { 14, 18, 34, 212 }, true, 6);
    r.DrawRoundedRectOutlineGradient(visPreview, 0.008f, { 142, 232, 255, 110 }, { 140, 150, 196, 42 }, 0.0010f, 6);
    const float barX  = visPreview.x + 0.010f;
    const float barW  = visPreview.width - 0.020f;
    const float barY  = visPreview.y + 0.033f;
    const float visX0 = hasFI ? (barX + barW * 0.30f) : barX;
    const float visX1 = hasHD ? (barX + barW * 0.68f) : (barX + barW);
    r.DrawRoundedRect({ barX, barY, barW, 0.009f }, 0.003f, { 26, 32, 56, 220 }, true, 4);
    if (visX1 > visX0 + 0.004f) {
        r.DrawRoundedGradientRect(
            { visX0, barY, visX1 - visX0, 0.009f },
            0.003f, cyan, gold, cyan, pink, 4, true);
    }
    RenderSelectSkinSpeedStrip(
        r, m_font, { visPreview.x + 0.006f, visPreview.y + 0.047f, visPreview.width - 0.012f, 0.039f },
        effRate, m_options.modFlags);
    float visLblX = barX;
    float visLblW = barW;
    if (narrowWindow) {
        const float invAspect = static_cast<float>(std::max(1, r.GetScreenHeight())) /
                                static_cast<float>(std::max(1, r.GetScreenWidth()));
        const float iconH = 0.0135f;
        const float iconW = iconH * invAspect;
        UIIcon::Draw(r, IconId::Sparkle, { barX, visPreview.y + 0.009f, iconW, iconH }, gold);
        const float adv = iconW + 0.0035f;
        visLblX += adv;
        visLblW = std::max(0.03f, barW - adv);
    }
    VisualStyle::DrawTextFit(
        r, m_font,
        narrowWindow ? "中段窄窗读谱已激活" : (hasHD ? "视野：上半程可见 → 下隐" : (hasFI ? "视野：上隐 → 下半程可见" : "视野：全轨道完整可见")),
        visLblX, visPreview.y + 0.0095f, 0.0118f, visLblW, narrowWindow ? gold : white);

    // Column 3 labels
    r.DrawText(m_font, "严苛试炼", col3.x + 0.012f, 0.299f, 0.0185f, pink);
    VisualStyle::DrawTextFit(r, m_font, "互斥单选 · 熔断局不入最高分",
                             col3.x + 0.012f, 0.325f, 0.0128f, col3.width - 0.024f, dim);
    VisualStyle::DrawTextFit(r, m_font, "出现 Bad / Miss 立即中止",
                             col3.x + 0.012f, 0.421f, 0.0122f, col3.width - 0.024f, dim);
    VisualStyle::DrawTextFit(r, m_font, "非 Perfect 立即触发熔断",
                             col3.x + 0.012f, 0.515f, 0.0122f, col3.width - 0.024f, dim);

    r.DrawRoundedRect(kModApRetryRowRect, 0.008f,
                      apRetry ? Color{ 56, 36, 70, 222 } : Color{ 18, 24, 44, 206 }, true, 6);
    r.DrawRoundedRectOutlineGradient(
        kModApRetryRowRect, 0.008f,
        apRetry ? pink : Color{ 152, 162, 202, 82 },
        { 120, 130, 172, 42 }, 0.0010f, 6);
    VisualStyle::DrawTextFit(
        r, m_font, "AP 失误立即重开",
        kModApRetryRowRect.x + 0.009f, kModApRetryRowRect.y + 0.018f,
        0.0132f, 0.112f, apRetry ? gold : white);

    // Footer status
    const std::string footerTxt = (m_options.modFlags == 0u)
        ? "当前未启用任何变奏模组  ·  Esc / 点击外部收起"
        : ("当前激活：" + SafeFormatModBadge(m_options.modFlags, " + ") + "  ·  Esc 收起");
    VisualStyle::DrawTextFit(
        r, m_font, footerTxt,
        0.204f, 0.704f, 0.0145f, 0.314f, m_options.modFlags == 0u ? dim : gold);

    for (auto& b : m_modDrawerButtons) b->Render(r);
    if (m_apAutoRetryToggle) m_apAutoRetryToggle->Render(r);
}

void SceneSelect::OnEvent(const SDL_Event& e) {
    if (m_topBar && m_topBar->HandleEvent(e)) return;
    if (m_profileModal && m_profileModal->HandleEvent(e)) return;
    if (e.type == SDL_EVENT_DROP_BEGIN) {
        auto& batch  = g_selectDropBatches[this];
        batch.active = true;
        batch.paths.clear();
        return;
    }
    if (e.type == SDL_EVENT_DROP_FILE && e.drop.data) {
        auto& batch = g_selectDropBatches[this];
        if (batch.active)
            batch.paths.emplace_back(e.drop.data);
        else
            AcceptImport(e.drop.data);
        return;
    }
    if (e.type == SDL_EVENT_DROP_COMPLETE) {
        if (auto it = g_selectDropBatches.find(this); it != g_selectDropBatches.end()) {
            it->second.active = false;
            if (!it->second.paths.empty()) {
                std::string packed;
                for (const auto& p : it->second.paths) {
                    if (!packed.empty()) packed.push_back('\n');
                    packed += p;
                }
                it->second.paths.clear();
                AcceptImport(packed);
            }
        }
        return;
    }

    const auto mouse = Input::GetMousePosition();

    if (m_modDrawerOpen) {
        if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
            if (e.key.scancode == SDL_SCANCODE_ESCAPE ||
                e.key.scancode == SDL_SCANCODE_F4 ||
                e.key.scancode == SDL_SCANCODE_M) {
                CloseModDrawer();
                return;
            }
            if (e.key.scancode == SDL_SCANCODE_R) {
                sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
                ResetAllMods();
                return;
            }
            return;
        }
        if (m_apAutoRetryToggle && m_apAutoRetryToggle->HandleEvent(e)) {
            return;
        }
        for (auto& b : m_modDrawerButtons) {
            if (b->HandleEvent(e)) return;
        }
        if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT) {
            if (!HitNormRect(kModDrawerRect, mouse.x, mouse.y)) {
                CloseModDrawer();
                return;
            }
            if (HitNormRect(kModApRetryRowRect, mouse.x, mouse.y)) {
                const bool nextVal = !Config::GetInstance().Get<bool>(ConfigKeys::kHudApAutoRetry, false);
                Config::GetInstance().Set(ConfigKeys::kHudApAutoRetry, nextVal);
                if (m_apAutoRetryToggle) m_apAutoRetryToggle->SetOn(nextVal, true);
                sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
                return;
            }
        }
        if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_RIGHT) {
            if (!HitNormRect(kModDrawerRect, mouse.x, mouse.y)) {
                CloseModDrawer();
            }
            return;
        }
        return;
    }

    if (e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_LEFT) {
        m_draggingPracticeHandle = 0;
        m_draggingSpeedTrack     = false;
        if (m_songScrollPanel) DispatchPanelEvent(*m_songScrollPanel, e);
        if (m_leaderboardScrollPanel) DispatchPanelEvent(*m_leaderboardScrollPanel, e);
        if (m_replayScrollPanel) DispatchPanelEvent(*m_replayScrollPanel, e);
    }

    if (e.type == SDL_EVENT_MOUSE_MOTION) {
        if (m_draggingPracticeHandle != 0 && m_rightTab == 2 && m_chartEnd > 0) {
            const NormRect npsBox = PracticeNpsRect();
            const float plotX     = npsBox.x + 0.009f;
            const float plotW     = std::max(0.02f, npsBox.width - 0.018f);
            const float durSec    = std::max(1.0f, static_cast<float>(m_chartEnd) / 1000.0f);
            const float frac      = std::clamp((mouse.x - plotX) / plotW, 0.0f, 1.0f);
            const int maxSec      = std::max(1, m_chartEnd / 1000);
            const int sec         = std::clamp(static_cast<int>(std::lround(frac * durSec)), 0, maxSec);
            if (m_draggingPracticeHandle == 1 && m_startInput) {
                int curEnd = maxSec;
                try {
                    const int rawE = std::stoi(m_endInput ? m_endInput->GetText() : "0");
                    curEnd = (rawE <= 0) ? maxSec : std::clamp(rawE, 1, maxSec);
                } catch (...) {}
                m_startInput->SetText(std::to_string(std::clamp(sec, 0, std::max(0, curEnd - 1))));
            } else if (m_draggingPracticeHandle == 2 && m_endInput) {
                int curStart = 0;
                try { curStart = std::clamp(std::stoi(m_startInput ? m_startInput->GetText() : "0"), 0, maxSec - 1); } catch (...) {}
                m_endInput->SetText(std::to_string(std::clamp(sec, curStart + 1, maxSec)));
            }
            return;
        }
        if (m_draggingSpeedTrack && m_rightTab == 2) {
            const NormRect spRect = SpeedTrackRect();
            const float frac = std::clamp((mouse.x - spRect.x) / std::max(0.01f, spRect.width), 0.0f, 1.0f);
            const float snapped = std::clamp(std::round((0.50f + frac * 1.50f) * 20.0f) / 20.0f, 0.50f, 2.00f);
            if (m_options.mode == PlayMode::Standard && std::abs(snapped - 1.0f) > 1e-3f)
                m_options.mode = PlayMode::Practice;
            m_options.rate = snapped;
            RefreshStartButtonLabel();
            m_rebuild = true;
            return;
        }
        if (m_songScrollPanel && DispatchPanelEvent(*m_songScrollPanel, e)) {
            PersistSelectContext(false);
            return;
        }
        if (m_rightTab == 1 && m_leaderboardScrollPanel && DispatchPanelEvent(*m_leaderboardScrollPanel, e)) return;
        if (m_rightTab == 2 && m_replayScrollPanel && DispatchPanelEvent(*m_replayScrollPanel, e)) return;
    }

    if (e.type == SDL_EVENT_MOUSE_WHEEL) {
        const NormRect songVp = SongListViewport();
        if (m_songScrollPanel && IsInsidePanelViewport(*m_songScrollPanel, mouse.x, mouse.y, songVp)) {
            DispatchPanelEvent(*m_songScrollPanel, e);
            PersistSelectContext(false);
            return;
        }
        if (m_rightTab == 1 && m_leaderboardScrollPanel &&
            IsInsidePanelViewport(*m_leaderboardScrollPanel, mouse.x, mouse.y, LeaderboardViewport())) {
            DispatchPanelEvent(*m_leaderboardScrollPanel, e);
            return;
        }
        if (m_rightTab == 2 && m_replayScrollPanel &&
            IsInsidePanelViewport(*m_replayScrollPanel, mouse.x, mouse.y, ReplayListViewport())) {
            DispatchPanelEvent(*m_replayScrollPanel, e);
            return;
        }
    }

    bool consumed = m_search ? m_search->HandleEvent(e) : false;
    if (m_selected >= 0 && m_rightTab == 2) {
        if (m_startInput) consumed = m_startInput->HandleEvent(e) || consumed;
        if (m_endInput) consumed = m_endInput->HandleEvent(e) || consumed;
    }
    if (consumed && (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_TEXT_INPUT || e.type == SDL_EVENT_TEXT_EDITING))
        return;

    const bool typing = (m_search && m_search->IsFocused())
        || (m_startInput && m_startInput->IsFocused())
        || (m_endInput && m_endInput->IsFocused());

    if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && !typing) {
        if (e.key.scancode == SDL_SCANCODE_ESCAPE) { Back(); return; }
        if (e.key.scancode == SDL_SCANCODE_F5) { Scan(); return; }
        if (e.key.scancode == SDL_SCANCODE_F2) { TriggerRandomRoulette(); return; }
        if (e.key.scancode == SDL_SCANCODE_F4 ||
            (e.key.scancode == SDL_SCANCODE_M && (e.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT)) == 0)) {
            ToggleModDrawer();
            return;
        }
        if (e.key.scancode == SDL_SCANCODE_F && (e.key.mod & SDL_KMOD_CTRL)) {
            if (m_search) m_search->SetFocused(true);
            return;
        }
        if (e.key.scancode == SDL_SCANCODE_TAB) {
            const int step = (e.key.mod & SDL_KMOD_SHIFT) ? 2 : 1;
            SetRightTab((m_rightTab + step) % 3);
            return;
        }
        if (e.key.scancode == SDL_SCANCODE_UP) { SelectRelative(-1); return; }
        if (e.key.scancode == SDL_SCANCODE_DOWN) { SelectRelative(1); return; }
        if (e.key.scancode == SDL_SCANCODE_PAGEUP) { SelectRelative(-6); return; }
        if (e.key.scancode == SDL_SCANCODE_PAGEDOWN) { SelectRelative(6); return; }
        if (e.key.scancode == SDL_SCANCODE_HOME && !m_visible.empty()) { Select(m_visible.front()); return; }
        if (e.key.scancode == SDL_SCANCODE_END && !m_visible.empty()) { Select(m_visible.back()); return; }
        if (e.key.scancode == SDL_SCANCODE_RETURN ||
            e.key.scancode == SDL_SCANCODE_KP_ENTER ||
            e.key.scancode == SDL_SCANCODE_SPACE) {
            Start(m_options.mode);
            return;
        }
        if (m_selected >= 0 && (e.key.scancode == SDL_SCANCODE_LEFT || e.key.scancode == SDL_SCANCODE_RIGHT)) {
            Select(m_selected, m_difficulty + (e.key.scancode == SDL_SCANCODE_LEFT ? -1 : 1));
            return;
        }
    }

    if (m_modsButton && m_modsButton->HandleEvent(e)) return;
    if (m_startButton && m_startButton->HandleEvent(e)) return;
    for (auto& b : m_dockButtons) if (b->HandleEvent(e)) return;
    for (auto& b : m_buttons) if (b->HandleEvent(e)) return;
    if (m_selected >= 0) {
        for (auto& b : m_detailButtons) if (b->HandleEvent(e)) return;
    }

    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT) {
        // 1. Song List Panel click (scrollbar or song card / favorite star)
        const NormRect songVp = SongListViewport();
        if (m_songScrollPanel && IsInsidePanelViewport(*m_songScrollPanel, mouse.x, mouse.y, songVp)) {
            DispatchPanelEvent(*m_songScrollPanel, e);
            const float contentH = static_cast<float>(m_visible.size()) * kSongRowStep - kSongRowGap + 0.008f;
            const bool hasSb     = (contentH > songVp.height + 1e-4f);
            const float availW   = std::max(0.08f, songVp.width - (hasSb ? 0.020f : 0.004f));
            if (mouse.x <= songVp.x + availW && !m_visible.empty()) {
                const float localY = (mouse.y - songVp.y) + m_songScrollPanel->GetScrollOffset();
                const int row      = static_cast<int>(std::floor(localY / kSongRowStep));
                const float inCard = localY - static_cast<float>(row) * kSongRowStep;
                if (row >= 0 && row < static_cast<int>(m_visible.size()) && inCard <= kSongRowHeight) {
                    const int chartIdx = m_visible[row];
                    const float indent = (chartIdx == m_selected) ? 0.008f : 0.004f;
                    const float cardY  = songVp.y + static_cast<float>(row) * kSongRowStep - m_songScrollPanel->GetScrollOffset();
                    const NormRect cardRect{ songVp.x + indent, cardY, std::max(0.05f, availW - indent), kSongRowHeight };
                    const NormRect starRect = SongCardStarRect(cardRect);
                    if (HitNormRect(starRect, mouse.x, mouse.y)) {
                        sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
                        FavoriteById(m_charts[chartIdx].id);
                        return;
                    }
                    Select(chartIdx);
                    if (e.button.clicks == 2) Start(m_options.mode);
                    return;
                }
            }
            return;
        }

        // 2. Tab 1 Leaderboard click (watch online/local replay or open player ProfileCardModal)
        if (m_selected >= 0 && m_rightTab == 1 && m_leaderboardScrollPanel) {
            const NormRect lbVp = LeaderboardViewport();
            if (IsInsidePanelViewport(*m_leaderboardScrollPanel, mouse.x, mouse.y, lbVp)) {
                DispatchPanelEvent(*m_leaderboardScrollPanel, e);
                const int count  = (m_leaderboardViewMode == 0)
                    ? std::min(50, static_cast<int>(m_localScores.size()))
                    : std::min(50, static_cast<int>(m_globalEntries.size()));
                const bool hasSb = (static_cast<float>(count) * kLbRowStep > lbVp.height + 1e-4f);
                const float rowW = std::max(0.08f, lbVp.width - (hasSb ? 0.018f : 0.006f));
                if (mouse.x <= lbVp.x + rowW && count > 0) {
                    const float localY = (mouse.y - lbVp.y) + m_leaderboardScrollPanel->GetScrollOffset();
                    const int rowIdx   = static_cast<int>(std::floor(localY / kLbRowStep));
                    const float inRow  = localY - static_cast<float>(rowIdx) * kLbRowStep;
                    if (rowIdx >= 0 && rowIdx < count && inRow <= kLbRowHeight) {
                        const float watchX = lbVp.x + rowW - 0.062f;
                        if (m_leaderboardViewMode == 0) {
                            const auto& rec = m_localScores[static_cast<size_t>(rowIdx)];
                            if (mouse.x >= watchX && ReplayFileExists(rec.replayFile)) {
                                sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
                                StartReplayFile(rec.replayFile);
                            }
                        } else {
                            const auto& row = m_globalEntries[static_cast<size_t>(rowIdx)];
                            if (row.hasReplay && mouse.x >= watchX) {
                                sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
                                WatchOnlineReplay(row);
                            } else if (!row.userId.empty() && m_profileModal) {
                                sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
                                m_profileModal->Open(row.userId, row.username);
                            }
                        }
                        return;
                    }
                }
                return;
            }
        }

        // 3. Tab 2 Practice Speed Track, Draggable NPS Handles, and Replay List
        if (m_selected >= 0 && m_rightTab == 2) {
            const NormRect spRect = SpeedTrackRect();
            if (HitNormRect(spRect, mouse.x, mouse.y)) {
                m_draggingSpeedTrack = true;
                const float frac    = std::clamp((mouse.x - spRect.x) / std::max(0.01f, spRect.width), 0.0f, 1.0f);
                const float snapped = std::clamp(std::round((0.50f + frac * 1.50f) * 20.0f) / 20.0f, 0.50f, 2.00f);
                if (m_options.mode == PlayMode::Standard && std::abs(snapped - 1.0f) > 1e-3f)
                    m_options.mode = PlayMode::Practice;
                m_options.rate = snapped;
                RefreshStartButtonLabel();
                m_rebuild = true;
                return;
            }

            const NormRect npsBox = PracticeNpsRect();
            if (m_chartEnd > 0 && HitNormRect(npsBox, mouse.x, mouse.y)) {
                if (m_options.mode == PlayMode::Standard) {
                    m_options.mode = PlayMode::Practice;
                    RefreshStartButtonLabel();
                    m_rebuild = true;
                }
                const float plotX  = npsBox.x + 0.009f;
                const float plotW  = std::max(0.02f, npsBox.width - 0.018f);
                const float durSec = std::max(1.0f, static_cast<float>(m_chartEnd) / 1000.0f);
                const int maxSec   = std::max(1, m_chartEnd / 1000);
                float sSec = 0.0f;
                float eSec = durSec;
                try { if (m_startInput) sSec = std::clamp(std::stof(m_startInput->GetText()), 0.0f, durSec); } catch (...) {}
                try {
                    if (m_endInput) {
                        const float rawE = std::stof(m_endInput->GetText());
                        eSec = (rawE <= 0.0f) ? durSec : std::clamp(rawE, sSec, durSec);
                    }
                } catch (...) {}
                const float hx1 = plotX + (sSec / durSec) * plotW;
                const float hx2 = plotX + (eSec / durSec) * plotW;
                m_draggingPracticeHandle = (std::abs(mouse.x - hx1) <= std::abs(mouse.x - hx2)) ? 1 : 2;
                const int sec = std::clamp(static_cast<int>(std::lround(std::clamp((mouse.x - plotX) / plotW, 0.0f, 1.0f) * durSec)), 0, maxSec);
                if (m_draggingPracticeHandle == 1 && m_startInput) {
                    const int curEnd = static_cast<int>(std::lround(eSec));
                    m_startInput->SetText(std::to_string(std::clamp(sec, 0, std::max(0, curEnd - 1))));
                } else if (m_draggingPracticeHandle == 2 && m_endInput) {
                    const int curStart = static_cast<int>(std::lround(sSec));
                    m_endInput->SetText(std::to_string(std::clamp(sec, curStart + 1, maxSec)));
                }
                return;
            }

            const NormRect repVp = ReplayListViewport();
            if (m_replayScrollPanel && IsInsidePanelViewport(*m_replayScrollPanel, mouse.x, mouse.y, repVp)) {
                DispatchPanelEvent(*m_replayScrollPanel, e);
                const int count  = static_cast<int>(m_localReplays.size());
                const bool hasSb = (static_cast<float>(count) * kReplayRowStep > repVp.height + 1e-4f);
                const float rowW = std::max(0.08f, repVp.width - (hasSb ? 0.018f : 0.006f));
                if (mouse.x <= repVp.x + rowW && count > 0) {
                    const float localY = (mouse.y - repVp.y) + m_replayScrollPanel->GetScrollOffset();
                    const int rowIdx   = static_cast<int>(std::floor(localY / kReplayRowStep));
                    const float inRow  = localY - static_cast<float>(rowIdx) * kReplayRowStep;
                    if (rowIdx >= 0 && rowIdx < count && inRow <= kReplayRowHeight) {
                        sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
                        StartReplayFile(m_localReplays[static_cast<size_t>(rowIdx)].path);
                        return;
                    }
                }
                return;
            }
        }
    }
}
}
