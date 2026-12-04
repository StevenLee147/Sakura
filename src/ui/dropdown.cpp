// dropdown.cpp — 下拉框 UI 组件实现

#include "dropdown.h"
#include "ui/ui_icon.h"
#include "ui/visual_style.h"
#include "core/input.h"
#include "utils/easing.h"

#include <algorithm>
#include <cmath>

namespace sakura::ui
{

// ── 构造 ──────────────────────────────────────────────────────────────────────

Dropdown::Dropdown(sakura::core::NormRect bounds,
                   const std::vector<std::string>& options,
                   int selectedIndex,
                   sakura::core::FontHandle fontHandle,
                   float normFontSize)
    : UIBase(bounds)
    , m_options(options)
    , m_selectedIndex(std::max(0, std::min(selectedIndex,
                                            static_cast<int>(options.size()) - 1)))
    , m_fontHandle(fontHandle)
    , m_normFontSize(normFontSize)
{
}

// ── 属性 ──────────────────────────────────────────────────────────────────────

const std::string& Dropdown::GetSelectedOption() const
{
    static std::string empty;
    if (m_selectedIndex < 0 || m_selectedIndex >= static_cast<int>(m_options.size()))
        return empty;
    return m_options[m_selectedIndex];
}

void Dropdown::SetOptions(const std::vector<std::string>& options)
{
    m_options   = options;
    m_selectedIndex = std::min(m_selectedIndex,
                               static_cast<int>(options.size()) - 1);
    if (m_selectedIndex < 0) m_selectedIndex = 0;
}

void Dropdown::SetSelectedIndex(int index)
{
    if (index >= 0 && index < static_cast<int>(m_options.size()))
    {
        m_selectedIndex = index;
    }
}

// ── 辅助 ──────────────────────────────────────────────────────────────────────

bool Dropdown::OpensUpward() const noexcept
{
    const float itemH = GetItemHeight();
    const float menuH = itemH * static_cast<float>(m_options.size());
    return (m_bounds.y + m_bounds.height + menuH > 0.95f) && (m_bounds.y - menuH > 0.05f);
}

sakura::core::NormRect Dropdown::GetDropdownRect() const
{
    const float itemH = GetItemHeight();
    const float menuH = itemH * static_cast<float>(m_options.size());
    const float menuY = OpensUpward() ? (m_bounds.y - menuH) : (m_bounds.y + m_bounds.height);
    return { m_bounds.x, menuY, m_bounds.width, menuH };
}

// ── Update ────────────────────────────────────────────────────────────────────

void Dropdown::Update(float dt)
{
    if (!m_isVisible) return;

    float target = m_isOpen ? 1.0f : 0.0f;
    float delta  = (target - m_openAnim) * (dt / OPEN_DURATION);
    m_openAnim   = std::clamp(m_openAnim + delta, 0.0f, 1.0f);
}

// ── HandleEvent ───────────────────────────────────────────────────────────────

bool Dropdown::HandleEvent(const SDL_Event& event)
{
    if (!m_isVisible || !m_isEnabled) return false;

    if(m_isOpen && event.type==SDL_EVENT_KEY_DOWN){
        if(event.key.scancode==SDL_SCANCODE_ESCAPE){Close();return true;}
        if(event.key.scancode==SDL_SCANCODE_DOWN || event.key.scancode==SDL_SCANCODE_UP){
            m_hoveredIndex=std::clamp((m_hoveredIndex<0?m_selectedIndex:m_hoveredIndex)+(event.key.scancode==SDL_SCANCODE_DOWN?1:-1),0,static_cast<int>(m_options.size())-1);return true;
        }
        if(event.key.scancode==SDL_SCANCODE_RETURN && !m_options.empty()){
            if(m_hoveredIndex>=0)m_selectedIndex=m_hoveredIndex;Close();if(m_onChange)m_onChange(m_selectedIndex,m_options[m_selectedIndex]);return true;
        }
    }
    auto [mx, my] = sakura::core::Input::GetMousePosition();

    if (event.type == SDL_EVENT_MOUSE_MOTION)
    {
        if (m_isOpen)
        {
            // 检测悬停的下拉项
            auto dropRect = GetDropdownRect();
            m_hoveredIndex = -1;
            for (int i = 0; i < static_cast<int>(m_options.size()); ++i)
            {
                float itemY = dropRect.y + GetItemHeight() * static_cast<float>(i);
                sakura::core::NormRect itemRect {
                    dropRect.x, itemY, dropRect.width, GetItemHeight()
                };
                if (mx >= itemRect.x && mx <= itemRect.x + itemRect.width &&
                    my >= itemRect.y && my <= itemRect.y + itemRect.height)
                {
                    m_hoveredIndex = i;
                    break;
                }
            }
        }
        return false;
    }

    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == 1)
    {
        // 点击主按钮：切换开关
        if (HitTest(mx, my))
        {
            m_isOpen = !m_isOpen;
            if (!m_isOpen) m_hoveredIndex = -1;
            return true;
        }

        // 点击下拉项
        if (m_isOpen)
        {
            auto dropRect = GetDropdownRect();
            for (int i = 0; i < static_cast<int>(m_options.size()); ++i)
            {
                float itemY = dropRect.y + GetItemHeight() * static_cast<float>(i);
                sakura::core::NormRect itemRect {
                    dropRect.x, itemY, dropRect.width, GetItemHeight()
                };
                if (mx >= itemRect.x && mx <= itemRect.x + itemRect.width &&
                    my >= itemRect.y && my <= itemRect.y + itemRect.height)
                {
                    int oldIdx = m_selectedIndex;
                    m_selectedIndex = i;
                    m_isOpen        = false;
                    m_hoveredIndex  = -1;
                    if (i != oldIdx && m_onChange)
                        m_onChange(i, m_options[i]);
                    return true;
                }
            }

            // 点击其他区域关闭
            m_isOpen       = false;
            m_hoveredIndex = -1;
            return false;
        }
    }

    return false;
}

// ── Render ────────────────────────────────────────────────────────────────────

void Dropdown::Render(sakura::core::Renderer& renderer)
{
    if (!m_isVisible) return;

    float cornerR = m_bounds.height * 0.28f;

    // 主按钮磨砂琉璃背景与鎏金上沿
    sakura::core::Color bgTop{
        static_cast<uint8_t>(std::min(255, static_cast<int>(m_bgColor.r) + 10)),
        static_cast<uint8_t>(std::min(255, static_cast<int>(m_bgColor.g) + 10)),
        static_cast<uint8_t>(std::min(255, static_cast<int>(m_bgColor.b) + 14)),
        m_bgColor.a
    };
    renderer.DrawRoundedGradientRect(m_bounds, cornerR, bgTop, bgTop, m_bgColor, m_bgColor, 12, true);
    renderer.DrawRoundedRectOutlineGradient(
        m_bounds, cornerR,
        m_isOpen ? sakura::core::Color{ 250, 216, 157, 215 } : sakura::core::Color{ 216, 196, 228, 125 },
        { 132, 144, 186, 60 }, 0.0014f, 12);

    const float padX       = std::clamp(m_bounds.width * 0.048f, 0.006f, 0.016f);
    const float arrowSlotW = std::clamp(m_bounds.height * 0.72f, 0.016f, m_bounds.width * 0.26f);
    const sakura::core::NormRect arrowSlot{
        m_bounds.x + m_bounds.width - arrowSlotW - padX * 0.35f,
        m_bounds.y,
        arrowSlotW,
        m_bounds.height
    };

    // 当前选项文字（使用 DrawTextEllipsis 严格限制在箭头左侧边界内）
    if (m_fontHandle != 0)
    {
        const std::string& selText = GetSelectedOption();
        const float textX    = m_bounds.x + padX;
        const float maxTextW = std::max(0.0f, arrowSlot.x - padX * 0.40f - textX);
        if (!selText.empty() && maxTextW > 0.001f)
        {
            const float textH = renderer.MeasureText(m_fontHandle, selText, m_normFontSize).height;
            VisualStyle::DrawTextEllipsis(
                renderer,
                m_fontHandle,
                selText,
                textX,
                m_bounds.y + (m_bounds.height - textH) * 0.5f,
                m_normFontSize,
                maxTextW,
                m_textColor,
                sakura::core::TextAlign::Left);
        }
    }

    // 矢量/SDF 高清上下箭头图标
    UIIcon::Draw(
        renderer,
        m_isOpen ? IconId::ChevronUp : IconId::ChevronDown,
        arrowSlot,
        m_arrowColor,
        0.56f);

    // 下拉列表（根据动画进度裁切高度，支持底部向上智能翻转与深色高不透明度磨砂遮罩）
    if (m_openAnim > 0.001f && !m_options.empty())
    {
        const float easedT   = sakura::utils::EaseOutQuad(m_openAnim);
        const auto  dropRect = GetDropdownRect();
        const float visibleH = dropRect.height * easedT;
        const float itemH    = GetItemHeight();
        const bool  upward   = OpensUpward();
        const float popY     = upward ? (dropRect.y + dropRect.height - visibleH) : dropRect.y;
        const sakura::core::NormRect popRect{ dropRect.x, popY, dropRect.width, visibleH };

        if (popRect.width > 0.001f && popRect.height > 0.001f)
        {
            renderer.DrawSoftShadow(
                popRect,
                cornerR,
                0.020f,
                { 2, 4, 12, 198 },
                upward ? -0.004f : 0.006f,
                12);
            renderer.DrawRoundedGradientRect(
                popRect,
                cornerR,
                { 18, 23, 42, 248 }, { 18, 23, 42, 248 },
                { 14, 18, 34, 248 }, { 14, 18, 34, 248 },
                12,
                true);

            renderer.PushClipRect(popRect);
            const int optCount = static_cast<int>(m_options.size());
            for (int i = 0; i < optCount; ++i)
            {
                const float itemY = dropRect.y + itemH * static_cast<float>(i);
                if (itemY + itemH < popRect.y || itemY > popRect.y + popRect.height)
                    continue;

                const sakura::core::NormRect itemRect{ dropRect.x, itemY, dropRect.width, itemH };
                const sakura::core::NormRect rowHighlightRect{
                    itemRect.x + 0.003f,
                    itemRect.y + 0.0015f,
                    std::max(0.0f, itemRect.width - 0.006f),
                    std::max(0.0f, itemRect.height - 0.003f)
                };

                if (i == m_selectedIndex)
                {
                    renderer.DrawRoundedRect(rowHighlightRect, cornerR * 0.65f, m_selectedColor, true, 8);
                    renderer.DrawRoundedGradientRect(
                        { rowHighlightRect.x + 0.0015f, rowHighlightRect.y + itemH * 0.18f, 0.0032f, itemH * 0.64f },
                        0.0016f,
                        { 250, 216, 157, 245 }, { 250, 216, 157, 245 },
                        { 246, 172, 204, 245 }, { 246, 172, 204, 245 },
                        6,
                        true);
                }
                else if (i == m_hoveredIndex)
                {
                    renderer.DrawRoundedRect(rowHighlightRect, cornerR * 0.65f, m_hoverColor, true, 8);
                }

                if (i + 1 < optCount)
                {
                    const float sepY = itemY + itemH;
                    renderer.DrawLine(
                        itemRect.x + padX * 0.8f, sepY,
                        itemRect.x + itemRect.width - padX * 0.8f, sepY,
                        { 186, 176, 218, 34 }, 0.0008f);
                }

                if (m_fontHandle != 0)
                {
                    const std::string& optText = m_options[static_cast<std::size_t>(i)];
                    const float optTextX = itemRect.x + padX + (i == m_selectedIndex ? 0.004f : 0.0f);
                    const float optMaxW  = std::max(0.0f, (itemRect.x + itemRect.width - padX) - optTextX);
                    if (!optText.empty() && optMaxW > 0.001f)
                    {
                        const float optTextH = renderer.MeasureText(m_fontHandle, optText, m_normFontSize).height;
                        const sakura::core::Color rowTextCol = (i == m_selectedIndex)
                            ? sakura::core::Color{ 255, 244, 224, 255 }
                            : m_textColor;
                        VisualStyle::DrawTextEllipsis(
                            renderer,
                            m_fontHandle,
                            optText,
                            optTextX,
                            itemY + (itemH - optTextH) * 0.5f,
                            m_normFontSize,
                            optMaxW,
                            rowTextCol,
                            sakura::core::TextAlign::Left);
                    }
                }
            }
            renderer.PopClipRect();

            renderer.DrawRoundedRectOutlineGradient(
                popRect,
                cornerR,
                { 250, 216, 157, 220 },
                { 196, 176, 232, 128 },
                0.0015f,
                12);
        }
    }
}

} // namespace sakura::ui
