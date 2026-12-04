// editor_timeline.cpp — 键盘轨道编辑区渲染与交互

#include "editor_timeline.h"
#include "core/theme.h"
#include "ui/visual_style.h"
#include "utils/logger.h"

#include <SDL3/SDL.h>
#include <miniaudio.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <mutex>
#include <sstream>

namespace sakura::editor
{

namespace
{
void EnsureMiniaudioWaveformDecoderRegistered()
{
    static std::once_flag s_onceFlag;
    std::call_once(s_onceFlag, []()
    {
        WaveformCache::SetExternalPcmDecoder([](
            const std::filesystem::path& path,
            std::vector<float>& outInterleaved,
            std::size_t& outFrames,
            int& outChannels,
            int& outSampleRate) -> bool
        {
            constexpr ma_uint32 kChannels   = 2;
            constexpr ma_uint32 kSampleRate = 44100;
            ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, kChannels, kSampleRate);
            ma_decoder dec{};
#ifdef _WIN32
            const ma_result initRes = ma_decoder_init_file_w(path.c_str(), &cfg, &dec);
#else
            const ma_result initRes = ma_decoder_init_file(path.c_str(), &cfg, &dec);
#endif
            if (initRes != MA_SUCCESS)
                return false;

            outInterleaved.clear();
            constexpr ma_uint64 kChunkFrames = 4096;
            std::vector<float> chunk(static_cast<std::size_t>(kChunkFrames * kChannels));
            std::size_t totalFrames = 0;

            while (true)
            {
                ma_uint64 framesRead = 0;
                const ma_result readRes = ma_decoder_read_pcm_frames(&dec, chunk.data(), kChunkFrames, &framesRead);
                if (framesRead > 0)
                {
                    const std::size_t sampleCount = static_cast<std::size_t>(framesRead) * static_cast<std::size_t>(kChannels);
                    outInterleaved.insert(
                        outInterleaved.end(),
                        chunk.begin(),
                        chunk.begin() + static_cast<std::ptrdiff_t>(sampleCount));
                    totalFrames += static_cast<std::size_t>(framesRead);
                }
                if (framesRead == 0 || readRes != MA_SUCCESS)
                    break;
            }
            ma_decoder_uninit(&dec);

            if (totalFrames == 0)
                return false;

            outFrames     = totalFrames;
            outChannels   = static_cast<int>(kChannels);
            outSampleRate = static_cast<int>(kSampleRate);
            return true;
        });
    });
}
} // namespace

// ── 构造 ──────────────────────────────────────────────────────────────────────

EditorTimeline::EditorTimeline(EditorCore& core)
    : m_core(core)
{
    EnsureMiniaudioWaveformDecoderRegistered();
}

// ═════════════════════════════════════════════════════════════════════════════
// 坐标转换
// ═════════════════════════════════════════════════════════════════════════════

float EditorTimeline::TimeToY(int timeMs) const
{
    // 底部（y = AREA_Y + AREA_H）对应 m_scrollTimeMs
    // 顶部（y = AREA_Y）对应 m_scrollTimeMs + m_viewDurationMs
    const float t = static_cast<float>(timeMs - m_scrollTimeMs)
                  / static_cast<float>(m_viewDurationMs);
    return (AREA_Y + AREA_H) - t * AREA_H;
}

float EditorTimeline::YToTimeRaw(float y) const
{
    // y = AREA_Y + AREA_H → scrollTimeMs; y = AREA_Y → scrollTimeMs + viewDurationMs
    const float t = ((AREA_Y + AREA_H) - y) / AREA_H;
    return static_cast<float>(m_scrollTimeMs)
         + t * static_cast<float>(m_viewDurationMs);
}

float EditorTimeline::LaneToX(int lane) const
{
    return TRACK_X + lane * TRACK_LANE_W;
}

float EditorTimeline::LaneWidth() const
{
    return TRACK_LANE_W;
}

int EditorTimeline::XToLane(float x) const
{
    if (x < TRACK_X || x >= TRACK_X + TRACK_W)
        return -1;
    int lane = static_cast<int>((x - TRACK_X) / TRACK_LANE_W);
    if (lane < 0 || lane > 4) return -1;
    return lane;
}

bool EditorTimeline::IsInArea(float x, float y) const
{
    return x >= AREA_X && x < AREA_X + AREA_W
        && y >= AREA_Y && y < AREA_Y + AREA_H;
}

namespace
{
sakura::core::Color LerpColor(sakura::core::Color a, sakura::core::Color b, float t)
{
    const float clamped = std::clamp(t, 0.0f, 1.0f);
    const auto lerpByte = [clamped](uint8_t c0, uint8_t c1) -> uint8_t {
        const float v = static_cast<float>(c0) + (static_cast<float>(c1) - static_cast<float>(c0)) * clamped;
        return static_cast<uint8_t>(std::clamp(std::round(v), 0.0f, 255.0f));
    };
    return {
        lerpByte(a.r, b.r),
        lerpByte(a.g, b.g),
        lerpByte(a.b, b.b),
        lerpByte(a.a, b.a)
    };
}
} // namespace

// ═════════════════════════════════════════════════════════════════════════════
// 视图控制
// ═════════════════════════════════════════════════════════════════════════════

void EditorTimeline::CenterOnTime(int timeMs)
{
    // 让 timeMs 出现在视图中部偏下（黄金视野/播放头焦点区）
    m_scrollTimeMs = timeMs - (m_viewDurationMs * 2) / 5;
}

void EditorTimeline::ZoomIn()
{
    m_viewDurationMs = std::max(500, m_viewDurationMs - 500);
}

void EditorTimeline::ZoomOut()
{
    m_viewDurationMs = std::min(30000, m_viewDurationMs + 500);
}

bool EditorTimeline::IsOnOffsetHandle(float x, float y) const
{
    if (!IsInArea(x, y)) return false;

    const float offsetY = TimeToY(m_core.GetChartInfo().offset);
    if (offsetY < AREA_Y - 0.015f || offsetY > AREA_Y + AREA_H + 0.015f)
        return false;

    constexpr float flagX = AREA_X + 0.003f;
    constexpr float flagW = 0.098f;
    constexpr float flagH = 0.024f;
    const float flagY = std::clamp(offsetY - flagH * 0.5f,
        AREA_Y + 0.002f, AREA_Y + AREA_H - flagH - 0.002f);

    if (x >= flagX && x <= flagX + flagW && y >= flagY && y <= flagY + flagH)
        return true;

    if (x >= AREA_X && x <= RULER_W + 0.012f && std::abs(y - offsetY) <= 0.012f)
        return true;

    return false;
}

void EditorTimeline::UpdateBoxSelection(bool additive)
{
    const float x0 = std::clamp(std::min(m_boxStartX, m_boxCurrentX), TRACK_X, TRACK_X + TRACK_W);
    const float x1 = std::clamp(std::max(m_boxStartX, m_boxCurrentX), TRACK_X, TRACK_X + TRACK_W);
    const float y0 = std::clamp(std::min(m_boxStartY, m_boxCurrentY), AREA_Y, AREA_Y + AREA_H);
    const float y1 = std::clamp(std::max(m_boxStartY, m_boxCurrentY), AREA_Y, AREA_Y + AREA_H);

    const int tA    = static_cast<int>(std::round(YToTimeRaw(y0)));
    const int tB    = static_cast<int>(std::round(YToTimeRaw(y1)));
    const int minMs = std::min(tA, tB);
    const int maxMs = std::max(tA, tB);

    int minLane = static_cast<int>((x0 - TRACK_X) / TRACK_LANE_W);
    int maxLane = static_cast<int>((std::max(x0, x1 - 1e-5f) - TRACK_X) / TRACK_LANE_W);
    minLane = std::clamp(minLane, 0, 4);
    maxLane = std::clamp(maxLane, 0, 4);
    if (minLane > maxLane) std::swap(minLane, maxLane);

    m_core.SelectKeyboardNotesInBox(minMs, maxMs, minLane, maxLane, additive);
}

// ═════════════════════════════════════════════════════════════════════════════
// Update
// ═════════════════════════════════════════════════════════════════════════════

void EditorTimeline::Update(float /*dt*/)
{
    // 播放中：自动滚动，保持播放位置在视图下 1/4 处
    if (m_core.IsPlaying())
    {
        int currentMs    = m_core.GetCurrentTimeMs();
        int targetScroll = currentMs - m_viewDurationMs / 4;
        // 平滑追踪：每帧直接更新（因为是编辑器，精确度优先）
        m_scrollTimeMs = targetScroll;
    }
}

// ═════════════════════════════════════════════════════════════════════════════
// HandleEvent
// ═════════════════════════════════════════════════════════════════════════════

bool EditorTimeline::HandleEvent(const SDL_Event& event)
{
    const SDL_Keymod mods = SDL_GetModState();
    const bool*      ks   = SDL_GetKeyboardState(nullptr);
    const bool shiftHeld  = ((mods & SDL_KMOD_SHIFT) != 0)
                         || (ks && (ks[SDL_SCANCODE_LSHIFT] || ks[SDL_SCANCODE_RSHIFT]));
    const bool ctrlHeld   = ((mods & SDL_KMOD_CTRL) != 0)
                         || (ks && (ks[SDL_SCANCODE_LCTRL] || ks[SDL_SCANCODE_RCTRL]));
    const bool altHeld    = ((mods & SDL_KMOD_ALT) != 0)
                         || (ks && (ks[SDL_SCANCODE_LALT] || ks[SDL_SCANCODE_RALT]));

    // ── 鼠标移动 ─────────────────────────────────────────────────────────────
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

        m_offsetHover = IsOnOffsetHandle(nx, ny);

        if (IsInArea(nx, ny))
        {
            m_lastMouseX = nx;
            m_lastMouseY = ny;
            m_hoverLane  = XToLane(nx);
            if (m_hoverLane >= 0)
            {
                const int rawTime = static_cast<int>(YToTimeRaw(ny));
                m_hoverTimeMs     = m_core.QuantizeTime(rawTime);
            }
            else
            {
                m_hoverTimeMs = -1;
            }
        }
        else
        {
            m_hoverLane   = -1;
            m_hoverTimeMs = -1;
        }

        if (m_offsetDragging)
        {
            const float rawDeltaMs = ((m_offsetDragStartY - ny) / AREA_H)
                                   * static_cast<float>(m_viewDurationMs);
            int previewOffset = m_dragOrigOffset + static_cast<int>(std::round(rawDeltaMs));
            if (shiftHeld)
            {
                previewOffset = static_cast<int>(std::round(static_cast<float>(previewOffset) / 5.0f)) * 5;
            }
            previewOffset = std::clamp(previewOffset, -60000, 60000);
            m_dragPreviewOffset = previewOffset;
            m_core.RawSetOffsetMs(previewOffset);
            return true;
        }

        if (m_boxSelecting)
        {
            m_boxCurrentX = std::clamp(nx, TRACK_X, TRACK_X + TRACK_W);
            m_boxCurrentY = std::clamp(ny, AREA_Y, AREA_Y + AREA_H);
            UpdateBoxSelection(ctrlHeld || m_boxAdditive);
            return true;
        }

        // Hold 拖拽：追踪当前 Y（严格限制在 AREA_Y .. AREA_Y + AREA_H 内）
        if (m_holdDragging)
        {
            m_holdDragCurrentY = std::clamp(ny, AREA_Y, AREA_Y + AREA_H);
            return true;
        }

        return false;
    }

    // ── 鼠标按下 ─────────────────────────────────────────────────────────────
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

        const int lane     = XToLane(nx);
        const int rawTime  = static_cast<int>(YToTimeRaw(ny));
        const int snapTime = m_core.QuantizeTime(rawTime);

        if (event.button.button == SDL_BUTTON_LEFT)
        {
            // 1. OFFSET 旗标手柄拖拽，或 Alt + 左键上下拖拽实时校准首拍 Offset
            if (altHeld || IsOnOffsetHandle(nx, ny))
            {
                m_holdDragging      = false;
                m_boxSelecting      = false;
                m_offsetDragging    = true;
                m_dragOrigOffset    = m_core.GetChartInfo().offset;
                m_dragPreviewOffset = m_dragOrigOffset;
                m_offsetDragStartY  = ny;
                return true;
            }

            // 2. Shift + 左键拖拽：键盘轨道矩形框选
            if (shiftHeld)
            {
                m_holdDragging = false;
                m_boxSelecting = true;
                m_boxAdditive  = ctrlHeld;
                m_boxStartX    = std::clamp(nx, TRACK_X, TRACK_X + TRACK_W);
                m_boxStartY    = std::clamp(ny, AREA_Y, AREA_Y + AREA_H);
                m_boxCurrentX  = m_boxStartX;
                m_boxCurrentY  = m_boxStartY;
                UpdateBoxSelection(ctrlHeld);
                return true;
            }

            // 3. 左侧标尺区点击：跳转播放头
            if (lane < 0)
            {
                m_core.SetCurrentTimeMs(snapTime);
                return true;
            }

            // 4. Ctrl + 左键点击已有音符：增减多选状态
            if (ctrlHeld)
            {
                int found = m_core.FindKeyboardNote(rawTime, lane);
                if (found < 0) found = m_core.FindKeyboardNote(snapTime, lane);
                if (found >= 0)
                {
                    m_core.ToggleKeyboardNoteSelection(found);
                }
                return true;
            }

            // 5. 常规工具放置/单选
            const NoteToolType tool = m_core.GetNoteTool();
            int found = m_core.FindKeyboardNote(rawTime, lane);
            if (found < 0) found = m_core.FindKeyboardNote(snapTime, lane);

            if (tool == NoteToolType::Hold)
            {
                if (found >= 0)
                {
                    m_core.SelectKeyboardNote(found);
                }
                else
                {
                    m_core.ClearSelection();
                    m_holdDragging     = true;
                    m_holdDragStartMs  = snapTime;
                    m_holdDragLane     = lane;
                    m_holdDragCurrentY = ny;
                }
                return true;
            }
            else
            {
                if (found >= 0)
                {
                    m_core.SelectKeyboardNote(found);
                }
                else
                {
                    m_core.ClearSelection();
                    m_core.PlaceKeyboardNote(snapTime, lane);
                }
                return true;
            }
        }

        if (event.button.button == SDL_BUTTON_RIGHT)
        {
            if (m_offsetDragging)
            {
                m_core.RawSetOffsetMs(m_dragOrigOffset);
                m_offsetDragging = false;
                return true;
            }
            if (m_boxSelecting)
            {
                m_boxSelecting = false;
                return true;
            }
            if (m_holdDragging)
            {
                m_holdDragging = false;
                return true;
            }
            if (lane < 0) return false;

            int found = m_core.FindKeyboardNote(rawTime, lane);
            if (found < 0) found = m_core.FindKeyboardNote(snapTime, lane);
            if (found >= 0)
            {
                if (m_core.IsKbNoteSelected(found))
                    m_core.ClearSelection();
                m_core.DeleteKeyboardNote(found);
            }
            return true;
        }
    }

    // ── 鼠标释放 ─────────────────────────────────────────────────────────────
    if (event.type == SDL_EVENT_MOUSE_BUTTON_UP)
    {
        if (event.button.button == SDL_BUTTON_LEFT)
        {
            if (m_offsetDragging)
            {
                SDL_Window* win = SDL_GetWindowFromID(event.button.windowID);
                if (win)
                {
                    int ww = 0;
                    int wh = 0;
                    SDL_GetWindowSize(win, &ww, &wh);
                    if (ww > 0 && wh > 0)
                    {
                        const float ny = event.button.y / static_cast<float>(wh);
                        const float rawDeltaMs = ((m_offsetDragStartY - ny) / AREA_H)
                                               * static_cast<float>(m_viewDurationMs);
                        int previewOffset = m_dragOrigOffset + static_cast<int>(std::round(rawDeltaMs));
                        if (shiftHeld)
                        {
                            previewOffset = static_cast<int>(std::round(static_cast<float>(previewOffset) / 5.0f)) * 5;
                        }
                        m_dragPreviewOffset = std::clamp(previewOffset, -60000, 60000);
                    }
                }
                const int finalOffset = m_dragPreviewOffset;
                m_offsetDragging = false;
                m_core.RawSetOffsetMs(m_dragOrigOffset);
                if (finalOffset != m_dragOrigOffset)
                {
                    m_core.SetChartOffsetWithUndo(finalOffset);
                }
                return true;
            }

            if (m_boxSelecting)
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
                        m_boxCurrentX = std::clamp(nx, TRACK_X, TRACK_X + TRACK_W);
                        m_boxCurrentY = std::clamp(ny, AREA_Y, AREA_Y + AREA_H);
                    }
                }
                UpdateBoxSelection(ctrlHeld || m_boxAdditive);
                m_boxSelecting = false;
                return true;
            }

            if (m_holdDragging)
            {
                SDL_Window* win = SDL_GetWindowFromID(event.button.windowID);
                if (win)
                {
                    int ww = 0;
                    int wh = 0;
                    SDL_GetWindowSize(win, &ww, &wh);
                    if (ww > 0 && wh > 0)
                    {
                        const float ny    = std::clamp(event.button.y / static_cast<float>(wh), AREA_Y, AREA_Y + AREA_H);
                        const int   endMs = m_core.QuantizeTime(static_cast<int>(YToTimeRaw(ny)));
                        const int   durMs = endMs - m_holdDragStartMs;

                        if (durMs > 0)
                        {
                            m_core.SetNoteTool(NoteToolType::Hold);
                            m_core.PlaceKeyboardNote(m_holdDragStartMs, m_holdDragLane, durMs);
                        }
                        else
                        {
                            m_core.SetNoteTool(NoteToolType::Hold);
                            m_core.PlaceKeyboardNote(m_holdDragStartMs, m_holdDragLane);
                        }
                    }
                }
                m_holdDragging = false;
                return true;
            }
        }
    }

    // ── 滚轮 ─────────────────────────────────────────────────────────────────
    if (event.type == SDL_EVENT_MOUSE_WHEEL)
    {
        SDL_Window* win = SDL_GetWindowFromID(event.wheel.windowID);
        if (!win) return false;
        int ww = 0;
        int wh = 0;
        SDL_GetWindowSize(win, &ww, &wh);
        if (ww <= 0 || wh <= 0) return false;

        float mx = 0.0f;
        float my = 0.0f;
        SDL_GetMouseState(&mx, &my);
        const float nx = mx / static_cast<float>(ww);
        const float ny = my / static_cast<float>(wh);
        if (!IsInArea(nx, ny)) return false;

        if (ctrlHeld)
        {
            if (event.wheel.y > 0) ZoomIn();
            else                   ZoomOut();
        }
        else
        {
            const float beatMs = m_core.GetBeatIntervalMs(m_core.GetCurrentTimeMs());
            int step = static_cast<int>(beatMs / static_cast<float>(std::max(1, m_core.GetBeatSnap())));
            if (step < 10) step = 10;
            m_scrollTimeMs -= static_cast<int>(event.wheel.y * static_cast<float>(step));
        }
        return true;
    }

    return false;
}

// ═════════════════════════════════════════════════════════════════════════════
// Render — 总入口
// ═════════════════════════════════════════════════════════════════════════════

void EditorTimeline::Render(sakura::core::Renderer& renderer)
{
    DrawBackground      (renderer);
    renderer.PushClipRect({ AREA_X, AREA_Y, AREA_W, AREA_H });
    RenderWaveform      (renderer);
    DrawGrid            (renderer);
    DrawLaneDividers    (renderer);
    DrawNotes           (renderer);
    DrawHoldDragPreview (renderer);
    DrawHoverPreview    (renderer);
    DrawSelectionBox    (renderer);
    DrawPlayhead        (renderer);
    DrawRuler           (renderer);
    DrawOffsetHandle    (renderer);
    renderer.PopClipRect();
}

// ═════════════════════════════════════════════════════════════════════════════
// DrawBackground
// ═════════════════════════════════════════════════════════════════════════════
void EditorTimeline::DrawBackground(sakura::core::Renderer& renderer)
{
    // 轨道主背景：深墨夜琉璃渐变
    renderer.DrawRoundedGradientRect(
        { AREA_X, AREA_Y, AREA_W, AREA_H }, 0.0f,
        { 12, 15, 28, 245 }, { 16, 18, 34, 245 },
        { 8, 10, 20, 252 },  { 11, 13, 26, 252 });

    // 左侧波形与时间标尺列
    renderer.DrawRoundedGradientRect(
        { AREA_X, AREA_Y, RULER_W, AREA_H }, 0.0f,
        { 18, 22, 42, 248 }, { 14, 17, 32, 248 },
        { 12, 15, 30, 252 }, { 10, 12, 24, 252 });

    // 交替轨道柔光底带（第 5 轨为鎏金 Space 拇指轨）
    for (int lane = 0; lane < 5; ++lane)
    {
        const float lx = TRACK_X + static_cast<float>(lane) * TRACK_LANE_W;
        const sakura::core::Color tint = (lane == 4)
            ? sakura::core::Color{ 52, 40, 24, 72 }
            : ((lane % 2 == 0) ? sakura::core::Color{ 24, 28, 50, 62 }
                               : sakura::core::Color{ 16, 20, 38, 34 });
        renderer.DrawFilledRect({ lx, AREA_Y, TRACK_LANE_W, AREA_H }, tint);
    }
}

// ═════════════════════════════════════════════════════════════════════════════
// DrawGrid — 拍子线与细分线（以 ChartInfo::offset 首拍为基准锚点）
// ═════════════════════════════════════════════════════════════════════════════
void EditorTimeline::DrawGrid(sakura::core::Renderer& renderer)
{
    const auto& palette  = sakura::core::Theme::GetInstance().Colors();
    const auto& chart    = m_core.GetChartData();
    const float beatMs   = m_core.GetBeatIntervalMs(m_core.GetCurrentTimeMs());
    const int   beatSnap = std::max(1, m_core.GetBeatSnap());
    const float snapMs   = beatMs / static_cast<float>(beatSnap);
    const int   anchorMs = m_core.GetChartInfo().offset;
    const int   beatsPerMeasure = (!chart.timingPoints.empty() && chart.timingPoints.front().timeSigNumerator > 0)
        ? chart.timingPoints.front().timeSigNumerator
        : 4;

    const float x1 = TRACK_X;
    const float x2 = TRACK_X + TRACK_W;

    if (snapMs >= 0.5f)
    {
        const int minStep = static_cast<int>(std::floor(
            static_cast<float>(m_scrollTimeMs - anchorMs) / snapMs)) - 1;
        const int maxStep = static_cast<int>(std::ceil(
            static_cast<float>(m_scrollTimeMs + m_viewDurationMs - anchorMs) / snapMs)) + 1;

        constexpr float areaBottom = AREA_Y + AREA_H;
        for (int s = minStep; s <= maxStep; ++s)
        {
            const int   t = anchorMs + static_cast<int>(std::round(static_cast<float>(s) * snapMs));
            const float y = TimeToY(t);
            if (y < AREA_Y || y > areaBottom) continue;

            const bool isBeat = (s % beatSnap == 0);
            const bool isMeasure = isBeat && (((s / beatSnap) % beatsPerMeasure) == 0);

            if (isMeasure)
            {
                renderer.DrawLine(x1, y, x2, y,
                    { palette.accent.r, palette.accent.g, palette.accent.b, 175 }, 0.0020f);
            }
            else if (isBeat)
            {
                renderer.DrawLine(x1, y, x2, y,
                    { 165, 158, 212, 112 }, 0.0012f);
            }
            else
            {
                renderer.DrawLine(x1, y, x2, y,
                    { 95, 90, 140, 58 }, 0.0010f);
            }
        }
    }

    constexpr float areaBottom = AREA_Y + AREA_H;

    // t=0 音频零点细参考线
    const float y0 = TimeToY(0);
    if (y0 >= AREA_Y && y0 <= areaBottom && anchorMs != 0)
    {
        renderer.DrawLine(x1, y0, x2, y0,
            { palette.accent.r, palette.accent.g, palette.accent.b, 105 }, 0.0015f);
    }

    // BPM 与 SV 节点可视化标记
    for (const auto& tp : chart.timingPoints)
    {
        const float y = TimeToY(tp.time);
        if (y < AREA_Y + 0.016f || y > areaBottom - 0.005f) continue;
        renderer.DrawLine(x1, y, x2, y, { 255, 212, 118, 195 }, 0.0018f);
        if (m_font != sakura::core::INVALID_HANDLE)
        {
            std::ostringstream bs;
            bs << "BPM " << std::fixed << std::setprecision(0) << tp.bpm;
            renderer.DrawText(m_font, bs.str(), x1 + 0.006f, y - 0.015f, 0.012f, { 255, 222, 138, 235 });
        }
    }
    for (const auto& sv : chart.svPoints)
    {
        const float y = TimeToY(sv.time);
        if (y < AREA_Y + 0.016f || y > areaBottom - 0.005f) continue;
        renderer.DrawLine(x1, y, x2, y, { 120, 232, 255, 195 }, 0.0018f);
        if (m_font != sakura::core::INVALID_HANDLE)
        {
            std::ostringstream ss;
            ss << "SV " << std::fixed << std::setprecision(2) << sv.speed << "x";
            renderer.DrawText(m_font, ss.str(), x2 - 0.006f, y - 0.015f, 0.012f,
                { 138, 238, 255, 235 }, sakura::core::TextAlign::Right);
        }
    }
}

// ═════════════════════════════════════════════════════════════════════════════
// DrawLaneDividers
// ═════════════════════════════════════════════════════════════════════════════
void EditorTimeline::DrawLaneDividers(sakura::core::Renderer& renderer)
{
    const auto& palette = sakura::core::Theme::GetInstance().Colors();
    constexpr float areaBottom = AREA_Y + AREA_H;
    const char* laneTags[5] = { "A", "S", "D", "F", "SP" };
    for (int i = 0; i <= 5; ++i)
    {
        const float x = TRACK_X + static_cast<float>(i) * TRACK_LANE_W;
        const sakura::core::Color lineCol = (i == 4)
            ? sakura::core::Color{ palette.accent.r, palette.accent.g, palette.accent.b, 155 }
            : sakura::core::Color{ 140, 135, 185, static_cast<uint8_t>((i == 0 || i == 5) ? 140 : 75) };
        renderer.DrawLine(x, AREA_Y, x, areaBottom, lineCol, 0.0011f);
        if (i < 5 && m_font != sakura::core::INVALID_HANDLE)
        {
            renderer.DrawText(m_font, laneTags[i],
                x + TRACK_LANE_W * 0.5f, AREA_Y + 0.008f, 0.013f,
                i == 4 ? palette.accent : palette.textMuted,
                sakura::core::TextAlign::Center);
        }
    }

    renderer.DrawLine(RULER_W, AREA_Y, RULER_W, areaBottom, palette.surfaceBorder, 0.0012f);
    renderer.DrawLine(AREA_X + AREA_W, AREA_Y, AREA_X + AREA_W, areaBottom, palette.gildedHairline, 0.0014f);
    renderer.DrawLine(AREA_X, areaBottom, AREA_X + AREA_W, areaBottom, palette.surfaceBorder, 0.0012f);
}

// ═════════════════════════════════════════════════════════════════════════════
// DrawRuler — 左侧时间标尺
// ═════════════════════════════════════════════════════════════════════════════
void EditorTimeline::DrawRuler(sakura::core::Renderer& renderer)
{
    if (m_font == sakura::core::INVALID_HANDLE) return;
    const auto& palette = sakura::core::Theme::GetInstance().Colors();
    constexpr float areaBottom = AREA_Y + AREA_H;

    float snapMs = m_core.GetBeatIntervalMs(m_core.GetCurrentTimeMs());
    if (snapMs < 1.0f) snapMs = 1.0f;

    const int anchorMs = m_core.GetChartInfo().offset;
    const int minBeat  = static_cast<int>(std::floor(static_cast<float>(m_scrollTimeMs - anchorMs) / snapMs)) - 1;
    const int maxBeat  = static_cast<int>(std::ceil(static_cast<float>(m_scrollTimeMs + m_viewDurationMs - anchorMs) / snapMs)) + 1;
    const int beatStride = std::max(1, (maxBeat - minBeat) / 24);

    for (int b = minBeat; b <= maxBeat; ++b)
    {
        if ((b % beatStride) != 0) continue;
        const int   t = anchorMs + static_cast<int>(std::round(static_cast<float>(b) * snapMs));
        const float y = TimeToY(t);
        if (y < AREA_Y + 0.012f || y > areaBottom - 0.010f) continue;

        const float sec    = static_cast<float>(t) / 1000.0f;
        const int   secInt = static_cast<int>(sec);
        const int   msRema = std::abs(t - secInt * 1000);

        std::ostringstream oss;
        if (t < 0) oss << "-";
        oss << std::abs(secInt) << "." << std::setw(3) << std::setfill('0') << msRema;

        renderer.DrawLine(RULER_W - 0.006f, y, RULER_W, y, { 175, 168, 215, 130 }, 0.001f);
        renderer.DrawText(m_font, oss.str(),
            RULER_W * 0.48f, y - 0.006f, 0.0125f,
            palette.textDim,
            sakura::core::TextAlign::Center);
    }
}

// ═════════════════════════════════════════════════════════════════════════════
// DrawNotes — 键盘音符渲染、鎏金青多选轮廓与 LINK #N 联动徽章
// ═════════════════════════════════════════════════════════════════════════════
void EditorTimeline::DrawNotes(sakura::core::Renderer& renderer)
{
    const auto& palette = sakura::core::Theme::GetInstance().Colors();
    const auto& notes   = m_core.GetChartData().keyboardNotes;

    for (int i = 0; i < static_cast<int>(notes.size()); ++i)
    {
        const auto& n = notes[i];
        if (n.time > m_scrollTimeMs + m_viewDurationMs + 500) continue;
        if (n.time + std::max(n.duration, 0) < m_scrollTimeMs - 500) continue;

        const float y = TimeToY(n.time);
        if (y < AREA_Y - NOTE_H * 2.0f && (n.type != sakura::game::NoteType::Hold))
            continue;

        const float x          = LaneToX(n.lane);
        const bool  isSelected = m_core.IsKbNoteSelected(i);
        const sakura::core::Color laneCol = (n.lane == 4)
            ? palette.accent
            : palette.laneColors[std::clamp(n.lane, 0, 3)];

        if (n.type == sakura::game::NoteType::Hold && n.duration > 0)
        {
            const float yBottom = TimeToY(n.time);
            const float yTop    = TimeToY(n.time + n.duration);
            const float holdH   = yBottom - yTop;
            if (holdH > 0.002f)
            {
                const sakura::core::NormRect bodyRect{
                    x + TRACK_LANE_W * 0.18f, yTop,
                    TRACK_LANE_W * 0.64f, holdH
                };
                renderer.DrawRoundedGradientRect(bodyRect, 0.005f,
                    { 170, 235, 255, 195 }, { palette.holdColor.r, palette.holdColor.g, palette.holdColor.b, 195 },
                    { palette.primary.r, palette.primary.g, palette.primary.b, 165 },
                    { palette.holdColor.r, palette.holdColor.g, palette.holdColor.b, 165 });
                renderer.DrawLine(x + TRACK_LANE_W * 0.50f, yTop + 0.003f,
                                  x + TRACK_LANE_W * 0.50f, yBottom - 0.003f,
                                  { 245, 252, 255, 175 }, 0.0016f);
                if (isSelected)
                {
                    renderer.DrawRoundedRectOutlineGradient(bodyRect, 0.005f,
                        { 122, 238, 255, 235 }, { 255, 214, 120, 225 }, 0.0016f);
                }
            }
        }

        if (y < AREA_Y - NOTE_H || y > (AREA_Y + AREA_H) + NOTE_H) continue;

        const sakura::core::NormRect gemRect{
            x + TRACK_LANE_W * 0.07f, y - NOTE_H,
            TRACK_LANE_W * 0.86f, NOTE_H * 2.0f
        };
        if (isSelected)
        {
            renderer.DrawSoftShadow(gemRect, 0.006f, 0.0075f, { 112, 232, 255, 155 }, 0.0f);
            renderer.DrawRoundedGradientRect(gemRect, 0.006f,
                { 234, 252, 255, 252 }, { 122, 228, 255, 246 },
                { 255, 220, 136, 246 }, palette.primary);

            const sakura::core::NormRect selOutlineRect{
                gemRect.x - 0.0020f, gemRect.y - 0.0020f,
                gemRect.width + 0.0040f, gemRect.height + 0.0040f
            };
            renderer.DrawRoundedRectOutlineGradient(selOutlineRect, 0.007f,
                { 122, 238, 255, 255 }, { 255, 214, 118, 255 }, 0.0022f);
            renderer.DrawRoundedRectOutlineGradient(gemRect, 0.006f,
                { 255, 255, 255, 248 }, { 138, 240, 255, 235 }, 0.0014f);
        }
        else
        {
            const sakura::core::Color baseCol = (n.type == sakura::game::NoteType::Hold)
                ? palette.holdColor
                : laneCol;
            renderer.DrawRoundedGradientRect(gemRect, 0.006f,
                { 255, 240, 248, 242 }, baseCol, baseCol, palette.primary);
            renderer.DrawRoundedRectOutlineGradient(gemRect, 0.006f,
                { 255, 255, 255, 210 }, palette.gildedHairline, 0.0013f);
        }

        if (n.linkId > 0)
        {
            renderer.DrawCircleFilled(x + TRACK_LANE_W * 0.5f, y, 0.0030f, { 132, 232, 255, 245 }, 12);
            if (m_font != sakura::core::INVALID_HANDLE)
            {
                const std::string linkLabel = "LINK #" + std::to_string(n.linkId);
                const float badgeW = TRACK_LANE_W * 0.92f;
                const float badgeH = 0.0155f;
                const sakura::core::NormRect badgeRect{
                    x + (TRACK_LANE_W - badgeW) * 0.5f,
                    std::max(AREA_Y + 0.002f, y - NOTE_H - badgeH - 0.002f),
                    badgeW,
                    badgeH
                };
                renderer.DrawRoundedGradientRect(badgeRect, 0.005f,
                    { 16, 42, 60, 228 }, { 26, 34, 66, 228 },
                    { 12, 30, 46, 236 }, { 20, 26, 52, 236 });
                renderer.DrawRoundedRectOutlineGradient(badgeRect, 0.005f,
                    { 122, 232, 255, 242 }, { 255, 212, 126, 220 }, 0.0012f);
                renderer.DrawText(m_font, linkLabel,
                    badgeRect.x + badgeRect.width * 0.5f,
                    badgeRect.y + 0.0020f,
                    0.0100f,
                    { 176, 246, 255, 255 },
                    sakura::core::TextAlign::Center);
            }
        }
    }
}

// ═════════════════════════════════════════════════════════════════════════════
// DrawSelectionBox — 半透明樱粉矩形框选层
// ═════════════════════════════════════════════════════════════════════════════
void EditorTimeline::DrawSelectionBox(sakura::core::Renderer& renderer)
{
    if (!m_boxSelecting) return;

    const float x0 = std::clamp(std::min(m_boxStartX, m_boxCurrentX), TRACK_X, TRACK_X + TRACK_W);
    const float x1 = std::clamp(std::max(m_boxStartX, m_boxCurrentX), TRACK_X, TRACK_X + TRACK_W);
    const float y0 = std::clamp(std::min(m_boxStartY, m_boxCurrentY), AREA_Y, AREA_Y + AREA_H);
    const float y1 = std::clamp(std::max(m_boxStartY, m_boxCurrentY), AREA_Y, AREA_Y + AREA_H);
    const float w  = x1 - x0;
    const float h  = y1 - y0;
    if (w < 0.001f && h < 0.001f) return;

    const sakura::core::NormRect boxRect{ x0, y0, std::max(w, 0.002f), std::max(h, 0.002f) };
    renderer.DrawRoundedGradientRect(boxRect, 0.004f,
        { 255, 150, 198, 58 }, { 255, 184, 220, 46 },
        { 255, 126, 182, 40 }, { 244, 162, 214, 54 });
    renderer.DrawRoundedRectOutlineGradient(boxRect, 0.004f,
        { 255, 214, 234, 235 }, { 255, 132, 190, 215 }, 0.0018f);
}

// ═════════════════════════════════════════════════════════════════════════════
// DrawPlayhead — 播放头（当前时间线）
// ═════════════════════════════════════════════════════════════════════════════
void EditorTimeline::DrawPlayhead(sakura::core::Renderer& renderer)
{
    const auto& palette = sakura::core::Theme::GetInstance().Colors();
    const int   curMs = m_core.GetCurrentTimeMs();
    const float y     = TimeToY(curMs);
    if (y < AREA_Y || y > AREA_Y + AREA_H) return;

    renderer.SetBlendMode(sakura::core::BlendMode::Additive);
    renderer.DrawRadialGradient(TRACK_X + TRACK_W * 0.5f, y, TRACK_W * 0.52f, 0.012f,
        { palette.primary.r, palette.primary.g, palette.primary.b, 85 },
        { palette.primary.r, palette.primary.g, palette.primary.b, 0 });
    renderer.SetBlendMode(sakura::core::BlendMode::Alpha);

    renderer.DrawLine(TRACK_X, y, TRACK_X + TRACK_W, y, palette.accent, 0.0028f);
    renderer.DrawRoundedGradientRect(
        { RULER_W - 0.014f, y - 0.006f, 0.014f, 0.012f }, 0.004f,
        palette.accent, palette.primary, palette.accent, palette.primary);
}

// ═════════════════════════════════════════════════════════════════════════════
// DrawOffsetHandle — 首拍 OFFSET 发光基准线与可拖拽旗标手柄
// ═════════════════════════════════════════════════════════════════════════════
void EditorTimeline::DrawOffsetHandle(sakura::core::Renderer& renderer)
{
    const int   offsetMs = m_core.GetChartInfo().offset;
    const float y        = TimeToY(offsetMs);
    if (y < AREA_Y || y > AREA_Y + AREA_H) return;

    const bool active = m_offsetDragging || m_offsetHover;

    renderer.SetBlendMode(sakura::core::BlendMode::Additive);
    renderer.DrawRadialGradient(
        TRACK_X + TRACK_W * 0.36f, y, TRACK_W * 0.55f, 0.011f,
        { 255, 194, 116, static_cast<uint8_t>(active ? 98 : 58) },
        { 255, 110, 156, 0 });
    renderer.SetBlendMode(sakura::core::BlendMode::Alpha);

    const sakura::core::Color lineCol = m_offsetDragging
        ? sakura::core::Color{ 255, 238, 152, 255 }
        : (m_offsetHover ? sakura::core::Color{ 255, 214, 132, 248 }
                         : sakura::core::Color{ 255, 184, 112, 228 });
    renderer.DrawLine(AREA_X + 0.003f, y, TRACK_X + TRACK_W, y, lineCol,
        active ? 0.0028f : 0.0022f);

    constexpr float flagX = AREA_X + 0.003f;
    constexpr float flagW = 0.098f;
    constexpr float flagH = 0.022f;
    const float flagY = std::clamp(y - flagH * 0.5f,
        AREA_Y + 0.002f, AREA_Y + AREA_H - flagH - 0.002f);

    const std::string label = "OFFSET "
        + std::string(offsetMs >= 0 ? "+" : "")
        + std::to_string(offsetMs) + "ms";

    const sakura::core::NormRect flagRect{ flagX, flagY, flagW, flagH };
    if (m_font != sakura::core::INVALID_HANDLE)
    {
        sakura::ui::VisualStyle::DrawBadgePill(renderer,
            flagRect, label, m_font, 0.0112f,
            active ? sakura::core::Color{ 64, 38, 48, 244 } : sakura::core::Color{ 44, 28, 42, 232 },
            lineCol,
            active ? sakura::core::Color{ 255, 248, 220, 255 } : sakura::core::Color{ 255, 226, 168, 250 });
    }
    else
    {
        renderer.DrawRoundedGradientRect(flagRect, 0.006f,
            { 64, 38, 48, 238 }, { 44, 28, 42, 232 },
            { 52, 32, 44, 238 }, { 36, 22, 36, 232 });
        renderer.DrawRoundedRectOutlineGradient(flagRect, 0.006f,
            lineCol, { 255, 110, 156, 220 }, 0.0016f);
    }
}

// ═════════════════════════════════════════════════════════════════════════════
// DrawHoverPreview — 鼠标悬停时的音符预览
// ═════════════════════════════════════════════════════════════════════════════
void EditorTimeline::DrawHoverPreview(sakura::core::Renderer& renderer)
{
    if (m_boxSelecting || m_offsetDragging || m_holdDragging) return;
    if (m_hoverLane < 0 || m_hoverTimeMs < 0) return;
    const auto& palette = sakura::core::Theme::GetInstance().Colors();

    const float y = TimeToY(m_hoverTimeMs);
    if (y < AREA_Y || y > AREA_Y + AREA_H) return;

    const float x = LaneToX(m_hoverLane);
    sakura::core::Color previewColor = palette.laneColors[std::clamp(m_hoverLane, 0, 3)];
    const NoteToolType tool = m_core.GetNoteTool();
    if      (tool == NoteToolType::Hold)   previewColor = palette.holdColor;
    else if (tool == NoteToolType::Circle) previewColor = palette.circleColor;
    previewColor.a = 115;

    const sakura::core::NormRect previewRect{
        x + TRACK_LANE_W * 0.07f, y - NOTE_H,
        TRACK_LANE_W * 0.86f, NOTE_H * 2.0f
    };
    renderer.DrawRoundedRect(previewRect, 0.006f, previewColor, true);
    renderer.DrawRoundedRectOutlineGradient(previewRect, 0.006f,
        { 255, 255, 255, 165 }, previewColor, 0.0012f);
}

// ═════════════════════════════════════════════════════════════════════════════
// DrawHoldDragPreview — Hold 工具拖拽时的实时预览
// ═════════════════════════════════════════════════════════════════════════════
void EditorTimeline::DrawHoldDragPreview(sakura::core::Renderer& renderer)
{
    if (!m_holdDragging || m_holdDragLane < 0) return;
    const auto& palette = sakura::core::Theme::GetInstance().Colors();

    const float startY  = std::clamp(TimeToY(m_holdDragStartMs), AREA_Y, AREA_Y + AREA_H);
    const float endY    = std::clamp(m_holdDragCurrentY, AREA_Y, AREA_Y + AREA_H);
    const float topY    = std::min(startY, endY);
    const float bottomY = std::max(startY, endY);
    const float holdH   = bottomY - topY;
    if (holdH < 0.002f) return;

    const float x = LaneToX(m_holdDragLane);
    renderer.DrawRoundedGradientRect(
        { x + TRACK_LANE_W * 0.16f, topY, TRACK_LANE_W * 0.68f, holdH }, 0.005f,
        { 170, 240, 255, 145 }, { palette.holdColor.r, palette.holdColor.g, palette.holdColor.b, 145 },
        { palette.primary.r, palette.primary.g, palette.primary.b, 115 },
        { palette.holdColor.r, palette.holdColor.g, palette.holdColor.b, 115 });
    renderer.DrawLine(x + TRACK_LANE_W * 0.10f, topY, x + TRACK_LANE_W * 0.90f, topY,
                      palette.accent, 0.0022f);
    renderer.DrawLine(x + TRACK_LANE_W * 0.10f, bottomY, x + TRACK_LANE_W * 0.90f, bottomY,
                      palette.holdColor, 0.0016f);
}

// ═════════════════════════════════════════════════════════════════════════════
// RenderWaveform — 多级 MIP 频谱双包络波形底图（全 0.0~1.0 归一化坐标）
// ═════════════════════════════════════════════════════════════════════════════
void EditorTimeline::RenderWaveform(sakura::core::Renderer& renderer)
{
    const WaveformCache* activeCache = (m_waveformCache && m_waveformCache->IsLoaded())
        ? m_waveformCache
        : (m_ownedWaveformCache.IsLoaded() ? &m_ownedWaveformCache : nullptr);

    if (activeCache)
    {
        constexpr int kSliceCount = 160;
        const int startVisMs = m_scrollTimeMs;
        const int endVisMs   = m_scrollTimeMs + m_viewDurationMs;
        activeCache->SampleViewport(startVisMs, endVisMs, kSliceCount, m_sampledBins);
        if (m_sampledBins.empty()) return;

        // 低频鼓点重拍：绯樱 #FF6E9C -> 暖琥珀 #FFB870
        constexpr sakura::core::Color kLowOuter{ 0xFF, 0x6E, 0x9C, 255 };
        constexpr sakura::core::Color kLowCore { 0xFF, 0xB8, 0x70, 255 };
        // 高频踩镲瞬态：霜青 #7AD7FF -> 霜紫 #C49BFF
        constexpr sakura::core::Color kHighCore { 0x7A, 0xD7, 0xFF, 255 };
        constexpr sakura::core::Color kHighOuter{ 0xC4, 0x9B, 0xFF, 255 };

        const int   binCount     = static_cast<int>(m_sampledBins.size());
        const float sliceH       = AREA_H / static_cast<float>(binCount);
        const float barH         = std::max(0.0018f, sliceH * 0.92f);
        const float coreH        = std::max(0.0013f, barH * 0.70f);
        const float trackCenterX = TRACK_X + TRACK_W * 0.50f;
        const float rulerCenterX = AREA_X + RULER_W * 0.50f;
        constexpr float kMaxTrackHalfW = TRACK_W * 0.46f;
        constexpr float kMaxRulerHalfW = RULER_W * 0.44f;

        for (int i = 0; i < binCount; ++i)
        {
            const WaveformBin& bin = m_sampledBins[static_cast<std::size_t>(i)];
            const float peak = std::clamp(bin.peak, 0.0f, 1.0f);
            if (peak < 0.002f) continue;

            const float rms = std::clamp(bin.rms, 0.0f, peak);
            const float spectralRatio = std::clamp(
                bin.highBand / (bin.lowBand + bin.highBand + 1e-5f), 0.0f, 1.0f);

            const sakura::core::Color outerBase = LerpColor(kLowOuter, kHighOuter, spectralRatio);
            const sakura::core::Color coreBase  = LerpColor(kLowCore,  kHighCore,  spectralRatio);

            const float yBottom = (AREA_Y + AREA_H) - static_cast<float>(i) * sliceH;
            const float yCenter = yBottom - sliceH * 0.5f;

            // 轨道区对称双包络：外层半透明轮廓 = peak，内层高亮核 = rms
            const float peakHalfW = kMaxTrackHalfW * peak;
            const uint8_t outerAlpha = static_cast<uint8_t>(std::clamp(26.0f + 78.0f * peak, 0.0f, 255.0f));
            renderer.DrawGradientRect(
                { trackCenterX - peakHalfW, yCenter - barH * 0.5f, peakHalfW * 2.0f, barH },
                outerBase.WithAlpha(outerAlpha), coreBase.WithAlpha(outerAlpha),
                outerBase.WithAlpha(outerAlpha), coreBase.WithAlpha(outerAlpha));

            if (rms > 0.002f)
            {
                const float rmsHalfW = std::max(0.0012f, kMaxTrackHalfW * rms);
                const uint8_t coreAlpha = static_cast<uint8_t>(std::clamp(74.0f + 138.0f * rms, 0.0f, 255.0f));
                renderer.DrawFilledRect(
                    { trackCenterX - rmsHalfW, yCenter - coreH * 0.5f, rmsHalfW * 2.0f, coreH },
                    coreBase.WithAlpha(coreAlpha));
            }

            // 左侧标尺列同步微缩频谱纹样
            const float rulerHalfW = kMaxRulerHalfW * peak;
            if (rulerHalfW >= 0.0005f)
            {
                const uint8_t rulerAlpha = static_cast<uint8_t>(std::clamp(52.0f + 112.0f * peak, 0.0f, 255.0f));
                renderer.DrawFilledRect(
                    { rulerCenterX - rulerHalfW, yCenter - barH * 0.45f, rulerHalfW * 2.0f, barH * 0.90f },
                    coreBase.WithAlpha(rulerAlpha));
            }
        }
        return;
    }

    // 回退分支：兼容旧版 LoadWaveform 单分辨率峰值数组
    if (m_waveform.empty()) return;
    const auto& palette = sakura::core::Theme::GetInstance().Colors();

    const float centerX      = RULER_W * 0.50f;
    const float trackCenterX = TRACK_X + TRACK_W * 0.50f;
    for (int i = 0; i < static_cast<int>(m_waveform.size()); ++i)
    {
        const int   timeMs = i * m_waveformWindowMs;
        const float y      = TimeToY(timeMs);
        if (y < AREA_Y || y > AREA_Y + AREA_H) continue;

        const float amplitude = std::clamp(m_waveform[i], 0.0f, 1.0f);
        const float halfW     = RULER_W * 0.44f * amplitude;
        if (halfW < 0.0004f) continue;

        const float trackHalfW = TRACK_W * 0.42f * amplitude;
        renderer.DrawFilledRect(
            { trackCenterX - trackHalfW, y - 0.0018f, trackHalfW * 2.0f, 0.0036f },
            { palette.holdColor.r, palette.holdColor.g, palette.holdColor.b,
              static_cast<uint8_t>(14.0f + 28.0f * amplitude) });

        const sakura::core::Color edgeCol{
            palette.holdColor.r, palette.holdColor.g, palette.holdColor.b,
            static_cast<uint8_t>(55.0f + 95.0f * amplitude)
        };
        const sakura::core::Color peakCol{
            palette.primary.r, palette.primary.g, palette.primary.b,
            static_cast<uint8_t>(90.0f + 120.0f * amplitude)
        };
        renderer.DrawRoundedGradientRect(
            { centerX - halfW, y - 0.0022f, halfW * 2.0f, 0.0044f }, 0.002f,
            edgeCol, peakCol, edgeCol, peakCol);
    }
}

void EditorTimeline::DrawWaveform(sakura::core::Renderer& renderer)
{
    RenderWaveform(renderer);
}

// ═════════════════════════════════════════════════════════════════════════════
// LoadWaveform — 使用 miniaudio 解码音频文件并计算波形数据
// ═════════════════════════════════════════════════════════════════════════════

void EditorTimeline::LoadWaveform(const std::string& audioPath)
{
    EnsureMiniaudioWaveformDecoderRegistered();
    m_ownedWaveformCache.Clear();
    m_waveform.clear();
    if (audioPath.empty()) return;

    if (m_ownedWaveformCache.LoadFromAudioFile(audioPath))
    {
        LOG_INFO("[EditorTimeline] 频谱波形缓存加载完成: {} ({} ms)",
                 audioPath, m_ownedWaveformCache.GetDurationMs());
        return;
    }

    ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 1, 44100);
    ma_decoder decoder;
    if (ma_decoder_init_file(audioPath.c_str(), &config, &decoder) != MA_SUCCESS)
    {
        LOG_WARN("[EditorTimeline] 波形解码失败: {}", audioPath);
        return;
    }

    const ma_uint64 windowSamples =
        static_cast<ma_uint64>(44100) * static_cast<ma_uint64>(m_waveformWindowMs) / 1000;

    std::vector<float> buf(static_cast<size_t>(windowSamples));

    float maxPeak = 0.0f;
    while (true)
    {
        ma_uint64 framesRead = 0;
        ma_result res = ma_decoder_read_pcm_frames(&decoder, buf.data(), windowSamples, &framesRead);
        if (framesRead == 0) break;

        float peak = 0.0f;
        for (ma_uint64 s = 0; s < framesRead; ++s)
        {
            float v = std::abs(buf[static_cast<size_t>(s)]);
            if (v > peak) peak = v;
        }
        maxPeak = std::max(maxPeak, peak);
        m_waveform.push_back(peak);

        if (res != MA_SUCCESS) break;
    }
    if (maxPeak > 1e-5f)
    {
        for (float& v : m_waveform) v = std::clamp(v / maxPeak, 0.0f, 1.0f);
    }

    ma_decoder_uninit(&decoder);
    LOG_INFO("[EditorTimeline] 波形加载完成: {} 个窗口 ({}ms/窗)",
             static_cast<int>(m_waveform.size()), m_waveformWindowMs);
}

} // namespace sakura::editor
