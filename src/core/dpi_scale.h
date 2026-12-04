#pragma once

// dpi_scale.h — Cross-platform Per-Monitor V2 HiDPI coordinate normalization & 4K adaptive geometry math (zero SDL dependency)

#include <cstdint>

namespace sakura::core
{

enum class WindowDisplayMode : int
{
    Windowed            = 0,
    BorderlessDesktop   = 1,
    ExclusiveFullscreen = 2
};

struct DpiNormPoint
{
    float x = 0.0f;
    float y = 0.0f;
};

struct DpiMetrics
{
    int   logicalWidth  = 1600;
    int   logicalHeight = 900;
    int   pixelWidth    = 1600;
    int   pixelHeight   = 900;
    float pixelDensity  = 1.0f;
    float displayScale  = 1.0f;
    float userUiScale   = 1.0f;
};

// Builds sanitized DpiMetrics (clamps dimensions >= 1, derives pixelDensity, clamps userUiScale to [0.85f, 1.30f]).
DpiMetrics BuildDpiMetrics(int logicalW,
                           int logicalH,
                           int pixelW,
                           int pixelH,
                           float displayScale = 1.0f,
                           float userUiScale = 1.0f) noexcept;

// Maps SDL3 logical window mouse coordinates to normalized [0..1] space across 100%..250% OS DPI scaling.
DpiNormPoint LogicalEventToNorm(float eventX, float eventY, const DpiMetrics& metrics) noexcept;

// Maps SDL3 logical relative mouse delta to normalized delta space.
DpiNormPoint LogicalDeltaToNorm(float deltaX, float deltaY, const DpiMetrics& metrics) noexcept;

// Snaps a physical pixel coordinate to the nearest integer pixel grid for razor-sharp 4K/QHD text.
float SnapPixelCoord(float pixelCoord) noexcept;

// Computes adaptive tessellation segment count for circles/arcs/rounded corners from physical pixel radius.
int ComputeAdaptiveArcSegments(float pixelRadius, int minSegments = 12, int maxSegments = 160) noexcept;

// Ensures ultra-thin strokes remain at least minPhysicalPixels wide on any display.
float ClampMinStrokePixels(float desiredPixels, float minPhysicalPixels = 1.0f) noexcept;

} // namespace sakura::core
