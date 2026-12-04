// editor_mouse_area.cpp — 鼠标端音符编辑区实现

#include "editor_mouse_area.h"
#include "core/theme.h"
#include "ui/visual_style.h"
#include "utils/logger.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace sakura::editor
{

EditorMouseArea::EditorMouseArea(EditorCore& core)
    : m_core(core)
{
}

// ═════════════════════════════════════════════════════════════════════════════
// 选区拾取与框选辅助
// ═════════════════════════════════════════════════════════════════════════════

int EditorMouseArea::FindVisibleMouseNote(int curTimeMs, float areaNX, float areaNY) const
{
    // 优先命中当前播放头附近的鼠标音符
    const int nearHit = m_core.FindMouseNote(curTimeMs, areaNX, areaNY, 120, 0.068f);
    if (nearHit >= 0) return nearHit;

    // 其次在当前可见接近时间窗 [curTime - m_approachMs, curTime + m_approachMs] 内拾取最近音符
    const auto& notes = m_core.GetChartData().mouseNotes;
    constexpr float kHitRadiusNX = 0.072f;
    int   bestIdx   = -1;
    float bestScore = 1e9f;

    for (int i = 0; i < static_cast<int>(notes.size()); ++i)
    {
        const auto& n = notes[i];
        const int timeDist = std::abs(n.time - curTimeMs);
        if (timeDist > m_approachMs) continue;

        float minXYDist = std::hypot(n.x - areaNX, n.y - areaNY);
        if (n.type == sakura::game::NoteType::Slider && !n.sliderPath.empty())
        {
            for (const auto& pt : n.sliderPath)
            {
                minXYDist = std::min(minXYDist, std::hypot(pt.first - areaNX, pt.second - areaNY));
            }
        }

        if (minXYDist <= kHitRadiusNX)
        {
            const float score = minXYDist * 10.0f
                              + static_cast<float>(timeDist) / static_cast<float>(std::max(1, m_approachMs));
            if (score < bestScore)
            {
                bestScore = score;
                bestIdx   = i;
            }
        }
    }
    return bestIdx;
}

void EditorMouseArea::UpdateBoxSelection(bool additive)
{
    const float minNX = std::clamp(std::min(m_boxStartNX, m_boxCurrentNX), 0.0f, 1.0f);
    const float maxNX = std::clamp(std::max(m_boxStartNX, m_boxCurrentNX), 0.0f, 1.0f);
    const float minNY = std::clamp(std::min(m_boxStartNY, m_boxCurrentNY), 0.0f, 1.0f);
    const float maxNY = std::clamp(std::max(m_boxStartNY, m_boxCurrentNY), 0.0f, 1.0f);
    const int curTime = m_core.GetCurrentTimeMs();

    m_core.SelectMouseNotesInBox(
        curTime - m_approachMs,
        curTime + m_approachMs,
        minNX, maxNX, minNY, maxNY,
        additive);
}

// ═════════════════════════════════════════════════════════════════════════════
// Render
// ═════════════════════════════════════════════════════════════════════════════

void EditorMouseArea::Render(sakura::core::Renderer& renderer)
{
    DrawBackground  (renderer);
    renderer.PushClipRect({ AREA_X, AREA_Y, AREA_W, AREA_H });
    DrawMouseNotes  (renderer);
    DrawWipSlider   (renderer);
    DrawHoverPreview(renderer);
    DrawSelectionBox(renderer);
    renderer.PopClipRect();
}

// ── DrawBackground ────────────────────────────────────────────────────────────
void EditorMouseArea::DrawBackground(sakura::core::Renderer& renderer)
{
    const auto& palette = sakura::core::Theme::GetInstance().Colors();
    sakura::ui::VisualStyle::DrawGlassCard(renderer, { AREA_X, AREA_Y, AREA_W, AREA_H },
        { 14, 18, 34, 218 }, { 9, 12, 24, 238 },
        palette.gildedHairline, palette.surfaceBorder, 0.010f, 0.36f);

    // 4×4 辅助构图网格与中心十字准星
    for (int g = 1; g <= 3; ++g)
    {
        const float gx = AREA_X + AREA_W * (static_cast<float>(g) * 0.25f);
        const float gy = AREA_Y + AREA_H * (static_cast<float>(g) * 0.25f);
        const uint8_t alpha = (g == 2) ? 48 : 24;
        renderer.DrawLine(gx, AREA_Y + 0.008f, gx, AREA_Y + AREA_H - 0.008f, { 155, 148, 198, alpha }, 0.001f);
        renderer.DrawLine(AREA_X + 0.008f, gy, AREA_X + AREA_W - 0.008f, gy, { 155, 148, 198, alpha }, 0.001f);
    }

    // 区域标题文字与工具胶囊
    if (m_font != sakura::core::INVALID_HANDLE)
    {
        const NoteToolType tool = m_core.GetNoteTool();
        const bool mouseActive = (tool == NoteToolType::Circle || tool == NoteToolType::Slider);
        const char* hint =
            (tool == NoteToolType::Circle) ? "左键放置  ·  Shift+拖拽框选  ·  Ctrl+点击多选" :
            (tool == NoteToolType::Slider) ? "左键添加折点  ·  右键 / Enter 完成  ·  Shift+拖拽框选" :
            "按 3 / 4 切换工具  ·  Shift+拖拽框选  ·  Ctrl+点击多选";

        sakura::ui::VisualStyle::DrawBadgePill(renderer,
            { AREA_X + AREA_W * 0.5f - 0.075f, AREA_Y + 0.012f, 0.150f, 0.028f },
            "2D 鼠标音符画布", m_font, 0.0145f,
            mouseActive ? sakura::core::Color{ 44, 30, 62, 205 } : sakura::core::Color{ 22, 26, 46, 185 },
            mouseActive ? palette.primary : palette.surfaceBorder,
            mouseActive ? palette.accent : palette.textDim);
        sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_font, hint,
            AREA_X + AREA_W * 0.5f, AREA_Y + 0.045f, 0.0136f, AREA_W - 0.024f,
            mouseActive ? palette.text : palette.textMuted,
            sakura::core::TextAlign::Center);
    }
}

// ── DrawMouseNotes ────────────────────────────────────────────────────────────
void EditorMouseArea::DrawMouseNotes(sakura::core::Renderer& renderer)
{
    const auto& palette   = sakura::core::Theme::GetInstance().Colors();
    const auto& notes     = m_core.GetChartData().mouseNotes;
    const int   curTimeMs = m_core.GetCurrentTimeMs();

    for (int i = 0; i < static_cast<int>(notes.size()); ++i)
    {
        const auto& n = notes[i];
        const int diffMs = n.time - curTimeMs;
        if (std::abs(diffMs) > m_approachMs) continue;

        const float proximity = 1.0f - std::clamp(
            static_cast<float>(std::abs(diffMs)) / static_cast<float>(std::max(1, m_approachMs)), 0.0f, 1.0f);
        const uint8_t baseAlpha = static_cast<uint8_t>(65.0f + 180.0f * proximity);
        const float sx = ToScreenX(n.x);
        const float sy = ToScreenY(n.y);
        const bool isSelected = m_core.IsMouseNoteSelected(i);

        if (n.type == sakura::game::NoteType::Circle)
        {
            const sakura::core::Color coreCol = isSelected
                ? palette.accent
                : sakura::core::Color{ palette.circleColor.r, palette.circleColor.g, palette.circleColor.b, baseAlpha };

            renderer.SetBlendMode(sakura::core::BlendMode::Additive);
            renderer.DrawRadialGradient(sx, sy, CIRCLE_R * 1.65f, CIRCLE_R * 1.65f,
                { coreCol.r, coreCol.g, coreCol.b, static_cast<uint8_t>(static_cast<float>(baseAlpha) * 0.42f) },
                { coreCol.r, coreCol.g, coreCol.b, 0 });
            renderer.SetBlendMode(sakura::core::BlendMode::Alpha);

            // 时间接近缩圈预览
            if (diffMs >= 0)
            {
                const float approachScale = 1.0f + std::clamp(static_cast<float>(diffMs) / 1500.0f, 0.0f, 1.4f);
                const float ar = CIRCLE_R * 0.72f * approachScale;
                renderer.DrawRingGradient(sx, sy, ar - 0.0014f, ar + 0.0018f,
                    { palette.accent.r, palette.accent.g, palette.accent.b, static_cast<uint8_t>(static_cast<float>(baseAlpha) * 0.65f) },
                    { palette.primary.r, palette.primary.g, palette.primary.b, 0 }, 36);
            }

            const float hitR = CIRCLE_R * 0.72f;
            renderer.DrawCircleFilled(sx, sy, hitR, coreCol, 32);
            renderer.DrawCircleFilled(sx, sy, hitR * 0.42f, { 255, 246, 250, baseAlpha }, 20);
            renderer.DrawCircleOutline(sx, sy, hitR,
                isSelected ? sakura::core::Color{ 255, 255, 255, 250 } : sakura::core::Color{ 255, 240, 248, baseAlpha },
                isSelected ? 0.0024f : 0.0016f, 36);

            if (isSelected)
            {
                renderer.SetBlendMode(sakura::core::BlendMode::Additive);
                renderer.DrawRingGradient(sx, sy, hitR + 0.002f, hitR + 0.013f,
                    { 122, 238, 255, 215 }, { 255, 214, 120, 0 }, 40);
                renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
                renderer.DrawCircleOutline(sx, sy, hitR + 0.0046f,
                    { 138, 242, 255, 248 }, 0.0020f, 40);
            }
        }
        else if (n.type == sakura::game::NoteType::Slider)
        {
            if (n.sliderPath.size() >= 2)
            {
                std::vector<sakura::core::RibbonNode> ribbon;
                ribbon.reserve(n.sliderPath.size());
                const sakura::core::Color spineCol = isSelected
                    ? sakura::core::Color{ palette.accent.r, palette.accent.g, palette.accent.b, std::max<uint8_t>(baseAlpha, 215) }
                    : sakura::core::Color{ 175, 235, 255, baseAlpha };
                const sakura::core::Color edgeCol = isSelected
                    ? sakura::core::Color{ palette.primary.r, palette.primary.g, palette.primary.b, 60 }
                    : sakura::core::Color{ palette.holdColor.r, palette.holdColor.g, palette.holdColor.b, 42 };

                for (const auto& pt : n.sliderPath)
                {
                    ribbon.push_back({
                        ToScreenX(pt.first), ToScreenY(pt.second), 0.0095f, spineCol, edgeCol
                    });
                }
                renderer.DrawRibbonStrip(ribbon.data(), static_cast<int>(ribbon.size()), true);

                for (size_t p = 1; p < n.sliderPath.size(); ++p)
                {
                    const float wx = ToScreenX(n.sliderPath[p].first);
                    const float wy = ToScreenY(n.sliderPath[p].second);
                    const bool isTail = (p + 1 == n.sliderPath.size());
                    renderer.DrawCircleFilled(wx, wy, isTail ? 0.0075f : 0.0052f, spineCol, 22);
                    renderer.DrawCircleOutline(wx, wy, isTail ? 0.0092f : 0.0068f,
                        isSelected ? sakura::core::Color{ 138, 242, 255, 235 }
                                   : sakura::core::Color{ 255, 255, 255, static_cast<uint8_t>(static_cast<float>(baseAlpha) * 0.8f) },
                        0.0012f, 22);
                }

                const float startX = ToScreenX(n.sliderPath.front().first);
                const float startY = ToScreenY(n.sliderPath.front().second);
                const float headR  = CIRCLE_R * 0.68f;
                renderer.DrawCircleFilled(startX, startY, headR,
                    isSelected ? palette.accent : sakura::core::Color{ palette.primary.r, palette.primary.g, palette.primary.b, baseAlpha }, 32);
                renderer.DrawCircleFilled(startX, startY, headR * 0.42f, { 255, 248, 252, baseAlpha }, 20);
                renderer.DrawCircleOutline(startX, startY, headR,
                    isSelected ? sakura::core::Color{ 255, 255, 255, 250 } : sakura::core::Color{ 255, 255, 255, baseAlpha },
                    isSelected ? 0.0022f : 0.0018f, 32);

                if (isSelected)
                {
                    renderer.SetBlendMode(sakura::core::BlendMode::Additive);
                    renderer.DrawRingGradient(startX, startY, headR + 0.002f, headR + 0.013f,
                        { 122, 238, 255, 215 }, { 255, 214, 120, 0 }, 40);
                    renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
                    renderer.DrawCircleOutline(startX, startY, headR + 0.0046f,
                        { 138, 242, 255, 248 }, 0.0020f, 40);
                }
            }
        }

        // 跨区连携同押组 LINK #N 胶囊徽章
        if (n.linkId > 0)
        {
            const float anchorX = (n.type == sakura::game::NoteType::Slider && !n.sliderPath.empty())
                ? ToScreenX(n.sliderPath.front().first)
                : sx;
            const float anchorY = (n.type == sakura::game::NoteType::Slider && !n.sliderPath.empty())
                ? ToScreenY(n.sliderPath.front().second)
                : sy;
            const float r = (n.type == sakura::game::NoteType::Slider) ? (CIRCLE_R * 0.68f) : (CIRCLE_R * 0.72f);

            renderer.DrawCircleOutline(anchorX, anchorY, r + 0.0024f,
                { 122, 232, 255, static_cast<uint8_t>(std::max<int>(baseAlpha, 195)) }, 0.0015f, 36);

            if (m_font != sakura::core::INVALID_HANDLE)
            {
                const std::string linkText = "LINK #" + std::to_string(n.linkId);
                constexpr float pillW = 0.058f;
                constexpr float pillH = 0.020f;
                const float pillX = std::clamp(anchorX - pillW * 0.5f,
                    AREA_X + 0.006f, AREA_X + AREA_W - pillW - 0.006f);
                float pillY = anchorY - r - pillH - 0.006f;
                if (pillY < AREA_Y + 0.058f)
                {
                    pillY = std::min(AREA_Y + AREA_H - pillH - 0.006f, anchorY + r + 0.006f);
                }
                sakura::ui::VisualStyle::DrawBadgePill(renderer,
                    { pillX, pillY, pillW, pillH },
                    linkText, m_font, 0.0115f,
                    { 18, 42, 60, 228 },
                    { 122, 232, 255, 235 },
                    { 176, 246, 255, 255 });
            }
        }
    }
}

// ── DrawWipSlider ─────────────────────────────────────────────────────────────
void EditorMouseArea::DrawWipSlider(sakura::core::Renderer& renderer)
{
    if (!m_core.HasWipSlider()) return;
    const sakura::game::MouseNote* wip = m_core.GetWipSlider();
    if (!wip || wip->sliderPath.empty()) return;
    const auto& palette = sakura::core::Theme::GetInstance().Colors();

    std::vector<sakura::core::RibbonNode> ribbon;
    ribbon.reserve(wip->sliderPath.size() + 1);
    for (const auto& pt : wip->sliderPath)
    {
        ribbon.push_back({
            ToScreenX(pt.first), ToScreenY(pt.second), 0.0095f,
            { 140, 255, 205, 225 }, { 80, 220, 175, 45 }
        });
    }
    if (ribbon.size() >= 2)
        renderer.DrawRibbonStrip(ribbon.data(), static_cast<int>(ribbon.size()), true);

    // 最后一个点到鼠标悬停位置的虚实引导线
    if (m_hoverNX >= 0.0f && !wip->sliderPath.empty())
    {
        const float lastX = ToScreenX(wip->sliderPath.back().first);
        const float lastY = ToScreenY(wip->sliderPath.back().second);
        const float hoverSX = ToScreenX(m_hoverNX);
        const float hoverSY = ToScreenY(m_hoverNY);
        renderer.DrawLine(lastX, lastY, hoverSX, hoverSY,
            { 140, 255, 205, 150 }, 0.0022f);
    }

    for (size_t idx = 0; idx < wip->sliderPath.size(); ++idx)
    {
        const float px = ToScreenX(wip->sliderPath[idx].first);
        const float py = ToScreenY(wip->sliderPath[idx].second);
        const float r  = (idx == 0) ? (CIRCLE_R * 0.62f) : 0.0065f;
        renderer.DrawCircleFilled(px, py, r, { 130, 250, 195, 235 }, 24);
        renderer.DrawCircleOutline(px, py, r + 0.002f, { 255, 255, 255, 220 }, 0.0014f, 24);
    }

    if (m_font != sakura::core::INVALID_HANDLE)
    {
        const std::string hint = "正在绘制 Slider · " + std::to_string(wip->sliderPath.size())
                               + " 锚点 (右键/Enter 完成)";
        const sakura::core::NormRect wipRect{ AREA_X + 0.020f, AREA_Y + AREA_H - 0.040f, AREA_W - 0.040f, 0.028f };
        sakura::ui::VisualStyle::DrawGlassCard(renderer, wipRect,
            { 18, 42, 38, 224 }, { 14, 32, 30, 236 },
            { 120, 245, 190, 215 }, { 80, 185, 150, 120 },
            wipRect.height * 0.48f, 0.16f);
        renderer.PushClipRect(wipRect);
        const float textH = renderer.MeasureText(m_font, "Ag", 0.0132f).height;
        sakura::ui::VisualStyle::DrawTextEllipsis(renderer, m_font, hint,
            wipRect.x + wipRect.width * 0.5f,
            wipRect.y + (wipRect.height - textH) * 0.5f,
            0.0132f, wipRect.width - 0.016f, palette.text, sakura::core::TextAlign::Center);
        renderer.PopClipRect();
    }
}

// ── DrawHoverPreview ──────────────────────────────────────────────────────────
void EditorMouseArea::DrawHoverPreview(sakura::core::Renderer& renderer)
{
    if (m_boxSelecting || m_hoverNX < 0.0f) return;
    const auto& palette = sakura::core::Theme::GetInstance().Colors();

    const float sx = ToScreenX(m_hoverNX);
    const float sy = ToScreenY(m_hoverNY);

    const NoteToolType tool = m_core.GetNoteTool();
    if (tool == NoteToolType::Circle)
    {
        const float r = CIRCLE_R * 0.72f;
        renderer.DrawRingGradient(sx, sy, r - 0.002f, r + 0.003f,
            { palette.circleColor.r, palette.circleColor.g, palette.circleColor.b, 165 },
            { palette.primary.r, palette.primary.g, palette.primary.b, 20 }, 36);
        renderer.DrawCircleFilled(sx, sy, r * 0.35f,
            { palette.accent.r, palette.accent.g, palette.accent.b, 160 }, 20);
    }
    else if (tool == NoteToolType::Slider)
    {
        renderer.DrawRingGradient(sx, sy, 0.006f, 0.010f,
            { 130, 250, 195, 185 }, { 130, 250, 195, 20 }, 28);
        renderer.DrawCircleFilled(sx, sy, 0.0035f, { 240, 255, 248, 200 }, 16);
    }
}

// ── DrawSelectionBox ──────────────────────────────────────────────────────────
void EditorMouseArea::DrawSelectionBox(sakura::core::Renderer& renderer)
{
    if (!m_boxSelecting) return;

    const float minNX = std::clamp(std::min(m_boxStartNX, m_boxCurrentNX), 0.0f, 1.0f);
    const float maxNX = std::clamp(std::max(m_boxStartNX, m_boxCurrentNX), 0.0f, 1.0f);
    const float minNY = std::clamp(std::min(m_boxStartNY, m_boxCurrentNY), 0.0f, 1.0f);
    const float maxNY = std::clamp(std::max(m_boxStartNY, m_boxCurrentNY), 0.0f, 1.0f);

    const float sx0 = ToScreenX(minNX);
    const float sy0 = ToScreenY(minNY);
    const float sw  = (maxNX - minNX) * AREA_W;
    const float sh  = (maxNY - minNY) * AREA_H;
    if (sw < 0.001f && sh < 0.001f) return;

    const sakura::core::NormRect boxRect{ sx0, sy0, std::max(sw, 0.002f), std::max(sh, 0.002f) };
    renderer.DrawRoundedGradientRect(boxRect, 0.005f,
        { 255, 150, 198, 54 }, { 122, 226, 255, 46 },
        { 255, 130, 188, 40 }, { 168, 196, 255, 50 });
    renderer.DrawRoundedRectOutlineGradient(boxRect, 0.005f,
        { 255, 214, 234, 235 }, { 122, 232, 255, 220 }, 0.0018f);
}

// ═════════════════════════════════════════════════════════════════════════════
// HandleEvent
// ═════════════════════════════════════════════════════════════════════════════

bool EditorMouseArea::HandleEvent(const SDL_Event& event)
{
    const SDL_Keymod mods = SDL_GetModState();
    const bool*      ks   = SDL_GetKeyboardState(nullptr);
    const bool shiftHeld  = ((mods & SDL_KMOD_SHIFT) != 0)
                         || (ks && (ks[SDL_SCANCODE_LSHIFT] || ks[SDL_SCANCODE_RSHIFT]));
    const bool ctrlHeld   = ((mods & SDL_KMOD_CTRL) != 0)
                         || (ks && (ks[SDL_SCANCODE_LCTRL] || ks[SDL_SCANCODE_RCTRL]));

    // 更新鼠标悬停位置与框选拖拽
    if (event.type == SDL_EVENT_MOUSE_MOTION)
    {
        SDL_Window* win = SDL_GetWindowFromID(event.motion.windowID);
        if (!win) return false;
        int ww = 0;
        int wh = 0;
        SDL_GetWindowSize(win, &ww, &wh);
        if (ww <= 0 || wh <= 0) return false;

        const float nx = event.motion.x / static_cast<float>(ww);
        const float ny = event.motion.y / static_cast<float>(wh);

        if (IsInArea(nx, ny))
        {
            m_hoverNX = ToNX(nx);
            m_hoverNY = ToNY(ny);
        }
        else
        {
            m_hoverNX = -1.0f;
            m_hoverNY = -1.0f;
        }

        if (m_boxSelecting)
        {
            m_boxCurrentNX = std::clamp(ToNX(nx), 0.0f, 1.0f);
            m_boxCurrentNY = std::clamp(ToNY(ny), 0.0f, 1.0f);
            UpdateBoxSelection(ctrlHeld || m_boxAdditive);
            return true;
        }

        return false;
    }

    // 鼠标按下
    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
    {
        SDL_Window* win = SDL_GetWindowFromID(event.button.windowID);
        if (!win) return false;
        int ww = 0;
        int wh = 0;
        SDL_GetWindowSize(win, &ww, &wh);
        if (ww <= 0 || wh <= 0) return false;

        const float nx = event.button.x / static_cast<float>(ww);
        const float ny = event.button.y / static_cast<float>(wh);

        if (!IsInArea(nx, ny)) return false;

        const float areaNX = std::clamp(ToNX(nx), 0.0f, 1.0f);
        const float areaNY = std::clamp(ToNY(ny), 0.0f, 1.0f);
        const int   timeMs = m_core.GetCurrentTimeMs();

        const NoteToolType tool = m_core.GetNoteTool();

        if (event.button.button == SDL_BUTTON_LEFT)
        {
            // 1. Shift + 左键拖拽：画布归一化矩形框选
            if (shiftHeld)
            {
                if (m_core.HasWipSlider())
                    m_core.CancelSlider();
                m_boxSelecting = true;
                m_boxAdditive  = ctrlHeld;
                m_boxStartNX   = areaNX;
                m_boxStartNY   = areaNY;
                m_boxCurrentNX = areaNX;
                m_boxCurrentNY = areaNY;
                UpdateBoxSelection(ctrlHeld);
                return true;
            }

            // 2. Ctrl + 左键点击可见鼠标音符：增减多选状态
            if (ctrlHeld)
            {
                if (m_core.HasWipSlider())
                    m_core.CancelSlider();
                const int found = FindVisibleMouseNote(timeMs, areaNX, areaNY);
                if (found >= 0)
                {
                    m_core.ToggleMouseNoteSelection(found);
                }
                return true;
            }

            // 3. 双击完成 Slider
            if (event.button.clicks == 2 && tool == NoteToolType::Slider && m_core.HasWipSlider())
            {
                m_core.FinalizeSlider();
                return true;
            }

            // 4. 常规工具交互
            if (tool == NoteToolType::Circle)
            {
                if (m_core.HasWipSlider())
                    m_core.CancelSlider();
                const int found = m_core.FindMouseNote(timeMs, areaNX, areaNY);
                if (found >= 0)
                {
                    m_core.SelectMouseNote(found);
                }
                else
                {
                    m_core.ClearSelection();
                    m_core.PlaceMouseNote(timeMs, areaNX, areaNY,
                        sakura::game::NoteType::Circle);
                }
                return true;
            }
            else if (tool == NoteToolType::Slider)
            {
                if (!m_core.HasWipSlider())
                {
                    m_core.StartSlider(timeMs, areaNX, areaNY);
                }
                else
                {
                    m_core.AddSliderPoint(areaNX, areaNY);
                }
                return true;
            }
            else
            {
                // Tap / Hold 工具下点击可见鼠标音符可直接选中查看属性
                const int found = FindVisibleMouseNote(timeMs, areaNX, areaNY);
                if (found >= 0)
                {
                    m_core.SelectMouseNote(found);
                    return true;
                }
            }
        }

        if (event.button.button == SDL_BUTTON_RIGHT)
        {
            if (m_boxSelecting)
            {
                m_boxSelecting = false;
                return true;
            }
            if (tool == NoteToolType::Slider && m_core.HasWipSlider())
            {
                m_core.FinalizeSlider();
                return true;
            }
            else
            {
                int found = m_core.FindMouseNote(timeMs, areaNX, areaNY);
                if (found < 0)
                    found = FindVisibleMouseNote(timeMs, areaNX, areaNY);
                if (found >= 0)
                {
                    if (m_core.IsMouseNoteSelected(found))
                        m_core.ClearSelection();
                    m_core.DeleteMouseNote(found);
                }
                return true;
            }
        }
    }

    // 鼠标释放：提交框选
    if (event.type == SDL_EVENT_MOUSE_BUTTON_UP)
    {
        if (event.button.button == SDL_BUTTON_LEFT && m_boxSelecting)
        {
            SDL_Window* win = SDL_GetWindowFromID(event.button.windowID);
            if (win)
            {
                int ww = 0;
                int wh = 0;
                SDL_GetWindowSize(win, &ww, &wh);
                if (ww > 0 && wh > 0)
                {
                    const float nx = event.button.x / static_cast<float>(ww);
                    const float ny = event.button.y / static_cast<float>(wh);
                    m_boxCurrentNX = std::clamp(ToNX(nx), 0.0f, 1.0f);
                    m_boxCurrentNY = std::clamp(ToNY(ny), 0.0f, 1.0f);
                }
            }
            UpdateBoxSelection(ctrlHeld || m_boxAdditive);
            m_boxSelecting = false;
            return true;
        }
    }

    return false;
}

} // namespace sakura::editor
