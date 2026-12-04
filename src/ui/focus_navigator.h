#pragma once

// focus_navigator.h — Zero-SDL 2D spatial focus solver, viewport-safe tooltip placement, and UTF-8 fuzzy command matcher

#include "ui/scroll_layout_math.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sakura::ui
{

enum class FocusDirection : int
{
    Up    = 0,
    Down  = 1,
    Left  = 2,
    Right = 3
};

struct FocusPoint
{
    float x = 0.0f;
    float y = 0.0f;
};

struct FocusableNode
{
    int        id         = -1;
    LayoutRect bounds{};
    int        groupOrder = 0;
    bool       enabled    = true;
};

class FocusNavigator
{
public:
    void SetNodes(std::span<const FocusableNode> nodes);
    void Clear() noexcept;

    int  GetFocusedId() const noexcept { return m_focusedId; }
    bool IsKeyboardFocusVisible() const noexcept { return m_keyboardActive && m_focusedId >= 0; }

    void SetFocusedId(int id, bool showRing = true) noexcept;
    void OnPointerMoved() noexcept { m_keyboardActive = false; }

    // Deterministic cycle sorted by (groupOrder, bounds.y, bounds.x), skipping !enabled.
    int StepTab(bool reverse = false) noexcept;

    // 2D cone nearest-neighbor (d_primary + 2.4f * d_ortho) with wrap-around fallback.
    int StepDirection(FocusDirection dir) noexcept;

    const FocusableNode* FindNode(int id) const noexcept;

private:
    std::vector<FocusableNode> m_nodes;
    int                        m_focusedId      = -1;
    bool                       m_keyboardActive = false;
};

// Computes viewport-clamped tooltip rectangle with automatic right/bottom edge flip.
LayoutRect ComputeTooltipPlacement(FocusPoint anchor,
                                   float boxW,
                                   float boxH,
                                   LayoutRect safeViewport = { 0.01f, 0.01f, 0.98f, 0.98f },
                                   float offsetX = 0.014f,
                                   float offsetY = 0.022f) noexcept;

// Scores UTF-8 query against command title + keywords: exact prefix > contiguous substring > subsequence (0 = no match).
int ScoreCommandMatch(std::string_view query,
                      std::string_view title,
                      std::string_view keywords = {}) noexcept;

} // namespace sakura::ui
