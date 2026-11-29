#include "gameplay_mods.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>
#include <utility>

namespace sakura::game
{

namespace
{

struct SplitMix32
{
    std::uint32_t state;

    constexpr explicit SplitMix32(std::uint32_t seed) noexcept
        : state(seed)
    {
    }

    constexpr std::uint32_t Next() noexcept
    {
        state += 0x9E3779B9u;
        std::uint32_t z = state;
        z = (z ^ (z >> 16)) * 0x85EBCA6Bu;
        z = (z ^ (z >> 13)) * 0xC2B2AE35u;
        z = z ^ (z >> 16);
        return z;
    }
};

constexpr float SmoothStep01(float t) noexcept
{
    const float clamped = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return clamped * clamped * (3.0f - 2.0f * clamped);
}

constexpr char AsciiLower(char ch) noexcept
{
    if (ch >= 'A' && ch <= 'Z')
        return static_cast<char>(ch - 'A' + 'a');
    return ch;
}

constexpr std::string_view TrimAsciiWhitespace(std::string_view sv) noexcept
{
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n'))
        sv.remove_prefix(1);
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n'))
        sv.remove_suffix(1);
    return sv;
}

constexpr bool EqualsIgnoreCase(std::string_view lhs, std::string_view rhs) noexcept
{
    if (lhs.size() != rhs.size())
        return false;
    for (std::size_t i = 0; i < lhs.size(); ++i)
    {
        if (AsciiLower(lhs[i]) != AsciiLower(rhs[i]))
            return false;
    }
    return true;
}

} // namespace

std::uint32_t EnsureNonZeroModSeed(std::uint32_t seed, std::uint64_t entropyHint) noexcept
{
    if (seed != 0u)
        return seed;

    std::uint64_t z = entropyHint + 0x9E3779B97F4A7C15ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    z = z ^ (z >> 31);
    const auto mixed = static_cast<std::uint32_t>((z >> 32) ^ (z & 0xFFFFFFFFull));
    return mixed != 0u ? mixed : 0x6D2B79F5u;
}

std::uint32_t SanitizeModFlags(std::uint32_t rawFlags, bool forSeasonMatch) noexcept
{
    std::uint32_t flags = rawFlags & ModBit(ModFlags::AllKnownMask);
    if (forSeasonMatch)
        flags &= ~ModBit(ModFlags::Random);
    return flags;
}

std::array<int, 4> BuildRandomLanePermutation(std::uint32_t seed) noexcept
{
    constexpr std::array<int, 4> kIdentity = {0, 1, 2, 3};
    SplitMix32 rng(EnsureNonZeroModSeed(seed));
    for (int attempt = 0; attempt < 64; ++attempt)
    {
        std::array<int, 4> perm = kIdentity;
        for (int i = 3; i >= 1; --i)
        {
            const std::uint32_t j = rng.Next() % static_cast<std::uint32_t>(i + 1);
            std::swap(perm[static_cast<std::size_t>(i)], perm[static_cast<std::size_t>(j)]);
        }
        if (perm != kIdentity)
            return perm;
    }
    return {3, 2, 1, 0};
}

void ApplyModsToChart(ChartData& chart, std::uint32_t modFlags, std::uint32_t modSeed) noexcept
{
    const bool applyMirror = HasMod(modFlags, ModFlags::Mirror);
    const bool applyRandom = HasMod(modFlags, ModFlags::Random);
    if (!applyMirror && !applyRandom)
        return;

    if (applyMirror)
    {
        for (auto& note : chart.keyboardNotes)
        {
            if (note.lane >= 0 && note.lane < kStandardLaneCount)
                note.lane = (kStandardLaneCount - 1) - note.lane;
        }

        for (auto& note : chart.mouseNotes)
        {
            note.x = 1.0f - note.x;
            for (auto& waypoint : note.sliderPath)
                waypoint.first = 1.0f - waypoint.first;
            if (note.requireLane >= 0 && note.requireLane < kStandardLaneCount)
                note.requireLane = (kStandardLaneCount - 1) - note.requireLane;
        }
    }

    if (applyRandom)
    {
        const auto perm = BuildRandomLanePermutation(modSeed);
        for (auto& note : chart.keyboardNotes)
        {
            if (note.lane >= 0 && note.lane < kStandardLaneCount)
                note.lane = perm[static_cast<std::size_t>(note.lane)];
        }

        for (auto& note : chart.mouseNotes)
        {
            if (note.requireLane >= 0 && note.requireLane < kStandardLaneCount)
                note.requireLane = perm[static_cast<std::size_t>(note.requireLane)];
        }
    }

    auto byTimeAsc = [](const auto& lhs, const auto& rhs) noexcept {
        return lhs.time < rhs.time;
    };
    if (!std::is_sorted(chart.keyboardNotes.begin(), chart.keyboardNotes.end(), byTimeAsc))
        std::stable_sort(chart.keyboardNotes.begin(), chart.keyboardNotes.end(), byTimeAsc);
    if (!std::is_sorted(chart.mouseNotes.begin(), chart.mouseNotes.end(), byTimeAsc))
        std::stable_sort(chart.mouseNotes.begin(), chart.mouseNotes.end(), byTimeAsc);
}

float ComputeModNoteAlpha(std::uint32_t modFlags, float normalizedProgress) noexcept
{
    const bool hidden = HasMod(modFlags, ModFlags::Hidden);
    const bool fadeIn = HasMod(modFlags, ModFlags::FadeIn);
    if (!hidden && !fadeIn)
        return 1.0f;

    const float p = std::isfinite(normalizedProgress)
        ? std::clamp(normalizedProgress, 0.0f, 1.0f)
        : 0.0f;

    float alpha = 1.0f;
    if (hidden)
    {
        float alphaHidden = 1.0f;
        if (p >= 0.70f)
            alphaHidden = 0.0f;
        else if (p > 0.42f)
            alphaHidden = 1.0f - SmoothStep01((p - 0.42f) / (0.70f - 0.42f));
        alpha = std::min(alpha, alphaHidden);
    }

    if (fadeIn)
    {
        float alphaFadeIn = 1.0f;
        if (p <= 0.25f)
            alphaFadeIn = 0.0f;
        else if (p < 0.52f)
            alphaFadeIn = SmoothStep01((p - 0.25f) / (0.52f - 0.25f));
        alpha = std::min(alpha, alphaFadeIn);
    }

    return alpha;
}

std::string FormatModBadge(std::uint32_t modFlags, std::string_view separator)
{
    struct BadgeDef
    {
        ModFlags         flag;
        std::string_view code;
    };

    constexpr std::array<BadgeDef, 6> kBadges = {{
        {ModFlags::Mirror, "MR"},
        {ModFlags::Random, "RD"},
        {ModFlags::Hidden, "HD"},
        {ModFlags::FadeIn, "FI"},
        {ModFlags::SuddenDeath, "SD"},
        {ModFlags::AllPerfectTrial, "AP"},
    }};

    std::string out;
    for (const auto& entry : kBadges)
    {
        if (HasMod(modFlags, entry.flag))
        {
            if (!out.empty())
                out.append(separator);
            out.append(entry.code);
        }
    }
    return out;
}

ModEligibility EvaluateModEligibility(std::uint32_t modFlags,
                                      float playbackRate,
                                      bool assisted,
                                      bool failedByMod)
{
    const bool hasUnknownBits = (modFlags & ~ModBit(ModFlags::AllKnownMask)) != 0u;
    const std::uint32_t knownFlags = modFlags & ModBit(ModFlags::AllKnownMask);

    ModEligibility eligibility;
    eligibility.hasRandomBadge = HasMod(knownFlags, ModFlags::Random);
    eligibility.modBadge       = FormatModBadge(knownFlags, "+");

    const bool standardRate = std::isfinite(playbackRate) && std::abs(playbackRate - 1.0f) < 0.01f;
    if (assisted || failedByMod || !standardRate || hasUnknownBits)
    {
        eligibility.rankedEligible = false;
        eligibility.seasonEligible = false;
        return eligibility;
    }

    eligibility.rankedEligible = true;
    eligibility.seasonEligible = !eligibility.hasRandomBadge;
    return eligibility;
}

HudAnchorPreset ParseHudAnchorPreset(std::string_view key) noexcept
{
    const auto trimmed = TrimAsciiWhitespace(key);
    if (EqualsIgnoreCase(trimmed, "above_keyboard") || EqualsIgnoreCase(trimmed, "abovekeyboard"))
        return HudAnchorPreset::AboveKeyboard;
    if (EqualsIgnoreCase(trimmed, "mouse_center") || EqualsIgnoreCase(trimmed, "mousecenter"))
        return HudAnchorPreset::MouseCenter;
    if (EqualsIgnoreCase(trimmed, "minimal"))
        return HudAnchorPreset::Minimal;
    return HudAnchorPreset::CenterStage;
}

const char* HudAnchorPresetToKey(HudAnchorPreset preset) noexcept
{
    switch (preset)
    {
    case HudAnchorPreset::CenterStage:
        return "center_stage";
    case HudAnchorPreset::AboveKeyboard:
        return "above_keyboard";
    case HudAnchorPreset::MouseCenter:
        return "mouse_center";
    case HudAnchorPreset::Minimal:
        return "minimal";
    }
    return "center_stage";
}

HudAnchorLayout ComputeHudAnchorLayout(HudAnchorPreset preset) noexcept
{
    switch (preset)
    {
    case HudAnchorPreset::CenterStage:
        return {0.425f, 0.42f, 0.425f, 0.50f, 1.00f, 0.95f, true};
    case HudAnchorPreset::AboveKeyboard:
        return {0.225f, 0.53f, 0.225f, 0.61f, 0.95f, 0.92f, true};
    case HudAnchorPreset::MouseCenter:
        return {0.700f, 0.46f, 0.700f, 0.53f, 0.90f, 0.62f, true};
    case HudAnchorPreset::Minimal:
        return {0.425f, 0.085f, 0.425f, 0.135f, 0.72f, 0.85f, false};
    }
    return {0.425f, 0.42f, 0.425f, 0.50f, 1.00f, 0.95f, true};
}

PaceTargetMode ParsePaceTargetMode(std::string_view key) noexcept
{
    const auto trimmed = TrimAsciiWhitespace(key);
    if (EqualsIgnoreCase(trimmed, "s"))
        return PaceTargetMode::S;
    if (EqualsIgnoreCase(trimmed, "ss"))
        return PaceTargetMode::SS;
    if (EqualsIgnoreCase(trimmed, "pb"))
        return PaceTargetMode::PB;
    return PaceTargetMode::Off;
}

const char* PaceTargetModeToKey(PaceTargetMode mode) noexcept
{
    switch (mode)
    {
    case PaceTargetMode::Off:
        return "off";
    case PaceTargetMode::S:
        return "s";
    case PaceTargetMode::SS:
        return "ss";
    case PaceTargetMode::PB:
        return "pb";
    }
    return "off";
}

PaceDeltaResult ComputeTargetPaceDelta(PaceTargetMode mode,
                                       float currentAccuracy,
                                       int currentScore,
                                       int judgedCount,
                                       int totalCount,
                                       bool hasPb,
                                       float pbAccuracy,
                                       int pbScore)
{
    PaceDeltaResult result;
    if (mode == PaceTargetMode::Off)
        return result;

    const float safeCurrentAcc = std::isfinite(currentAccuracy) ? currentAccuracy : 0.0f;
    const int safeJudged = std::max(0, judgedCount);
    const int safeTotal = std::max(1, totalCount);
    const double ratio = std::clamp(static_cast<double>(safeJudged) / static_cast<double>(safeTotal), 0.0, 1.0);

    result.visible = true;
    int targetFullScore = 950000;

    if (mode == PaceTargetMode::SS)
    {
        result.effectiveMode         = PaceTargetMode::SS;
        result.degradedFromMissingPb = false;
        result.targetAccuracy        = 99.0f;
        targetFullScore              = 990000;
    }
    else if (mode == PaceTargetMode::PB)
    {
        const bool validPb = hasPb && std::isfinite(pbAccuracy) && (pbAccuracy > 0.0f || pbScore > 0);
        if (validPb)
        {
            result.effectiveMode         = PaceTargetMode::PB;
            result.degradedFromMissingPb = false;
            result.targetAccuracy        = pbAccuracy;
            targetFullScore              = std::max(0, pbScore);
        }
        else
        {
            result.effectiveMode         = PaceTargetMode::S;
            result.degradedFromMissingPb = true;
            result.targetAccuracy        = 95.0f;
            targetFullScore              = 950000;
        }
    }
    else
    {
        result.effectiveMode         = PaceTargetMode::S;
        result.degradedFromMissingPb = false;
        result.targetAccuracy        = 95.0f;
        targetFullScore              = 950000;
    }

    result.deltaAccuracy    = safeCurrentAcc - result.targetAccuracy;
    result.expectedScoreNow = static_cast<int>(std::lround(static_cast<double>(targetFullScore) * ratio));
    result.deltaScore       = currentScore - result.expectedScoreNow;

    const double roundedDelta = std::round(static_cast<double>(result.deltaAccuracy) * 100.0) / 100.0;
    const double normalizedDelta = std::abs(roundedDelta) < 0.005 ? 0.0 : roundedDelta;

    std::ostringstream oss;
    oss.imbue(std::locale::classic());
    oss << (normalizedDelta >= 0.0 ? '+' : '-')
        << std::fixed << std::setprecision(2) << std::abs(normalizedDelta) << '%';
    if (result.degradedFromMissingPb)
    {
        oss << " \xC2\xB7 Target: S (No PB)";
    }
    else
    {
        switch (result.effectiveMode)
        {
        case PaceTargetMode::SS:
            oss << " (SS)";
            break;
        case PaceTargetMode::PB:
            oss << " (PB)";
            break;
        case PaceTargetMode::S:
        case PaceTargetMode::Off:
            oss << " (S)";
            break;
        }
    }
    result.label = oss.str();
    return result;
}

PaceDeltaResult ComputeTargetPaceDelta(PaceTargetMode mode,
                                       float currentAccuracy,
                                       int currentScore,
                                       int judgedCount,
                                       int totalCount,
                                       float pbAccuracy,
                                       int pbScore)
{
    const bool hasPb = std::isfinite(pbAccuracy) && (pbAccuracy > 0.0f || pbScore > 0);
    return ComputeTargetPaceDelta(mode, currentAccuracy, currentScore, judgedCount, totalCount, hasPb, pbAccuracy, pbScore);
}

} // namespace sakura::game
