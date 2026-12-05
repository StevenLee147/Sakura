#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

#ifdef SAKURA_APP_TARGET
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#endif

namespace sakura::core
{

struct GlyphPackInput
{
    std::uint32_t codepoint = 0;
    int           width     = 0;
    int           height    = 0;
    int           advance   = 0;
};

struct PackedGlyph
{
    std::uint32_t codepoint = 0;
    int           pixelX    = 0;
    int           pixelY    = 0;
    int           width     = 0;
    int           height    = 0;
    int           advance   = 0;
    float         u0        = 0.0f;
    float         v0        = 0.0f;
    float         u1        = 0.0f;
    float         v1        = 0.0f;
};

struct GlyphPackResult
{
    bool                     ok          = false;
    int                      atlasWidth  = 0;
    int                      atlasHeight = 0;
    int                      paddingPx   = 2;
    std::vector<PackedGlyph> glyphs;
};

// 纯算法矩形装箱排布器（含防渗色像素安全边距 paddingPx，供单测与 GPU 图集共用）
GlyphPackResult PackGlyphRects(
    std::span<const GlyphPackInput> inputs,
    int atlasWidth  = 1024,
    int atlasHeight = 1024,
    int paddingPx   = 2);

// 返回 95 个可打印 ASCII 字符码点 (0x20..0x7E)，覆盖 HUD 分数/连击/准确率/毫秒误差/帧率
std::vector<std::uint32_t> GetDefaultHudAtlasCodepoints();

// 判断字符串是否完全由可走 HUD 图集合批的可打印 ASCII 组成
bool IsAsciiAtlasTextCandidate(std::string_view text) noexcept;

#ifdef SAKURA_APP_TARGET
class GlyphAtlas
{
public:
    GlyphAtlas() = default;
    ~GlyphAtlas();

    GlyphAtlas(const GlyphAtlas&) = delete;
    GlyphAtlas& operator=(const GlyphAtlas&) = delete;
    GlyphAtlas(GlyphAtlas&& other) noexcept;
    GlyphAtlas& operator=(GlyphAtlas&& other) noexcept;

    bool Build(SDL_Renderer* renderer, TTF_Font* sizedFont, int atlasSize = 1024, int paddingPx = 2);
    void Release();

    bool IsValid() const noexcept { return m_texture != nullptr; }
    SDL_Texture* GetTexture() const noexcept { return m_texture; }
    int GetLineHeightPx() const noexcept { return m_lineHeightPx; }
    const PackedGlyph* FindGlyph(std::uint32_t codepoint) const noexcept;
    float MeasureAsciiWidthPx(std::string_view text) const noexcept;

private:
    SDL_Texture*                                    m_texture      = nullptr;
    int                                             m_atlasWidth   = 0;
    int                                             m_atlasHeight  = 0;
    int                                             m_lineHeightPx = 0;
    std::unordered_map<std::uint32_t, PackedGlyph>  m_glyphs;
};
#endif

} // namespace sakura::core
