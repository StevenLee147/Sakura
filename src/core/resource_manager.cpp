// Audio implementations live in audio/audio_backend.cpp.
#include <miniaudio.h>

#include "resource_manager.h"
#include "utils/logger.h"
#include "utils/utf8_path.h"

#include <SDL3_image/SDL_image.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <algorithm>
#include <filesystem>
#include <string_view>

namespace sakura::core
{

// ── 析构 ──────────────────────────────────────────────────────────────────────

ResourceManager::~ResourceManager()
{
    ReleaseAll();
}

// ── 单例 ──────────────────────────────────────────────────────────────────────

ResourceManager& ResourceManager::GetInstance()
{
    static ResourceManager instance;
    return instance;
}

// ── 初始化 ────────────────────────────────────────────────────────────────────

bool ResourceManager::Initialize(SDL_Renderer* renderer)
{
    if (!renderer)
    {
        LOG_ERROR("ResourceManager::Initialize: renderer 为 nullptr");
        return false;
    }
    m_renderer = renderer;

    // 初始化 SDL3_ttf
    if (!TTF_Init())
    {
        LOG_ERROR("TTF_Init 失败: {}", SDL_GetError());
        return false;
    }
    m_ttfInitialized = true;
    LOG_INFO("SDL3_ttf 初始化成功");

    m_fallbackFontHandles.clear();

    // 加载默认字体（NotoSansSC-Regular.ttf，24pt）
    constexpr const char* DEFAULT_FONT_PATH  = "resources/fonts/NotoSansSC-Regular.ttf";
    constexpr const char* BOLD_FONT_PATH     = "resources/fonts/NotoSansSC-Bold.ttf";
    constexpr const char* FALLBACK_FONT_PATH = "resources/fonts/SakuraFallback-Regular.ttf";
    constexpr int DEFAULT_FONT_SIZE = 24;

    std::vector<FontHandle> collectedFallbacks;
    if (auto fallbackHandle = LoadFont(FALLBACK_FONT_PATH, DEFAULT_FONT_SIZE))
    {
        collectedFallbacks.push_back(*fallbackHandle);
        LOG_INFO("回退字体加载成功 (handle={})", *fallbackHandle);
    }
    else
    {
        LOG_WARN("回退字体加载失败: {}", FALLBACK_FONT_PATH);
    }

    constexpr const char* kSystemFallbackCandidates[] = {
        "C:/Windows/Fonts/malgun.ttf",
        "C:/Windows/Fonts/YuGothM.ttc",
        "C:/Windows/Fonts/msjh.ttc",
        "C:/Windows/Fonts/seguisym.ttf",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
        "/System/Library/Fonts/AppleSDGothicNeo.ttc",
    };
    for (const char* sysFontPath : kSystemFallbackCandidates)
    {
        std::error_code ec;
        if (std::filesystem::exists(sakura::utils::Utf8ToPath(sysFontPath), ec) && !ec)
        {
            if (auto sysFbHandle = LoadFont(sysFontPath, DEFAULT_FONT_SIZE))
            {
                collectedFallbacks.push_back(*sysFbHandle);
                LOG_INFO("系统多语种回退字体已挂载: {} (handle={})", sysFontPath, *sysFbHandle);
            }
        }
    }
    m_fallbackFontHandles = std::move(collectedFallbacks);

    auto fontHandle = LoadFont(DEFAULT_FONT_PATH, DEFAULT_FONT_SIZE);
    if (!fontHandle)
    {
        LOG_WARN("默认字体加载失败，文字渲染将不可用");
    }
    else
    {
        m_defaultFontHandle = *fontHandle;
        LOG_INFO("默认字体加载成功 (handle={})", m_defaultFontHandle);
    }

    if (auto boldHandle = LoadFont(BOLD_FONT_PATH, DEFAULT_FONT_SIZE))
    {
        m_boldFontHandle = *boldHandle;
        LOG_INFO("粗体字体加载成功 (handle={})", m_boldFontHandle);
    }

    LOG_INFO("ResourceManager 初始化完成");
    return true;
}

// ── 释放所有资源 ──────────────────────────────────────────────────────────────

void ResourceManager::ReleaseAll()
{
    LOG_DEBUG("ResourceManager: 释放所有资源...");

    for (auto& [handle, tex] : m_textures)
    {
        if (tex) SDL_DestroyTexture(tex);
    }
    m_textures.clear();
    m_texturePaths.clear();
    m_texturePathsByHandle.clear();
    m_textureReferences.clear();

    for (auto& [handle, font] : m_fonts)
    {
        if (font) TTF_ClearFallbackFonts(font);
    }
    for (auto& [handle, font] : m_fonts)
    {
        if (font) TTF_CloseFont(font);
    }
    m_fonts.clear();
    m_fontKeys.clear();
    m_fontKeysByHandle.clear();
    m_fallbackFontHandles.clear();

    for (auto& [handle, dec] : m_sounds)
    {
        if (dec)
        {
            ma_decoder_uninit(dec);
            delete dec;
        }
    }
    m_sounds.clear();
    m_soundPaths.clear();
    m_soundPathsByHandle.clear();

    for (auto& [handle, dec] : m_musics)
    {
        if (dec)
        {
            ma_decoder_uninit(dec);
            delete dec;
        }
    }
    m_musics.clear();
    m_musicPaths.clear();
    m_musicPathsByHandle.clear();

    m_defaultFontHandle = INVALID_HANDLE;
    m_boldFontHandle    = INVALID_HANDLE;
    m_nextHandle        = INVALID_HANDLE;

    if (m_ttfInitialized) TTF_Quit();
    m_ttfInitialized = false;
    LOG_DEBUG("ResourceManager: 资源释放完成");
}

// ── 纹理 ──────────────────────────────────────────────────────────────────────

std::optional<TextureHandle> ResourceManager::LoadTexture(const std::string& path)
{
    // 查缓存
    auto it = m_texturePaths.find(path);
    if (it != m_texturePaths.end())
    {
        LOG_DEBUG("纹理缓存命中: {}", path);
        ++m_textureReferences[it->second];
        return it->second;
    }

    std::error_code ec;
    if (!std::filesystem::exists(sakura::utils::Utf8ToPath(path), ec))
    {
        LOG_ERROR("纹理文件不存在: {}", path);
        return std::nullopt;
    }

    SDL_Texture* tex = IMG_LoadTexture(m_renderer, path.c_str());
    if (!tex)
    {
        LOG_ERROR("IMG_LoadTexture 失败 [{}]: {}", path, SDL_GetError());
        return std::nullopt;
    }
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);

    TextureHandle handle = NextHandle();
    m_texturePaths[path]    = handle;
    m_textures[handle]      = tex;
    m_texturePathsByHandle[handle] = path;
    m_textureReferences[handle] = 1;

    LOG_DEBUG("纹理已加载: {} (handle={})", path, handle);
    return handle;
}

SDL_Texture* ResourceManager::GetTexture(TextureHandle handle) const
{
    auto it = m_textures.find(handle);
    return (it != m_textures.end()) ? it->second : nullptr;
}

void ResourceManager::UnloadTexture(TextureHandle handle)
{
    auto it = m_textures.find(handle);
    if (it == m_textures.end()) return;
    if(--m_textureReferences[handle]>0)return;
    m_textureReferences.erase(handle);

    if (it->second) SDL_DestroyTexture(it->second);
    m_textures.erase(it);

    auto pathIt = m_texturePathsByHandle.find(handle);
    if (pathIt != m_texturePathsByHandle.end())
    {
        m_texturePaths.erase(pathIt->second);
        m_texturePathsByHandle.erase(pathIt);
    }
}

// ── 字体 ──────────────────────────────────────────────────────────────────────

std::optional<FontHandle> ResourceManager::LoadFont(const std::string& path, int ptSize)
{
    std::string key = path + ":" + std::to_string(ptSize);

    auto it = m_fontKeys.find(key);
    if (it != m_fontKeys.end())
    {
        LOG_DEBUG("字体缓存命中: {}", key);
        return it->second;
    }

    const auto fsPath = sakura::utils::Utf8ToPath(path);
    std::error_code ec;
    if (!std::filesystem::exists(fsPath, ec))
    {
        LOG_ERROR("字体文件不存在: {}", path);
        return std::nullopt;
    }

    TTF_Font* font = TTF_OpenFont(path.c_str(), static_cast<float>(ptSize));
    if (!font)
    {
        LOG_ERROR("TTF_OpenFont 失败 [{}:{}]: {}", path, ptSize, SDL_GetError());
        return std::nullopt;
    }

    FontHandle handle = NextHandle();
    m_fontKeys[key]   = handle;
    m_fonts[handle]   = font;
    m_fontKeysByHandle[handle] = key;

    const std::string normPath = sakura::utils::PathToGenericUtf8(fsPath);
    const bool isFallbackSelf = (normPath == "resources/fonts/SakuraFallback-Regular.ttf") ||
        (sakura::utils::PathToUtf8(fsPath.filename()) == "SakuraFallback-Regular.ttf");
    if (!isFallbackSelf)
    {
        for (FontHandle fbHandle : m_fallbackFontHandles)
        {
            if (fbHandle == handle)
            {
                continue;
            }
            bool samePath = false;
            if (auto fbKeyIt = m_fontKeysByHandle.find(fbHandle); fbKeyIt != m_fontKeysByHandle.end())
            {
                const std::size_t sep = fbKeyIt->second.rfind(':');
                const std::string_view fbPathView = (sep != std::string::npos)
                    ? std::string_view(fbKeyIt->second).substr(0, sep)
                    : std::string_view(fbKeyIt->second);
                const auto fbFsPath = sakura::utils::Utf8ToPath(fbPathView);
                std::error_code eqEc;
                samePath = (sakura::utils::PathToGenericUtf8(fbFsPath) == normPath) ||
                           (std::filesystem::equivalent(fsPath, fbFsPath, eqEc) && !eqEc);
            }
            if (samePath)
            {
                continue;
            }
            if (TTF_Font* fbFont = GetFont(fbHandle); fbFont && fbFont != font)
            {
                TTF_AddFallbackFont(font, fbFont);
            }
        }
    }

    LOG_DEBUG("字体已加载: {}:{}pt (handle={})", path, ptSize, handle);
    return handle;
}

TTF_Font* ResourceManager::GetFont(FontHandle handle) const
{
    auto it = m_fonts.find(handle);
    return (it != m_fonts.end()) ? it->second : nullptr;
}

bool ResourceManager::HasGlyphInChain(FontHandle fontHandle, uint32_t codepoint) const
{
    TTF_Font* primary = GetFont(fontHandle);
    if (!primary)
    {
        return false;
    }
    if (TTF_FontHasGlyph(primary, codepoint))
    {
        return true;
    }
    for (FontHandle fbHandle : m_fallbackFontHandles)
    {
        if (fbHandle == fontHandle)
        {
            continue;
        }
        if (TTF_Font* fbFont = GetFont(fbHandle))
        {
            if (TTF_FontHasGlyph(fbFont, codepoint))
            {
                return true;
            }
        }
    }
    return false;
}

void ResourceManager::UnloadFont(FontHandle handle)
{
    auto it = m_fonts.find(handle);
    if (it == m_fonts.end()) return;

    TTF_Font* targetFont = it->second;
    auto fbIt = std::find(m_fallbackFontHandles.begin(), m_fallbackFontHandles.end(), handle);
    if (fbIt != m_fallbackFontHandles.end())
    {
        if (targetFont)
        {
            for (auto& [otherHandle, otherFont] : m_fonts)
            {
                if (otherHandle != handle && otherFont)
                {
                    TTF_RemoveFallbackFont(otherFont, targetFont);
                }
            }
        }
        m_fallbackFontHandles.erase(fbIt);
    }

    if (targetFont)
    {
        TTF_ClearFallbackFonts(targetFont);
        TTF_CloseFont(targetFont);
    }
    m_fonts.erase(it);

    auto keyIt = m_fontKeysByHandle.find(handle);
    if (keyIt != m_fontKeysByHandle.end())
    {
        m_fontKeys.erase(keyIt->second);
        m_fontKeysByHandle.erase(keyIt);
    }
}

// ── 音效 ──────────────────────────────────────────────────────────────────────

std::optional<SoundHandle> ResourceManager::LoadSound(const std::string& path)
{
    auto it = m_soundPaths.find(path);
    if (it != m_soundPaths.end())
    {
        LOG_DEBUG("音效缓存命中: {}", path);
        return it->second;
    }

    std::error_code ec;
    if (!std::filesystem::exists(sakura::utils::Utf8ToPath(path), ec))
    {
        LOG_ERROR("音效文件不存在: {}", path);
        return std::nullopt;
    }

    ma_decoder* dec = new ma_decoder();
#ifdef _WIN32
    ma_result result = ma_decoder_init_file_w(sakura::utils::Utf8ToPath(path).wstring().c_str(), nullptr, dec);
#else
    ma_result result = ma_decoder_init_file(path.c_str(), nullptr, dec);
#endif
    if (result != MA_SUCCESS)
    {
        LOG_ERROR("ma_decoder_init_file 失败 [{}]: error={}", path, static_cast<int>(result));
        delete dec;
        return std::nullopt;
    }

    SoundHandle handle = NextHandle();
    m_soundPaths[path] = handle;
    m_sounds[handle]   = dec;
    m_soundPathsByHandle[handle] = path;

    LOG_DEBUG("音效已加载: {} (handle={})", path, handle);
    return handle;
}

ma_decoder* ResourceManager::GetSound(SoundHandle handle) const
{
    auto it = m_sounds.find(handle);
    return (it != m_sounds.end()) ? it->second : nullptr;
}

std::optional<std::string> ResourceManager::GetSoundPath(SoundHandle handle) const
{
    auto it = m_soundPathsByHandle.find(handle);
    if (it == m_soundPathsByHandle.end())
        return std::nullopt;
    return it->second;
}

void ResourceManager::UnloadSound(SoundHandle handle)
{
    auto it = m_sounds.find(handle);
    if (it == m_sounds.end()) return;

    if (it->second)
    {
        ma_decoder_uninit(it->second);
        delete it->second;
    }
    m_sounds.erase(it);

    auto pathIt = m_soundPathsByHandle.find(handle);
    if (pathIt != m_soundPathsByHandle.end())
    {
        m_soundPaths.erase(pathIt->second);
        m_soundPathsByHandle.erase(pathIt);
    }
}

// ── 音乐 ──────────────────────────────────────────────────────────────────────

std::optional<MusicHandle> ResourceManager::LoadMusic(const std::string& path)
{
    auto it = m_musicPaths.find(path);
    if (it != m_musicPaths.end())
    {
        LOG_DEBUG("音乐缓存命中: {}", path);
        return it->second;
    }

    std::error_code ec;
    if (!std::filesystem::exists(sakura::utils::Utf8ToPath(path), ec))
    {
        LOG_ERROR("音乐文件不存在: {}", path);
        return std::nullopt;
    }

    ma_decoder* dec = new ma_decoder();
#ifdef _WIN32
    ma_result result = ma_decoder_init_file_w(sakura::utils::Utf8ToPath(path).wstring().c_str(), nullptr, dec);
#else
    ma_result result = ma_decoder_init_file(path.c_str(), nullptr, dec);
#endif
    if (result != MA_SUCCESS)
    {
        LOG_ERROR("ma_decoder_init_file 失败 [{}]: error={}", path, static_cast<int>(result));
        delete dec;
        return std::nullopt;
    }

    MusicHandle handle = NextHandle();
    m_musicPaths[path] = handle;
    m_musics[handle]   = dec;
    m_musicPathsByHandle[handle] = path;

    LOG_DEBUG("音乐已加载: {} (handle={})", path, handle);
    return handle;
}

ma_decoder* ResourceManager::GetMusic(MusicHandle handle) const
{
    auto it = m_musics.find(handle);
    return (it != m_musics.end()) ? it->second : nullptr;
}

std::optional<std::string> ResourceManager::GetMusicPath(MusicHandle handle) const
{
    auto it = m_musicPathsByHandle.find(handle);
    if (it == m_musicPathsByHandle.end())
        return std::nullopt;
    return it->second;
}

void ResourceManager::UnloadMusic(MusicHandle handle)
{
    auto it = m_musics.find(handle);
    if (it == m_musics.end()) return;

    if (it->second)
    {
        ma_decoder_uninit(it->second);
        delete it->second;
    }
    m_musics.erase(it);

    auto pathIt = m_musicPathsByHandle.find(handle);
    if (pathIt != m_musicPathsByHandle.end())
    {
        m_musicPaths.erase(pathIt->second);
        m_musicPathsByHandle.erase(pathIt);
    }
}

} // namespace sakura::core
