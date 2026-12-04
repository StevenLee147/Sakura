#pragma once

// command_palette.h — Global Ctrl+K frosted glass command palette with fuzzy scene/song/action search

#include "core/renderer.h"
#include "scene/scene_manager.h"
#include "ui/focus_navigator.h"
#include "ui/ui_icon.h"

#include <SDL3/SDL.h>
#include <functional>
#include <string>
#include <vector>

namespace sakura::ui
{

struct PaletteCommandItem
{
    std::string           id;
    std::string           title;
    std::string           subtitle;
    std::string           keywords;
    std::string           badge;
    IconId                icon = IconId::Sparkle;
    std::function<void()> action;
};

class CommandPalette
{
public:
    static CommandPalette& Instance();

    bool IsOpen() const noexcept { return m_open; }
    void Open(sakura::scene::SceneManager& sceneMgr);
    void Close() noexcept;
    void Toggle(sakura::scene::SceneManager& sceneMgr);

    void Update(float dt) noexcept;
    bool HandleEvent(const SDL_Event& event, sakura::scene::SceneManager& sceneMgr);
    void Render(sakura::core::Renderer& renderer);

private:
    CommandPalette() = default;

    void RebuildCatalog(sakura::scene::SceneManager& sceneMgr);
    void RefreshFiltered() noexcept;
    void ExecuteSelected() noexcept;

    bool                            m_open          = false;
    float                           m_openAnim      = 0.0f;
    std::string                     m_query;
    std::vector<PaletteCommandItem> m_catalog;
    std::vector<int>                m_filteredIndices;
    int                             m_selectedRow   = 0;
    int                             m_scrollOffset  = 0;
};

} // namespace sakura::ui
