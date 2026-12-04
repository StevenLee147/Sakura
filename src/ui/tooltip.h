#pragma once

// tooltip.h — Frosted glass hover tooltip manager with 0.36s debounce and automatic viewport edge-flip

#include "core/renderer.h"
#include "core/resource_manager.h"
#include "ui/focus_navigator.h"
#include "ui/ui_icon.h"

#include <string>
#include <string_view>

namespace sakura::ui
{

class TooltipManager
{
public:
    static TooltipManager& Instance();

    // Registers a hover candidate for the current frame; call during Scene::OnRender or OnUpdate.
    void Request(sakura::core::NormRect targetBounds,
                 std::string_view title,
                 std::string_view detail = {},
                 std::string_view shortcutBadge = {},
                 IconId icon = IconId::None);

    void ClearImmediate() noexcept;
    void OnPointerMoved(float normX, float normY) noexcept;
    void Update(float dt) noexcept;
    void Render(sakura::core::Renderer& renderer);

private:
    TooltipManager() = default;

    std::string m_pendingTitle;
    std::string m_pendingDetail;
    std::string m_pendingShortcut;
    IconId      m_pendingIcon = IconId::None;
    bool        m_hasRequestThisFrame = false;

    std::string m_activeTitle;
    std::string m_activeDetail;
    std::string m_activeShortcut;
    IconId      m_activeIcon = IconId::None;

    float m_pointerX   = 0.5f;
    float m_pointerY   = 0.5f;
    float m_hoverTimer = 0.0f;
    float m_fadeAlpha  = 0.0f;
};

} // namespace sakura::ui
