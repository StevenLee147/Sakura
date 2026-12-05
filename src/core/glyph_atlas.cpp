#include "core/glyph_atlas.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#ifdef SAKURA_APP_TARGET
#include "utils/logger.h"
#endif

namespace sakura::core
{

GlyphPackResult PackGlyphRects(
    std::span<const GlyphPackInput> inputs,
    int atlasWidth,
    int atlasHeight,
    int paddingPx)
{
    GlyphPackResult result{};
    result.atlasWidth  = atlasWidth;
    result.atlasHeight = atlasHeight;
    result.paddingPx   = paddingPx;

    if (paddingPx < 0 ||
        atlasWidth <= 0 ||
        atlasHeight <= 0 ||
        static_cast<std::int64_t>(atlasWidth) <= static_cast<std::int64_t>(paddingPx) * 2 ||
        static_cast<std::int64_t>(atlasHeight) <= static_cast<std::int64_t>(paddingPx) * 2)
    {
        result.ok = false;
        return result;
    }

    if (inputs.empty())
    {
        result.ok = true;
        return result;
    }

    const int maxRight  = atlasWidth - paddingPx;
    const int maxBottom = atlasHeight - paddingPx;
    const int usableW   = atlasWidth - paddingPx * 2;
    const int usableH   = atlasHeight - paddingPx * 2;

    for (const auto& item : inputs)
    {
        if (item.width < 0 || item.height < 0 || item.width > usableW || item.height > usableH)
        {
            result.ok = false;
            return result;
        }
    }

    std::vector<std::size_t> order(inputs.size());
    for (std::size_t i = 0; i < inputs.size(); ++i)
    {
        order[i] = i;
    }

    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        if (inputs[a].height != inputs[b].height)
        {
            return inputs[a].height > inputs[b].height;
        }
        return inputs[a].width > inputs[b].width;
    });

    result.glyphs.resize(inputs.size());

    int cursorX     = paddingPx;
    int shelfY      = paddingPx;
    int shelfHeight = 0;

    const float fAtlasW = static_cast<float>(atlasWidth);
    const float fAtlasH = static_cast<float>(atlasHeight);

    for (const std::size_t idx : order)
    {
        const GlyphPackInput& src = inputs[idx];

        if (cursorX > paddingPx && cursorX + src.width > maxRight)
        {
            shelfY += shelfHeight + paddingPx;
            cursorX = paddingPx;
            shelfHeight = 0;
        }

        if (shelfY + src.height > maxBottom)
        {
            result.glyphs.clear();
            result.ok = false;
            return result;
        }

        PackedGlyph packed{};
        packed.codepoint = src.codepoint;
        packed.pixelX    = cursorX;
        packed.pixelY    = shelfY;
        packed.width     = src.width;
        packed.height    = src.height;
        packed.advance   = src.advance;
        packed.u0        = static_cast<float>(packed.pixelX) / fAtlasW;
        packed.v0        = static_cast<float>(packed.pixelY) / fAtlasH;
        packed.u1        = static_cast<float>(packed.pixelX + packed.width) / fAtlasW;
        packed.v1        = static_cast<float>(packed.pixelY + packed.height) / fAtlasH;

        result.glyphs[idx] = packed;

        shelfHeight = std::max(shelfHeight, src.height);
        cursorX += src.width + paddingPx;
    }

    result.ok = true;
    return result;
}

std::vector<std::uint32_t> GetDefaultHudAtlasCodepoints()
{
    std::vector<std::uint32_t> codepoints;
    codepoints.reserve(95);
    for (std::uint32_t cp = 0x20U; cp <= 0x7EU; ++cp)
    {
        codepoints.push_back(cp);
    }
    return codepoints;
}

bool IsAsciiAtlasTextCandidate(std::string_view text) noexcept
{
    if (text.empty())
    {
        return false;
    }
    for (const char ch : text)
    {
        const unsigned char byte = static_cast<unsigned char>(ch);
        if (byte < 0x20U || byte > 0x7EU)
        {
            return false;
        }
    }
    return true;
}

#ifdef SAKURA_APP_TARGET

GlyphAtlas::~GlyphAtlas()
{
    Release();
}

GlyphAtlas::GlyphAtlas(GlyphAtlas&& other) noexcept
    : m_texture(other.m_texture)
    , m_atlasWidth(other.m_atlasWidth)
    , m_atlasHeight(other.m_atlasHeight)
    , m_lineHeightPx(other.m_lineHeightPx)
    , m_glyphs(std::move(other.m_glyphs))
{
    other.m_texture      = nullptr;
    other.m_atlasWidth   = 0;
    other.m_atlasHeight  = 0;
    other.m_lineHeightPx = 0;
}

GlyphAtlas& GlyphAtlas::operator=(GlyphAtlas&& other) noexcept
{
    if (this != &other)
    {
        Release();
        m_texture      = other.m_texture;
        m_atlasWidth   = other.m_atlasWidth;
        m_atlasHeight  = other.m_atlasHeight;
        m_lineHeightPx = other.m_lineHeightPx;
        m_glyphs       = std::move(other.m_glyphs);

        other.m_texture      = nullptr;
        other.m_atlasWidth   = 0;
        other.m_atlasHeight  = 0;
        other.m_lineHeightPx = 0;
    }
    return *this;
}

void GlyphAtlas::Release()
{
    if (m_texture)
    {
        SDL_DestroyTexture(m_texture);
        m_texture = nullptr;
    }
    m_atlasWidth   = 0;
    m_atlasHeight  = 0;
    m_lineHeightPx = 0;
    m_glyphs.clear();
}

bool GlyphAtlas::Build(SDL_Renderer* renderer, TTF_Font* sizedFont, int atlasSize, int paddingPx)
{
    Release();

    if (!renderer || !sizedFont || paddingPx < 0 ||
        atlasSize <= 0 ||
        static_cast<std::int64_t>(atlasSize) <= static_cast<std::int64_t>(paddingPx) * 2)
    {
        return false;
    }

    int lineHeight = TTF_GetFontHeight(sizedFont);
    if (lineHeight <= 0)
    {
        lineHeight = TTF_GetFontLineSkip(sizedFont);
    }
    if (lineHeight <= 0)
    {
        return false;
    }

    const std::vector<std::uint32_t> codepoints = GetDefaultHudAtlasCodepoints();
    std::vector<GlyphPackInput> packInputs(codepoints.size());
    std::vector<SDL_Surface*> glyphSurfaces(codepoints.size(), nullptr);

    struct SurfaceGuard
    {
        std::vector<SDL_Surface*>& list;
        ~SurfaceGuard()
        {
            for (SDL_Surface*& surf : list)
            {
                if (surf)
                {
                    SDL_DestroySurface(surf);
                    surf = nullptr;
                }
            }
        }
    } surfaceGuard{ glyphSurfaces };

    const SDL_Color white{ 255, 255, 255, 255 };
    int renderedGlyphCount = 0;

    for (std::size_t i = 0; i < codepoints.size(); ++i)
    {
        const std::uint32_t cp = codepoints[i];
        int minx = 0;
        int maxx = 0;
        int miny = 0;
        int maxy = 0;
        int advance = 0;
        const bool hasMetrics = TTF_GetGlyphMetrics(sizedFont, cp, &minx, &maxx, &miny, &maxy, &advance);

        if (cp == 0x20U)
        {
            if (!hasMetrics || advance <= 0)
            {
                advance = std::max(1, lineHeight / 3);
            }
            packInputs[i] = GlyphPackInput{ cp, 0, 0, advance };
            continue;
        }

        SDL_Surface* glyphSurf = TTF_RenderGlyph_Blended(sizedFont, cp, white);
        glyphSurfaces[i] = glyphSurf;

        if (!glyphSurf || glyphSurf->w <= 0 || glyphSurf->h <= 0)
        {
            if (!hasMetrics || advance <= 0)
            {
                advance = std::max(1, lineHeight / 3);
            }
            packInputs[i] = GlyphPackInput{ cp, 0, 0, advance };
            continue;
        }

        if (!hasMetrics || advance <= 0)
        {
            advance = glyphSurf->w;
        }

        lineHeight = std::max(lineHeight, glyphSurf->h);
        packInputs[i] = GlyphPackInput{ cp, glyphSurf->w, glyphSurf->h, advance };
        ++renderedGlyphCount;
    }

    if (renderedGlyphCount == 0)
    {
        return false;
    }

    const GlyphPackResult packed = PackGlyphRects(packInputs, atlasSize, atlasSize, paddingPx);
    if (!packed.ok || packed.glyphs.size() != codepoints.size())
    {
        return false;
    }

    SDL_Surface* atlasSurface = SDL_CreateSurface(atlasSize, atlasSize, SDL_PIXELFORMAT_RGBA32);
    if (!atlasSurface)
    {
        LOG_WARN("GlyphAtlas::Build: SDL_CreateSurface 失败: {}", SDL_GetError());
        return false;
    }

    SDL_ClearSurface(atlasSurface, 1.0f, 1.0f, 1.0f, 0.0f);

    for (std::size_t i = 0; i < codepoints.size(); ++i)
    {
        SDL_Surface* glyphSurf = glyphSurfaces[i];
        const PackedGlyph& dstGlyph = packed.glyphs[i];
        if (!glyphSurf || dstGlyph.width <= 0 || dstGlyph.height <= 0)
        {
            continue;
        }

        SDL_SetSurfaceBlendMode(glyphSurf, SDL_BLENDMODE_NONE);
        const SDL_Rect dstRect{
            dstGlyph.pixelX,
            dstGlyph.pixelY,
            dstGlyph.width,
            dstGlyph.height
        };
        SDL_BlitSurface(glyphSurf, nullptr, atlasSurface, &dstRect);
    }

    SDL_Texture* texture = SDL_CreateTextureFromSurface(renderer, atlasSurface);
    SDL_DestroySurface(atlasSurface);

    if (!texture)
    {
        LOG_WARN("GlyphAtlas::Build: SDL_CreateTextureFromSurface 失败: {}", SDL_GetError());
        return false;
    }

    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);

    m_texture      = texture;
    m_atlasWidth   = atlasSize;
    m_atlasHeight  = atlasSize;
    m_lineHeightPx = lineHeight;
    m_glyphs.reserve(packed.glyphs.size());
    for (const PackedGlyph& glyph : packed.glyphs)
    {
        m_glyphs[glyph.codepoint] = glyph;
    }

    return true;
}

const PackedGlyph* GlyphAtlas::FindGlyph(std::uint32_t codepoint) const noexcept
{
    const auto it = m_glyphs.find(codepoint);
    return (it != m_glyphs.end()) ? &it->second : nullptr;
}

float GlyphAtlas::MeasureAsciiWidthPx(std::string_view text) const noexcept
{
    if (text.empty() || m_glyphs.empty())
    {
        return 0.0f;
    }

    int totalWidth = 0;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        const auto cp = static_cast<std::uint32_t>(static_cast<unsigned char>(text[i]));
        const PackedGlyph* glyph = FindGlyph(cp);
        if (!glyph)
        {
            continue;
        }
        if (i + 1U == text.size())
        {
            totalWidth += std::max(glyph->advance, glyph->width);
        }
        else
        {
            totalWidth += glyph->advance;
        }
    }
    return static_cast<float>(totalWidth);
}

#endif // SAKURA_APP_TARGET

} // namespace sakura::core
