// tests/test_v460_navigation_tooltips_palette.cpp — v4.6.0 FocusNavigator, ComputeTooltipPlacement & ScoreCommandMatch tests
// Pure C++20 cross-platform unit tests (zero SDL headers/dependencies; Windows MSVC /W4 /WX & Linux GCC compatible)

#include "test_framework.h"

#include "ui/focus_navigator.h"
#include "ui/scroll_layout_math.h"
#include "utils/encoding.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

using sakura::tests::Matchers::WithinAbs;
using sakura::ui::ComputeSafeAspectViewport;
using sakura::ui::ComputeTooltipPlacement;
using sakura::ui::FocusableNode;
using sakura::ui::FocusDirection;
using sakura::ui::FocusNavigator;
using sakura::ui::FocusPoint;
using sakura::ui::LayoutRect;
using sakura::ui::ScoreCommandMatch;

namespace
{

bool IsFiniteRect(const LayoutRect& r) noexcept
{
    return std::isfinite(r.x) && std::isfinite(r.y) &&
           std::isfinite(r.width) && std::isfinite(r.height);
}

struct MockPaletteEntry
{
    std::string_view id;
    std::string_view title;
    std::string_view keywords;
};

std::string_view TopCommandIdForQuery(std::span<const MockPaletteEntry> catalog,
                                      std::string_view query)
{
    int              bestScore = 0;
    std::string_view bestId{};
    for (const MockPaletteEntry& item : catalog)
    {
        const int score = ScoreCommandMatch(query, item.title, item.keywords);
        if (score > bestScore)
        {
            bestScore = score;
            bestId    = item.id;
        }
    }
    return bestId;
}

} // namespace

TEST_CASE("v4.6.0 FocusNavigator: deterministic StepTab closed permutation, disabled skipping, and SetNodes focus preservation",
          "[ui][focus][navigation][v460]")
{
    FocusNavigator nav;
    REQUIRE(nav.GetFocusedId() == -1);
    REQUIRE(!nav.IsKeyboardFocusVisible());
    REQUIRE(nav.FindNode(0) == nullptr);
    REQUIRE(nav.FindNode(-1) == nullptr);
    REQUIRE(nav.StepTab(false) == -1);
    REQUIRE(nav.StepTab(true) == -1);
    REQUIRE(nav.StepDirection(FocusDirection::Down) == -1);
    REQUIRE(!nav.IsKeyboardFocusVisible());

    // Scrambled order across groups, rows, columns, and disabled controls
    const std::array<FocusableNode, 8> kNodes = { {
        { 202, LayoutRect{ 0.65f, 0.40f, 0.12f, 0.05f }, 2, true  },
        { 102, LayoutRect{ 0.35f, 0.20f, 0.12f, 0.05f }, 1, true  },
        { 999, LayoutRect{ 0.10f, 0.10f, 0.12f, 0.05f }, 0, false }, // disabled
        { 101, LayoutRect{ 0.10f, 0.20f, 0.12f, 0.05f }, 1, true  },
        { 100, LayoutRect{ 0.50f, 0.08f, 0.12f, 0.05f }, 0, true  },
        { 888, LayoutRect{ 0.20f, 0.20f, 0.12f, 0.05f }, 1, false }, // disabled
        { 201, LayoutRect{ 0.65f, 0.15f, 0.12f, 0.05f }, 2, true  },
        { 103, LayoutRect{ 0.10f, 0.55f, 0.12f, 0.05f }, 1, true  },
    } };

    nav.SetNodes(kNodes);
    REQUIRE(nav.GetFocusedId() == -1);
    REQUIRE(!nav.IsKeyboardFocusVisible());
    REQUIRE(nav.FindNode(101) != nullptr);
    REQUIRE(nav.FindNode(999) != nullptr);
    REQUIRE(nav.FindNode(777) == nullptr);

    // Expected deterministic sort by (groupOrder, bounds.y, bounds.x), skipping !enabled:
    //   100 (group 0, y=0.08, x=0.50)
    //   101 (group 1, y=0.20, x=0.10)
    //   102 (group 1, y=0.20, x=0.35)
    //   103 (group 1, y=0.55, x=0.10)
    //   201 (group 2, y=0.15, x=0.65)
    //   202 (group 2, y=0.40, x=0.65)
    constexpr std::array<int, 6> kExpectedOrder = { 100, 101, 102, 103, 201, 202 };

    // Forward Tab forms a complete closed cycle
    for (std::size_t cycle = 0U; cycle < 2U; ++cycle)
    {
        for (const int expectedId : kExpectedOrder)
        {
            REQUIRE(nav.StepTab(false) == expectedId);
            REQUIRE(nav.GetFocusedId() == expectedId);
            REQUIRE(nav.IsKeyboardFocusVisible());
        }
    }

    // Currently at 202 (last in order); one more forward step wraps to 100
    REQUIRE(nav.StepTab(false) == 100);

    // Reverse Shift+Tab forms the exact inverse closed cycle
    constexpr std::array<int, 6> kExpectedReverse = { 202, 201, 103, 102, 101, 100 };
    for (const int expectedId : kExpectedReverse)
    {
        REQUIRE(nav.StepTab(true) == expectedId);
        REQUIRE(nav.GetFocusedId() == expectedId);
        REQUIRE(nav.IsKeyboardFocusVisible());
    }

    // Mouse pointer hides ring while preserving focused ID; next keyboard step wakes ring
    nav.OnPointerMoved();
    REQUIRE(nav.GetFocusedId() == 100);
    REQUIRE(!nav.IsKeyboardFocusVisible());
    REQUIRE(nav.StepTab(false) == 101);
    REQUIRE(nav.IsKeyboardFocusVisible());

    // SetFocusedId ignores disabled/non-existent IDs and supports showRing=false
    nav.SetFocusedId(999, true);
    REQUIRE(nav.GetFocusedId() == 101);
    nav.SetFocusedId(201, false);
    REQUIRE(nav.GetFocusedId() == 201);
    REQUIRE(!nav.IsKeyboardFocusVisible());
    nav.SetFocusedId(201, true);
    REQUIRE(nav.IsKeyboardFocusVisible());

    // SetNodes preserves m_focusedId when still enabled, resets to -1 when disabled or removed
    std::vector<FocusableNode> updated(kNodes.begin(), kNodes.end());
    nav.SetNodes(updated);
    REQUIRE(nav.GetFocusedId() == 201);

    for (FocusableNode& n : updated)
    {
        if (n.id == 201)
        {
            n.enabled = false;
        }
    }
    nav.SetNodes(updated);
    REQUIRE(nav.GetFocusedId() == -1);
    REQUIRE(!nav.IsKeyboardFocusVisible());

    // Shift+Tab from unfocused (-1) starts at the last enabled item (202)
    REQUIRE(nav.StepTab(true) == 202);

    nav.Clear();
    REQUIRE(nav.GetFocusedId() == -1);
    REQUIRE(!nav.IsKeyboardFocusVisible());
    REQUIRE(nav.FindNode(202) == nullptr);
}

TEST_CASE("v4.6.0 FocusNavigator: 2D cone metric (d_primary + 2.4 * d_ortho), disabled jump, and opposite-edge wrap-around",
          "[ui][focus][spatial][v460]")
{
    // 1. 3x3 grid with center cell (id=4) disabled:
    //    0  1  2   (y = 0.10)
    //    3 [X] 5   (y = 0.45)
    //    6  7  8   (y = 0.80)
    const std::array<FocusableNode, 9> kGrid = { {
        { 0, LayoutRect{ 0.10f, 0.10f, 0.10f, 0.06f }, 0, true  },
        { 1, LayoutRect{ 0.45f, 0.10f, 0.10f, 0.06f }, 0, true  },
        { 2, LayoutRect{ 0.80f, 0.10f, 0.10f, 0.06f }, 0, true  },
        { 3, LayoutRect{ 0.10f, 0.45f, 0.10f, 0.06f }, 0, true  },
        { 4, LayoutRect{ 0.45f, 0.45f, 0.10f, 0.06f }, 0, false }, // disabled center
        { 5, LayoutRect{ 0.80f, 0.45f, 0.10f, 0.06f }, 0, true  },
        { 6, LayoutRect{ 0.10f, 0.80f, 0.10f, 0.06f }, 0, true  },
        { 7, LayoutRect{ 0.45f, 0.80f, 0.10f, 0.06f }, 0, true  },
        { 8, LayoutRect{ 0.80f, 0.80f, 0.10f, 0.06f }, 0, true  },
    } };

    FocusNavigator nav;
    nav.SetNodes(kGrid);

    // First directional step from unfocused picks deterministic entry
    REQUIRE(nav.StepDirection(FocusDirection::Right) == 0);
    REQUIRE(nav.IsKeyboardFocusVisible());

    // Top row traversal + right-edge wrap-around back to id=0
    REQUIRE(nav.StepDirection(FocusDirection::Right) == 1);
    REQUIRE(nav.StepDirection(FocusDirection::Right) == 2);
    REQUIRE(nav.StepDirection(FocusDirection::Right) == 0);
    // Left-edge wrap-around back to id=2
    REQUIRE(nav.StepDirection(FocusDirection::Left) == 2);

    // Right column vertical traversal + bottom/top wrap-around
    REQUIRE(nav.StepDirection(FocusDirection::Down) == 5);
    REQUIRE(nav.StepDirection(FocusDirection::Down) == 8);
    REQUIRE(nav.StepDirection(FocusDirection::Down) == 2);
    REQUIRE(nav.StepDirection(FocusDirection::Up) == 8);

    // Disabled center cell (id=4) is cleanly skipped in all 4 directions
    nav.SetFocusedId(1, true);
    REQUIRE(nav.StepDirection(FocusDirection::Down) == 7);
    REQUIRE(nav.StepDirection(FocusDirection::Up) == 1);

    nav.SetFocusedId(3, true);
    REQUIRE(nav.StepDirection(FocusDirection::Right) == 5);
    REQUIRE(nav.StepDirection(FocusDirection::Left) == 3);

    // 2. Irregular asymmetric button matrix verifying (d_primary + 2.4f * d_ortho):
    //    Origin id=10 center = (0.20, 0.50)
    //    id=11 center = (0.55, 0.50) -> d_primary=0.35, d_ortho=0.00 -> score = 0.35
    //    id=12 center = (0.30, 0.70) -> d_primary=0.10, d_ortho=0.20 -> score = 0.10 + 0.48 = 0.58
    //    id=13 center = (0.20, 0.25) -> dot = 0.0 (purely orthogonal -> excluded from Right half-plane)
    std::array<FocusableNode, 4> irregular = { {
        { 10, LayoutRect{ 0.15f, 0.47f, 0.10f, 0.06f }, 0, true },
        { 11, LayoutRect{ 0.50f, 0.47f, 0.10f, 0.06f }, 0, true },
        { 12, LayoutRect{ 0.25f, 0.67f, 0.10f, 0.06f }, 0, true },
        { 13, LayoutRect{ 0.15f, 0.22f, 0.10f, 0.06f }, 0, true },
    } };

    nav.SetNodes(irregular);
    nav.SetFocusedId(10, true);
    // Aligned button id=11 beats closer-in-X but diagonally skewed id=12
    REQUIRE(nav.StepDirection(FocusDirection::Right) == 11);

    // When id=11 is disabled, id=12 is the remaining forward candidate in Right half-plane
    irregular[1].enabled = false;
    nav.SetNodes(irregular);
    nav.SetFocusedId(10, true);
    REQUIRE(nav.StepDirection(FocusDirection::Right) == 12);

    // Purely horizontal strip: pressing Up/Down with zero vertical candidates preserves current focus
    const std::array<FocusableNode, 2> kHorizontalOnly = { {
        { 30, LayoutRect{ 0.20f, 0.50f, 0.10f, 0.05f }, 0, true },
        { 31, LayoutRect{ 0.60f, 0.50f, 0.10f, 0.05f }, 0, true },
    } };
    nav.SetNodes(kHorizontalOnly);
    nav.SetFocusedId(30, true);
    REQUIRE(nav.StepDirection(FocusDirection::Up) == 30);
    REQUIRE(nav.StepDirection(FocusDirection::Down) == 30);
    REQUIRE(nav.StepDirection(FocusDirection::Right) == 31);
    REQUIRE(nav.StepDirection(FocusDirection::Right) == 30);
}

TEST_CASE("v4.6.0 ComputeTooltipPlacement: four-corner anti-overflow, edge flips, and viewport clamping",
          "[ui][tooltip][layout][v460]")
{
    constexpr LayoutRect kDefaultSafe{ 0.01f, 0.01f, 0.98f, 0.98f };
    constexpr float      kBoxW = 0.24f;
    constexpr float      kBoxH = 0.12f;
    constexpr float      kOffX = 0.014f;
    constexpr float      kOffY = 0.022f;

    // 1. Roadmap 4.2.2 mandatory 4-corner extreme assertions: x >= 0.01, y >= 0.01, x+w <= 0.99, y+h <= 0.99
    constexpr std::array<FocusPoint, 4> kExtremeCorners = { {
        { 0.00f, 0.00f },
        { 0.99f, 0.01f },
        { 0.01f, 0.99f },
        { 0.99f, 0.99f },
    } };

    for (const FocusPoint& corner : kExtremeCorners)
    {
        const LayoutRect placed = ComputeTooltipPlacement(corner, kBoxW, kBoxH, kDefaultSafe, kOffX, kOffY);
        REQUIRE(IsFiniteRect(placed));
        REQUIRE_THAT(placed.width, WithinAbs(kBoxW, 1e-6));
        REQUIRE_THAT(placed.height, WithinAbs(kBoxH, 1e-6));
        REQUIRE(placed.x >= 0.01f);
        REQUIRE(placed.y >= 0.01f);
        REQUIRE(placed.x + placed.width <= 0.99f);
        REQUIRE(placed.y + placed.height <= 0.99f);
    }

    // 2. Exact placement & flip formulas
    // Center anchor -> default bottom-right offset (anchor.x + offsetX, anchor.y + offsetY)
    const LayoutRect normal = ComputeTooltipPlacement(FocusPoint{ 0.30f, 0.30f }, kBoxW, kBoxH, kDefaultSafe, kOffX, kOffY);
    REQUIRE_THAT(normal.x, WithinAbs(0.30f + kOffX, 1e-6));
    REQUIRE_THAT(normal.y, WithinAbs(0.30f + kOffY, 1e-6));

    // Right-edge overflow -> flips to anchor.x - boxW - offsetX
    const LayoutRect rightFlip = ComputeTooltipPlacement(FocusPoint{ 0.85f, 0.30f }, kBoxW, kBoxH, kDefaultSafe, kOffX, kOffY);
    REQUIRE_THAT(rightFlip.x, WithinAbs(0.85f - kBoxW - kOffX, 1e-6));
    REQUIRE_THAT(rightFlip.y, WithinAbs(0.30f + kOffY, 1e-6));

    // Bottom-edge overflow -> flips to anchor.y - boxH - offsetY
    const LayoutRect bottomFlip = ComputeTooltipPlacement(FocusPoint{ 0.30f, 0.92f }, kBoxW, kBoxH, kDefaultSafe, kOffX, kOffY);
    REQUIRE_THAT(bottomFlip.x, WithinAbs(0.30f + kOffX, 1e-6));
    REQUIRE_THAT(bottomFlip.y, WithinAbs(0.92f - kBoxH - kOffY, 1e-6));

    // Simultaneous right + bottom overflow -> flips on both axes
    const LayoutRect bothFlip = ComputeTooltipPlacement(FocusPoint{ 0.92f, 0.94f }, kBoxW, kBoxH, kDefaultSafe, kOffX, kOffY);
    REQUIRE_THAT(bothFlip.x, WithinAbs(0.92f - kBoxW - kOffX, 1e-6));
    REQUIRE_THAT(bothFlip.y, WithinAbs(0.94f - kBoxH - kOffY, 1e-6));

    // 3. Oversized tooltip hard-clamps width/height to safeViewport and pins to safeViewport origin
    const LayoutRect oversized = ComputeTooltipPlacement(FocusPoint{ 0.50f, 0.50f }, 1.60f, 1.35f, kDefaultSafe, kOffX, kOffY);
    REQUIRE(IsFiniteRect(oversized));
    REQUIRE_THAT(oversized.x, WithinAbs(kDefaultSafe.x, 1e-6));
    REQUIRE_THAT(oversized.y, WithinAbs(kDefaultSafe.y, 1e-6));
    REQUIRE(oversized.width <= kDefaultSafe.width);
    REQUIRE(oversized.height <= kDefaultSafe.height);
    REQUIRE(oversized.x + oversized.width <= kDefaultSafe.x + kDefaultSafe.width);
    REQUIRE(oversized.y + oversized.height <= kDefaultSafe.y + kDefaultSafe.height);

    // 4. Dense sweep across ultrawide 21:9 / 32:9 safe viewports and out-of-range anchors
    const std::array<LayoutRect, 3> kViewports = {
        kDefaultSafe,
        ComputeSafeAspectViewport(3440, 1440),
        ComputeSafeAspectViewport(5120, 1440),
    };
    for (const LayoutRect& vp : kViewports)
    {
        for (int ix = 0; ix <= 14; ++ix)
        {
            for (int iy = 0; iy <= 14; ++iy)
            {
                const float ax = -0.20f + 1.40f * (static_cast<float>(ix) / 14.0f);
                const float ay = -0.20f + 1.40f * (static_cast<float>(iy) / 14.0f);
                const LayoutRect r = ComputeTooltipPlacement(FocusPoint{ ax, ay }, 0.31f, 0.17f, vp);
                REQUIRE(IsFiniteRect(r));
                REQUIRE(r.x >= vp.x);
                REQUIRE(r.y >= vp.y);
                REQUIRE(r.x + r.width <= vp.x + vp.width);
                REQUIRE(r.y + r.height <= vp.y + vp.height);
            }
        }
    }

    // Degenerate / NaN inputs fallback safely
    const float nanVal = std::numeric_limits<float>::quiet_NaN();
    const LayoutRect nanSafe = ComputeTooltipPlacement(
        FocusPoint{ nanVal, nanVal }, nanVal, -0.5f, LayoutRect{ 0.0f, 0.0f, -1.0f, 0.0f });
    REQUIRE(IsFiniteRect(nanSafe));
    REQUIRE(nanSafe.x >= 0.01f);
    REQUIRE(nanSafe.y >= 0.01f);
    REQUIRE(nanSafe.x + nanSafe.width <= 0.99f);
    REQUIRE(nanSafe.y + nanSafe.height <= 0.99f);
}

TEST_CASE("v4.6.0 ScoreCommandMatch: UTF-8 codepoint-safe fuzzy ranking and bilingual Ctrl+K Top-1 accuracy",
          "[ui][palette][utf8][fuzzy][v460]")
{
    // 1. Empty & whitespace queries return 1
    REQUIRE(ScoreCommandMatch("", "选歌大厅", "select song") == 1);
    REQUIRE(ScoreCommandMatch("   \t\r\n ", "选歌大厅", "select song") == 1);
    REQUIRE(ScoreCommandMatch("　", "选歌大厅", "select song") == 1);

    // 2. Strict tier ordering (ASCII case-insensitive): exact title prefix > word/keyword prefix > contiguous substring > subsequence > 0
    const int enExactPrefix = ScoreCommandMatch("CAL", "Calibration Wizard", "");
    const int enWordPrefix  = ScoreCommandMatch("CAL", "Audio Calibration", "");
    const int enKwPrefix    = ScoreCommandMatch("CAL", "Offset Wizard", "audio calibration latency");
    const int enSubstring   = ScoreCommandMatch("CAL", "Recalibrate Audio", "");
    const int enSubsequence = ScoreCommandMatch("CAL", "Chart Analyzer", "");
    const int enNoMatch     = ScoreCommandMatch("CAL", "Main Menu", "home start");

    REQUIRE(enExactPrefix > enWordPrefix);
    REQUIRE(enExactPrefix > enKwPrefix);
    REQUIRE(enWordPrefix > enSubstring);
    REQUIRE(enKwPrefix > enSubstring);
    REQUIRE(enSubstring > enSubsequence);
    REQUIRE(enSubsequence > 1);
    REQUIRE(enNoMatch == 0);

    // 3. Strict tier ordering (UTF-8 Chinese): exact title prefix > word/keyword prefix > contiguous substring > subsequence > 0
    const int zhExactPrefix = ScoreCommandMatch("校准", "校准延迟向导", "");
    const int zhWordPrefix  = ScoreCommandMatch("校准", "音频 · 校准", "");
    const int zhKwPrefix    = ScoreCommandMatch("校准", "音频偏移设置", "延迟 校准 offset");
    const int zhSubstring   = ScoreCommandMatch("校准", "音频延迟校准", "");
    const int zhSubsequence = ScoreCommandMatch("校准", "校对判定标准", "");
    const int zhNoMatch     = ScoreCommandMatch("校准", "选歌大厅", "曲库 列表");

    REQUIRE(zhExactPrefix > zhWordPrefix);
    REQUIRE(zhExactPrefix > zhKwPrefix);
    REQUIRE(zhWordPrefix > zhSubstring);
    REQUIRE(zhKwPrefix > zhSubstring);
    REQUIRE(zhSubstring > zhSubsequence);
    REQUIRE(zhSubsequence > 1);
    REQUIRE(zhNoMatch == 0);

    // 4. UTF-8 multi-byte codepoint atomicity: distinct codepoints sharing UTF-8 bytes must NEVER false-match
    //    "樱" (E6 A8 B1) vs "模" (E6 A8 A1) + "柱" (E6 9F B1) share E6, A8, B1 at the raw byte level!
    constexpr std::string_view kSharedByteHaystack = "模柱花瓣";
    REQUIRE(sakura::utils::IsValidUtf8(kSharedByteHaystack));
    REQUIRE(ScoreCommandMatch("樱", kSharedByteHaystack, "") == 0);

    //    4-byte emoji: 🌸 (F0 9F 8C B8) vs 🌺 (F0 9F 8C BA) share 3 leading bytes F0 9F 8C
    constexpr std::string_view kCherryBlossom = "\xF0\x9F\x8C\xB8";
    constexpr std::string_view kHibiscus      = "\xF0\x9F\x8C\xBA";
    REQUIRE(sakura::utils::IsValidUtf8(kCherryBlossom));
    REQUIRE(sakura::utils::IsValidUtf8(kHibiscus));
    REQUIRE(ScoreCommandMatch(kCherryBlossom, kHibiscus, "") == 0);
    REQUIRE(ScoreCommandMatch(kCherryBlossom, "Sakura \xF0\x9F\x8C\xB8 Theme", "") > 0);

    // 5. Roadmap 4.2.3 Ctrl+K Command Palette bilingual catalog 100% Top-1 accuracy
    constexpr std::array<MockPaletteEntry, 10> kCatalog = { {
        { "scene.menu",        "主菜单",               "main menu home 首页 返回" },
        { "scene.select",      "选歌大厅",             "select song music 选曲 曲库 演奏" },
        { "scene.market",      "在线谱面市场",         "online market beatmap download 市场 下载 谱面" },
        { "scene.arena",       "多人竞技场",           "multiplayer arena room match 竞技场 对战 联机" },
        { "scene.course",      "樱华道场",             "course dojo dan 段位 考核 道场" },
        { "scene.editor",      "制谱工坊",             "editor workshop atelier chart 制谱 工坊 编辑器" },
        { "scene.calibration", "延迟校准",             "calibration offset audio latency 延迟 校准 音频" },
        { "scene.stats",       "生涯统计",             "career stats profile b30 统计 生涯 档案" },
        { "scene.settings",    "系统设置",             "settings options config 设置 选项" },
        { "action.4k",         "切换全屏 / 无边框 4K", "fullscreen borderless 4k uhd resolution 全屏 无边框 分辨率" },
    } };

    REQUIRE(TopCommandIdForQuery(kCatalog, "校准") == "scene.calibration");
    REQUIRE(TopCommandIdForQuery(kCatalog, "工坊") == "scene.editor");
    REQUIRE(TopCommandIdForQuery(kCatalog, "4K") == "action.4k");
    REQUIRE(TopCommandIdForQuery(kCatalog, "4k") == "action.4k");
    REQUIRE(TopCommandIdForQuery(kCatalog, "主菜单") == "scene.menu");
    REQUIRE(TopCommandIdForQuery(kCatalog, "选歌") == "scene.select");
    REQUIRE(TopCommandIdForQuery(kCatalog, "市场") == "scene.market");
    REQUIRE(TopCommandIdForQuery(kCatalog, "竞技") == "scene.arena");
    REQUIRE(TopCommandIdForQuery(kCatalog, "道场") == "scene.course");
    REQUIRE(TopCommandIdForQuery(kCatalog, "统计") == "scene.stats");
    REQUIRE(TopCommandIdForQuery(kCatalog, "设置") == "scene.settings");
    REQUIRE(TopCommandIdForQuery(kCatalog, "cal") == "scene.calibration");
    REQUIRE(TopCommandIdForQuery(kCatalog, "atelier") == "scene.editor");
    REQUIRE(TopCommandIdForQuery(kCatalog, "arena") == "scene.arena");
    REQUIRE(TopCommandIdForQuery(kCatalog, "b30") == "scene.stats");
}
