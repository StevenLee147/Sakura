#pragma once

#include <SDL3/SDL.h>
#include "core/dpi_scale.h"
#include "core/glyph_atlas.h"
#include "resource_manager.h"
#include "ui/scroll_layout_math.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <string_view>
#include <unordered_map>

namespace sakura::core
{

// ============================================================================
// Color — RGBA 颜色
// ============================================================================
struct Color
{
    uint8_t r = 255;
    uint8_t g = 255;
    uint8_t b = 255;
    uint8_t a = 255;

    constexpr Color() = default;
    constexpr Color(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255)
        : r(r), g(g), b(b), a(a) {}

    SDL_FColor ToSDLFColor() const
    {
        return { r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f };
    }

    Color WithAlpha(uint8_t newAlpha) const { return { r, g, b, newAlpha }; }

    // 预制颜色
    static const Color White;
    static const Color Black;
    static const Color Red;
    static const Color Green;
    static const Color Blue;
    static const Color Yellow;
    static const Color Cyan;
    static const Color Magenta;
    static const Color Transparent;
    static const Color DarkBlue;    // 深蓝色背景 (15,15,35)
};

// ============================================================================
// NormRect — 归一化矩形 (x,y,width,height 均为 0.0~1.0)
// ============================================================================
struct NormPoint
{
    float x = 0.0f;
    float y = 0.0f;

    constexpr NormPoint() = default;
    constexpr NormPoint(float x, float y) : x(x), y(y) {}
};

struct RibbonNode
{
    float x         = 0.0f;
    float y         = 0.0f;
    float normWidth = 0.008f; // 全宽（相对屏幕短边）
    Color coreColor = Color::White;
    Color edgeColor = Color{ 255, 255, 255, 0 };
};

struct NormRect
{
    float x      = 0.0f;
    float y      = 0.0f;
    float width  = 1.0f;
    float height = 1.0f;

    constexpr NormRect() = default;
    constexpr NormRect(float x, float y, float w, float h)
        : x(x), y(y), width(w), height(h) {}

    // 归一化坐标 → 像素矩形
    SDL_FRect ToPixel(int screenW, int screenH) const
    {
        return {
            x      * static_cast<float>(screenW),
            y      * static_cast<float>(screenH),
            width  * static_cast<float>(screenW),
            height * static_cast<float>(screenH)
        };
    }
};

// ============================================================================
// TextAlign — 文字对齐方式
// ============================================================================
enum class TextAlign
{
    Left,
    Center,
    Right
};

struct TextMetrics
{
    float width  = 0.0f;
    float height = 0.0f;
};

// ============================================================================
// BlendMode — 混合模式
// ============================================================================
enum class BlendMode
{
    None,
    Alpha,
    Additive,
    Multiply
};

struct RenderFrameStats
{
    uint32_t batchCount  = 0;
    uint32_t vertexCount = 0;
    uint32_t indexCount  = 0;
};

// ============================================================================
// Renderer — SDL3 GPU 加速的 2D 渲染器
// ============================================================================
class Renderer
{
public:
    Renderer();
    ~Renderer();

    // 不允许拷贝
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // 初始化，绑定到指定窗口
    bool Initialize(SDL_Window* window);

    // 销毁渲染器
    void Destroy();

    // ── 帧管理 ────────────────────────────────────────────────────────────────

    // 开始新一帧
    void BeginFrame();

    // 结束帧，提交渲染
    void EndFrame();
    RenderFrameStats GetLastFrameStats() const { return m_lastFrameStats; }
    RenderFrameStats GetCurrentFrameStats() const { return m_currFrameStats; }

    // 设置清屏颜色并清屏
    void Clear(Color color = Color::DarkBlue);

    // ── 归一化坐标转换 ────────────────────────────────────────────────────────

    float ToPixelX(float normX) const;
    float ToPixelY(float normY) const;
    float ToPixelW(float normW) const;
    float ToPixelH(float normH) const;

    // ── 基础图形绘制（归一化坐标）────────────────────────────────────────────

    void DrawFilledRect(NormRect rect, Color color);
    void DrawRectOutline(NormRect rect, Color color, float normThickness = 0.002f);
    void DrawGradientRect(NormRect rect, Color colorTopLeft, Color colorTopRight, Color colorBottomLeft, Color colorBottomRight);

    // ── 文字渲染 ──────────────────────────────────────────────────────────────

    // normFontSize: 字号相对屏幕高度的比例（0.03 = 屏幕高度的 3%）
    // normX, normY: 文字左上角/中心/右上角的归一化坐标（取决于 align）
    void DrawText(FontHandle font,
                  std::string_view text,
                  float normX,
                  float normY,
                  float normFontSize,
                  Color color,
                  TextAlign align = TextAlign::Left);

    void DrawAtlasText(FontHandle font,
                       std::string_view text,
                       float normX,
                       float normY,
                       float normFontSize,
                       Color color,
                       TextAlign align = TextAlign::Left);

    // 测量文字的归一化宽度（用来布局）
    float MeasureTextWidth(FontHandle font,
                           std::string_view text,
                           float normFontSize) const;

    TextMetrics MeasureText(FontHandle font,
                            std::string_view text,
                            float normFontSize) const;

    // ── Sprite 渲染 ───────────────────────────────────────────────────────────

    // 简单贴图（整张纹理，可旋转）
    // rotation: 顺时针度数，0 = 不旋转
    void DrawSprite(TextureHandle texture,
                    NormRect dest,
                    float rotation = 0.0f,
                    Color tint     = Color::White,
                    float alpha    = 1.0f);

    // 带源矩形的贴图（精灵图集）
    void DrawSpriteEx(TextureHandle texture,
                      NormRect src,
                      NormRect dest,
                      float rotation = 0.0f,
                      Color tint     = Color::White,
                      float alpha    = 1.0f);

    // ── 几何图形（归一化坐标）────────────────────────────────────────────────

    // 实心圆，cx/cy = 圆心，normRadius = 半径（相对屏幕较短边）
    void DrawCircleFilled(float cx, float cy, float normRadius, Color color,
                          int segments = 64);

    // 圆形轮廓
    void DrawCircleOutline(float cx, float cy, float normRadius, Color color,
                           float normThickness = 0.002f, int segments = 64);

    // 直线（带厚度），x1/y1 → x2/y2 均为归一化坐标
    void DrawLine(float x1, float y1, float x2, float y2, Color color,
                  float normThickness = 0.002f);

    // 弧线，angles 单位：度（0 = 右方，顺时针）
    void DrawArc(float cx, float cy, float normRadius,
                 float startAngleDeg, float endAngleDeg,
                 Color color, float normThickness = 0.002f,
                 int segments = 64);

    // 圆角矩形
    void DrawRoundedRect(NormRect rect, float normCornerRadius,
                         Color color, bool filled = true,
                         int cornerSegments = 12,
                         float normThickness = 0.002f);

    // 四角渐变抗锯齿填充圆角矩形
    void DrawRoundedGradientRect(NormRect rect, float normCornerRadius,
                                 Color topLeft, Color topRight,
                                 Color bottomLeft, Color bottomRight,
                                 int cornerSegments = 12,
                                 bool antiAliased = true);

    // 上下渐变无接缝圆角描边（用于磨砂玻璃鎏金高光边框）
    void DrawRoundedRectOutlineGradient(NormRect rect, float normCornerRadius,
                                        Color topColor, Color bottomColor,
                                        float normThickness = 0.002f,
                                        int cornerSegments = 12);

    // 柔和圆角外阴影 / 外发光扩散环
    void DrawSoftShadow(NormRect rect, float normCornerRadius,
                        float normSpread, Color shadowColor,
                        float normOffsetY = 0.004f,
                        int cornerSegments = 10);

    // 径向渐变椭圆/圆（cx/cy 归一化，半径相对屏幕短边）
    void DrawRadialGradient(float cx, float cy,
                            float normRadiusX, float normRadiusY,
                            Color innerColor, Color outerColor,
                            int segments = 48);

    // 环形/扇环内外径向渐变（用于缩圈、水波纹、光环）
    void DrawRingGradient(float cx, float cy,
                          float normInnerRadius, float normOuterRadius,
                          Color innerColor, Color outerColor,
                          int segments = 64,
                          float startAngleDeg = 0.0f,
                          float endAngleDeg = 360.0f);

    // 任意四点彩色四边形（透视光柱、斜切流光条、菱形装饰）
    void DrawQuad(NormPoint p0, NormPoint p1, NormPoint p2, NormPoint p3,
                  Color c0, Color c1, Color c2, Color c3);

    // 任意四点变形精灵贴图（用于 3D 翻飞樱瓣透视缩进）
    void DrawSpriteQuad(TextureHandle texture,
                        NormPoint p0, NormPoint p1, NormPoint p2, NormPoint p3,
                        Color tint = Color::White, float alpha = 1.0f);

    // 变宽发光丝绸条带（中心高亮核 + 边缘柔化光晕）
    void DrawRibbonStrip(const RibbonNode* nodes, int count, bool roundedCaps = true);

    // Catmull-Rom 平滑样条丝绸条带（用于滑条轨道、光标拖尾、音频丝带）
    void DrawCatmullRomRibbon(const NormPoint* controlPoints, int count,
                              float startNormWidth, float endNormWidth,
                              Color coreStart, Color coreEnd,
                              Color auraStart, Color auraEnd,
                              int subdivisionsPerSegment = 8,
                              bool roundedCaps = true);

    // ── 混合模式 ──────────────────────────────────────────────────────────────
    void SetBlendMode(BlendMode mode);

    // ── 归一化裁剪矩形栈 ──────────────────────────────────────────────────────
    void PushClipRect(NormRect normRect);
    void PopClipRect();
    void ResetClipRects();
    bool HasActiveClipRect() const noexcept;
    NormRect GetCurrentClipRect() const noexcept;

    // ── 屏幕震动 viewport 偏移 ────────────────────────────────────────────────
    // 每帧在 Clear() 之前调用，设置渲染偏移（单位：像素）
    // 正值 => 内容向右/下移；负值 => 向左/上移
    void SetViewportShake(int pixelDx, int pixelDy);

    // 重置震动偏移（恢复全屏 viewport）
    void ResetViewportShake();

    // ── 屏幕信息 ──────────────────────────────────────────────────────────────
    int GetScreenWidth()  const;
    int GetScreenHeight() const;
    void RefreshOutputSize();
    void SyncOutputSizeOverride(int width, int height);

    // ── 原生访问器 ────────────────────────────────────────────────────────────
    SDL_Renderer* GetSDLRenderer() const { Flush(); return m_renderer; }
    void Flush() const;
    void ReleaseTextResources();
    void DrawPetal(float cx, float cy, float size, float rotation, Color color);

    // 获取底层 GPU 设备（SDL 3.2+，可能为 nullptr）
    SDL_GPUDevice* GetGPUDevice()   const;

    bool IsValid() const { return m_renderer != nullptr; }

private:
    struct TextCacheEntry
    {
        SDL_Texture* texture = nullptr;
        float width = 0.0f;
        float height = 0.0f;
        std::size_t byteSize = 0;
        uint64_t lastUsed = 0;
    };

    TTF_Font* GetOrCreateSizedFont(FontHandle fontHandle, int pixelFontSize);
    TextCacheEntry* GetOrCreateTextCacheEntry(FontHandle fontHandle,
                                              std::string_view text,
                                              int pixelFontSize);
    void TrimTextCache();
    void ClearTextCache();
    void EvictSizedFont(uint64_t fontKey);
    void ClearSizedFonts();
#ifdef SAKURA_APP_TARGET
    struct GlyphAtlasCacheEntry
    {
        GlyphAtlas atlas;
        uint64_t   lastUsed = 0;
    };
    GlyphAtlas* GetOrCreateGlyphAtlas(FontHandle fontHandle, int pixelFontSize);
    void TrimGlyphAtlasCache();
#endif
    void FlushAtlasBatch() const;
    void FlushUntexturedBatch() const;
    void QueueGeometry(const SDL_Vertex* vertices, int vertexCount, const int* indices, int indexCount);
    void ApplyClipRect(sakura::ui::LayoutRect rect);

    static constexpr std::size_t MAX_TEXT_CACHE_ENTRIES  = 768;
    static constexpr std::size_t MAX_TEXT_CACHE_BYTES    = 96ULL * 1024ULL * 1024ULL;
    static constexpr std::size_t MAX_GLYPH_ATLAS_ENTRIES = 12;

    SDL_Renderer* m_renderer = nullptr;
    SDL_Window*   m_window   = nullptr;
    std::unordered_map<std::string, TextCacheEntry> m_textCache;
    std::size_t m_textCacheBytes = 0;
    uint64_t m_textCacheUseCounter = 0;
#ifdef SAKURA_APP_TARGET
    std::unordered_map<uint64_t, GlyphAtlasCacheEntry> m_glyphAtlases;
    uint64_t m_glyphAtlasUseCounter = 0;
#endif
    std::unordered_map<uint64_t, TTF_Font*> m_sizedFonts;
    std::unordered_map<uint64_t, std::vector<TTF_Font*>> m_sizedFontFallbacks;
    mutable SDL_Texture* m_atlasBatchTexture = nullptr;
    mutable std::vector<SDL_Vertex> m_atlasVertices;
    mutable std::vector<int> m_atlasIndices;
    mutable std::vector<SDL_Vertex> m_vertices;
    mutable std::vector<int> m_indices;
    int m_width = 0, m_height = 0;

    // 屏幕震动用 viewport 偏移（像素）
    int m_shakeOffsetX = 0;
    int m_shakeOffsetY = 0;
    sakura::ui::ClipRectStack m_clipStack;
    mutable RenderFrameStats m_currFrameStats{};
    RenderFrameStats         m_lastFrameStats{};
};

} // namespace sakura::core
