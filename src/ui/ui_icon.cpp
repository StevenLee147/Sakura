// ui_icon.cpp — Dual-mode (high-DPI SDF sprite + anti-aliased procedural vector fallback) UI icon renderer

#include "ui/ui_icon.h"
#include "core/resource_manager.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string>

namespace sakura::ui
{

namespace
{

std::array<sakura::core::TextureHandle, kIconCount> g_iconTextureCache{};

} // namespace

sakura::core::NormRect UIIcon::ComputeSquareDestRect(const sakura::core::Renderer& renderer,
                                                     sakura::core::NormRect slotRect,
                                                     float scale) noexcept
{
    const LayoutRect sq = ComputeSquareIconRect(
        LayoutRect{ slotRect.x, slotRect.y, slotRect.width, slotRect.height },
        std::max(1, renderer.GetScreenWidth()),
        std::max(1, renderer.GetScreenHeight()),
        scale);
    return sakura::core::NormRect{ sq.x, sq.y, sq.width, sq.height };
}

void UIIcon::ResetCache() noexcept
{
    g_iconTextureCache.fill(sakura::core::INVALID_HANDLE);
}

void UIIcon::Draw(sakura::core::Renderer& renderer,
                  IconId icon,
                  sakura::core::NormRect slotRect,
                  sakura::core::Color tint,
                  float scale)
{
    if (icon == IconId::None || tint.a == 0)
        return;

    const auto raw = static_cast<std::size_t>(icon);
    if (raw == 0U || raw >= static_cast<std::size_t>(IconId::Count))
        return;

    const sakura::core::NormRect dest = ComputeSquareDestRect(renderer, slotRect, scale);
    if (dest.width <= 0.0f || dest.height <= 0.0f)
        return;

    auto& rm = sakura::core::ResourceManager::GetInstance();
    sakura::core::TextureHandle& handle = g_iconTextureCache[raw - 1U];
    if (handle == sakura::core::INVALID_HANDLE || rm.GetTexture(handle) == nullptr)
    {
        const IconMetadata& meta = GetIconMetadata(icon);
        if (!meta.assetPath.empty())
        {
            handle = rm.LoadTexture(std::string(meta.assetPath)).value_or(sakura::core::INVALID_HANDLE);
            if (SDL_Texture* loaded = rm.GetTexture(handle))
            {
                SDL_SetTextureScaleMode(loaded, SDL_SCALEMODE_LINEAR);
            }
        }
    }

    if (handle != sakura::core::INVALID_HANDLE && rm.GetTexture(handle) != nullptr)
    {
        renderer.DrawSprite(
            handle,
            dest,
            0.0f,
            sakura::core::Color{ tint.r, tint.g, tint.b, 255 },
            static_cast<float>(tint.a) / 255.0f);
        return;
    }

    DrawVectorFallback(renderer, icon, dest, tint);
}

void UIIcon::DrawVectorFallback(sakura::core::Renderer& renderer,
                                IconId icon,
                                sakura::core::NormRect squareRect,
                                sakura::core::Color tint)
{
    if (icon == IconId::None || tint.a == 0 || squareRect.width <= 0.0f || squareRect.height <= 0.0f)
        return;

    const int sw = std::max(1, renderer.GetScreenWidth());
    const int sh = std::max(1, renderer.GetScreenHeight());
    const float minDim = static_cast<float>(std::min(sw, sh));
    const float sidePx = std::min(squareRect.width * static_cast<float>(sw),
                                  squareRect.height * static_cast<float>(sh));
    if (sidePx <= 0.25f)
        return;

    const float s = sidePx / minDim;
    const float stroke = std::max(0.075f * s, 1.15f / minDim);
    const float thinStroke = std::max(0.058f * s, 0.95f / minDim);

    auto X = [&](float u) noexcept -> float { return squareRect.x + u * squareRect.width; };
    auto Y = [&](float v) noexcept -> float { return squareRect.y + v * squareRect.height; };
    auto P = [&](float u, float v) noexcept -> sakura::core::NormPoint { return { X(u), Y(v) }; };
    auto R = [&](float u, float v, float uw, float vh) noexcept -> sakura::core::NormRect {
        return { X(u), Y(v), uw * squareRect.width, vh * squareRect.height };
    };

    auto drawCappedLine = [&](float u1, float v1, float u2, float v2, float t)
    {
        renderer.DrawLine(X(u1), Y(v1), X(u2), Y(v2), tint, t);
        const float capR = t * 0.48f;
        renderer.DrawCircleFilled(X(u1), Y(v1), capR, tint, 10);
        renderer.DrawCircleFilled(X(u2), Y(v2), capR, tint, 10);
    };

    auto drawTri = [&](float u0, float v0, float u1, float v1, float u2, float v2, sakura::core::Color c)
    {
        const auto p0 = P(u0, v0);
        const auto p1 = P(u1, v1);
        const auto p2 = P(u2, v2);
        renderer.DrawQuad(p0, p1, p2, p2, c, c, c, c);
    };

    auto drawQuad = [&](float u0, float v0, float u1, float v1,
                        float u2, float v2, float u3, float v3, sakura::core::Color c)
    {
        renderer.DrawQuad(P(u0, v0), P(u1, v1), P(u2, v2), P(u3, v3), c, c, c, c);
    };

    constexpr float kPi = std::numbers::pi_v<float>;

    switch (icon)
    {
    case IconId::Play:
        drawTri(0.27f, 0.18f, 0.81f, 0.50f, 0.27f, 0.82f, tint);
        break;

    case IconId::Pause:
        renderer.DrawRoundedRect(R(0.23f, 0.19f, 0.19f, 0.62f), 0.05f * s, tint, true, 6);
        renderer.DrawRoundedRect(R(0.58f, 0.19f, 0.19f, 0.62f), 0.05f * s, tint, true, 6);
        break;

    case IconId::Stop:
        renderer.DrawRoundedRect(R(0.22f, 0.22f, 0.56f, 0.56f), 0.08f * s, tint, true, 6);
        break;

    case IconId::Replay:
        renderer.DrawArc(X(0.50f), Y(0.52f), 0.30f * s, 32.0f, 315.0f, tint, stroke, 28);
        drawTri(0.62f, 0.14f, 0.82f, 0.31f, 0.56f, 0.36f, tint);
        break;

    case IconId::Volume:
        drawQuad(0.15f, 0.38f, 0.30f, 0.38f, 0.30f, 0.62f, 0.15f, 0.62f, tint);
        drawQuad(0.28f, 0.38f, 0.50f, 0.21f, 0.50f, 0.79f, 0.28f, 0.62f, tint);
        renderer.DrawArc(X(0.52f), Y(0.50f), 0.17f * s, -42.0f, 42.0f, tint, thinStroke, 16);
        renderer.DrawArc(X(0.52f), Y(0.50f), 0.30f * s, -46.0f, 46.0f, tint, thinStroke, 20);
        break;

    case IconId::MusicNote:
        renderer.DrawCircleFilled(X(0.30f), Y(0.73f), 0.115f * s, tint, 18);
        renderer.DrawCircleFilled(X(0.68f), Y(0.66f), 0.115f * s, tint, 18);
        drawCappedLine(0.39f, 0.72f, 0.39f, 0.25f, stroke);
        drawCappedLine(0.77f, 0.65f, 0.77f, 0.18f, stroke);
        drawQuad(0.37f, 0.22f, 0.79f, 0.15f, 0.79f, 0.27f, 0.37f, 0.34f, tint);
        break;

    case IconId::Back:
        drawCappedLine(0.23f, 0.50f, 0.80f, 0.50f, stroke);
        drawCappedLine(0.47f, 0.24f, 0.21f, 0.50f, stroke);
        drawCappedLine(0.21f, 0.50f, 0.47f, 0.76f, stroke);
        break;

    case IconId::Forward:
        drawCappedLine(0.20f, 0.50f, 0.77f, 0.50f, stroke);
        drawCappedLine(0.53f, 0.24f, 0.79f, 0.50f, stroke);
        drawCappedLine(0.79f, 0.50f, 0.53f, 0.76f, stroke);
        break;

    case IconId::ChevronLeft:
        drawCappedLine(0.63f, 0.20f, 0.33f, 0.50f, stroke);
        drawCappedLine(0.33f, 0.50f, 0.63f, 0.80f, stroke);
        break;

    case IconId::ChevronRight:
        drawCappedLine(0.37f, 0.20f, 0.67f, 0.50f, stroke);
        drawCappedLine(0.67f, 0.50f, 0.37f, 0.80f, stroke);
        break;

    case IconId::ChevronUp:
        drawCappedLine(0.20f, 0.63f, 0.50f, 0.33f, stroke);
        drawCappedLine(0.50f, 0.33f, 0.80f, 0.63f, stroke);
        break;

    case IconId::ChevronDown:
        drawCappedLine(0.20f, 0.37f, 0.50f, 0.67f, stroke);
        drawCappedLine(0.50f, 0.67f, 0.80f, 0.37f, stroke);
        break;

    case IconId::Home:
        drawCappedLine(0.16f, 0.48f, 0.50f, 0.18f, stroke);
        drawCappedLine(0.50f, 0.18f, 0.84f, 0.48f, stroke);
        drawCappedLine(0.26f, 0.43f, 0.26f, 0.80f, stroke);
        drawCappedLine(0.74f, 0.43f, 0.74f, 0.80f, stroke);
        drawCappedLine(0.26f, 0.80f, 0.74f, 0.80f, stroke);
        renderer.DrawRoundedRect(R(0.43f, 0.56f, 0.14f, 0.24f), 0.02f * s, tint, true, 4);
        break;

    case IconId::External:
        drawCappedLine(0.52f, 0.22f, 0.20f, 0.22f, thinStroke);
        drawCappedLine(0.20f, 0.22f, 0.20f, 0.80f, thinStroke);
        drawCappedLine(0.20f, 0.80f, 0.78f, 0.80f, thinStroke);
        drawCappedLine(0.78f, 0.80f, 0.78f, 0.48f, thinStroke);
        drawCappedLine(0.46f, 0.54f, 0.82f, 0.18f, stroke);
        drawCappedLine(0.58f, 0.18f, 0.82f, 0.18f, stroke);
        drawCappedLine(0.82f, 0.18f, 0.82f, 0.42f, stroke);
        break;

    case IconId::Check:
        drawCappedLine(0.20f, 0.53f, 0.42f, 0.75f, stroke * 1.1f);
        drawCappedLine(0.42f, 0.75f, 0.82f, 0.26f, stroke * 1.1f);
        break;

    case IconId::Close:
        drawCappedLine(0.24f, 0.24f, 0.76f, 0.76f, stroke * 1.05f);
        drawCappedLine(0.76f, 0.24f, 0.24f, 0.76f, stroke * 1.05f);
        break;

    case IconId::Warning:
        drawCappedLine(0.50f, 0.16f, 0.85f, 0.80f, thinStroke);
        drawCappedLine(0.85f, 0.80f, 0.15f, 0.80f, thinStroke);
        drawCappedLine(0.15f, 0.80f, 0.50f, 0.16f, thinStroke);
        drawCappedLine(0.50f, 0.39f, 0.50f, 0.59f, stroke);
        renderer.DrawCircleFilled(X(0.50f), Y(0.70f), 0.048f * s, tint, 12);
        break;

    case IconId::Info:
        renderer.DrawCircleOutline(X(0.50f), Y(0.50f), 0.35f * s, tint, thinStroke, 28);
        renderer.DrawCircleFilled(X(0.50f), Y(0.31f), 0.050f * s, tint, 12);
        drawCappedLine(0.50f, 0.45f, 0.50f, 0.71f, stroke);
        break;

    case IconId::OnlineDot:
        renderer.DrawCircleFilled(X(0.50f), Y(0.50f), 0.37f * s,
                                  tint.WithAlpha(static_cast<uint8_t>(tint.a / 3U)), 24);
        renderer.DrawCircleFilled(X(0.50f), Y(0.50f), 0.24f * s, tint, 24);
        break;

    case IconId::OfflineRing:
        renderer.DrawCircleOutline(X(0.50f), Y(0.50f), 0.29f * s, tint, stroke, 24);
        break;

    case IconId::SyncSpin:
        renderer.DrawArc(X(0.50f), Y(0.50f), 0.31f * s, 22.0f, 158.0f, tint, stroke, 20);
        renderer.DrawArc(X(0.50f), Y(0.50f), 0.31f * s, 202.0f, 338.0f, tint, stroke, 20);
        drawTri(0.12f, 0.37f, 0.30f, 0.35f, 0.20f, 0.53f, tint);
        drawTri(0.88f, 0.63f, 0.70f, 0.65f, 0.80f, 0.47f, tint);
        break;

    case IconId::Doctor:
        renderer.DrawCircleOutline(X(0.50f), Y(0.50f), 0.36f * s, tint, thinStroke, 28);
        renderer.DrawRoundedRect(R(0.42f, 0.26f, 0.16f, 0.48f), 0.03f * s, tint, true, 4);
        renderer.DrawRoundedRect(R(0.26f, 0.42f, 0.48f, 0.16f), 0.03f * s, tint, true, 4);
        break;

    case IconId::StarFilled:
    {
        constexpr float outerR = 0.39f;
        constexpr float innerR = 0.165f;
        for (int i = 0; i < 5; ++i)
        {
            const float a0 = -kPi * 0.5f + static_cast<float>(i) * (2.0f * kPi / 5.0f);
            const float aL = a0 - kPi / 5.0f;
            const float aR = a0 + kPi / 5.0f;
            const float tipU = 0.50f + std::cos(a0) * outerR;
            const float tipV = 0.52f + std::sin(a0) * outerR;
            const float inLU = 0.50f + std::cos(aL) * innerR;
            const float inLV = 0.52f + std::sin(aL) * innerR;
            const float inRU = 0.50f + std::cos(aR) * innerR;
            const float inRV = 0.52f + std::sin(aR) * innerR;
            drawQuad(0.50f, 0.52f, inLU, inLV, tipU, tipV, inRU, inRV, tint);
        }
        break;
    }

    case IconId::StarOutline:
    {
        constexpr float outerR = 0.38f;
        constexpr float innerR = 0.165f;
        float prevU = 0.0f;
        float prevV = 0.0f;
        float firstU = 0.0f;
        float firstV = 0.0f;
        for (int i = 0; i < 10; ++i)
        {
            const float a = -kPi * 0.5f + static_cast<float>(i) * (kPi / 5.0f);
            const float r = (i % 2 == 0) ? outerR : innerR;
            const float u = 0.50f + std::cos(a) * r;
            const float v = 0.52f + std::sin(a) * r;
            if (i == 0)
            {
                firstU = u;
                firstV = v;
            }
            else
            {
                drawCappedLine(prevU, prevV, u, v, thinStroke);
            }
            prevU = u;
            prevV = v;
        }
        drawCappedLine(prevU, prevV, firstU, firstV, thinStroke);
        break;
    }

    case IconId::Sparkle:
        drawQuad(0.50f, 0.12f, 0.61f, 0.50f, 0.50f, 0.88f, 0.39f, 0.50f, tint);
        drawQuad(0.12f, 0.50f, 0.50f, 0.39f, 0.88f, 0.50f, 0.50f, 0.61f, tint);
        renderer.DrawCircleFilled(X(0.77f), Y(0.24f), 0.055f * s, tint, 12);
        break;

    case IconId::Trophy:
        drawQuad(0.28f, 0.20f, 0.72f, 0.20f, 0.64f, 0.54f, 0.36f, 0.54f, tint);
        renderer.DrawArc(X(0.28f), Y(0.34f), 0.11f * s, 90.0f, 270.0f, tint, thinStroke, 14);
        renderer.DrawArc(X(0.72f), Y(0.34f), 0.11f * s, -90.0f, 90.0f, tint, thinStroke, 14);
        drawCappedLine(0.50f, 0.54f, 0.50f, 0.76f, stroke);
        renderer.DrawRoundedRect(R(0.31f, 0.74f, 0.38f, 0.10f), 0.03f * s, tint, true, 4);
        break;

    case IconId::Crown:
        drawTri(0.17f, 0.70f, 0.18f, 0.30f, 0.40f, 0.70f, tint);
        drawTri(0.31f, 0.70f, 0.50f, 0.20f, 0.69f, 0.70f, tint);
        drawTri(0.60f, 0.70f, 0.82f, 0.30f, 0.83f, 0.70f, tint);
        renderer.DrawRoundedRect(R(0.17f, 0.68f, 0.66f, 0.13f), 0.03f * s, tint, true, 4);
        break;

    case IconId::RivalSwords:
        drawCappedLine(0.20f, 0.78f, 0.80f, 0.18f, stroke);
        drawCappedLine(0.18f, 0.60f, 0.38f, 0.80f, thinStroke);
        drawCappedLine(0.80f, 0.78f, 0.20f, 0.18f, stroke);
        drawCappedLine(0.62f, 0.80f, 0.82f, 0.60f, thinStroke);
        break;

    case IconId::DanCrest:
        drawCappedLine(0.50f, 0.14f, 0.82f, 0.36f, thinStroke);
        drawCappedLine(0.82f, 0.36f, 0.72f, 0.78f, thinStroke);
        drawCappedLine(0.72f, 0.78f, 0.50f, 0.88f, thinStroke);
        drawCappedLine(0.50f, 0.88f, 0.28f, 0.78f, thinStroke);
        drawCappedLine(0.28f, 0.78f, 0.18f, 0.36f, thinStroke);
        drawCappedLine(0.18f, 0.36f, 0.50f, 0.14f, thinStroke);
        drawQuad(0.50f, 0.31f, 0.64f, 0.51f, 0.50f, 0.71f, 0.36f, 0.51f, tint);
        break;

    case IconId::Search:
        renderer.DrawCircleOutline(X(0.44f), Y(0.44f), 0.24f * s, tint, stroke, 24);
        drawCappedLine(0.62f, 0.62f, 0.82f, 0.82f, stroke * 1.1f);
        break;

    case IconId::Filter:
        drawQuad(0.16f, 0.21f, 0.84f, 0.21f, 0.58f, 0.52f, 0.42f, 0.52f, tint);
        drawQuad(0.42f, 0.50f, 0.58f, 0.50f, 0.58f, 0.82f, 0.42f, 0.74f, tint);
        break;

    case IconId::Sort:
        drawCappedLine(0.33f, 0.20f, 0.33f, 0.80f, stroke);
        drawCappedLine(0.19f, 0.36f, 0.33f, 0.20f, stroke);
        drawCappedLine(0.33f, 0.20f, 0.47f, 0.36f, stroke);
        drawCappedLine(0.67f, 0.20f, 0.67f, 0.80f, stroke);
        drawCappedLine(0.53f, 0.64f, 0.67f, 0.80f, stroke);
        drawCappedLine(0.67f, 0.80f, 0.81f, 0.64f, stroke);
        break;

    case IconId::Folder:
        renderer.DrawRoundedRect(R(0.15f, 0.22f, 0.32f, 0.16f), 0.04f * s, tint, true, 4);
        renderer.DrawRoundedRect(R(0.15f, 0.31f, 0.70f, 0.48f), 0.06f * s, tint, false, 6, stroke);
        break;

    case IconId::Download:
        drawCappedLine(0.50f, 0.17f, 0.50f, 0.64f, stroke);
        drawCappedLine(0.31f, 0.47f, 0.50f, 0.66f, stroke);
        drawCappedLine(0.50f, 0.66f, 0.69f, 0.47f, stroke);
        drawCappedLine(0.21f, 0.81f, 0.79f, 0.81f, stroke);
        break;

    case IconId::Upload:
        drawCappedLine(0.50f, 0.66f, 0.50f, 0.19f, stroke);
        drawCappedLine(0.31f, 0.38f, 0.50f, 0.19f, stroke);
        drawCappedLine(0.50f, 0.19f, 0.69f, 0.38f, stroke);
        drawCappedLine(0.21f, 0.81f, 0.79f, 0.81f, stroke);
        break;

    case IconId::Settings:
        renderer.DrawCircleOutline(X(0.50f), Y(0.50f), 0.23f * s, tint, stroke * 1.15f, 24);
        for (int i = 0; i < 8; ++i)
        {
            const float a = static_cast<float>(i) * (kPi * 0.25f);
            const float ca = std::cos(a);
            const float sa = std::sin(a);
            drawCappedLine(0.50f + ca * 0.25f, 0.50f + sa * 0.25f,
                           0.50f + ca * 0.38f, 0.50f + sa * 0.38f, stroke * 1.05f);
        }
        break;

    case IconId::Display:
        renderer.DrawRoundedRect(R(0.15f, 0.19f, 0.70f, 0.47f), 0.05f * s, tint, false, 6, stroke);
        drawCappedLine(0.50f, 0.66f, 0.50f, 0.81f, stroke);
        drawCappedLine(0.32f, 0.81f, 0.68f, 0.81f, stroke);
        break;

    case IconId::Controls:
        drawCappedLine(0.18f, 0.28f, 0.82f, 0.28f, thinStroke);
        drawCappedLine(0.18f, 0.50f, 0.82f, 0.50f, thinStroke);
        drawCappedLine(0.18f, 0.72f, 0.82f, 0.72f, thinStroke);
        renderer.DrawCircleFilled(X(0.36f), Y(0.28f), 0.085f * s, tint, 14);
        renderer.DrawCircleFilled(X(0.66f), Y(0.50f), 0.085f * s, tint, 14);
        renderer.DrawCircleFilled(X(0.44f), Y(0.72f), 0.085f * s, tint, 14);
        break;

    case IconId::Palette:
        renderer.DrawCircleOutline(X(0.50f), Y(0.50f), 0.35f * s, tint, thinStroke, 28);
        renderer.DrawCircleFilled(X(0.36f), Y(0.38f), 0.060f * s, tint, 12);
        renderer.DrawCircleFilled(X(0.52f), Y(0.31f), 0.060f * s, tint, 12);
        renderer.DrawCircleFilled(X(0.65f), Y(0.43f), 0.060f * s, tint, 12);
        renderer.DrawCircleFilled(X(0.38f), Y(0.60f), 0.065f * s, tint, 12);
        break;

    case IconId::Data:
        renderer.DrawRoundedRect(R(0.20f, 0.18f, 0.60f, 0.17f), 0.08f * s, tint, false, 6, thinStroke);
        renderer.DrawRoundedRect(R(0.20f, 0.41f, 0.60f, 0.17f), 0.08f * s, tint, false, 6, thinStroke);
        renderer.DrawRoundedRect(R(0.20f, 0.64f, 0.60f, 0.17f), 0.08f * s, tint, false, 6, thinStroke);
        break;

    case IconId::Eye:
        renderer.DrawArc(X(0.50f), Y(0.68f), 0.36f * s, 212.0f, 328.0f, tint, thinStroke, 22);
        renderer.DrawArc(X(0.50f), Y(0.32f), 0.36f * s, 32.0f, 148.0f, tint, thinStroke, 22);
        renderer.DrawCircleFilled(X(0.50f), Y(0.50f), 0.11f * s, tint, 16);
        break;

    case IconId::EyeOff:
        renderer.DrawArc(X(0.50f), Y(0.68f), 0.36f * s, 212.0f, 328.0f, tint, thinStroke, 22);
        renderer.DrawArc(X(0.50f), Y(0.32f), 0.36f * s, 32.0f, 148.0f, tint, thinStroke, 22);
        renderer.DrawCircleFilled(X(0.50f), Y(0.50f), 0.095f * s, tint, 14);
        drawCappedLine(0.20f, 0.80f, 0.80f, 0.20f, stroke);
        break;

    case IconId::Lock:
        renderer.DrawArc(X(0.50f), Y(0.44f), 0.17f * s, 180.0f, 360.0f, tint, stroke, 18);
        renderer.DrawRoundedRect(R(0.24f, 0.44f, 0.52f, 0.38f), 0.06f * s, tint, false, 6, stroke);
        renderer.DrawCircleFilled(X(0.50f), Y(0.62f), 0.055f * s, tint, 12);
        break;

    case IconId::EditPen:
        drawQuad(0.29f, 0.61f, 0.67f, 0.23f, 0.77f, 0.33f, 0.39f, 0.71f, tint);
        drawTri(0.29f, 0.61f, 0.39f, 0.71f, 0.20f, 0.80f, tint);
        drawCappedLine(0.20f, 0.84f, 0.78f, 0.84f, thinStroke);
        break;

    case IconId::None:
    case IconId::Count:
    default:
        break;
    }
}

} // namespace sakura::ui
