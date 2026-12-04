#pragma once

// icon_catalog.h — Cross-platform semantic UI icon catalog & 1:1 square slot math (zero SDL dependency)

#include "ui/scroll_layout_math.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace sakura::ui
{

enum class IconId : std::uint8_t
{
    None = 0,
    // Media & Transport
    Play,
    Pause,
    Stop,
    Replay,
    Volume,
    MusicNote,
    // Direction & Navigation
    Back,
    Forward,
    ChevronLeft,
    ChevronRight,
    ChevronUp,
    ChevronDown,
    Home,
    External,
    // Status & Feedback
    Check,
    Close,
    Warning,
    Info,
    OnlineDot,
    OfflineRing,
    SyncSpin,
    Doctor,
    // Collection & Competitive
    StarFilled,
    StarOutline,
    Sparkle,
    Trophy,
    Crown,
    RivalSwords,
    DanCrest,
    // Tools & System
    Search,
    Filter,
    Sort,
    Folder,
    Download,
    Upload,
    Settings,
    Display,
    Controls,
    Palette,
    Data,
    Eye,
    EyeOff,
    Lock,
    EditPen,

    Count
};

struct IconMetadata
{
    IconId           id = IconId::None;
    std::string_view slug;       // e.g. "play"
    std::string_view assetPath;  // e.g. "resources/images/ui/icons/play.png"
    std::string_view a11yLabel;  // e.g. "Play"
};

inline constexpr std::size_t kIconCount = static_cast<std::size_t>(IconId::Count) - 1U;

// Returns metadata for a given IconId (IconId::None returns an entry with empty slug/assetPath).
const IconMetadata& GetIconMetadata(IconId id) noexcept;

// Returns all 44 active icon metadata entries (Play .. EditPen).
const std::array<IconMetadata, kIconCount>& GetAllIcons() noexcept;

// Computes a centered normalized destination rectangle inside slotRect that projects to an exact 1:1 pixel square.
LayoutRect ComputeSquareIconRect(LayoutRect slotRect,
                                 int screenWidth,
                                 int screenHeight,
                                 float scale = 1.0f) noexcept;

} // namespace sakura::ui
