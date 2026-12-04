#pragma once

// ui_icon.h — Dual-mode (high-DPI SDF sprite + anti-aliased procedural vector fallback) UI icon renderer

#include "core/renderer.h"
#include "ui/icon_catalog.h"

namespace sakura::ui
{

class UIIcon
{
public:
    // Computes a 1:1 pixel-square NormRect centered inside slotRect on the current renderer output.
    static sakura::core::NormRect ComputeSquareDestRect(const sakura::core::Renderer& renderer,
                                                        sakura::core::NormRect slotRect,
                                                        float scale = 1.0f) noexcept;

    // Draws the semantic icon tinted with `tint` (including alpha), preferring cached SDF PNG sprite
    // and smoothly falling back to native anti-aliased vector geometry if texture is unavailable.
    static void Draw(sakura::core::Renderer& renderer,
                     IconId icon,
                     sakura::core::NormRect slotRect,
                     sakura::core::Color tint = sakura::core::Color::White,
                     float scale = 1.0f);

    // Draws the procedural anti-aliased vector geometry directly inside a precomputed square NormRect.
    static void DrawVectorFallback(sakura::core::Renderer& renderer,
                                   IconId icon,
                                   sakura::core::NormRect squareRect,
                                   sakura::core::Color tint);

    // Resets cached texture handles.
    static void ResetCache() noexcept;
};

} // namespace sakura::ui
