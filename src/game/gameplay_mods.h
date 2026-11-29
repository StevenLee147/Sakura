#pragma once

#include "chart.h"

#include <array>
#include <concepts>
#include <cstdint>
#include <string>
#include <string_view>

namespace sakura::game
{

enum class ModFlags : std::uint32_t
{
    None            = 0u,
    Mirror          = 1u << 0,
    Random          = 1u << 1,
    Hidden          = 1u << 2,
    FadeIn          = 1u << 3,
    SuddenDeath     = 1u << 4,
    AllPerfectTrial = 1u << 5,
    AllKnownMask    = (1u << 6) - 1u
};

inline constexpr std::uint32_t ModBit(ModFlags mod) noexcept
{
    return static_cast<std::uint32_t>(mod);
}

inline constexpr ModFlags operator|(ModFlags lhs, ModFlags rhs) noexcept
{
    return static_cast<ModFlags>(ModBit(lhs) | ModBit(rhs));
}

inline constexpr ModFlags operator&(ModFlags lhs, ModFlags rhs) noexcept
{
    return static_cast<ModFlags>(ModBit(lhs) & ModBit(rhs));
}

inline constexpr ModFlags operator^(ModFlags lhs, ModFlags rhs) noexcept
{
    return static_cast<ModFlags>(ModBit(lhs) ^ ModBit(rhs));
}

inline constexpr ModFlags operator~(ModFlags mod) noexcept
{
    return static_cast<ModFlags>(~ModBit(mod));
}

inline constexpr ModFlags& operator|=(ModFlags& lhs, ModFlags rhs) noexcept
{
    lhs = lhs | rhs;
    return lhs;
}

inline constexpr ModFlags& operator&=(ModFlags& lhs, ModFlags rhs) noexcept
{
    lhs = lhs & rhs;
    return lhs;
}

inline constexpr ModFlags& operator^=(ModFlags& lhs, ModFlags rhs) noexcept
{
    lhs = lhs ^ rhs;
    return lhs;
}

inline constexpr std::uint32_t operator|(std::uint32_t lhs, ModFlags rhs) noexcept
{
    return lhs | ModBit(rhs);
}

inline constexpr std::uint32_t operator|(ModFlags lhs, std::uint32_t rhs) noexcept
{
    return ModBit(lhs) | rhs;
}

inline constexpr std::uint32_t operator&(std::uint32_t lhs, ModFlags rhs) noexcept
{
    return lhs & ModBit(rhs);
}

inline constexpr std::uint32_t operator&(ModFlags lhs, std::uint32_t rhs) noexcept
{
    return ModBit(lhs) & rhs;
}

inline constexpr std::uint32_t operator^(std::uint32_t lhs, ModFlags rhs) noexcept
{
    return lhs ^ ModBit(rhs);
}

inline constexpr std::uint32_t operator^(ModFlags lhs, std::uint32_t rhs) noexcept
{
    return ModBit(lhs) ^ rhs;
}

inline constexpr std::uint32_t& operator|=(std::uint32_t& lhs, ModFlags rhs) noexcept
{
    lhs |= ModBit(rhs);
    return lhs;
}

inline constexpr std::uint32_t& operator&=(std::uint32_t& lhs, ModFlags rhs) noexcept
{
    lhs &= ModBit(rhs);
    return lhs;
}

inline constexpr std::uint32_t& operator^=(std::uint32_t& lhs, ModFlags rhs) noexcept
{
    lhs ^= ModBit(rhs);
    return lhs;
}

inline constexpr bool HasMod(std::uint32_t flags, ModFlags mod) noexcept
{
    return (flags & static_cast<std::uint32_t>(mod)) != 0u;
}

inline constexpr bool HasMod(ModFlags flags, ModFlags mod) noexcept
{
    return (ModBit(flags) & ModBit(mod)) != 0u;
}

enum class HudAnchorPreset
{
    CenterStage   = 0,
    AboveKeyboard = 1,
    MouseCenter   = 2,
    Minimal       = 3
};

enum class PaceTargetMode
{
    Off = 0,
    S   = 1,
    SS  = 2,
    PB  = 3
};

struct HudAnchorLayout
{
    float comboX         = 0.425f;
    float comboY         = 0.42f;
    float judgeX         = 0.425f;
    float judgeY         = 0.50f;
    float fontScale      = 1.0f;
    float alpha          = 0.95f;
    bool  allowPopBounce = true;
};

struct PaceDeltaResult
{
    bool           visible               = false;
    PaceTargetMode effectiveMode         = PaceTargetMode::Off;
    bool           degradedFromMissingPb = false;
    float          targetAccuracy        = 95.0f;
    float          deltaAccuracy         = 0.0f;
    int            expectedScoreNow      = 0;
    int            deltaScore            = 0;
    std::string    label;
};

struct ModEligibility
{
    bool        rankedEligible = true;
    bool        seasonEligible = true;
    bool        hasRandomBadge = false;
    std::string modBadge;
};

std::uint32_t EnsureNonZeroModSeed(std::uint32_t seed,
                                   std::uint64_t entropyHint = 0x9E3779B97F4A7C15ull) noexcept;

std::uint32_t SanitizeModFlags(std::uint32_t rawFlags, bool forSeasonMatch = false) noexcept;

std::array<int, 4> BuildRandomLanePermutation(std::uint32_t seed) noexcept;

void ApplyModsToChart(ChartData& chart, std::uint32_t modFlags, std::uint32_t modSeed = 0) noexcept;

float ComputeModNoteAlpha(std::uint32_t modFlags, float normalizedProgress) noexcept;

std::string FormatModBadge(std::uint32_t modFlags, std::string_view separator = "+");

ModEligibility EvaluateModEligibility(std::uint32_t modFlags,
                                      float playbackRate,
                                      bool assisted,
                                      bool failedByMod = false);

template <typename T>
    requires std::same_as<T, ModFlags>
inline std::uint32_t SanitizeModFlags(T rawFlags, bool forSeasonMatch = false) noexcept
{
    return SanitizeModFlags(ModBit(rawFlags), forSeasonMatch);
}

template <typename T>
    requires std::same_as<T, ModFlags>
inline void ApplyModsToChart(ChartData& chart, T modFlags, std::uint32_t modSeed = 0) noexcept
{
    ApplyModsToChart(chart, ModBit(modFlags), modSeed);
}

template <typename T>
    requires std::same_as<T, ModFlags>
inline float ComputeModNoteAlpha(T modFlags, float normalizedProgress) noexcept
{
    return ComputeModNoteAlpha(ModBit(modFlags), normalizedProgress);
}

template <typename T>
    requires std::same_as<T, ModFlags>
inline std::string FormatModBadge(T modFlags, std::string_view separator = "+")
{
    return FormatModBadge(ModBit(modFlags), separator);
}

template <typename T>
    requires std::same_as<T, ModFlags>
inline ModEligibility EvaluateModEligibility(T modFlags,
                                             float playbackRate,
                                             bool assisted,
                                             bool failedByMod = false)
{
    return EvaluateModEligibility(ModBit(modFlags), playbackRate, assisted, failedByMod);
}

HudAnchorPreset ParseHudAnchorPreset(std::string_view key) noexcept;
const char* HudAnchorPresetToKey(HudAnchorPreset preset) noexcept;
HudAnchorLayout ComputeHudAnchorLayout(HudAnchorPreset preset) noexcept;

PaceTargetMode ParsePaceTargetMode(std::string_view key) noexcept;
const char* PaceTargetModeToKey(PaceTargetMode mode) noexcept;

PaceDeltaResult ComputeTargetPaceDelta(PaceTargetMode mode,
                                       float currentAccuracy,
                                       int currentScore,
                                       int judgedCount,
                                       int totalCount,
                                       bool hasPb,
                                       float pbAccuracy,
                                       int pbScore);

PaceDeltaResult ComputeTargetPaceDelta(PaceTargetMode mode,
                                       float currentAccuracy,
                                       int currentScore,
                                       int judgedCount,
                                       int totalCount,
                                       float pbAccuracy,
                                       int pbScore);

inline PaceDeltaResult ComputeTargetPaceDelta(PaceTargetMode mode,
                                              float currentAccuracy,
                                              int currentScore,
                                              int judgedCount,
                                              int totalCount,
                                              bool hasPb = false)
{
    return ComputeTargetPaceDelta(mode, currentAccuracy, currentScore, judgedCount, totalCount, hasPb, 0.0f, 0);
}

} // namespace sakura::game
