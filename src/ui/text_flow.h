#pragma once

// text_flow.h — UTF-8 codepoint-safe ellipsis truncation, smooth marquee math, and collision-free toolbar solver (zero SDL dependency)

#include "ui/scroll_layout_math.h"

#include <array>
#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sakura::ui
{

enum class ToolbarAnchor : int
{
    Left   = 0,
    Center = 1,
    Right  = 2
};

struct ToolbarSlotSpec
{
    int           id         = 0;
    ToolbarAnchor anchor     = ToolbarAnchor::Left;
    float         preferredW = 0.06f;
    float         minW       = 0.03f;
    float         flexShrink = 1.0f;
};

struct SolvedTextFit
{
    std::string text;
    float       scale     = 1.0f;
    bool        truncated = false;
};

using TextWidthMeasureFn = std::function<float(std::string_view)>;

// Fits text down to `minScale` if sufficient; otherwise truncates cleanly on UTF-8 codepoint boundaries and appends ellipsis.
SolvedTextFit FitOrEllipsizeUtf8(std::string_view utf8Text,
                                 float maxWidth,
                                 const TextWidthMeasureFn& measureAtBaseSize,
                                 float minScale = 0.86f,
                                 std::string_view ellipsis = "\xE2\x80\xA6");

// Truncates UTF-8 text at base scale (1.0f) so measured width <= maxWidth without splitting multi-byte codepoints.
std::string EllipsizeUtf8(std::string_view utf8Text,
                          float maxWidth,
                          const TextWidthMeasureFn& measureFn,
                          std::string_view ellipsis = "\xE2\x80\xA6");

// Computes smooth horizontal marquee offset in [-(contentWidth - viewportWidth), 0.0f] with start/end dwell pauses.
float ComputeMarqueeOffset(float contentWidth,
                           float viewportWidth,
                           float elapsedSec,
                           float speedNormPerSec = 0.045f,
                           float pauseSec = 1.4f) noexcept;

// Solves a horizontal bar into strictly non-overlapping LayoutRects inside barRect across Left/Center/Right zones.
std::vector<LayoutRect> SolveHorizontalToolbar(LayoutRect barRect,
                                               std::span<const ToolbarSlotSpec> slots,
                                               float minGap = 0.005f,
                                               float horizontalPadding = 0.008f);

struct EditorToolbarLayout
{
    LayoutRect barOuter{};
    LayoutRect row1Rect{};
    LayoutRect row2Rect{};
    // Row 1: Archive, Difficulty & Publish
    LayoutRect btnBack{};
    LayoutRect titleBadge{};
    LayoutRect btnDiffPrev{};
    LayoutRect diffLabel{};
    LayoutRect btnDiffNext{};
    LayoutRect btnDiffAdd{};
    LayoutRect btnHeaderProps{};
    LayoutRect btnSave{};
    LayoutRect btnExport{};
    LayoutRect btnPublish{};
    // Row 2: Transport, Note Tools, Snap & Playability Doctor
    LayoutRect btnPlay{};
    LayoutRect btnPreview{};
    LayoutRect btnUndo{};
    LayoutRect btnRedo{};
    std::array<LayoutRect, 4> toolBtns{};
    LayoutRect bpmBadge{};
    LayoutRect btnSnapDec{};
    LayoutRect snapBadge{};
    LayoutRect btnSnapInc{};
    LayoutRect btnDoctor{};
};

EditorToolbarLayout ComputeEditorToolbarLayout(int screenWidth, int screenHeight) noexcept;

} // namespace sakura::ui
