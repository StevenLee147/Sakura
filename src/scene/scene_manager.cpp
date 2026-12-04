#include "scene_manager.h"
#include "core/config.h"
#include "effects/stage_vfx_profile.h"
#include "utils/logger.h"

#include <algorithm>
#include <cmath>

namespace
{
uint8_t ClampAlphaByte(float value) noexcept
{
    if (!std::isfinite(value))
        return 0;
    return static_cast<uint8_t>(std::clamp(std::lround(value), 0L, 255L));
}

float SampleCurtainBlade(int bladeIndex,
                         int bladeCount,
                         float fullProgress01,
                         float coverAmount01,
                         bool switched,
                         bool reducedMotion) noexcept
{
    const float probeMid = sakura::effects::ComputeCurtainBladeAlpha(0, bladeCount, 0.5f, false);
    const float probeEnd = sakura::effects::ComputeCurtainBladeAlpha(0, bladeCount, 1.0f, false);
    const bool usesFullTimeline = (probeMid > probeEnd + 0.25f && probeEnd < 0.25f);

    const int effectiveIdx = (!usesFullTimeline && switched)
        ? (bladeCount - 1 - bladeIndex)
        : bladeIndex;
    const float progressArg = usesFullTimeline ? fullProgress01 : coverAmount01;
    const float raw = sakura::effects::ComputeCurtainBladeAlpha(
        effectiveIdx, bladeCount, progressArg, reducedMotion);
    if (!std::isfinite(raw))
        return 0.0f;
    return std::clamp(raw, 0.0f, 1.0f);
}
} // namespace

namespace sakura::scene
{
SceneManager::SceneManager() = default;
SceneManager::~SceneManager() { Clear(); }

void SceneManager::Clear()
{
    m_pendingScene.reset();
    m_pendingIsPop = m_pendingIsPush = false;
    m_isTransitioning = false;
    while (!m_sceneStack.empty())
    {
        m_sceneStack.back()->OnExit();
        m_sceneStack.pop_back();
    }
    if (m_texFrom) SDL_DestroyTexture(m_texFrom);
    if (m_texTo) SDL_DestroyTexture(m_texTo);
    m_texFrom = m_texTo = nullptr;
}

Scene* SceneManager::GetCurrentScene() const
{
    return m_sceneStack.empty() ? nullptr : m_sceneStack.back().get();
}

void SceneManager::SwitchScene(std::unique_ptr<Scene> scene, TransitionType type, float duration)
{
    m_pendingScene = std::move(scene);
    m_pendingIsPush = m_pendingIsPop = false;
    m_transitionType = type;
    m_transitionDuration = std::max(0.05f, duration);
}

void SceneManager::PushScene(std::unique_ptr<Scene> scene, TransitionType type, float duration)
{
    SwitchScene(std::move(scene), type, duration);
    m_pendingIsPush = true;
}

void SceneManager::PopScene(TransitionType type, float duration)
{
    if (m_sceneStack.size() < 2) return;
    m_pendingScene.reset();
    m_pendingIsPop = true;
    m_pendingIsPush = false;
    m_transitionType = type;
    m_transitionDuration = std::max(0.05f, duration);
}

void SceneManager::ApplyPendingSwitch()
{
    const bool pop = m_pendingIsPop;
    const bool push = m_pendingIsPush;
    auto next = std::move(m_pendingScene);
    // Clear flags before callbacks, which may request a fallback scene on load failure.
    m_pendingIsPop = m_pendingIsPush = false;
    if (pop)
    {
        m_sceneStack.back()->OnExit();
        m_sceneStack.pop_back();
        return;
    }
    if (!next) return;
    if (!push)
        while (!m_sceneStack.empty())
        {
            m_sceneStack.back()->OnExit();
            m_sceneStack.pop_back();
        }
    m_sceneStack.push_back(std::move(next));
    m_sceneStack.back()->OnEnter();
}

void SceneManager::Update(float dt)
{
    if (m_isTransitioning)
    {
        m_transitionTimer += dt;
        if (!m_switched && m_transitionTimer >= m_transitionDuration * 0.5f)
        {
            m_switched = true;
            ApplyPendingSwitch();
        }
        if (m_transitionTimer < m_transitionDuration) return;
        m_isTransitioning = false;
        if (m_texFrom) SDL_DestroyTexture(m_texFrom);
        m_texFrom = nullptr;
        if(m_texTo)SDL_DestroyTexture(m_texTo);
        m_texTo=nullptr;
    }
    if (m_pendingScene || m_pendingIsPop)
    {
        if (m_transitionType == TransitionType::None || m_sceneStack.empty())
        {
            ApplyPendingSwitch();
        }
        else
        {
            if (m_texFrom) { SDL_DestroyTexture(m_texFrom); m_texFrom = nullptr; }
            if (m_texTo)   { SDL_DestroyTexture(m_texTo);   m_texTo   = nullptr; }
            if (sakura::core::Config::GetInstance().Get<bool>("graphics.reduced_motion", false))
                m_transitionDuration = std::clamp(m_transitionDuration, 0.08f, 0.18f);
            m_isTransitioning = true;
            m_switched = false;
            m_transitionTimer = 0.0f;
        }
        return;
    }
    if (auto* scene = GetCurrentScene()) scene->OnUpdate(dt);
}

void SceneManager::HandleEvent(const SDL_Event& event)
{
    if (m_isTransitioning || m_pendingScene || m_pendingIsPop) return;
    if (auto* scene = GetCurrentScene()) scene->OnEvent(event);
}

void SceneManager::RenderStack(sakura::core::Renderer& renderer)
{
    if (m_sceneStack.empty()) return;
    size_t first = m_sceneStack.size() - 1;
    while (first > 0 && m_sceneStack[first]->IsTransparent()) --first;
    for (size_t i = first; i < m_sceneStack.size(); ++i) m_sceneStack[i]->OnRender(renderer);
}

void SceneManager::Render(sakura::core::Renderer& renderer)
{
    if (m_isTransitioning) RenderTransition(renderer);
    else RenderStack(renderer);
}

void SceneManager::RenderTransition(sakura::core::Renderer& renderer)
{
    auto* native = renderer.GetSDLRenderer();
    const int screenW = renderer.GetScreenWidth();
    const int screenH = renderer.GetScreenHeight();
    if (!native || screenW <= 0 || screenH <= 0)
    {
        RenderStack(renderer);
        return;
    }

    const float width  = static_cast<float>(screenW);
    const float height = static_cast<float>(screenH);
    const float safeDuration = std::max(0.001f, m_transitionDuration);
    const float t = std::clamp(m_transitionTimer / safeDuration, 0.0f, 1.0f);

    auto*& texture = m_switched ? m_texTo : m_texFrom;
    if (!texture)
    {
        texture = SDL_CreateTexture(native, SDL_PIXELFORMAT_RGBA8888,
                                    SDL_TEXTUREACCESS_TARGET, screenW, screenH);
        if (texture)
        {
            auto* previous = SDL_GetRenderTarget(native);
            SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
            if (SDL_SetRenderTarget(native, texture))
            {
                SDL_SetRenderDrawColor(native, 12, 15, 26, 255);
                SDL_RenderClear(native);
                RenderStack(renderer);
                renderer.Flush();
                SDL_SetRenderTarget(native, previous);
            }
            else
            {
                SDL_DestroyTexture(texture);
                texture = nullptr;
            }
        }
    }
    if (!texture)
    {
        RenderStack(renderer);
        return;
    }

    const float progress = m_switched
        ? std::clamp((t - 0.5f) * 2.0f, 0.0f, 1.0f)
        : std::clamp(t * 2.0f, 0.0f, 1.0f);
    const float eased  = progress * progress * (3.0f - 2.0f * progress);
    const float amount = m_switched ? (1.0f - eased) : eased;
    const bool reducedMotion = sakura::core::Config::GetInstance().Get<bool>("graphics.reduced_motion", false);

    SDL_SetRenderDrawColor(native, 10, 14, 26, 255);
    SDL_RenderClear(native);
    SDL_FRect destination{ 0.0f, 0.0f, width, height };

    if (reducedMotion)
    {
        const float curtainFade = SampleCurtainBlade(0, 1, t, amount, m_switched, true);
        const float gentleFade  = (curtainFade > 0.001f)
            ? std::max(amount * 0.85f, curtainFade)
            : amount;
        SDL_SetTextureAlphaMod(texture, ClampAlphaByte((1.0f - gentleFade) * 255.0f));
        SDL_RenderTexture(native, texture, nullptr, &destination);
        SDL_SetTextureAlphaMod(texture, 255);
        renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
        renderer.DrawFilledRect({ 0.0f, 0.0f, 1.0f, 1.0f },
                                { 14, 18, 32, ClampAlphaByte(gentleFade * 84.0f) });
        renderer.Flush();
        return;
    }

    switch (m_transitionType)
    {
    case TransitionType::SlideLeft:
        destination.x = (m_switched ? 1.0f : -1.0f) * amount * width;
        break;
    case TransitionType::SlideRight:
        destination.x = (m_switched ? -1.0f : 1.0f) * amount * width;
        break;
    case TransitionType::SlideUp:
        destination.y = (m_switched ? 1.0f : -1.0f) * amount * height;
        break;
    case TransitionType::SlideDown:
        destination.y = (m_switched ? -1.0f : 1.0f) * amount * height;
        break;
    case TransitionType::Scale:
        destination.w = width * (1.0f - 0.12f * amount);
        destination.h = height * (1.0f - 0.12f * amount);
        destination.x = (width - destination.w) * 0.5f;
        destination.y = (height - destination.h) * 0.5f;
        SDL_SetTextureAlphaMod(texture, ClampAlphaByte((1.0f - amount) * 255.0f));
        break;
    case TransitionType::CircleWipe:
    {
        constexpr int segments = 96;
        SDL_Vertex vertices[segments + 2];
        int indices[segments * 3];
        const float radius = std::sqrt(width * width + height * height) * 0.51f * (1.0f - amount);
        vertices[0] = { { width * 0.5f, height * 0.5f }, { 1.0f, 1.0f, 1.0f, 1.0f }, { 0.5f, 0.5f } };
        for (int i = 0; i <= segments; ++i)
        {
            const float angle = static_cast<float>(i) * 6.283185307f / static_cast<float>(segments);
            const float x = width * 0.5f + std::cos(angle) * radius;
            const float y = height * 0.5f + std::sin(angle) * radius;
            vertices[i + 1] = { { x, y }, { 1.0f, 1.0f, 1.0f, 1.0f }, { x / width, y / height } };
            if (i < segments)
            {
                indices[i * 3]     = 0;
                indices[i * 3 + 1] = i + 1;
                indices[i * 3 + 2] = i + 2;
            }
        }
        SDL_RenderGeometry(native, texture, vertices, segments + 2, indices, segments * 3);
        return;
    }
    case TransitionType::SilkShutter:
    case TransitionType::SakuraSweep:
    case TransitionType::SakuraCurtain:
    {
        const bool isSweepVariant = (m_transitionType == TransitionType::SakuraSweep);
        if (isSweepVariant)
        {
            destination.x = (m_switched ? 0.026f : -0.026f) * amount * width;
        }
        else
        {
            destination.w = width * (1.0f - 0.018f * amount);
            destination.h = height * (1.0f - 0.018f * amount);
            destination.x = (width - destination.w) * 0.5f;
            destination.y = (height - destination.h) * 0.5f;
        }
        SDL_SetTextureAlphaMod(texture, ClampAlphaByte((1.0f - amount * 0.34f) * 255.0f));
        SDL_RenderTexture(native, texture, nullptr, &destination);
        SDL_SetTextureAlphaMod(texture, 255);

        const int bladeCount = isSweepVariant ? 11 : 9;
        const float skew     = isSweepVariant ? 0.16f : 0.13f;
        const float span     = 1.0f + skew;
        const float slotW    = span / static_cast<float>(bladeCount);

        renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
        for (int i = 0; i < bladeCount; ++i)
        {
            const float bladeAlpha = SampleCurtainBlade(i, bladeCount, t, amount, m_switched, false);
            if (bladeAlpha <= 0.003f)
                continue;

            const float center = (static_cast<float>(i) + 0.5f) * slotW - skew * 0.5f;
            const float halfW  = slotW * (0.28f + 0.28f * bladeAlpha);
            const float xTopL  = center - halfW + skew * 0.5f;
            const float xTopR  = center + halfW + skew * 0.5f;
            const float xBotR  = center + halfW - skew * 0.5f;
            const float xBotL  = center - halfW - skew * 0.5f;

            const sakura::core::Color glassTop{
                15, 20, 40, ClampAlphaByte(246.0f * bladeAlpha)
            };
            const sakura::core::Color glassMid{
                22, 24, 46, ClampAlphaByte(249.0f * bladeAlpha)
            };
            const sakura::core::Color glassBot{
                30, 22, 50, ClampAlphaByte(252.0f * bladeAlpha)
            };
            renderer.DrawQuad(
                { xTopL, 0.0f }, { xTopR, 0.0f },
                { xBotR, 1.0f }, { xBotL, 1.0f },
                glassTop, glassMid, glassBot, glassMid);

            // Frosted sakura glass specular sheen strip near leading louver edge
            const float sheenW = halfW * 0.22f;
            const sakura::core::Color sheenTop{
                246, 188, 214, ClampAlphaByte(44.0f * bladeAlpha)
            };
            const sakura::core::Color sheenBot{
                186, 210, 246, ClampAlphaByte(22.0f * bladeAlpha)
            };
            renderer.DrawQuad(
                { xTopR - sheenW, 0.0f }, { xTopR, 0.0f },
                { xBotR, 1.0f },          { xBotR - sheenW, 1.0f },
                sheenTop, sheenTop, sheenBot, sheenBot);
        }

        renderer.SetBlendMode(sakura::core::BlendMode::Additive);
        for (int i = 0; i < bladeCount; ++i)
        {
            const float bladeAlpha = SampleCurtainBlade(i, bladeCount, t, amount, m_switched, false);
            if (bladeAlpha <= 0.003f)
                continue;

            const float center = (static_cast<float>(i) + 0.5f) * slotW - skew * 0.5f;
            const float halfW  = slotW * (0.28f + 0.28f * bladeAlpha);
            renderer.DrawLine(center + halfW + skew * 0.5f, 0.0f,
                              center + halfW - skew * 0.5f, 1.0f,
                              { 250, 216, 157, ClampAlphaByte(175.0f * bladeAlpha) }, 0.0017f);
            renderer.DrawLine(center - halfW + skew * 0.5f, 0.0f,
                              center - halfW - skew * 0.5f, 1.0f,
                              { 246, 176, 206, ClampAlphaByte(96.0f * bladeAlpha) }, 0.0011f);
        }

        const float smoothT = t * t * (3.0f - 2.0f * t);
        const float glowX   = isSweepVariant ? (1.06f - 1.12f * smoothT) : 0.50f;
        renderer.DrawRadialGradient(glowX, 0.50f, 0.30f * amount, 0.26f * amount,
                                    { 246, 182, 210, ClampAlphaByte(74.0f * amount) },
                                    { 246, 182, 210, 0 }, 40);
        renderer.SetBlendMode(sakura::core::BlendMode::Alpha);
        renderer.Flush();
        return;
    }
    default:
        SDL_SetTextureAlphaMod(texture, ClampAlphaByte((1.0f - amount) * 255.0f));
        break;
    }

    SDL_RenderTexture(native, texture, nullptr, &destination);
    SDL_SetTextureAlphaMod(texture, 255);
}
} // namespace sakura::scene
