#include "core/dpi_scale.h"

#include <algorithm>
#include <cmath>

namespace sakura::core
{

DpiMetrics BuildDpiMetrics(int logicalW,
                           int logicalH,
                           int pixelW,
                           int pixelH,
                           float displayScale,
                           float userUiScale) noexcept
{
    DpiMetrics metrics{};
    metrics.logicalWidth  = std::max(1, logicalW);
    metrics.logicalHeight = std::max(1, logicalH);
    metrics.pixelWidth    = std::max(1, pixelW);
    metrics.pixelHeight   = std::max(1, pixelH);
    metrics.pixelDensity  = static_cast<float>(metrics.pixelWidth) / static_cast<float>(metrics.logicalWidth);
    metrics.displayScale  = (std::isfinite(displayScale) && displayScale > 0.0f)
        ? std::clamp(displayScale, 0.5f, 4.0f)
        : 1.0f;
    metrics.userUiScale   = std::isfinite(userUiScale)
        ? std::clamp(userUiScale, 0.85f, 1.30f)
        : 1.0f;
    return metrics;
}

DpiNormPoint LogicalEventToNorm(float eventX, float eventY, const DpiMetrics& metrics) noexcept
{
    return {
        eventX / static_cast<float>(std::max(1, metrics.logicalWidth)),
        eventY / static_cast<float>(std::max(1, metrics.logicalHeight))
    };
}

DpiNormPoint LogicalDeltaToNorm(float deltaX, float deltaY, const DpiMetrics& metrics) noexcept
{
    return {
        deltaX / static_cast<float>(std::max(1, metrics.logicalWidth)),
        deltaY / static_cast<float>(std::max(1, metrics.logicalHeight))
    };
}

float SnapPixelCoord(float pixelCoord) noexcept
{
    return std::round(pixelCoord);
}

int ComputeAdaptiveArcSegments(float pixelRadius, int minSegments, int maxSegments) noexcept
{
    maxSegments = std::max(minSegments, maxSegments);
    if (!(pixelRadius > 0.0f))
    {
        return minSegments;
    }

    const float cappedRadius = std::min(pixelRadius, 100000.0f);
    int raw = static_cast<int>(std::ceil(cappedRadius * 0.45f + 12.0f));
    if (raw % 2 != 0)
    {
        ++raw;
    }
    return std::clamp(raw, minSegments, maxSegments);
}

float ClampMinStrokePixels(float desiredPixels, float minPhysicalPixels) noexcept
{
    return std::max(desiredPixels, minPhysicalPixels);
}

} // namespace sakura::core
