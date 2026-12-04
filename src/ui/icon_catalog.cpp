// icon_catalog.cpp — Cross-platform semantic UI icon catalog & 1:1 square slot math (zero SDL dependency)

#include "ui/icon_catalog.h"

#include <algorithm>
#include <array>
#include <cstddef>

namespace sakura::ui
{

namespace
{

constexpr IconMetadata kNoneMetadata{
    IconId::None,
    {},
    {},
    {}
};

constexpr std::array<IconMetadata, kIconCount> kIcons{{
    // Media & Transport
    { IconId::Play,         "play",          "resources/images/ui/icons/play.png",          "Play" },
    { IconId::Pause,        "pause",         "resources/images/ui/icons/pause.png",         "Pause" },
    { IconId::Stop,         "stop",          "resources/images/ui/icons/stop.png",          "Stop" },
    { IconId::Replay,       "replay",        "resources/images/ui/icons/replay.png",        "Replay" },
    { IconId::Volume,       "volume",        "resources/images/ui/icons/volume.png",        "Volume" },
    { IconId::MusicNote,    "music_note",    "resources/images/ui/icons/music_note.png",    "Music Note" },
    // Direction & Navigation
    { IconId::Back,         "back",          "resources/images/ui/icons/back.png",          "Back" },
    { IconId::Forward,      "forward",       "resources/images/ui/icons/forward.png",       "Forward" },
    { IconId::ChevronLeft,  "chevron_left",  "resources/images/ui/icons/chevron_left.png",  "Chevron Left" },
    { IconId::ChevronRight, "chevron_right", "resources/images/ui/icons/chevron_right.png", "Chevron Right" },
    { IconId::ChevronUp,    "chevron_up",    "resources/images/ui/icons/chevron_up.png",    "Chevron Up" },
    { IconId::ChevronDown,  "chevron_down",  "resources/images/ui/icons/chevron_down.png",  "Chevron Down" },
    { IconId::Home,         "home",          "resources/images/ui/icons/home.png",          "Home" },
    { IconId::External,     "external",      "resources/images/ui/icons/external.png",      "External Link" },
    // Status & Feedback
    { IconId::Check,        "check",         "resources/images/ui/icons/check.png",         "Check" },
    { IconId::Close,        "close",         "resources/images/ui/icons/close.png",         "Close" },
    { IconId::Warning,      "warning",       "resources/images/ui/icons/warning.png",       "Warning" },
    { IconId::Info,         "info",          "resources/images/ui/icons/info.png",          "Info" },
    { IconId::OnlineDot,    "online_dot",    "resources/images/ui/icons/online_dot.png",    "Online" },
    { IconId::OfflineRing,  "offline_ring",  "resources/images/ui/icons/offline_ring.png",  "Offline" },
    { IconId::SyncSpin,     "sync_spin",     "resources/images/ui/icons/sync_spin.png",     "Sync" },
    { IconId::Doctor,       "doctor",        "resources/images/ui/icons/doctor.png",        "Chart Doctor" },
    // Collection & Competitive
    { IconId::StarFilled,   "star_filled",   "resources/images/ui/icons/star_filled.png",   "Star Filled" },
    { IconId::StarOutline,  "star_outline",  "resources/images/ui/icons/star_outline.png",  "Star Outline" },
    { IconId::Sparkle,      "sparkle",       "resources/images/ui/icons/sparkle.png",       "Sparkle" },
    { IconId::Trophy,       "trophy",        "resources/images/ui/icons/trophy.png",        "Trophy" },
    { IconId::Crown,        "crown",         "resources/images/ui/icons/crown.png",         "Crown" },
    { IconId::RivalSwords,  "rival_swords",  "resources/images/ui/icons/rival_swords.png",  "Rival Swords" },
    { IconId::DanCrest,     "dan_crest",     "resources/images/ui/icons/dan_crest.png",     "Dan Crest" },
    // Tools & System
    { IconId::Search,       "search",        "resources/images/ui/icons/search.png",        "Search" },
    { IconId::Filter,       "filter",        "resources/images/ui/icons/filter.png",        "Filter" },
    { IconId::Sort,         "sort",          "resources/images/ui/icons/sort.png",          "Sort" },
    { IconId::Folder,       "folder",        "resources/images/ui/icons/folder.png",        "Folder" },
    { IconId::Download,     "download",      "resources/images/ui/icons/download.png",      "Download" },
    { IconId::Upload,       "upload",        "resources/images/ui/icons/upload.png",        "Upload" },
    { IconId::Settings,     "settings",      "resources/images/ui/icons/settings.png",      "Settings" },
    { IconId::Display,      "display",       "resources/images/ui/icons/display.png",       "Display" },
    { IconId::Controls,     "controls",      "resources/images/ui/icons/controls.png",      "Controls" },
    { IconId::Palette,      "palette",       "resources/images/ui/icons/palette.png",       "Palette" },
    { IconId::Data,         "data",          "resources/images/ui/icons/data.png",          "Data" },
    { IconId::Eye,          "eye",           "resources/images/ui/icons/eye.png",           "Show Password" },
    { IconId::EyeOff,       "eye_off",       "resources/images/ui/icons/eye_off.png",       "Hide Password" },
    { IconId::Lock,         "lock",          "resources/images/ui/icons/lock.png",          "Lock" },
    { IconId::EditPen,      "edit_pen",      "resources/images/ui/icons/edit_pen.png",      "Edit" }
}};

constexpr bool ValidateCatalogOrder() noexcept
{
    if constexpr (kIconCount != 44U)
        return false;
    for (std::size_t i = 0; i < kIconCount; ++i)
    {
        if (kIcons[i].id != static_cast<IconId>(i + 1U))
            return false;
        if (kIcons[i].slug.empty() || kIcons[i].assetPath.empty() || kIcons[i].a11yLabel.empty())
            return false;
    }
    return true;
}
static_assert(ValidateCatalogOrder(), "kIcons must match IconId enum order exactly");

} // namespace

const IconMetadata& GetIconMetadata(IconId id) noexcept
{
    const auto raw = static_cast<std::size_t>(id);
    if (raw == 0U || raw >= static_cast<std::size_t>(IconId::Count))
        return kNoneMetadata;
    return kIcons[raw - 1U];
}

const std::array<IconMetadata, kIconCount>& GetAllIcons() noexcept
{
    return kIcons;
}

LayoutRect ComputeSquareIconRect(LayoutRect slotRect,
                                 int screenWidth,
                                 int screenHeight,
                                 float scale) noexcept
{
    if (screenWidth <= 0 || screenHeight <= 0 || slotRect.width <= 0.0f || slotRect.height <= 0.0f)
        return LayoutRect{ slotRect.x, slotRect.y, 0.0f, 0.0f };

    const float sw = static_cast<float>(screenWidth);
    const float sh = static_cast<float>(screenHeight);
    const float pw = slotRect.width * sw;
    const float ph = slotRect.height * sh;
    const float sidePx = std::min(pw, ph) * std::clamp(scale, 0.05f, 4.0f);
    const float nw = sidePx / sw;
    const float nh = sidePx / sh;

    return LayoutRect{
        slotRect.x + (slotRect.width - nw) * 0.5f,
        slotRect.y + (slotRect.height - nh) * 0.5f,
        nw,
        nh
    };
}

} // namespace sakura::ui
