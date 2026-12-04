// tooltip.cpp — Frosted glass hover tooltip manager with 0.36s debounce and automatic viewport edge-flip

#include "ui/tooltip.h"

#include "core/config.h"
#include "core/layout.h"
#include "core/theme.h"
#include "ui/visual_style.h"
#include "utils/easing.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sakura::ui
{

namespace
{
constexpr float kHoverDelaySec      = 0.36f;
constexpr float kFadeInDurationSec  = 0.14f;
constexpr float kFadeOutDurationSec = 0.10f;
constexpr float kMinTooltipWidth    = 0.092f;
constexpr float kMaxTooltipWidth    = 0.460f;
constexpr float kMaxDetailLineWidth = 0.400f;
constexpr std::size_t kMaxDetailLines = 4;

sakura::core::Color ScaleAlpha(sakura::core::Color color, float alphaScale) noexcept
{
    alphaScale = std::clamp(alphaScale, 0.0f, 1.0f);
    color.a = static_cast<uint8_t>(
        std::clamp(static_cast<float>(color.a) * alphaScale, 0.0f, 255.0f));
    return color;
}

std::size_t NextUtf8CodepointEnd(std::string_view text, std::size_t pos) noexcept
{
    if (pos >= text.size())
    {
        return text.size();
    }
    ++pos;
    while (pos < text.size() &&
           (static_cast<unsigned char>(text[pos]) & 0xC0U) == 0x80U)
    {
        ++pos;
    }
    return pos;
}

float EstimateFallbackTextWidth(std::string_view text, float fontSize) noexcept
{
    float units = 0.0f;
    std::size_t pos = 0;
    while (pos < text.size())
    {
        const std::size_t next = NextUtf8CodepointEnd(text, pos);
        units += (next - pos > 1U) ? 1.0f : 0.56f;
        pos = next;
    }
    return units * fontSize * 0.62f;
}

float MeasureLineWidth(const sakura::core::Renderer& renderer,
                       sakura::core::FontHandle font,
                       std::string_view text,
                       float fontSize)
{
    if (text.empty())
    {
        return 0.0f;
    }
    if (font != sakura::core::INVALID_HANDLE)
    {
        const float measured = renderer.MeasureTextWidth(font, text, fontSize);
        if (measured > 0.0f)
        {
            return measured;
        }
    }
    return EstimateFallbackTextWidth(text, fontSize);
}

std::vector<std::string> WrapDetailLines(const sakura::core::Renderer& renderer,
                                         sakura::core::FontHandle font,
                                         std::string_view detail,
                                         float fontSize,
                                         float maxLineWidth)
{
    std::vector<std::string> lines;
    if (detail.empty() || maxLineWidth <= 0.01f)
    {
        return lines;
    }

    std::size_t lineStart = 0;
    while (lineStart < detail.size() && lines.size() < kMaxDetailLines)
    {
        std::size_t nlPos = detail.find('\n', lineStart);
        std::string_view paragraph = (nlPos == std::string_view::npos)
            ? detail.substr(lineStart)
            : detail.substr(lineStart, nlPos - lineStart);
        if (!paragraph.empty() && paragraph.back() == '\r')
        {
            paragraph.remove_suffix(1);
        }

        if (paragraph.empty())
        {
            lineStart = (nlPos == std::string_view::npos) ? detail.size() : (nlPos + 1U);
            continue;
        }

        std::size_t cursor = 0;
        while (cursor < paragraph.size() && lines.size() < kMaxDetailLines)
        {
            while (cursor < paragraph.size() && paragraph[cursor] == ' ')
            {
                ++cursor;
            }
            if (cursor >= paragraph.size())
            {
                break;
            }

            const std::string_view remaining = paragraph.substr(cursor);
            if (MeasureLineWidth(renderer, font, remaining, fontSize) <= maxLineWidth)
            {
                lines.emplace_back(remaining);
                cursor = paragraph.size();
                break;
            }

            std::size_t bestEnd = NextUtf8CodepointEnd(paragraph, cursor);
            std::size_t probe   = bestEnd;
            std::size_t lastSpaceSplit = 0;
            while (probe < paragraph.size())
            {
                const std::size_t nextProbe = NextUtf8CodepointEnd(paragraph, probe);
                const std::string_view slice = paragraph.substr(cursor, nextProbe - cursor);
                if (MeasureLineWidth(renderer, font, slice, fontSize) > maxLineWidth)
                {
                    break;
                }
                bestEnd = nextProbe;
                if (paragraph[probe] == ' ')
                {
                    lastSpaceSplit = nextProbe;
                }
                probe = nextProbe;
            }

            const std::size_t splitEnd = (lastSpaceSplit > cursor) ? lastSpaceSplit : bestEnd;
            std::string_view chosen = paragraph.substr(cursor, splitEnd - cursor);
            while (!chosen.empty() && chosen.back() == ' ')
            {
                chosen.remove_suffix(1);
            }
            lines.emplace_back(chosen);
            cursor = splitEnd;
        }

        lineStart = (nlPos == std::string_view::npos) ? detail.size() : (nlPos + 1U);
    }

    return lines;
}
} // namespace

TooltipManager& TooltipManager::Instance()
{
    static TooltipManager s_instance;
    return s_instance;
}

void TooltipManager::Request(sakura::core::NormRect targetBounds,
                             std::string_view title,
                             std::string_view detail,
                             std::string_view shortcutBadge,
                             IconId icon)
{
    if (title.empty() || targetBounds.width <= 0.0f || targetBounds.height <= 0.0f)
    {
        return;
    }

    const bool hovered =
        (m_pointerX >= targetBounds.x) &&
        (m_pointerX <= targetBounds.x + targetBounds.width) &&
        (m_pointerY >= targetBounds.y) &&
        (m_pointerY <= targetBounds.y + targetBounds.height);
    if (!hovered)
    {
        return;
    }

    m_pendingTitle.assign(title);
    m_pendingDetail.assign(detail);
    m_pendingShortcut.assign(shortcutBadge);
    m_pendingIcon         = icon;
    m_hasRequestThisFrame = true;
}

void TooltipManager::ClearImmediate() noexcept
{
    m_pendingTitle.clear();
    m_pendingDetail.clear();
    m_pendingShortcut.clear();
    m_pendingIcon         = IconId::None;
    m_hasRequestThisFrame = false;

    m_activeTitle.clear();
    m_activeDetail.clear();
    m_activeShortcut.clear();
    m_activeIcon  = IconId::None;

    m_hoverTimer = 0.0f;
    m_fadeAlpha  = 0.0f;
}

void TooltipManager::OnPointerMoved(float normX, float normY) noexcept
{
    if (std::isfinite(normX))
    {
        m_pointerX = std::clamp(normX, 0.0f, 1.0f);
    }
    if (std::isfinite(normY))
    {
        m_pointerY = std::clamp(normY, 0.0f, 1.0f);
    }
}

void TooltipManager::Update(float dt) noexcept
{
    if (!std::isfinite(dt) || dt < 0.0f)
    {
        dt = 0.0f;
    }

    const bool reducedMotion = sakura::core::Config::GetInstance().Get<bool>("graphics.reduced_motion", false);

    if (m_hasRequestThisFrame)
    {
        const bool targetChanged =
            (m_activeTitle != m_pendingTitle) ||
            (m_activeDetail != m_pendingDetail) ||
            (m_activeShortcut != m_pendingShortcut) ||
            (m_activeIcon != m_pendingIcon);
        if (targetChanged && m_fadeAlpha <= 0.001f)
        {
            m_hoverTimer = 0.0f;
        }

        m_activeTitle    = std::move(m_pendingTitle);
        m_activeDetail   = std::move(m_pendingDetail);
        m_activeShortcut = std::move(m_pendingShortcut);
        m_activeIcon     = m_pendingIcon;

        const float prevTimer = m_hoverTimer;
        m_hoverTimer += dt;

        if (m_hoverTimer >= kHoverDelaySec)
        {
            if (reducedMotion)
            {
                m_fadeAlpha = 1.0f;
            }
            else
            {
                const float activeDt = (prevTimer < kHoverDelaySec)
                    ? (m_hoverTimer - kHoverDelaySec)
                    : dt;
                m_fadeAlpha = std::clamp(m_fadeAlpha + activeDt / kFadeInDurationSec, 0.0f, 1.0f);
            }
        }
    }
    else
    {
        m_hoverTimer = 0.0f;
        if (reducedMotion || m_fadeAlpha <= 0.001f)
        {
            m_fadeAlpha = 0.0f;
        }
        else
        {
            m_fadeAlpha = std::max(0.0f, m_fadeAlpha - dt / kFadeOutDurationSec);
        }

        if (m_fadeAlpha <= 0.001f)
        {
            m_fadeAlpha = 0.0f;
            m_activeTitle.clear();
            m_activeDetail.clear();
            m_activeShortcut.clear();
            m_activeIcon = IconId::None;
        }
    }

    m_pendingTitle.clear();
    m_pendingDetail.clear();
    m_pendingShortcut.clear();
    m_pendingIcon         = IconId::None;
    m_hasRequestThisFrame = false;
}

void TooltipManager::Render(sakura::core::Renderer& renderer)
{
    if (m_fadeAlpha <= 0.001f || m_activeTitle.empty())
    {
        return;
    }

    const bool reducedMotion = sakura::core::Config::GetInstance().Get<bool>("graphics.reduced_motion", false);
    const float alpha = reducedMotion
        ? std::clamp(m_fadeAlpha, 0.0f, 1.0f)
        : sakura::utils::EaseOutCubic(std::clamp(m_fadeAlpha, 0.0f, 1.0f));
    if (alpha <= 0.001f)
    {
        return;
    }

    auto& rm = sakura::core::ResourceManager::GetInstance();
    const sakura::core::FontHandle defaultFont = rm.GetDefaultFontHandle();
    const sakura::core::FontHandle boldFont    = rm.GetBoldFontHandle();
    const sakura::core::FontHandle titleFont   = (boldFont != sakura::core::INVALID_HANDLE) ? boldFont : defaultFont;
    const sakura::core::FontHandle detailFont  = (defaultFont != sakura::core::INVALID_HANDLE) ? defaultFont : boldFont;

    const float uiScale        = sakura::core::Layout::UiScale();
    const float titleFontSize  = sakura::core::Layout::FontSizeFromShortSide(renderer, 0.0165f);
    const float detailFontSize = sakura::core::Layout::FontSizeFromShortSide(renderer, 0.0136f);
    const float badgeFontSize  = sakura::core::Layout::FontSizeFromShortSide(renderer, 0.0120f);

    const float aspect = static_cast<float>(renderer.GetScreenHeight()) /
                         static_cast<float>(std::max(1, renderer.GetScreenWidth()));
    const float padY   = 0.0105f * uiScale;
    const float padX   = padY * std::clamp(aspect * 1.45f, 0.62f, 1.0f);
    const float rowGap = 0.0048f * uiScale;
    const float colGap = padX * 0.72f;

    sakura::core::TextMetrics titleMetrics{};
    if (titleFont != sakura::core::INVALID_HANDLE)
    {
        titleMetrics = renderer.MeasureText(titleFont, m_activeTitle, titleFontSize);
    }
    const float titleW = (titleMetrics.width > 0.0f)
        ? titleMetrics.width
        : EstimateFallbackTextWidth(m_activeTitle, titleFontSize);
    const float titleH = (titleMetrics.height > 0.0f)
        ? titleMetrics.height
        : (titleFontSize * 1.18f);

    const bool hasIcon = (m_activeIcon != IconId::None);
    sakura::core::NormRect iconSq{};
    if (hasIcon)
    {
        const float iconRefH = std::max(titleH * 1.04f, 0.020f * uiScale);
        iconSq = UIIcon::ComputeSquareDestRect(
            renderer,
            { 0.0f, 0.0f, 0.060f, iconRefH },
            1.0f);
    }

    const bool hasBadge = !m_activeShortcut.empty();
    float badgeW = 0.0f;
    float badgeH = 0.0f;
    if (hasBadge)
    {
        sakura::core::TextMetrics badgeMetrics{};
        if (titleFont != sakura::core::INVALID_HANDLE)
        {
            badgeMetrics = renderer.MeasureText(titleFont, m_activeShortcut, badgeFontSize);
        }
        const float rawBadgeW = (badgeMetrics.width > 0.0f)
            ? badgeMetrics.width
            : EstimateFallbackTextWidth(m_activeShortcut, badgeFontSize);
        const float rawBadgeH = (badgeMetrics.height > 0.0f)
            ? badgeMetrics.height
            : (badgeFontSize * 1.16f);
        badgeW = std::max(0.024f, rawBadgeW + padX * 1.50f);
        badgeH = std::max(titleH * 0.96f, rawBadgeH + 0.0062f * uiScale);
    }

    const float leadingOffset = hasIcon ? (iconSq.width + colGap) : 0.0f;
    const float maxDetailAvailW = std::max(0.08f, std::min(kMaxDetailLineWidth, kMaxTooltipWidth - padX * 2.0f - leadingOffset));
    const std::vector<std::string> detailLines = WrapDetailLines(
        renderer, detailFont, m_activeDetail, detailFontSize, maxDetailAvailW);

    float detailLineH  = detailFontSize * 1.18f;
    float maxDetailW   = 0.0f;
    if (!detailLines.empty())
    {
        if (detailFont != sakura::core::INVALID_HANDLE)
        {
            const auto dm = renderer.MeasureText(detailFont, detailLines.front(), detailFontSize);
            if (dm.height > 0.0f)
            {
                detailLineH = dm.height;
            }
        }
        for (const std::string& line : detailLines)
        {
            maxDetailW = std::max(maxDetailW, MeasureLineWidth(renderer, detailFont, line, detailFontSize));
        }
    }

    const float headerH = std::max({ titleH, hasIcon ? iconSq.height : 0.0f, hasBadge ? badgeH : 0.0f });
    const float headerContentW =
        leadingOffset + titleW + (hasBadge ? (colGap * 1.25f + badgeW) : 0.0f);
    const float detailContentW =
        detailLines.empty() ? 0.0f : (leadingOffset + maxDetailW);

    const float detailLineGap = 0.0030f * uiScale;
    const float detailBlockH  = detailLines.empty()
        ? 0.0f
        : (rowGap +
           static_cast<float>(detailLines.size()) * detailLineH +
           static_cast<float>(detailLines.size() - 1U) * detailLineGap);

    const float boxW = std::clamp(
        std::max(headerContentW, detailContentW) + padX * 2.0f,
        kMinTooltipWidth,
        kMaxTooltipWidth);
    const float boxH = std::clamp(
        padY * 2.0f + headerH + detailBlockH,
        0.036f,
        0.480f);

    const LayoutRect placed = ComputeTooltipPlacement({ m_pointerX, m_pointerY }, boxW, boxH);
    const float settleOffsetY = reducedMotion ? 0.0f : ((1.0f - alpha) * 0.0035f);
    const float cardY = std::clamp(placed.y + settleOffsetY, 0.01f, std::max(0.01f, 0.99f - placed.height));
    const sakura::core::NormRect cardRect{ placed.x, cardY, placed.width, placed.height };

    const auto& colors = sakura::core::Theme::GetInstance().Colors();
    VisualStyle::DrawGlassCard(
        renderer,
        cardRect,
        ScaleAlpha({ 24, 31, 56, 242 }, alpha),
        ScaleAlpha({ 13, 17, 34, 248 }, alpha),
        ScaleAlpha({ 250, 216, 157, 198 }, alpha),
        ScaleAlpha({ 246, 172, 200, 96 }, alpha),
        0.012f,
        0.52f * alpha);

    const float headerY = cardRect.y + padY;
    const float contentX = cardRect.x + padX;
    const float textLeftX = contentX + leadingOffset;

    if (hasIcon)
    {
        const sakura::core::NormRect iconSlot{
            contentX,
            headerY + (headerH - iconSq.height) * 0.5f,
            iconSq.width,
            iconSq.height
        };
        UIIcon::Draw(renderer, m_activeIcon, iconSlot, ScaleAlpha(colors.accent, alpha), 1.0f);
    }

    float titleRightEdge = cardRect.x + cardRect.width - padX;
    if (hasBadge)
    {
        const float clampedBadgeW = std::min(badgeW, std::max(0.022f, cardRect.width * 0.42f));
        const sakura::core::NormRect badgeRect{
            cardRect.x + cardRect.width - padX - clampedBadgeW,
            headerY + (headerH - badgeH) * 0.5f,
            clampedBadgeW,
            badgeH
        };
        VisualStyle::DrawBadgePill(
            renderer,
            badgeRect,
            m_activeShortcut,
            titleFont,
            badgeFontSize,
            ScaleAlpha({ 42, 48, 82, 228 }, alpha),
            ScaleAlpha({ 250, 216, 157, 175 }, alpha),
            ScaleAlpha({ 250, 216, 157, 255 }, alpha));
        titleRightEdge = badgeRect.x - colGap;
    }

    if (titleFont != sakura::core::INVALID_HANDLE)
    {
        const float availTitleW = std::max(0.010f, titleRightEdge - textLeftX);
        VisualStyle::DrawTextEllipsis(
            renderer,
            titleFont,
            m_activeTitle,
            textLeftX,
            headerY + (headerH - titleH) * 0.5f,
            titleFontSize,
            availTitleW,
            ScaleAlpha(colors.text, alpha),
            sakura::core::TextAlign::Left,
            0.88f);
    }

    if (!detailLines.empty() && detailFont != sakura::core::INVALID_HANDLE)
    {
        const float availDetailW = std::max(0.010f, (cardRect.x + cardRect.width - padX) - textLeftX);
        const sakura::core::Color detailColor = ScaleAlpha({ 184, 192, 216, 242 }, alpha);
        float lineY = headerY + headerH + rowGap;
        for (const std::string& line : detailLines)
        {
            VisualStyle::DrawTextEllipsis(
                renderer,
                detailFont,
                line,
                textLeftX,
                lineY,
                detailFontSize,
                availDetailW,
                detailColor,
                sakura::core::TextAlign::Left,
                0.90f);
            lineY += detailLineH + detailLineGap;
        }
    }
}

} // namespace sakura::ui
