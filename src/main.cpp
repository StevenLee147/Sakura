#include <SDL3/SDL_main.h>
#include <SDL3_image/SDL_image.h>
#include "core/app.h"
#include "core/auth_store.h"
#include "core/config.h"
#include "core/paths.h"
#include "game/chart_loader.h"
#include "scene/scene_menu.h"
#include "scene/scene_market.h"
#include "scene/scene_course.h"
#include "scene/scene_arena.h"
#include "game/course.h"
#include "game/ghost_runner.h"
#include "scene/scene_splash.h"
#include "scene/scene_select.h"
#include "game/achievement_manager.h"
#include "scene/scene_settings.h"
#include "scene/scene_game.h"
#include "scene/scene_result.h"
#include "scene/scene_tutorial.h"
#include "scene/scene_stats.h"
#include "scene/scene_editor.h"
#include "scene/scene_chart_wizard.h"
#include "scene/scene_calibration.h"
#include "scene/scene_pause.h"
#include "scene/record_session.h"
#include "data/database.h"
#include "audio/audio_manager.h"
#include "audio/audio_visualizer.h"
#include <fstream>
#include <cmath>
#include "effects/shader_manager.h"
#include "ui/scroll_layout_math.h"
#include "ui/visual_qa_inspector.h"
#include "utils/archive.h"
#include "utils/file_io.h"
#include "utils/logger.h"
#include "utils/utf8_path.h"

#include <algorithm>
#include <filesystem>
#include <memory>
#include <string_view>
#include <nlohmann/json.hpp>

namespace
{
// SDL_main passes UTF-8 arguments on Windows; keep non-ASCII script/output paths intact.
std::filesystem::path Utf8ArgumentPath(const char* text)
{
    return std::filesystem::absolute(sakura::utils::Utf8ToPath(text ? text : ""));
}

// Reproducible screenshots exercise the real SDL renderer, scenes, assets and
// shutdown sequence. A separate user directory keeps validation out of player data.
class CaptureApp final : public sakura::core::App
{
public:
    explicit CaptureApp(std::filesystem::path directory, bool verify, bool verify4k = false)
        : m_directory(std::move(directory)), m_verify4k(verify4k)
    {
        if (m_verify4k)
        {
            m_scenes = {"menu", "select", "market", "course", "arena", "settings", "stats", "editor", "game", "result"};
        }
        if (verify)
        {
            for (const auto* name : {"verify_live", "verify_replay", "verify_practice", "verify_album", "verify_missing_audio"})
                m_scenes.emplace_back(name);
        }
    }
    ~CaptureApp()
    {
        ReleaseTarget4k();
    }
    void ReleaseTarget4k()
    {
        if (m_target4k != nullptr)
        {
            if (GetRenderer().IsValid())
            {
                SDL_Renderer* sdlRenderer = GetRenderer().GetSDLRenderer();
                if (sdlRenderer != nullptr && SDL_GetRenderTarget(sdlRenderer) == m_target4k)
                    SDL_SetRenderTarget(sdlRenderer, nullptr);
                SDL_DestroyTexture(m_target4k);
            }
            m_target4k = nullptr;
        }
    }
    bool succeeded = true;
private:
    std::filesystem::path m_directory;
    bool m_verify4k = false;
    bool m_target4kChecked = false;
    SDL_Texture* m_target4k = nullptr;
    std::vector<std::string> m_scenes = {"first_run", "first_run_skip", "menu", "select", "select_practice", "market", "course", "arena", "settings", "settings_audio", "settings_controls", "settings_display", "settings_visual", "settings_data", "tutorial", "stats",
        "editor", "editor_properties", "editor_preview", "editor_return", "create", "create_complete", "calibration", "game", "pause", "game_bga_f3", "result", "result_detail"};
    size_t m_stage = 0;
    bool m_started = false;
    bool m_capture = false;
    float m_time = 0;
    std::vector<float> m_frameTimes;
    std::vector<double> m_cpuTimes;
    nlohmann::json m_manifest = nlohmann::json::array();
    sakura::game::ChartInfo m_chart, m_fixture;
    bool m_action=false, m_retried=false, m_paused=false, m_resuming=false, m_reheld=false,m_resized=false;
    float m_resultWait=0, m_pauseWait=0;
    size_t m_eventCursor=0;
    sakura::game::GameResult m_liveResult;
    std::vector<sakura::game::SessionInput> m_events;
    long long m_initialPlays=0;
    bool m_semantic=true;
    void Key(SDL_Scancode code, SDL_Keymod mod=SDL_KMOD_NONE) { SDL_Event e{};e.type=SDL_EVENT_KEY_DOWN;e.key.scancode=code;e.key.mod=mod;GetSceneManager().HandleEvent(e); }
    void Type(const std::string& value) { SDL_Event e{};e.type=SDL_EVENT_TEXT_INPUT;e.text.text=value.c_str();GetSceneManager().HandleEvent(e); }
    void Click(float x,float y) {
        int w=0,h=0;SDL_GetWindowSize(GetWindow().GetSDLWindow(),&w,&h);
        SDL_Event e{};e.type=SDL_EVENT_MOUSE_MOTION;e.motion.x=x*w;e.motion.y=y*h;SDL_PushEvent(&e);
        e={};e.type=SDL_EVENT_MOUSE_BUTTON_DOWN;e.button.button=SDL_BUTTON_LEFT;e.button.x=x*w;e.button.y=y*h;SDL_PushEvent(&e);
        e.type=SDL_EVENT_MOUSE_BUTTON_UP;SDL_PushEvent(&e);
    }
    void Fixture() {
        using namespace sakura::game;
        const auto folder=m_directory/"fixture";std::filesystem::create_directories(folder);
        const nlohmann::json data={{"version",3},{"timing_points",{{{"time",0},{"bpm",120}}}},
            {"keyboard_notes",{{{"time",500},{"lane",0},{"type","tap"}},{{"time",1000},{"lane",1},{"type","hold"},{"duration",1000}},{{"time",2100},{"lane",2},{"type","tap"}},{{"time",2450},{"lane",4},{"type","tap"},{"link_id",1}}}},
            {"mouse_notes",{{{"time",800},{"x",0.5},{"y",0.5},{"type","circle"}},{{"time",1400},{"x",0.35},{"y",0.5},{"type","slider"},{"slider_duration",800},{"slider_path",{{0.65,0.5}}}},{{"time",2450},{"x",0.5},{"y",0.5},{"type","circle"},{"link_id",1},{"require_lane",4}}}}};
        sakura::utils::AtomicWrite(folder/"normal.json",data.dump());
        constexpr int samples=44100*3;std::ofstream wav(folder/"music.wav",std::ios::binary);
        auto u16=[&](uint16_t v){wav.put(static_cast<char>(v));wav.put(static_cast<char>(v>>8));};
        auto u32=[&](uint32_t v){u16(static_cast<uint16_t>(v));u16(static_cast<uint16_t>(v>>16));};
        wav.write("RIFF",4);u32(36+samples*2);wav.write("WAVEfmt ",8);u32(16);u16(1);u16(1);u32(44100);u32(88200);u16(2);u16(16);wav.write("data",4);u32(samples*2);
        for(int i=0;i<samples;++i)u16(static_cast<uint16_t>(static_cast<int16_t>(std::sin(i*6.2831853*220/44100)*1000)));
        m_fixture.id="qa_fixture";m_fixture.title="Input & Replay Validation";m_fixture.folderPath=sakura::utils::PathToUtf8(folder);m_fixture.musicFile="music.wav";
        DifficultyInfo diff;diff.name="Normal";diff.chartFile="normal.json";m_fixture.difficulties={diff};
        m_events={{500,InputKind::LaneDown,0},{540,InputKind::LaneUp,0},{800,InputKind::MouseDown,0,0.5f,0.5f},{840,InputKind::MouseUp},
            {1000,InputKind::LaneDown,1},{1400,InputKind::MouseDown,0,0.35f,0.5f},{2010,InputKind::LaneUp,1},
            {2100,InputKind::LaneDown,2},{2150,InputKind::LaneUp,2},{2185,InputKind::Pointer,0,0.65f,0.5f},{2260,InputKind::MouseUp},
            {2450,InputKind::LaneDown,4},{2452,InputKind::MouseDown,0,0.5f,0.5f},{2490,InputKind::MouseUp},{2495,InputKind::LaneUp,4}};
    }
    void Input(const sakura::game::SessionInput& input) {
        using namespace sakura::game;SDL_Event event{};event.common.timestamp=SDL_GetTicksNS();
        constexpr SDL_Scancode keys[]={SDL_SCANCODE_A,SDL_SCANCODE_S,SDL_SCANCODE_D,SDL_SCANCODE_F,SDL_SCANCODE_SPACE};
        if(input.kind==InputKind::LaneDown||input.kind==InputKind::LaneUp){event.type=input.kind==InputKind::LaneDown?SDL_EVENT_KEY_DOWN:SDL_EVENT_KEY_UP;event.key.scancode=keys[input.lane];}
        else {
            int w=0,h=0;SDL_GetWindowSize(GetWindow().GetSDLWindow(),&w,&h);
            if(input.kind==InputKind::MouseDown||input.kind==InputKind::Pointer){SDL_Event motion{};motion.type=SDL_EVENT_MOUSE_MOTION;motion.motion.x=(0.45f+input.x*0.5f)*w;motion.motion.y=(0.16f+input.y*0.66f)*h;SDL_PushEvent(&motion);}
            if(input.kind==InputKind::Pointer)return;
            event.type=input.kind==InputKind::MouseDown?SDL_EVENT_MOUSE_BUTTON_DOWN:SDL_EVENT_MOUSE_BUTTON_UP;event.button.button=SDL_BUTTON_LEFT;
            event.button.x=(0.45f+input.x*0.5f)*w;event.button.y=(0.16f+input.y*0.66f)*h;
        }
        SDL_PushEvent(&event);
    }


    void OnUpdate(float dt) override
    {
        auto& manager = GetSceneManager();
        if (!m_started && m_stage == 0)
        {
            auto& rm = sakura::core::ResourceManager::GetInstance();
            const auto dpiMetrics = GetWindow().GetDpiMetrics();
            if (dpiMetrics.logicalWidth <= 0 || dpiMetrics.logicalHeight <= 0 ||
                dpiMetrics.pixelWidth <= 0 || dpiMetrics.pixelHeight <= 0)
            {
                succeeded = false;
                RequestQuit();
                return;
            }
            const auto defaultFont = rm.GetDefaultFontHandle();
            const auto boldFont    = rm.GetBoldFontHandle();
            if (defaultFont == sakura::core::INVALID_HANDLE || boldFont == sakura::core::INVALID_HANDLE)
            {
                succeeded = false;
                RequestQuit();
                return;
            }
            for (const char32_t cp : std::u32string_view(U"★☆▶⏸■♪✓✕⚠●○◌◎✦◆←→↑↓"))
            {
                if (!rm.HasGlyphInChain(defaultFont, static_cast<uint32_t>(cp)) ||
                    !rm.HasGlyphInChain(boldFont, static_cast<uint32_t>(cp)))
                {
                    succeeded = false;
                    RequestQuit();
                    return;
                }
            }
            for (const char32_t cp : std::u32string_view(U"樱华道场桜ノ詩新建验证"))
            {
                if (!rm.HasGlyphInChain(defaultFont, static_cast<uint32_t>(cp)) ||
                    !rm.HasGlyphInChain(boldFont, static_cast<uint32_t>(cp)))
                {
                    succeeded = false;
                    RequestQuit();
                    return;
                }
            }

            const auto glyphCheck = [&rm, defaultFont, boldFont](std::uint32_t cp) -> bool
            {
                return rm.HasGlyphInChain(defaultFont, cp) && rm.HasGlyphInChain(boldFont, cp);
            };

            const auto uiCorpusAudit = sakura::ui::VisualQaInspector::AuditGlyphAndUtf8Corpus(
                sakura::ui::VisualQaInspector::GetCoreUiCorpus(), glyphCheck);
            if (!uiCorpusAudit.ok)
            {
                LOG_ERROR("[VisualQA] Core UI corpus audit failed ({} issues): {}",
                          uiCorpusAudit.issues.size(),
                          uiCorpusAudit.issues.empty() ? std::string() : uiCorpusAudit.issues.front().detail);
                succeeded = false;
                RequestQuit();
                return;
            }

            const auto chartsAudit = sakura::ui::VisualQaInspector::AuditChartsDirectory(
                sakura::utils::Utf8ToPath("resources/charts"), glyphCheck);
            if (!chartsAudit.ok)
            {
                LOG_ERROR("[VisualQA] Built-in charts UTF-8/glyph audit failed ({} issues): {}",
                          chartsAudit.issues.size(),
                          chartsAudit.issues.empty() ? std::string() : chartsAudit.issues.front().detail);
                succeeded = false;
                RequestQuit();
                return;
            }

            const auto selectLayout = sakura::ui::ComputeSelectScreenLayout(
                GetRenderer().GetScreenWidth(), GetRenderer().GetScreenHeight());
            const std::array<sakura::ui::QaWidgetRect, 4> selectRects = {{
                { "filterBar", selectLayout.filterBar.x, selectLayout.filterBar.y, selectLayout.filterBar.width, selectLayout.filterBar.height, 0, {}, true },
                { "songListPanel", selectLayout.songListPanel.x, selectLayout.songListPanel.y, selectLayout.songListPanel.width, selectLayout.songListPanel.height, 0, {}, true },
                { "rightDetailPanel", selectLayout.rightTabContent.x, selectLayout.rightTabContent.y, selectLayout.rightTabContent.width, selectLayout.rightTabContent.height, 0, {}, true },
                { "heroStartButton", selectLayout.heroStartButton.x, selectLayout.heroStartButton.y, selectLayout.heroStartButton.width, selectLayout.heroStartButton.height, 0, {}, true },
            }};
            const auto rectAudit = sakura::ui::VisualQaInspector::AuditInteractiveRects(selectRects);
            if (!rectAudit.ok)
            {
                LOG_ERROR("[VisualQA] SelectScreenLayout interactive rect audit failed ({} issues): {}",
                          rectAudit.issues.size(),
                          rectAudit.issues.empty() ? std::string() : rectAudit.issues.front().detail);
                succeeded = false;
                RequestQuit();
                return;
            }
        }
        if (!m_started)
        {
            using namespace sakura::scene;
            if (m_chart.id.empty())
            {
                sakura::game::ChartLoader loader;
                auto charts = loader.ScanCharts("resources/charts");
                if (charts.empty()) { succeeded = false; RequestQuit(); return; }
                m_chart = charts.front();
                for (const auto& c : charts) if (c.id == "sakura_awakening") { m_chart = c; break; }
            }
            std::unique_ptr<Scene> scene;
            const auto& name = m_scenes[m_stage];
            if (name == "first_run") {
                sakura::core::Config::GetInstance().Set("tutorial.prompt_shown",false);
                scene=std::make_unique<SceneSplash>(manager);
            }
            if (name == "menu") scene = std::make_unique<SceneMenu>(manager);
            if (name == "select" || name=="select_practice") scene = std::make_unique<SceneSelect>(manager);
            if (name == "market") scene = std::make_unique<SceneMarket>(manager);
            if (name == "course") scene = std::make_unique<SceneCourse>(manager);
            if (name == "arena") scene = std::make_unique<SceneArena>(manager);
            if (name.starts_with("settings")) scene = std::make_unique<SceneSettings>(manager);
            if (name == "tutorial") scene = std::make_unique<SceneTutorial>(manager);
            if (name == "stats") {
                std::error_code statsEc;
                std::filesystem::remove(sakura::utils::Utf8ToPath(sakura::core::Paths::User("exports/sakura_b30_card.png")), statsEc);
                scene = std::make_unique<SceneStats>(manager);
            }
            if (name.starts_with("editor") && name != "editor_return") scene = std::make_unique<SceneEditor>(manager, m_chart.folderPath, m_chart.difficulties[0].chartFile);
            if (name == "create" || name == "create_complete") scene = std::make_unique<SceneChartWizard>(manager);
            if (name == "calibration") scene = std::make_unique<SceneCalibration>(manager);
            if (name == "game")
            {
                sakura::game::PlayOptions options;
                options.mode = sakura::game::PlayMode::AutoPlay;
                scene = std::make_unique<SceneGame>(manager, m_chart, 0, options);
            }
            if (name == "game_bga_f3")
            {
                sakura::game::ChartLoader loader;
                auto charts = loader.ScanCharts("resources/charts");
                sakura::game::ChartInfo bgaChart = m_chart;
                for (const auto& c : charts) if (c.id == "sakura_breath" || !c.videoFile.empty()) { bgaChart = c; break; }
                sakura::game::PlayOptions options;
                options.mode = sakura::game::PlayMode::AutoPlay;
                scene = std::make_unique<SceneGame>(manager, bgaChart, 0, options);
            }
            if (name == "pause")
            {
                SDL_Event event{};
                event.type = SDL_EVENT_KEY_DOWN;
                event.key.scancode = SDL_SCANCODE_ESCAPE;
                manager.HandleEvent(event);
            }
            if (name == "result" || name == "result_detail")
            {
                sakura::game::GameResult result;
                result.chartId = m_chart.id; result.chartTitle = m_chart.title;
                result.difficulty = m_chart.difficulties[0].name;
                result.difficultyLevel = m_chart.difficulties[0].level;
                result.score = 982430; result.accuracy = 98.42f; result.grade = sakura::game::Grade::S;
                result.perfectCount = 187; result.greatCount = 10; result.goodCount = 2; result.missCount = 1;
                result.maxCombo = 124; result.playTimeSeconds = 75.0; result.assisted = true;
                for (int i = 0; i < 150; ++i) {
                    const int err = (i * 17 % 67) - 27;
                    result.hitErrors.push_back(err);
                    const auto jr = (i == 92) ? sakura::game::JudgeResult::Miss : sakura::game::JudgeResult::Perfect;
                    const int cb = (i < 92) ? (i + 1) : (i == 92 ? 0 : (i - 92));
                    result.samples.push_back({ i * 500, err, jr, (i % 4 != 3), i % 5, (i % 7 == 0), cb, true });
                }
                scene = std::make_unique<SceneResult>(manager, result, m_chart);
            }
            if(name.starts_with("verify_")){
                sakura::game::PlayOptions options;
                if(m_fixture.id.empty()){Fixture();m_initialPlays=sakura::data::Database::GetInstance().GetTotalPlayCount();}
                if(name=="verify_replay"){options.mode=sakura::game::PlayMode::Replay;options.replayFile=m_liveResult.replayFile;}
                if(name=="verify_practice"){options.mode=sakura::game::PlayMode::Practice;options.startMs=900;options.endMs=2050;options.rate=0.75f;}
                if(name=="verify_album"){options.mode=sakura::game::PlayMode::AutoPlay;options.rate=2;}
                auto chart=name=="verify_album"?m_chart:m_fixture;
                if(name=="verify_missing_audio")chart.musicFile="missing.wav";
                scene=std::make_unique<SceneGame>(manager,chart,0,options);
                m_resultWait=0;m_eventCursor=0;
            }
            if (scene) manager.SwitchScene(std::move(scene), TransitionType::None);
            m_started = true;
            m_time = 0; m_action=false; m_semantic=true;
            m_frameTimes.clear();
            m_cpuTimes.clear();
        }
        m_time += dt;
        if (m_time > 0.5f) {m_frameTimes.push_back(dt * 1000.0f);m_cpuTimes.push_back(GetCpuFrameMs());}
        const auto& name=m_scenes[m_stage];
        if(!m_action && m_time>0.3f && !manager.IsTransitioning()){
            m_action=true;
            if(name.starts_with("settings_")){
                int tabs=name=="settings_audio"?1:name=="settings_controls"?2:name=="settings_display"?3:name=="settings_visual"?4:5;
                for(int i=0;i<tabs;++i)Key(SDL_SCANCODE_TAB);
            }
            if(name=="select_practice")Click(0.73f,0.615f);
            if(name=="stats")Click(0.66f,0.955f);
            if(name=="editor_properties")Click(0.585f,0.852f);
            if(name=="editor_preview")Key(SDL_SCANCODE_F5);
            if(name=="result_detail")Key(SDL_SCANCODE_TAB);
            if(name=="game_bga_f3"){SDL_Event f3{};f3.type=SDL_EVENT_KEY_DOWN;f3.key.scancode=SDL_SCANCODE_F3;SDL_PushEvent(&f3);}
            if(name=="editor_return" || name=="first_run_skip")Key(SDL_SCANCODE_ESCAPE);
            if(name=="create_complete"){
                const std::array<std::string,9> fields={"新建验证","Sakura QA","123","25","普通",
                    sakura::utils::PathToUtf8(std::filesystem::absolute(
                        sakura::utils::Utf8ToPath(m_chart.folderPath)/sakura::utils::Utf8ToPath(m_chart.musicFile))),"","",
                    sakura::utils::PathToGenericUtf8(
                        sakura::utils::Utf8ToPath(sakura::core::Paths::User("charts"))/sakura::utils::Utf8ToPath("新建验证"))};
                for(size_t i=0;i<fields.size();++i){Key(SDL_SCANCODE_A,SDL_KMOD_CTRL);Type(fields[i]);if(i+1<fields.size())Key(SDL_SCANCODE_TAB);}
                Key(SDL_SCANCODE_RETURN);
            }
        }
        if(name.starts_with("verify_")) {
            using namespace sakura::game;using namespace sakura::scene;
            if(auto* game=dynamic_cast<SceneGame*>(manager.GetCurrentScene());game && !manager.IsTransitioning()){
                if(name=="verify_live"){
                    if(!m_retried && m_time>0.6f){Key(SDL_SCANCODE_R);m_retried=true;return;}
                    if(game->State().IsPlaying()){
                        const int now=game->State().GetCurrentTime();
                        if(!m_resized && now>=1700){SDL_SetWindowSize(GetWindow().GetSDLWindow(),1280,800);m_resized=true;}
                        if(!m_paused&&now>=1600){Key(SDL_SCANCODE_ESCAPE);m_paused=true;return;}
                        if(m_resuming&&!m_reheld){Input({now,InputKind::LaneDown,1});Input({now,InputKind::MouseDown,0,0.35f,0.5f});m_reheld=true;}
                        while(m_eventCursor<m_events.size()&&m_events[m_eventCursor].time<=now)Input(m_events[m_eventCursor++]);
                    }
                }
            }
            if(name=="verify_live"&&dynamic_cast<ScenePause*>(manager.GetCurrentScene())){
                m_pauseWait+=dt;if(m_pauseWait>0.5f&&!manager.IsTransitioning()){Key(SDL_SCANCODE_ESCAPE);m_resuming=true;}
            }
            if(auto* result=dynamic_cast<SceneResult*>(manager.GetCurrentScene());result&&!manager.IsTransitioning()){
                m_resultWait+=dt;
                if(m_resultWait>1.6f){
                    const auto& r=result->Result();
                    if(name=="verify_live"){m_liveResult=r;m_semantic=r.isFullCombo&&r.missCount==0&&r.score>=900000&&r.totalJudgments==9&&r.synergyCount>=1&&r.thumbHitCount>=1&&!r.replayFile.empty()&&m_reheld;}
                    if(name=="verify_replay")m_semantic=r.score==m_liveResult.score&&r.hitErrors==m_liveResult.hitErrors&&r.assisted;
                    if(name=="verify_practice")m_semantic=r.totalJudgments==2&&r.assisted; // only complete hold in this range
                    if(name=="verify_album")m_semantic=r.score==1000000&&r.missCount==0&&r.assisted;
                    m_semantic &= sakura::data::Database::GetInstance().GetTotalPlayCount()==m_initialPlays+1;
                    m_capture=true;
                }
            }
            if(name=="verify_missing_audio" && m_time>2.0f){m_semantic=dynamic_cast<SceneSelect*>(manager.GetCurrentScene())!=nullptr;m_capture=true;}
            if(m_time>160){m_semantic=false;m_capture=true;}
        } else {
            const float duration = name=="game" ? 9.6f : name=="game_bga_f3" ? 4.6f : name=="first_run"?6.5f:name=="result"?1.8f:1.3f;
            if(m_time>duration&&!manager.IsTransitioning())m_capture=true;
        }
    }

    void OnFrameBegin() override
    {
        if (!m_verify4k || !GetRenderer().IsValid())
            return;
        SDL_Renderer* sdlRenderer = GetRenderer().GetSDLRenderer();
        if (!m_target4kChecked)
        {
            m_target4kChecked = true;
            const Sint64 maxTexSize = SDL_GetNumberProperty(
                SDL_GetRendererProperties(sdlRenderer),
                SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER,
                0);
            if (maxTexSize >= 3840)
            {
                m_target4k = SDL_CreateTexture(
                    sdlRenderer,
                    SDL_PIXELFORMAT_RGBA8888,
                    SDL_TEXTUREACCESS_TARGET,
                    3840,
                    2160);
                if (m_target4k != nullptr)
                {
                    SDL_SetTextureBlendMode(m_target4k, SDL_BLENDMODE_NONE);
                    SDL_SetTextureScaleMode(m_target4k, SDL_SCALEMODE_LINEAR);
                }
                else
                {
                    LOG_ERROR("[Verify4K] Failed to create 3840x2160 render target: {}", SDL_GetError());
                }
            }
            else
            {
                LOG_ERROR("[Verify4K] Renderer max texture size {} < 3840", maxTexSize);
            }
        }
        if (m_target4k != nullptr)
        {
            if (!SDL_SetRenderTarget(sdlRenderer, m_target4k))
            {
                LOG_ERROR("[Verify4K] SDL_SetRenderTarget(m_target4k) failed: {}", SDL_GetError());
                succeeded = false;
                RequestQuit();
                return;
            }
            sakura::effects::ShaderManager::GetInstance().OnResize(3840, 2160);
        }
    }

    void OnFrameEnd() override
    {
        if (!m_verify4k || !m_target4k || !GetRenderer().IsValid())
            return;
        SDL_Renderer* sdlRenderer = GetRenderer().GetSDLRenderer();
        SDL_SetRenderTarget(sdlRenderer, nullptr);
        SDL_SetRenderViewport(sdlRenderer, nullptr);
        SDL_SetRenderClipRect(sdlRenderer, nullptr);
        SDL_RenderTexture(sdlRenderer, m_target4k, nullptr, nullptr);
    }

    void OnRender() override
    {
        if (!m_capture) return;
        m_capture = false;
        SDL_Renderer* sdlRenderer = GetRenderer().GetSDLRenderer();
        SDL_SetRenderViewport(sdlRenderer, nullptr);
        auto* surface = SDL_RenderReadPixels(sdlRenderer, nullptr);
        bool nonBlack = false;
        if (surface != nullptr && surface->w > 0 && surface->h > 0)
        {
            for (int gy = 0; gy < 8 && !nonBlack; ++gy)
            {
                const int py = std::clamp((gy * 2 + 1) * surface->h / 16, 0, surface->h - 1);
                for (int gx = 0; gx < 8; ++gx)
                {
                    const int px = std::clamp((gx * 2 + 1) * surface->w / 16, 0, surface->w - 1);
                    Uint8 r = 0, g = 0, b = 0, a = 0;
                    if (SDL_ReadSurfacePixel(surface, px, py, &r, &g, &b, &a) &&
                        (static_cast<int>(r) + static_cast<int>(g) + static_cast<int>(b) > 20))
                    {
                        nonBlack = true;
                        break;
                    }
                }
            }
        }
        bool sizeValid = (surface != nullptr);
        if (m_verify4k)
        {
            sizeValid = (surface != nullptr && surface->w == 3840 && surface->h == 2160);
            if (!sizeValid || !nonBlack)
            {
                LOG_ERROR("[Verify4K] Frame assertion failed on scene '{}': surface={}x{}, nonBlack={}",
                          m_scenes[m_stage],
                          surface ? surface->w : 0,
                          surface ? surface->h : 0,
                          nonBlack);
            }
        }
        const auto file = m_directory / (m_scenes[m_stage] + ".png");
        const bool saved = sizeValid && nonBlack && IMG_SavePNG(surface, sakura::utils::PathToUtf8(file).c_str());
        if (surface) SDL_DestroySurface(surface);
        const auto& name=m_scenes[m_stage];
        auto* current=GetSceneManager().GetCurrentScene();
        using namespace sakura::scene;
        if(name=="first_run")m_semantic=dynamic_cast<SceneTutorial*>(current)!=nullptr;
        if(name=="first_run_skip")m_semantic=dynamic_cast<SceneMenu*>(current)&&sakura::core::Config::GetInstance().Get<bool>("tutorial.prompt_shown",false);
        if(name=="menu")m_semantic=dynamic_cast<SceneMenu*>(current)!=nullptr;
        if(name.starts_with("select")) {const auto* select=dynamic_cast<SceneSelect*>(current);m_semantic=select && (name!="select_practice" || select->CurrentMode()==sakura::game::PlayMode::Practice);}
        if(name=="market")m_semantic=dynamic_cast<SceneMarket*>(current)!=nullptr;
        if(name=="course")m_semantic=dynamic_cast<SceneCourse*>(current)!=nullptr;
        if(name=="arena")m_semantic=dynamic_cast<SceneArena*>(current)!=nullptr;
        if(name=="stats"){
            auto* statsScene=dynamic_cast<SceneStats*>(current);
            const std::filesystem::path cardPath = sakura::utils::Utf8ToPath(sakura::core::Paths::User("exports/sakura_b30_card.png"));
            std::error_code statsEc;
            bool cardValid = std::filesystem::exists(cardPath, statsEc) && std::filesystem::file_size(cardPath, statsEc) > 4096;
            if (cardValid)
            {
                SDL_Surface* cardSurf = IMG_Load(sakura::utils::PathToUtf8(cardPath).c_str());
                const Sint64 maxTexSize = SDL_GetNumberProperty(
                    SDL_GetRendererProperties(GetRenderer().GetSDLRenderer()),
                    SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER,
                    0);
                cardValid = (cardSurf != nullptr && cardSurf->w >= 1920 && cardSurf->h >= 1080);
                if (cardValid && maxTexSize >= 3840)
                    cardValid = (cardSurf->w == 3840 && cardSurf->h == 2160);
                if (cardSurf != nullptr)
                    SDL_DestroySurface(cardSurf);
            }
            m_semantic = (statsScene != nullptr) && cardValid;
        }
        if(name.starts_with("settings")){const auto* settings=dynamic_cast<SceneSettings*>(current);int page=name=="settings"?0:name=="settings_audio"?1:name=="settings_controls"?2:name=="settings_display"?3:name=="settings_visual"?4:5;m_semantic=settings&&settings->CurrentPage()==page;}
        if(name=="game"){const auto* game=dynamic_cast<SceneGame*>(current);m_semantic=game&&game->State().IsPlaying()&&game->Session().Score().GetJudgedCount()>0;}
        if(name=="game_bga_f3"){const auto* game=dynamic_cast<SceneGame*>(current);m_semantic=game&&game->State().IsPlaying()&&IsDiagnosticsOverlayVisible();SetDiagnosticsOverlayVisible(false);}
        if(name=="pause")m_semantic=dynamic_cast<ScenePause*>(current)!=nullptr;
        if(name=="editor_properties"){const auto* editor=dynamic_cast<SceneEditor*>(current);m_semantic=editor&&editor->PropertyDialogOpen();}
        if(name=="editor_preview"){const auto* game=dynamic_cast<SceneGame*>(current);m_semantic=game&&game->State().GetOptions().returnToEditor;}
        if(name=="editor_return")m_semantic=dynamic_cast<SceneEditor*>(current)!=nullptr;
        if(name=="create_complete"){
            sakura::game::ChartLoader loader;
            const auto charts=loader.ScanCharts(sakura::utils::PathToGenericUtf8(
                sakura::utils::Utf8ToPath(sakura::core::Paths::User("charts"))));
            m_semantic=dynamic_cast<SceneEditor*>(current)&&std::any_of(charts.begin(),charts.end(),[](const auto& chart){
                return chart.title=="新建验证" && chart.id=="新建验证" && chart.bpm==123 && chart.offset==25 &&
                    chart.coverFile.empty() && chart.backgroundFile.empty() &&
                    std::filesystem::exists(sakura::utils::Utf8ToPath(chart.folderPath)/sakura::utils::Utf8ToPath(chart.musicFile));
            });
        }
        if(name=="result")m_semantic=dynamic_cast<SceneResult*>(current)!=nullptr;
        succeeded &= saved && m_semantic;
        std::sort(m_frameTimes.begin(), m_frameTimes.end());
        std::sort(m_cpuTimes.begin(),m_cpuTimes.end());
        const double cpu95=m_cpuTimes.empty()?0:m_cpuTimes[static_cast<size_t>((m_cpuTimes.size()-1)*0.95)];
        const float p95 = m_frameTimes.empty() ? 0 : m_frameTimes[static_cast<size_t>((m_frameTimes.size() - 1) * 0.95)];
        m_manifest.push_back({{"scene", m_scenes[m_stage]}, {"saved", saved}, {"verified",m_semantic}, {"frame_ms_p95", p95},
            {"width", GetRenderer().GetScreenWidth()}, {"height", GetRenderer().GetScreenHeight()}, {"cpu_submission_ms_p95",cpu95},
            {"renderer", SDL_GetRendererName(GetRenderer().GetSDLRenderer())}});
        if (++m_stage >= m_scenes.size())
        {
            succeeded &= sakura::utils::AtomicWrite(m_directory / "manifest.json", m_manifest.dump(2));
            RequestQuit();
        }
        else m_started = false;
    }
};
}

#include "utils/archive.h"
#include "net/api_client.h"
#include "core/updater.h"
#include "game/replay.h"

namespace
{
bool RunVerifyOnline(const std::string& baseUrl)
{
    using namespace sakura::game;
    namespace fs = std::filesystem;

    std::error_code tmpEc;
    const fs::path e2eDir = fs::temp_directory_path(tmpEc) / "sakura_e2e_v110";
    fs::remove_all(e2eDir, tmpEc);
    fs::create_directories(e2eDir, tmpEc);
    sakura::core::Config::GetInstance().Load(sakura::utils::PathToUtf8(e2eDir / "settings.json"));
    sakura::net::APIClient api(nullptr, sakura::utils::PathToUtf8(e2eDir / "queue.json"));
    api.LoadFromConfig();
    api.SetServerUrl(baseUrl);

    if (!api.CheckHealth()) return false;

    const auto upd = sakura::core::Updater::GetInstance().CheckNow("v0.9.1-beta", nullptr, baseUrl + "/api/v1/version");
    if (!upd.ok || !upd.hasUpdate || upd.installerExeUrl.empty() || upd.portableZipUrl.empty() || upd.sha256SumsUrl.empty())
        return false;

    const auto guest = api.LoginGuest("SakuraGuest");
    if (!guest.ok) return false;

    const std::string uname = "E2E_" + std::to_string(SDL_GetTicksNS() % 100000000ULL);
    const auto reg = api.Register(uname, "SakuraPass123!");
    if (!reg.ok) return false;
    const auto login = api.Login(uname, "SakuraPass123!");
    if (!login.ok || !api.IsAuthenticated()) return false;
    const auto me = api.RefreshProfile();
    if (!me.ok || me.user.username != uname) return false;

    // Construct deterministic Chart v3 fixture and drive PlaySession with real human inputs
    ChartData chart;
    chart.version = 3;
    chart.timingPoints = { { 0, 120.0f, 4, 4 } };
    KeyboardNote k0; k0.time = 500;  k0.lane = 0; k0.type = NoteType::Tap;
    KeyboardNote k1; k1.time = 1000; k1.lane = 1; k1.type = NoteType::Hold; k1.duration = 1000;
    KeyboardNote k2; k2.time = 2100; k2.lane = 2; k2.type = NoteType::Tap;
    KeyboardNote k3; k3.time = 2450; k3.lane = 4; k3.type = NoteType::Tap; k3.linkId = 1;
    chart.keyboardNotes = { k0, k1, k2, k3 };

    MouseNote m0; m0.time = 800;  m0.x = 0.5f;  m0.y = 0.5f; m0.type = NoteType::Circle;
    MouseNote m1; m1.time = 1400; m1.x = 0.35f; m1.y = 0.5f; m1.type = NoteType::Slider;
    m1.sliderDuration = 800; m1.sliderPath = { { 0.65f, 0.5f } };
    MouseNote m2; m2.time = 2450; m2.x = 0.5f;  m2.y = 0.5f; m2.type = NoteType::Circle;
    m2.linkId = 1; m2.requireLane = 4;
    chart.mouseNotes = { m0, m1, m2 };

    const std::string chartHash = Replay::Hash(chart, 0);
    const std::vector<SessionInput> script = {
        { 500, InputKind::LaneDown, 0 }, { 540, InputKind::LaneUp, 0 },
        { 800, InputKind::MouseDown, 0, 0.5f, 0.5f }, { 840, InputKind::MouseUp },
        { 1000, InputKind::LaneDown, 1 }, { 1400, InputKind::MouseDown, 0, 0.35f, 0.5f },
        { 2005, InputKind::Tick }, { 2010, InputKind::LaneUp, 1 },
        { 2100, InputKind::LaneDown, 2 }, { 2150, InputKind::LaneUp, 2 },
        { 2185, InputKind::Pointer, 0, 0.65f, 0.5f }, { 2205, InputKind::Tick },
        { 2260, InputKind::MouseUp }, { 2450, InputKind::LaneDown, 4 },
        { 2452, InputKind::MouseDown, 0, 0.5f, 0.5f }, { 2490, InputKind::MouseUp },
        { 2495, InputKind::LaneUp, 4 }
    };

    ChartData liveChart = chart;
    PlaySession liveSession;
    liveSession.Initialize(liveChart, false, 0, 0);
    for (const auto& ev : script) liveSession.Submit(ev);
    liveSession.Finish();

    GameResult liveResult = liveSession.Score().GetResult("sakura_breath", "Sakura Breath", "Expert", 2, 10.5f, 3.0);
    liveResult.chartHash      = chartHash;
    liveResult.totalJudgments = liveSession.Score().GetJudgedCount();
    liveResult.assisted       = false;

    const fs::path replayOut = sakura::utils::Utf8ToPath(sakura::core::Paths::User("replays")) / "e2e_live.skr";
    std::error_code ec;
    fs::create_directories(replayOut.parent_path(), ec);
    Replay recorded;
    recorded.chartId   = "sakura_breath";
    recorded.chartHash = chartHash;
    recorded.difficulty = 2;
    recorded.rate      = 1.0f;
    recorded.startMs   = 0;
    recorded.inputs    = liveSession.Recording();
    if (!recorded.Save(sakura::utils::PathToUtf8(replayOut))) return false;
    liveResult.replayFile = sakura::utils::PathToUtf8(replayOut);

    // Assisted score must be rejected by server
    GameResult assistedResult = liveResult;
    assistedResult.assisted = true;
    // Direct server check via unassisted vs tampered
    GameResult tampered = liveResult;
    tampered.score = 1200000;
    if (api.SubmitScore(tampered).ok) return false;

    // Valid unassisted score + .skr upload
    const auto submitted = api.SubmitScore(liveResult);
    if (!submitted.ok || submitted.rank != 1 || submitted.pp <= 0.0 || submitted.scoreId.empty())
        return false;
    const auto profAfterScore = api.RefreshProfile();
    if (!profAfterScore.ok || profAfterScore.user.sakuraRating <= 0.0)
        return false;

    // Fetch leaderboard and verify #1 entry & myRank
    const auto lb = api.FetchLeaderboard("sakura_breath", "Expert", 10);
    if (!lb.ok || !lb.myRank.has_value() || *lb.myRank != 1 || lb.entries.empty())
        return false;
    if (lb.entries[0].username != uname || lb.entries[0].score != liveResult.score || !lb.entries[0].hasReplay)
        return false;

    // Download replay and verify deterministic frame-accurate playback parity
    const fs::path dlPath = sakura::utils::Utf8ToPath(sakura::core::Paths::User("replays")) / "e2e_downloaded.skr";
    if (!api.DownloadReplay(submitted.scoreId, sakura::utils::PathToUtf8(dlPath)))
        return false;
    const auto dlReplay = Replay::Load(sakura::utils::PathToUtf8(dlPath));
    if (!dlReplay || dlReplay->chartHash != chartHash)
        return false;

    ChartData replayChart = chart;
    PlaySession replaySession;
    replaySession.Initialize(replayChart, false, 0, 0);
    for (const auto& ev : dlReplay->inputs) replaySession.Submit(ev);
    replaySession.Finish();

    if (replaySession.Score().GetScore() != liveResult.score ||
        replaySession.Score().GetMaxCombo() != liveResult.maxCombo ||
        replaySession.Score().GetHitErrors() != liveResult.hitErrors)
    {
        return false;
    }

    // v1.2.0 E2E: Export & publish .sakura -> Market search & rate -> Fresh user install -> Play & rank -> Cloud Sync restore
    const std::string mktSlug = "e2e_bloom_" + std::to_string(SDL_GetTicksNS() % 100000000ULL);
    const fs::path srcPkgDir  = e2eDir / "workshop_chart";
    const fs::path pkgArchive = e2eDir / (mktSlug + ".sakura");
    fs::remove_all(srcPkgDir, ec);
    fs::create_directories(srcPkgDir, ec);

    const nlohmann::json pkgInfo = {
        { "version", 3 },
        { "id", mktSlug },
        { "title", "E2E Blossom " + mktSlug },
        { "artist", "Sakura Atelier" },
        { "charter", uname },
        { "music_file", "music.wav" },
        { "bpm", 120.0 },
        { "tags", { "e2e", "synergy" } },
        { "difficulties", nlohmann::json::array({
            { { "name", "Expert" }, { "level", 10.8 }, { "chart_file", "expert.json" } }
        }) }
    };
    const nlohmann::json pkgDiff = {
        { "version", 3 },
        { "timing_points", nlohmann::json::array({ { { "time", 0 }, { "bpm", 120.0 } } }) },
        { "keyboard_notes", nlohmann::json::array({
            { { "time", 500 }, { "lane", 0 }, { "type", "tap" } },
            { { "time", 1000 }, { "lane", 1 }, { "type", "hold" }, { "duration", 1000 } },
            { { "time", 2100 }, { "lane", 2 }, { "type", "tap" } },
            { { "time", 2450 }, { "lane", 4 }, { "type", "tap" }, { "link_id", 1 } }
        }) },
        { "mouse_notes", nlohmann::json::array({
            { { "time", 800 }, { "x", 0.5 }, { "y", 0.5 }, { "type", "circle" } },
            { { "time", 1400 }, { "x", 0.35 }, { "y", 0.5 }, { "type", "slider" }, { "slider_duration", 800 }, { "slider_path", nlohmann::json::array({ nlohmann::json::array({ 0.65, 0.5 }) }) } },
            { { "time", 2450 }, { "x", 0.5 }, { "y", 0.5 }, { "type", "circle" }, { "link_id", 1 }, { "require_lane", 4 } }
        }) }
    };
    if (!sakura::utils::AtomicWrite(srcPkgDir / "info.json", pkgInfo.dump(2))) return false;
    if (!sakura::utils::AtomicWrite(srcPkgDir / "expert.json", pkgDiff.dump(2))) return false;
    {
        constexpr int samples = 44100;
        std::ofstream wav(srcPkgDir / "music.wav", std::ios::binary);
        auto u16 = [&](uint16_t v) { wav.put(static_cast<char>(v & 0xFF)); wav.put(static_cast<char>((v >> 8) & 0xFF)); };
        auto u32 = [&](uint32_t v) { u16(static_cast<uint16_t>(v & 0xFFFF)); u16(static_cast<uint16_t>((v >> 16) & 0xFFFF)); };
        wav.write("RIFF", 4); u32(36 + samples * 2); wav.write("WAVEfmt ", 8);
        u32(16); u16(1); u16(1); u32(44100); u32(88200); u16(2); u16(16);
        wav.write("data", 4); u32(samples * 2);
        for (int i = 0; i < samples; ++i) u16(0);
    }
    if (!sakura::utils::CreateZipArchive(srcPkgDir, pkgArchive)) return false;

    auto failStep = [](const char* step, const std::string& detail = {}) {
        std::ofstream f(sakura::utils::Utf8ToPath(sakura::core::Paths::User("verify-online-fail.txt")), std::ios::app);
        f << "[verify-online] FAIL at " << step << ": " << detail << "\n";
        return false;
    };

    const auto pubRes = api.PublishChartPackage(sakura::utils::PathToUtf8(pkgArchive), "Automated v1.2.0 E2E package");
    if (!pubRes.ok || pubRes.chart.id.empty()) return failStep("PublishChartPackage", pubRes.error);

    sakura::net::MarketQuery mq;
    mq.q        = mktSlug;
    mq.minLevel = 9.0f;
    mq.maxLevel = 15.0f;
    const auto mktList = api.FetchMarketCharts(mq);
    if (!mktList.ok || mktList.charts.empty() || mktList.charts[0].id != pubRes.chart.id)
        return failStep("FetchMarketCharts", mktList.error);

    const auto rateRes = api.RateMarketChart(pubRes.chart.id, 5, "E2E verified 5 stars");
    if (!rateRes.ok || rateRes.myRating != 5) return failStep("RateMarketChart", rateRes.error);

    const fs::path freshChartsDir = e2eDir / "fresh_user_charts";
    fs::remove_all(freshChartsDir, ec);
    float lastProgress = 0.0f;
    const auto dlRes = api.DownloadAndInstallChart(mktList.charts[0], sakura::utils::PathToUtf8(freshChartsDir),
        [&](float p) { lastProgress = std::max(lastProgress, p); });
    if (!dlRes.ok || lastProgress < 0.99f)
        return failStep("DownloadAndInstallChart", dlRes.error + " prog=" + std::to_string(lastProgress));
    if (sakura::net::APIClient::GetInstalledMarketState(mktList.charts[0], sakura::utils::PathToUtf8(freshChartsDir)) != sakura::net::MarketInstallState::Installed)
        return failStep("GetInstalledMarketState");

    ChartLoader mktLoader;
    const auto installedCharts = mktLoader.ScanCharts(sakura::utils::PathToUtf8(freshChartsDir));
    if (installedCharts.size() != 1 || installedCharts[0].id != mktSlug)
        return failStep("ScanCharts", "count=" + std::to_string(installedCharts.size()));
    auto loadedDiff = mktLoader.LoadChartData(installedCharts[0].folderPath + "/" + installedCharts[0].difficulties[0].chartFile);
    if (!loadedDiff) return failStep("LoadChartData");

    PlaySession mktSession;
    mktSession.Initialize(*loadedDiff, false, 0, 0);
    for (const auto& ev : script) mktSession.Submit(ev);
    mktSession.Finish();

    GameResult mktResult = mktSession.Score().GetResult(mktSlug, installedCharts[0].title, "Expert", 0, 10.8f, 3.0);
    mktResult.chartHash      = Replay::Hash(*loadedDiff, 0);
    mktResult.totalJudgments = mktSession.Score().GetJudgedCount();
    mktResult.assisted       = false;
    const auto mktSub = api.SubmitScore(mktResult);
    if (!mktSub.ok || mktSub.rank != 1) return failStep("SubmitMarketScore", mktSub.error);

    // Multi-device Cloud Sync push on Device A -> pull restore on clean Device B
    auto& db  = sakura::data::Database::GetInstance();
    auto& cfg = sakura::core::Config::GetInstance();
    db.Shutdown();
    const fs::path dbA = e2eDir / "device_a.db";
    const fs::path dbB = e2eDir / "device_b.db";
    fs::remove(dbA, ec); fs::remove(dbB, ec);
    if (!db.Initialize(sakura::utils::PathToUtf8(dbA))) return failStep("InitDbA");
    if (!db.SaveScore(mktResult)) return failStep("SaveScoreDbA");
    if (!db.SaveAchievement("first_fc")) return failStep("SaveAchDbA");
    cfg.Set("gameplay.note_speed", 7.6f);
    cfg.Set("audio.global_offset_ms", -15);
    cfg.Set("online.settings_updated_at", static_cast<long long>(std::time(nullptr)) + 10LL);
    const auto syncPush = api.SyncCloudSave();
    if (!syncPush.ok) return failStep("SyncPush", syncPush.error);

    db.Shutdown();
    if (!db.Initialize(sakura::utils::PathToUtf8(dbB))) return failStep("InitDbB");
    cfg.Set("gameplay.note_speed", 5.0f);
    cfg.Set("audio.global_offset_ms", 0);
    cfg.Set("online.settings_updated_at", 0LL);
    const auto syncPull = api.SyncCloudSave();
    if (!syncPull.ok || syncPull.scoresPulled < 1 || syncPull.achievementsPulled < 1)
        return failStep("SyncPull", syncPull.error + " sp=" + std::to_string(syncPull.scoresPulled) + " ap=" + std::to_string(syncPull.achievementsPulled));
    const auto restoredBest = db.GetBestScore(mktSlug, "Expert", mktResult.chartHash);
    if (!restoredBest || restoredBest->score != mktResult.score || !db.IsAchievementUnlocked("first_fc"))
        return failStep("VerifyRestoredDbB");
    if (std::abs(cfg.Get<float>("gameplay.note_speed", 5.0f) - 7.6f) > 0.05f ||
        cfg.Get<int>("audio.global_offset_ms", 0) != -15)
    {
        return failStep("VerifyRestoredSettings");
    }
    db.Shutdown();

    // v1.4.0 E2E: Daily Challenge parity + daily leaderboard rank + Course Dan badge & Collections sync
    const auto dailyInfo    = api.FetchDailyChallenge("2026-11-26", 10);
    const auto offlineDaily = ComputeOfflineDailyChallenge("2026-11-26");
    if (!dailyInfo.ok || dailyInfo.offlineFallback || dailyInfo.spec.chartId != offlineDaily.chartId)
        return failStep("FetchDailyChallenge", dailyInfo.error + " chart=" + dailyInfo.spec.chartId);

    GameResult validDailyGameResult;
    validDailyGameResult.chartId         = dailyInfo.spec.chartId;
    validDailyGameResult.chartTitle      = dailyInfo.spec.chartTitle.empty() ? dailyInfo.spec.chartId : dailyInfo.spec.chartTitle;
    validDailyGameResult.chartHash       = "e2e_daily_hash";
    validDailyGameResult.difficulty      = dailyInfo.spec.difficultyName;
    validDailyGameResult.difficultyLevel = dailyInfo.spec.difficultyLevel;
    validDailyGameResult.score           = 988000;
    validDailyGameResult.accuracy        = 99.2f;
    validDailyGameResult.maxCombo        = 100;
    validDailyGameResult.grade           = Grade::S;
    validDailyGameResult.perfectCount    = 99;
    validDailyGameResult.greatCount      = 1;
    validDailyGameResult.goodCount       = 0;
    validDailyGameResult.badCount        = 0;
    validDailyGameResult.missCount       = 0;
    validDailyGameResult.totalJudgments  = 100;
    validDailyGameResult.isFullCombo     = true;
    validDailyGameResult.isAllPerfect    = false;
    validDailyGameResult.assisted        = false;
    validDailyGameResult.playbackRate    = 1.0f;
    const auto dailySub = api.SubmitDailyScore("2026-11-26", validDailyGameResult);
    if (!dailySub.ok || dailySub.rank != 1)
        return failStep("SubmitDailyScore", dailySub.error + " rank=" + std::to_string(dailySub.rank));

    const fs::path dbV140 = e2eDir / "device_v140.db";
    fs::remove(dbV140, ec);
    if (!db.Initialize(sakura::utils::PathToUtf8(dbV140))) return failStep("InitDbV140");
    const CourseRecord kaidenRec{ "dan_kaiden", "皆传", 10, 3920000, 99.1f, 84.0f, true, 1795600000LL };
    if (!db.SaveCourseRecord(kaidenRec)) return failStep("SaveCourseRecordV140");

    std::vector<SongCollection> e2eCols = CollectionManager::LoadFromConfig();
    const SongCollection e2eCol = CollectionManager::CreateCollection(e2eCols, "E2E_Col", 1795600000LL);
    CollectionManager::ToggleChartInCollection(e2eCols, e2eCol.id, "sakura_breath", 1795600001LL);
    CollectionManager::SaveToConfig(e2eCols);

    const auto syncV140 = api.SyncCloudSave();
    if (!syncV140.ok) return failStep("SyncCloudSaveV140", syncV140.error);
    const auto profV140 = api.RefreshProfile();
    if (!profV140.ok || profV140.user.danBadge != "皆传" || profV140.user.sakuraRating <= 0.0)
        return failStep("RefreshProfileDanBadge", profV140.error + " badge=" + profV140.user.danBadge + " rating=" + std::to_string(profV140.user.sakuraRating));
    db.Shutdown();

    // v1.6.0 E2E: GhostRunner deterministic parity + 2-player Arena room match
    GhostRunner ghost;
    if (!ghost.InitializeFromFile(chart, sakura::utils::PathToUtf8(dlPath), "OnlineRival"))
        return failStep("GhostInitializeFromFile");
    GhostSnapshot ghostSnap;
    for (int t = 0; t <= 2600; t += 20)
        ghostSnap = ghost.AdvanceTo(t, liveResult.score);
    if (!ghostSnap.active || ghostSnap.ghostScore != liveResult.score || ghostSnap.deltaScore != 0)
        return failStep("GhostAdvanceTo", "ghost=" + std::to_string(ghostSnap.ghostScore) + " live=" + std::to_string(liveResult.score));

    sakura::net::APIClient apiB(nullptr, sakura::utils::PathToUtf8(e2eDir / "queue_rival.json"));
    apiB.SetServerUrl(baseUrl);
    const std::string rivalName = uname + "_Rival";
    const auto regB = apiB.Register(rivalName, "SakuraPass123!");
    if (!regB.ok) return failStep("ArenaRegisterRival", regB.error);
    const auto loginB = apiB.Login(rivalName, "SakuraPass123!");
    if (!loginB.ok || !apiB.IsAuthenticated()) return failStep("ArenaLoginRival", loginB.error);

    const auto createdRoom = api.CreateArenaRoom("E2E Arena Room", "sakura_awakening", "樱光初醒", "Hard", 7.0f, chartHash);
    if (!createdRoom.ok || createdRoom.room.code.empty())
        return failStep("CreateArenaRoom", createdRoom.error);
    const std::string roomCode = createdRoom.room.code;

    const auto listedRooms = apiB.ListArenaRooms();
    const bool foundRoom = listedRooms.ok && std::any_of(
        listedRooms.rooms.begin(), listedRooms.rooms.end(),
        [&](const sakura::net::ArenaRoomState& r) { return r.code == roomCode; });
    if (!foundRoom)
        return failStep("ListArenaRooms", listedRooms.error);

    const auto joinedRoom = apiB.JoinArenaRoom(roomCode);
    if (!joinedRoom.ok || joinedRoom.room.players.size() < 2)
        return failStep("JoinArenaRoom", joinedRoom.error);

    const auto unreadyRes = apiB.SetArenaReady(roomCode, false, false);
    if (!unreadyRes.ok)
        return failStep("SetArenaReadyFalse", unreadyRes.error);
    const auto readyRes = apiB.SetArenaReady(roomCode, true, false);
    if (!readyRes.ok)
        return failStep("SetArenaReadyTrue", readyRes.error);

    const auto startRes = api.SetArenaReady(roomCode, true, true);
    if (!startRes.ok || startRes.room.status != "playing")
        return failStep("StartArenaMatch", startRes.error + " status=" + startRes.room.status);

    const auto progHost = api.ReportArenaProgress(roomCode, 992500, 99.4f, 186, 186, "SS", true);
    if (!progHost.ok)
        return failStep("ReportArenaProgressHost", progHost.error);
    const auto progRival = apiB.ReportArenaProgress(roomCode, 964000, 97.8f, 142, 150, "S", true);
    if (!progRival.ok)
        return failStep("ReportArenaProgressRival", progRival.error);

    const auto arenaFinal = api.FetchArenaRoomState(roomCode);
    if (!arenaFinal.ok || arenaFinal.room.status != "finished" || arenaFinal.room.players.size() != 2)
        return failStep("FetchArenaRoomState", arenaFinal.error + " status=" + arenaFinal.room.status);

    int hostPlacement  = 0;
    int rivalPlacement = 0;
    for (const auto& p : arenaFinal.room.players)
    {
        if (p.username == uname && p.finished && p.score == 992500)
            hostPlacement = p.placement;
        if (p.username == rivalName && p.finished && p.score == 964000)
            rivalPlacement = p.placement;
    }
    if (hostPlacement != 1 || rivalPlacement != 2)
        return failStep("VerifyArenaPlacements", "host=" + std::to_string(hostPlacement) + " rival=" + std::to_string(rivalPlacement));
    apiB.Shutdown();

    // v2.1.0 E2E: Isolated AuthStore + Guest -> SubmitScore -> UpgradeGuest -> RefreshSession -> ChangePassword -> ResetToDefaults survival -> Logout
    {
        const fs::path queueV210 = e2eDir / "queue_v210.json";
        const fs::path authV210  = e2eDir / "auth_v210.json";
        fs::remove(queueV210, ec);
        fs::remove(authV210, ec);

        sakura::net::APIClient apiV210(nullptr, sakura::utils::PathToUtf8(queueV210), sakura::utils::PathToUtf8(authV210));
        apiV210.SetServerUrl(baseUrl);

        const auto guestV210 = apiV210.LoginGuest("GuestV210");
        if (!guestV210.ok || !guestV210.user.isGuest || guestV210.user.id.empty() ||
            apiV210.GetRefreshToken().empty() ||
            apiV210.GetAuthState() != sakura::net::AuthState::AuthenticatedOnline)
        {
            return failStep("V210LoginGuest", guestV210.error);
        }
        const std::string guestUserIdV210 = guestV210.user.id;

        const auto scoreSubV210 = apiV210.SubmitScore(liveResult);
        if (!scoreSubV210.ok || scoreSubV210.pp <= 0.0 || scoreSubV210.scoreId.empty())
            return failStep("V210SubmitScore", scoreSubV210.error);

        const std::string upgradedNameV210 = "Upg_" + std::to_string(SDL_GetTicksNS() % 100000000ULL);
        const std::string initialPassV210  = "SakuraV210Pass!";
        const std::string updatedPassV210  = "SakuraV210NewPass#9";

        const auto upgResV210 = apiV210.UpgradeGuest(upgradedNameV210, initialPassV210);
        if (!upgResV210.ok || upgResV210.user.id != guestUserIdV210 || upgResV210.user.isGuest ||
            upgResV210.user.username != upgradedNameV210 || upgResV210.user.sakuraRating <= 0.0)
        {
            return failStep("V210UpgradeGuest",
                upgResV210.error + " id=" + upgResV210.user.id +
                " guest=" + std::to_string(upgResV210.user.isGuest) +
                " rating=" + std::to_string(upgResV210.user.sakuraRating));
        }

        const std::string prevRefreshV210 = apiV210.GetRefreshToken();
        const auto refResV210 = apiV210.RefreshSession();
        if (!refResV210.ok || apiV210.GetRefreshToken().empty() ||
            apiV210.GetRefreshToken() == prevRefreshV210 ||
            apiV210.GetCurrentUser().id != guestUserIdV210)
        {
            return failStep("V210RefreshSession", refResV210.error);
        }

        const std::string prePwdRefreshV210 = apiV210.GetRefreshToken();
        const auto pwdResV210 = apiV210.ChangePassword(initialPassV210, updatedPassV210);
        if (!pwdResV210.ok || apiV210.GetRefreshToken().empty() ||
            apiV210.GetRefreshToken() == prePwdRefreshV210)
        {
            return failStep("V210ChangePassword", pwdResV210.error);
        }
        apiV210.Shutdown();

        cfg.ResetToDefaults();
        cfg.SaveForce();

        sakura::net::APIClient apiV210Reloaded(nullptr, sakura::utils::PathToUtf8(queueV210), sakura::utils::PathToUtf8(authV210));
        apiV210Reloaded.LoadFromConfig();
        if (!apiV210Reloaded.IsAuthenticated() ||
            apiV210Reloaded.GetCurrentUser().id != guestUserIdV210 ||
            apiV210Reloaded.GetCurrentUser().username != upgradedNameV210 ||
            apiV210Reloaded.GetCurrentUser().isGuest)
        {
            return failStep("V210ReloadAfterConfigReset", "session did not survive Config::ResetToDefaults()");
        }

        apiV210Reloaded.SetServerUrl(baseUrl);
        const auto reloadedProfV210 = apiV210Reloaded.RefreshProfile();
        if (!reloadedProfV210.ok || reloadedProfV210.user.id != guestUserIdV210 ||
            reloadedProfV210.user.username != upgradedNameV210 || reloadedProfV210.user.isGuest ||
            reloadedProfV210.user.sakuraRating <= 0.0 ||
            apiV210Reloaded.GetAuthState() != sakura::net::AuthState::AuthenticatedOnline)
        {
            return failStep("V210RefreshProfileAfterReload", reloadedProfV210.error);
        }

        apiV210Reloaded.Logout();
        if (apiV210Reloaded.IsAuthenticated() ||
            apiV210Reloaded.GetAuthState() != sakura::net::AuthState::Unauthenticated)
        {
            return failStep("V210Logout", "expected AuthState::Unauthenticated");
        }
        apiV210Reloaded.Shutdown();
    }

    // v2.2.0 E2E: OnlineCache + ETag 304 revalidation, Arena auto marketChartId, DownloadMarketChartById & delta quick-chat
    {
        struct V220SpyTransport final : public sakura::net::IHttpTransport
        {
            std::shared_ptr<sakura::net::IHttpTransport> inner = sakura::net::CreateDefaultHttpTransport();
            std::mutex                                   spyMutex;
            int                                          lbRequests  = 0;
            int                                          lb304Count  = 0;
            std::string                                  lastIfNoneMatch;
            std::string                                  lastEtag;

            sakura::net::HttpResponse Send(const sakura::net::HttpRequest& request) override
            {
                sakura::net::HttpResponse response = inner->Send(request);
                if (request.url.find("/api/v1/leaderboards/") != std::string::npos)
                {
                    std::lock_guard<std::mutex> lk(spyMutex);
                    ++lbRequests;
                    lastIfNoneMatch.clear();
                    for (const auto& [hk, hv] : request.headers)
                    {
                        if (hk == "If-None-Match" || hk == "if-none-match")
                            lastIfNoneMatch = hv;
                    }
                    const std::string etagHeader = response.GetHeader("ETag");
                    if (!etagHeader.empty())
                        lastEtag = etagHeader;
                    if (response.IsNotModified())
                        ++lb304Count;
                }
                return response;
            }
        };

        auto spyV220                = std::make_shared<V220SpyTransport>();
        const auto prevTransport220 = api.GetTransport();
        struct RestoreTransportGuard
        {
            sakura::net::APIClient&                      client;
            std::shared_ptr<sakura::net::IHttpTransport> saved;
            ~RestoreTransportGuard() { client.SetTransport(saved); }
        } restoreTransport{ api, prevTransport220 };

        api.SetTransport(spyV220);
        api.SetServerUrl(baseUrl);
        api.GetOnlineCache().Clear();

        const auto lbColdV220 = api.FetchLeaderboard("sakura_breath", "Expert", 10);
        if (!lbColdV220.ok || lbColdV220.entries.empty() ||
            spyV220->lbRequests != 1 || spyV220->lastEtag.empty() ||
            !api.GetCachedLeaderboard("sakura_breath", "Expert").has_value())
        {
            return failStep("V220LeaderboardColdCache",
                lbColdV220.error + " reqs=" + std::to_string(spyV220->lbRequests) + " etag=" + spyV220->lastEtag);
        }

        const auto lbSoftV220 = api.FetchLeaderboard("sakura_breath", "Expert", 10);
        if (!lbSoftV220.ok || lbSoftV220.entries.empty() || spyV220->lbRequests != 1)
        {
            return failStep("V220LeaderboardSoftTtlHit",
                lbSoftV220.error + " reqs=" + std::to_string(spyV220->lbRequests));
        }

        api.GetOnlineCache().MarkStale("leaderboard:sakura_breath:");
        const auto lbRevalV220 = api.FetchLeaderboard("sakura_breath", "Expert", 10);
        if (!lbRevalV220.ok || lbRevalV220.entries.empty() ||
            lbRevalV220.entries[0].score != liveResult.score ||
            spyV220->lbRequests != 2 || spyV220->lastIfNoneMatch.empty() ||
            spyV220->lb304Count != 1 ||
            api.GetOnlineCache().Lookup("leaderboard:sakura_breath:Expert").isStale)
        {
            return failStep("V220LeaderboardETag304",
                lbRevalV220.error + " reqs=" + std::to_string(spyV220->lbRequests) +
                " c304=" + std::to_string(spyV220->lb304Count) +
                " inm=" + spyV220->lastIfNoneMatch);
        }

        // Create Arena room with mktSlug (omitting marketChartId) -> server must auto-populate marketChartId
        const auto roomResV220 = api.CreateArenaRoom(
            "E2E v2.2 AutoSync Room",
            mktSlug,
            "E2E Blossom " + mktSlug,
            "Expert",
            10.8f,
            mktResult.chartHash);
        if (!roomResV220.ok || roomResV220.room.code.empty() ||
            roomResV220.room.marketChartId != pubRes.chart.id)
        {
            return failStep("V220CreateArenaRoomAutoMarketId",
                roomResV220.error + " got=" + roomResV220.room.marketChartId +
                " expected=" + pubRes.chart.id);
        }
        const std::string codeV220 = roomResV220.room.code;

        std::error_code ecV220;
        const fs::path queueRivalV220 = e2eDir / "queue_rival_v220.json";
        const fs::path authRivalV220  = e2eDir / "auth_rival_v220.json";
        fs::remove(queueRivalV220, ecV220);
        fs::remove(authRivalV220, ecV220);

        sakura::net::APIClient apiRivalV220(nullptr, sakura::utils::PathToUtf8(queueRivalV220), sakura::utils::PathToUtf8(authRivalV220));
        apiRivalV220.SetServerUrl(baseUrl);
        const auto loginRivalV220 = apiRivalV220.Login(rivalName, "SakuraPass123!");
        if (!loginRivalV220.ok || !apiRivalV220.IsAuthenticated())
            return failStep("V220RivalLogin", loginRivalV220.error);

        const auto joinedV220 = apiRivalV220.JoinArenaRoom(codeV220);
        if (!joinedV220.ok || joinedV220.room.players.size() < 2 ||
            joinedV220.room.marketChartId != pubRes.chart.id)
        {
            return failStep("V220JoinArenaRoom",
                joinedV220.error + " mktId=" + joinedV220.room.marketChartId);
        }

        const fs::path arenaAutoDlDir = e2eDir / "arena_auto_dl_charts";
        fs::remove_all(arenaAutoDlDir, ecV220);
        float arenaAutoDlProgress = 0.0f;
        const auto arenaAutoDlRes = apiRivalV220.DownloadMarketChartById(
            joinedV220.room.marketChartId,
            sakura::utils::PathToUtf8(arenaAutoDlDir),
            [&](float p) { arenaAutoDlProgress = std::max(arenaAutoDlProgress, p); });
        if (!arenaAutoDlRes.ok || arenaAutoDlRes.chartId != mktSlug || arenaAutoDlProgress <= 0.0f)
        {
            return failStep("V220DownloadMarketChartById",
                arenaAutoDlRes.error + " chartId=" + arenaAutoDlRes.chartId +
                " prog=" + std::to_string(arenaAutoDlProgress));
        }

        const auto syncedArenaCharts = mktLoader.ScanCharts(sakura::utils::PathToUtf8(arenaAutoDlDir));
        if (syncedArenaCharts.size() != 1 || syncedArenaCharts[0].id != mktSlug)
        {
            return failStep("V220ScanArenaSyncedChart",
                "count=" + std::to_string(syncedArenaCharts.size()));
        }

        const int revBeforeChat = joinedV220.room.revision;
        const auto chatResV220  = apiRivalV220.SendArenaChat(codeV220, 0);
        if (!chatResV220.ok || chatResV220.room.messages.empty() ||
            chatResV220.room.messages.back().phraseId != 0 ||
            chatResV220.room.revision <= revBeforeChat)
        {
            return failStep("V220SendArenaChat",
                chatResV220.error + " msgs=" + std::to_string(chatResV220.room.messages.size()) +
                " rev=" + std::to_string(chatResV220.room.revision) +
                " prevRev=" + std::to_string(revBeforeChat));
        }

        const auto deltaResV220 = api.FetchArenaRoomState(codeV220, chatResV220.room.revision);
        if (!deltaResV220.ok || !deltaResV220.unchanged)
        {
            return failStep("V220FetchArenaRoomStateUnchanged",
                deltaResV220.error + " unchanged=" + std::to_string(deltaResV220.unchanged));
        }

        (void)apiRivalV220.LeaveArenaRoom(codeV220);
        (void)api.LeaveArenaRoom(codeV220);

        // v2.5.0 E2E: Player bio/title update, B15 profile fetch, Rival follow, scope=rivals leaderboard & Top 100 Rating ladder
        const auto updProfV250 = api.UpdateMyProfile("E2E Moonlit Sakura", "月夜皆传");
        if (!updProfV250.ok || updProfV250.profile.bio != "E2E Moonlit Sakura" || updProfV250.profile.featuredTitle != "月夜皆传")
            return failStep("V250UpdateMyProfile", updProfV250.error);

        const std::string hostIdV250 = api.GetCurrentUser().id;
        const auto fetchedProfV250 = apiRivalV220.FetchUserProfile(hostIdV250);
        if (!fetchedProfV250.ok || fetchedProfV250.profile.featuredTitle != "月夜皆传" || fetchedProfV250.profile.bestScores.empty())
            return failStep("V250FetchUserProfile", fetchedProfV250.error);

        const auto addRivalV250 = apiRivalV220.AddRival(hostIdV250);
        if (!addRivalV250.ok || !addRivalV250.isRival)
            return failStep("V250AddRival", addRivalV250.error);

        const auto rivalListV250 = apiRivalV220.FetchRivals();
        if (!rivalListV250.ok || rivalListV250.rivals.empty() || rivalListV250.rivals[0].userId != hostIdV250)
            return failStep("V250FetchRivals", rivalListV250.error);

        const auto rivalLbV250 = apiRivalV220.FetchLeaderboard("sakura_breath", "Expert", 10, "rivals");
        if (!rivalLbV250.ok || rivalLbV250.entries.empty() || rivalLbV250.entries[0].userId != hostIdV250)
            return failStep("V250RivalScopedLeaderboard", rivalLbV250.error);

        const auto ratingLadderV250 = apiRivalV220.FetchRatingLadder(50);
        if (!ratingLadderV250.ok || ratingLadderV250.entries.empty() || !ratingLadderV250.entries[0].isRival)
            return failStep("V250FetchRatingLadder", ratingLadderV250.error);

        // v3.0.0 E2E: Sakura Season Ranked current spec, stage submission & global SP leaderboard
        const auto curSeasonV300 = api.FetchCurrentSeason("2026-11");
        if (!curSeasonV300.ok || curSeasonV300.stages.size() != 3)
            return failStep("V300FetchCurrentSeason", curSeasonV300.error);

        sakura::game::GameResult seasonPlayV300{};
        seasonPlayV300.chartId         = curSeasonV300.stages[0].chartId;
        seasonPlayV300.chartTitle      = curSeasonV300.stages[0].chartTitle;
        seasonPlayV300.chartHash       = curSeasonV300.stages[0].chartId;
        seasonPlayV300.difficulty      = curSeasonV300.stages[0].difficulty;
        seasonPlayV300.difficultyLevel = curSeasonV300.stages[0].difficultyLevel;
        seasonPlayV300.score           = 1000000;
        seasonPlayV300.accuracy        = 100.0f;
        seasonPlayV300.maxCombo        = 500;
        seasonPlayV300.grade           = sakura::game::Grade::SS;
        seasonPlayV300.isFullCombo     = true;
        seasonPlayV300.isAllPerfect    = true;
        seasonPlayV300.assisted        = false;
        seasonPlayV300.playbackRate    = 1.0f;

        const auto subSeasonV300 = api.SubmitSeasonScore("2026-11", seasonPlayV300);
        if (!subSeasonV300.ok || subSeasonV300.stageSP != 1000 || subSeasonV300.totalSP != 1000)
            return failStep("V300SubmitSeasonScore", subSeasonV300.error);

        const auto seasonLbV300 = apiRivalV220.FetchSeasonLeaderboard("2026-11", 50);
        if (!seasonLbV300.ok || seasonLbV300.entries.empty() || seasonLbV300.entries[0].totalSP != 1000)
            return failStep("V300FetchSeasonLeaderboard", seasonLbV300.error);

        apiRivalV220.Shutdown();

        // v3.1.0 E2E: Roaming credential vault bridge, 60s refresh token rotation grace window & BootstrapSession silent auto-relogin
        {
            std::error_code ec310;
            const fs::path roamingVaultPath = e2eDir / "roaming_v310" / "auth_session.json";
            const fs::path queue310A        = e2eDir / "queue_v310_a.json";
            const fs::path auth310A         = e2eDir / "auth_v310_a.json";
            const fs::path portableQueue    = e2eDir / "queue_v310_portable.json";
            const fs::path portableAuthPath = e2eDir / "portable_v310" / "config" / "auth_session.json";
            const fs::path queue310Relogin  = e2eDir / "queue_v310_relogin.json";
            const fs::path auth310Relogin   = e2eDir / "auth_v310_relogin.json";
            const fs::path dbV310           = e2eDir / "device_v310.db";

            fs::remove_all(roamingVaultPath.parent_path(), ec310);
            fs::remove_all(e2eDir / "portable_v310", ec310);
            fs::remove(queue310A, ec310);
            fs::remove(auth310A, ec310);
            fs::remove(portableQueue, ec310);
            fs::remove(queue310Relogin, ec310);
            fs::remove(auth310Relogin, ec310);
            fs::remove(dbV310, ec310);

            const std::string uname310 = "Roam_" + std::to_string(SDL_GetTicksNS() % 100000000ULL);
            const std::string pwd310   = "SakuraV310Vault#Pass9";

            // a) Register + SetRememberPassword + LoginWithRemember on api310A with roaming vault enabled
            sakura::net::APIClient api310A(nullptr, sakura::utils::PathToUtf8(queue310A), sakura::utils::PathToUtf8(auth310A));
            api310A.GetAuthStore().SetCustomRoamingStorePath(roamingVaultPath);
            api310A.GetAuthStore().SetRoamingSyncEnabled(true);
            api310A.SetServerUrl(baseUrl);

            const auto reg310 = api310A.Register(uname310, pwd310);
            if (!reg310.ok || reg310.user.id.empty())
                return failStep("V310Register", reg310.error);

            api310A.SetRememberPassword(true, pwd310);
            const auto login310 = api310A.LoginWithRemember(uname310, pwd310, true);
            if (!login310.ok || !api310A.IsAuthenticated() || !api310A.GetRememberPassword() ||
                api310A.GetRefreshToken().empty())
            {
                return failStep("V310LoginWithRemember", login310.error);
            }

            if (!fs::is_regular_file(roamingVaultPath, ec310))
                return failStep("V310RoamingVaultExists", "roaming vault file was not created");

            std::string vaultRaw;
            {
                std::ifstream vfs(roamingVaultPath, std::ios::binary);
                vaultRaw.assign(std::istreambuf_iterator<char>(vfs), std::istreambuf_iterator<char>());
            }
            if (vaultRaw.empty() || vaultRaw.find(pwd310) != std::string::npos ||
                vaultRaw.find(api310A.GetAuthToken()) != std::string::npos)
            {
                return failStep("V310RoamingVaultNoPlaintext", "plaintext secret detected or empty vault");
            }

            // b) Fresh portable client bridges active session from roamingVaultPath via LoadFromConfig()
            sakura::net::APIClient api310Portable(nullptr, sakura::utils::PathToUtf8(portableQueue), sakura::utils::PathToUtf8(portableAuthPath));
            api310Portable.GetAuthStore().SetCustomRoamingStorePath(roamingVaultPath);
            api310Portable.GetAuthStore().SetRoamingSyncEnabled(true);
            api310Portable.LoadFromConfig();
            api310Portable.SetServerUrl(baseUrl);

            if (!api310Portable.IsAuthenticated() ||
                api310Portable.GetCurrentUser().id != login310.user.id ||
                api310Portable.GetCurrentUser().username != uname310 ||
                !api310Portable.GetRememberPassword() ||
                !fs::is_regular_file(portableAuthPath, ec310))
            {
                return failStep("V310PortableBridgeSession",
                    "auth=" + std::to_string(api310Portable.IsAuthenticated()) +
                    " user=" + api310Portable.GetCurrentUser().username);
            }

            // c) 60s Refresh Token Grace Window: api310A rotates oldRefresh, then api310Portable refreshes with pre-rotation oldRefresh
            const std::string oldRefresh = api310A.GetRefreshToken();
            if (oldRefresh.empty() || api310Portable.GetRefreshToken() != oldRefresh)
                return failStep("V310PreGraceRefreshParity", "portable refresh token mismatch before rotation");

            const auto rot310A = api310A.RefreshSession();
            if (!rot310A.ok || api310A.GetRefreshToken().empty() || api310A.GetRefreshToken() == oldRefresh)
                return failStep("V310PrimaryRefreshRotate", rot310A.error);

            if (api310Portable.GetRefreshToken() != oldRefresh)
                return failStep("V310PortableStillHoldsOldRefresh", "expected pre-rotation refresh token in memory");

            const auto grace310Portable = api310Portable.RefreshSession();
            if (!grace310Portable.ok ||
                api310Portable.GetAuthState() != sakura::net::AuthState::AuthenticatedOnline ||
                api310Portable.GetRefreshToken().empty() ||
                api310Portable.GetRefreshToken() == oldRefresh)
            {
                return failStep("V310RefreshGraceWindow", grace310Portable.error);
            }

            // d) BootstrapSession(true) + BootstrapSession(false) silent auto-relogin when refresh token is invalidated
            if (!db.Initialize(sakura::utils::PathToUtf8(dbV310)))
                return failStep("V310InitDb");
            const auto bootSync310 = api310Portable.BootstrapSession(true);
            db.Shutdown();
            if (!bootSync310.ok || !bootSync310.cloudSync.ok ||
                bootSync310.authState != sakura::net::AuthState::AuthenticatedOnline)
            {
                return failStep("V310BootstrapSessionWithSync", bootSync310.error);
            }

            const std::string invalidRefresh310 = "rt_v310_invalidated_refresh_token_00000000";
            {
                sakura::core::AuthStore seedReloginStore(auth310Relogin);
                seedReloginStore.SetRoamingSyncEnabled(false);
                sakura::core::AuthSessionData seedSess = api310Portable.GetAuthStore().GetSession();
                seedSess.serverUrl                     = baseUrl;
                seedSess.accessToken.clear();
                seedSess.profile.encryptedAccessToken.clear();
                seedSess.refreshToken                  = invalidRefresh310;
                seedSess.expiresAt                     = 1;
                seedSess.rememberPassword              = true;
                seedSess.password                      = pwd310;
                seedSess.profile.rememberPassword      = true;
                seedReloginStore.UpsertActiveSession(seedSess);
                seedReloginStore.SetRememberPassword(true, pwd310);
                if (!seedReloginStore.Save())
                    return failStep("V310SeedReloginStore", "failed to persist seed store");
            }

            sakura::net::APIClient api310Relogin(nullptr, sakura::utils::PathToUtf8(queue310Relogin), sakura::utils::PathToUtf8(auth310Relogin));
            api310Relogin.GetAuthStore().SetRoamingSyncEnabled(false);
            api310Relogin.LoadFromConfig();
            api310Relogin.SetServerUrl(baseUrl);

            if (!api310Relogin.GetAuthToken().empty() || !api310Relogin.IsAuthenticated() ||
                api310Relogin.GetAuthState() != sakura::net::AuthState::AuthenticatedOffline)
            {
                return failStep("V310ReloginColdStartOffline", "expected AuthenticatedOffline before bootstrap");
            }

            const auto bootRelogin310 = api310Relogin.BootstrapSession(false);
            if (!bootRelogin310.ok || !bootRelogin310.reloggedIn ||
                bootRelogin310.authState != sakura::net::AuthState::AuthenticatedOnline ||
                api310Relogin.GetAuthState() != sakura::net::AuthState::AuthenticatedOnline ||
                api310Relogin.GetAuthToken().empty() ||
                api310Relogin.GetRefreshToken().empty() ||
                api310Relogin.GetRefreshToken() == invalidRefresh310)
            {
                return failStep("V310BootstrapSilentAutoRelogin",
                    bootRelogin310.error + " reloggedIn=" + std::to_string(bootRelogin310.reloggedIn));
            }

            api310Relogin.Shutdown();
            api310Portable.Shutdown();
            api310A.Shutdown();
        }

        // v3.2.0 E2E: Native WebSocket full-duplex Arena realtime sync, EWMA latency probe & zero-disruption HTTP fallback
        {
            std::error_code ec320;
            const fs::path queueWsHost  = e2eDir / "queue_v320_host.json";
            const fs::path authWsHost   = e2eDir / "auth_v320_host.json";
            const fs::path queueWsGuest = e2eDir / "queue_v320_guest.json";
            const fs::path authWsGuest  = e2eDir / "auth_v320_guest.json";
            fs::remove(queueWsHost, ec320);
            fs::remove(authWsHost, ec320);
            fs::remove(queueWsGuest, ec320);
            fs::remove(authWsGuest, ec320);

            sakura::net::APIClient apiWsHost(
                sakura::net::CreateDefaultHttpTransport(), sakura::utils::PathToUtf8(queueWsHost), sakura::utils::PathToUtf8(authWsHost));
            sakura::net::APIClient apiWsGuest(
                sakura::net::CreateDefaultHttpTransport(), sakura::utils::PathToUtf8(queueWsGuest), sakura::utils::PathToUtf8(authWsGuest));
            apiWsHost.GetAuthStore().SetRoamingSyncEnabled(false);
            apiWsGuest.GetAuthStore().SetRoamingSyncEnabled(false);
            apiWsHost.SetServerUrl(baseUrl);
            apiWsGuest.SetServerUrl(baseUrl);

            const auto wsHostLogin  = apiWsHost.LoginGuest("WsHost320");
            const auto wsGuestLogin = apiWsGuest.LoginGuest("WsGuest320");
            if (!wsHostLogin.ok || wsHostLogin.user.id.empty())
                return failStep("V320LoginGuestHost", wsHostLogin.error);
            if (!wsGuestLogin.ok || wsGuestLogin.user.id.empty())
                return failStep("V320LoginGuestGuest", wsGuestLogin.error);

            (void)apiWsHost.ConnectWebSocket();
            (void)apiWsGuest.ConnectWebSocket();
            for (int i = 0; i < 40 && (!apiWsHost.IsWebSocketConnected() || !apiWsGuest.IsWebSocketConnected()); ++i)
            {
                SDL_Delay(25);
                apiWsHost.PumpCallbacks();
                apiWsGuest.PumpCallbacks();
                if (!apiWsHost.IsWebSocketConnected())
                    (void)apiWsHost.ConnectWebSocket();
                if (!apiWsGuest.IsWebSocketConnected())
                    (void)apiWsGuest.ConnectWebSocket();
            }
            if (!apiWsHost.IsWebSocketConnected() || !apiWsGuest.IsWebSocketConnected())
            {
                return failStep("V320ConnectWebSocket",
                    "host=" + std::to_string(apiWsHost.IsWebSocketConnected()) +
                    " guest=" + std::to_string(apiWsGuest.IsWebSocketConnected()));
            }

            apiWsHost.TriggerLatencyProbeAsync();
            apiWsGuest.TriggerLatencyProbeAsync();
            for (int i = 0; i < 80; ++i)
            {
                apiWsHost.PumpCallbacks();
                apiWsGuest.PumpCallbacks();
                if (apiWsHost.GetLatencyMs() > 0 &&
                    apiWsHost.GetNetworkBadgeText().starts_with("WS · ") &&
                    apiWsHost.GetNetworkBadgeText().find("--") == std::string::npos)
                {
                    break;
                }
                SDL_Delay(25);
            }
            if (apiWsHost.GetLatencyMs() <= 0 || !apiWsHost.GetNetworkBadgeText().starts_with("WS · "))
            {
                return failStep("V320LatencyProbe",
                    "latency=" + std::to_string(apiWsHost.GetLatencyMs()) +
                    " badge=" + apiWsHost.GetNetworkBadgeText());
            }

            const auto wsRoomCreated = apiWsHost.CreateArenaRoom(
                "E2E v3.2 WS Room", "sakura_awakening", "樱光初醒", "Hard", 7.0f, chartHash);
            if (!wsRoomCreated.ok || wsRoomCreated.room.code.empty())
                return failStep("V320CreateArenaRoom", wsRoomCreated.error);
            const std::string wsRoomCode = wsRoomCreated.room.code;

            const auto wsRoomJoined = apiWsGuest.JoinArenaRoom(wsRoomCode);
            if (!wsRoomJoined.ok || wsRoomJoined.room.players.size() < 2)
                return failStep("V320JoinArenaRoom", wsRoomJoined.error);

            std::vector<sakura::net::ArenaRealtimeEvent> hostWsEvents;
            std::vector<sakura::net::ArenaRealtimeEvent> guestWsEvents;
            apiWsHost.SubscribeArenaRoom(wsRoomCode, [&](const sakura::net::ArenaRealtimeEvent& ev) {
                hostWsEvents.push_back(ev);
            });
            apiWsGuest.SubscribeArenaRoom(wsRoomCode, [&](const sakura::net::ArenaRealtimeEvent& ev) {
                guestWsEvents.push_back(ev);
            });

            for (int i = 0; i < 40; ++i)
            {
                apiWsHost.PumpCallbacks();
                apiWsGuest.PumpCallbacks();
                if (!hostWsEvents.empty() && !guestWsEvents.empty())
                    break;
                SDL_Delay(25);
            }

            const auto wsGuestReady = apiWsGuest.SetArenaReady(wsRoomCode, true, false);
            if (!wsGuestReady.ok)
                return failStep("V320GuestSetReady", wsGuestReady.error);

            const auto wsHostStart = apiWsHost.SetArenaReady(wsRoomCode, true, true);
            if (!wsHostStart.ok || wsHostStart.room.status != "playing")
                return failStep("V320HostStartMatch", wsHostStart.error + " status=" + wsHostStart.room.status);

            bool guestReceivedStartPush = false;
            for (int i = 0; i < 80 && !guestReceivedStartPush; ++i)
            {
                apiWsHost.PumpCallbacks();
                apiWsGuest.PumpCallbacks();
                for (const auto& ev : guestWsEvents)
                {
                    if (ev.type == "arena.match_start" || ev.room.status == "playing")
                    {
                        guestReceivedStartPush = true;
                        break;
                    }
                }
                if (!guestReceivedStartPush)
                    SDL_Delay(25);
            }
            if (!guestReceivedStartPush)
                return failStep("V320GuestMatchStartPush", "events=" + std::to_string(guestWsEvents.size()));

            if (!apiWsHost.PushArenaLiveScoreRealtime(wsRoomCode, 654321, 99.1f, 210, 210, "S", true))
                return failStep("V320PushArenaLiveScoreRealtime", "PushArenaLiveScoreRealtime returned false");

            bool guestReceivedLiveStandings = false;
            for (int i = 0; i < 80 && !guestReceivedLiveStandings; ++i)
            {
                apiWsHost.PumpCallbacks();
                apiWsGuest.PumpCallbacks();
                for (const auto& ev : guestWsEvents)
                {
                    if (ev.type == "arena.live_standings")
                    {
                        for (const auto& p : ev.room.players)
                        {
                            if (p.userId == wsHostLogin.user.id && p.score == 654321 && p.finished)
                            {
                                guestReceivedLiveStandings = true;
                                break;
                            }
                        }
                    }
                    if (guestReceivedLiveStandings)
                        break;
                }
                if (!guestReceivedLiveStandings)
                    SDL_Delay(25);
            }
            if (!guestReceivedLiveStandings)
                return failStep("V320GuestLiveStandingsPush", "events=" + std::to_string(guestWsEvents.size()));

            apiWsGuest.DisconnectWebSocket();
            if (apiWsGuest.IsWebSocketConnected())
                return failStep("V320GuestDisconnectWebSocket", "expected !IsWebSocketConnected()");

            const auto fallbackState320 = apiWsGuest.FetchArenaRoomState(wsRoomCode, 0);
            if (!fallbackState320.ok || fallbackState320.room.code != wsRoomCode)
                return failStep("V320GuestHttpFallbackFetch", fallbackState320.error);

            if (!apiWsGuest.GetNetworkBadgeText().starts_with("HTTP · "))
                return failStep("V320GuestHttpFallbackBadge", "badge=" + apiWsGuest.GetNetworkBadgeText());

            apiWsHost.UnsubscribeArenaRoom(wsRoomCode);
            apiWsGuest.UnsubscribeArenaRoom(wsRoomCode);
            (void)apiWsGuest.LeaveArenaRoom(wsRoomCode);
            (void)apiWsHost.LeaveArenaRoom(wsRoomCode);
            apiWsGuest.Shutdown();
            apiWsHost.Shutdown();
        }
    }

    // v3.3.0 E2E: .sakura cover/preview extraction, ETag 304 DiskLruCache revalidation & WinHTTP Range 206 resumable download
    {
        std::error_code ec330;
        const std::string slug330    = "e2e_stream_" + std::to_string(SDL_GetTicksNS() % 100000000ULL);
        const fs::path    srcDir330  = e2eDir / "workshop_chart_v330";
        const fs::path    pkgPath330 = e2eDir / (slug330 + ".sakura");
        const fs::path    install330 = e2eDir / "charts_v330";
        fs::remove_all(srcDir330, ec330);
        fs::remove_all(install330, ec330);
        fs::create_directories(srcDir330, ec330);

        // Valid minimal 1x1 RGBA PNG (signature + IHDR + zlib stored IDAT + IEND)
        std::string png330;
        {
            static constexpr unsigned char kPngSig[8] = {
                0x89U, 0x50U, 0x4EU, 0x47U, 0x0DU, 0x0AU, 0x1AU, 0x0AU
            };
            png330.append(reinterpret_cast<const char*>(kPngSig), sizeof(kPngSig));
            auto appendBe32 = [&](std::uint32_t v) {
                png330.push_back(static_cast<char>((v >> 24U) & 0xFFU));
                png330.push_back(static_cast<char>((v >> 16U) & 0xFFU));
                png330.push_back(static_cast<char>((v >> 8U) & 0xFFU));
                png330.push_back(static_cast<char>(v & 0xFFU));
            };
            auto appendPngChunk = [&](const char (&type)[5], const std::uint8_t* data, std::size_t len) {
                appendBe32(static_cast<std::uint32_t>(len));
                std::vector<std::uint8_t> crcInput(4U + len);
                std::copy_n(reinterpret_cast<const std::uint8_t*>(type), 4U, crcInput.data());
                if (len > 0U && data != nullptr)
                    std::copy_n(data, len, crcInput.data() + 4U);
                png330.append(type, 4U);
                if (len > 0U && data != nullptr)
                    png330.append(reinterpret_cast<const char*>(data), len);
                appendBe32(sakura::utils::ComputeCrc32(crcInput.data(), crcInput.size()));
            };
            static constexpr std::uint8_t kIhdr[13] = {
                0x00U, 0x00U, 0x00U, 0x01U,
                0x00U, 0x00U, 0x00U, 0x01U,
                0x08U, 0x06U, 0x00U, 0x00U, 0x00U
            };
            static constexpr std::uint8_t kIdat[16] = {
                0x78U, 0x01U, 0x01U, 0x05U, 0x00U, 0xFAU, 0xFFU,
                0x00U, 0xFFU, 0x69U, 0xB4U, 0xFFU,
                0x07U, 0xA3U, 0x03U, 0x1CU
            };
            appendPngChunk("IHDR", kIhdr, sizeof(kIhdr));
            appendPngChunk("IDAT", kIdat, sizeof(kIdat));
            appendPngChunk("IEND", nullptr, 0U);
        }
        if (!sakura::utils::AtomicWrite(srcDir330 / "cover.png", png330))
            return failStep("V330WriteCoverPng");

        // Valid minimal PCM .wav
        {
            constexpr int samples330 = 44100;
            std::ofstream wav330(srcDir330 / "music.wav", std::ios::binary);
            auto u16 = [&](uint16_t v) {
                wav330.put(static_cast<char>(v & 0xFFU));
                wav330.put(static_cast<char>((v >> 8U) & 0xFFU));
            };
            auto u32 = [&](uint32_t v) {
                u16(static_cast<uint16_t>(v & 0xFFFFU));
                u16(static_cast<uint16_t>((v >> 16U) & 0xFFFFU));
            };
            wav330.write("RIFF", 4);
            u32(36U + static_cast<uint32_t>(samples330 * 2));
            wav330.write("WAVEfmt ", 8);
            u32(16U); u16(1U); u16(1U); u32(44100U); u32(88200U); u16(2U); u16(16U);
            wav330.write("data", 4);
            u32(static_cast<uint32_t>(samples330 * 2));
            for (int i = 0; i < samples330; ++i)
            {
                const auto s = static_cast<int16_t>(std::sin(static_cast<double>(i) * 6.2831853 * 440.0 / 44100.0) * 1600.0);
                u16(static_cast<uint16_t>(s));
            }
        }

        const nlohmann::json info330 = {
            { "version", 3 },
            { "id", slug330 },
            { "title", "E2E Streaming Bloom " + slug330 },
            { "artist", "Sakura Atelier" },
            { "charter", uname },
            { "cover", "cover.png" },
            { "cover_file", "cover.png" },
            { "music", "music.wav" },
            { "music_file", "music.wav" },
            { "preview_file", "music.wav" },
            { "preview_start_ms", 500 },
            { "bpm", 128.0 },
            { "tags", { "e2e", "v330", "streaming" } },
            { "difficulties", nlohmann::json::array({
                { { "name", "Expert" }, { "level", 11.2 }, { "chart_file", "expert.json" } }
            }) }
        };
        if (!sakura::utils::AtomicWrite(srcDir330 / "info.json", info330.dump(2)))
            return failStep("V330WriteInfoJson");
        if (!sakura::utils::AtomicWrite(srcDir330 / "expert.json", pkgDiff.dump(2)))
            return failStep("V330WriteExpertJson");
        if (!sakura::utils::CreateZipArchive(srcDir330, pkgPath330))
            return failStep("V330ExportSakuraPackage");

        std::string pkgBytes330;
        {
            std::ifstream pkgIfs330(pkgPath330, std::ios::binary);
            pkgBytes330.assign(std::istreambuf_iterator<char>(pkgIfs330), std::istreambuf_iterator<char>());
        }
        if (pkgBytes330.size() < 64U)
            return failStep("V330PackageTooSmall", std::to_string(pkgBytes330.size()));

        const auto upRes = api.PublishChartPackage(sakura::utils::PathToUtf8(pkgPath330), "Automated v3.3.0 streaming media & Range E2E");
        if (!upRes.ok || upRes.chart.id.empty() ||
            !upRes.chart.hasCover || !upRes.chart.hasPreview ||
            upRes.chart.previewStartMs != 500)
        {
            return failStep("V330PublishChartPackageMedia",
                upRes.error +
                " hasCover=" + std::to_string(upRes.chart.hasCover) +
                " hasPreview=" + std::to_string(upRes.chart.hasPreview) +
                " previewStartMs=" + std::to_string(upRes.chart.previewStartMs));
        }

        auto utf8ToFsPath = [](std::string_view utf8) {
            const std::u8string u8(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size());
            return fs::path(u8);
        };

        const auto covCold330 = api.FetchMarketChartCover(upRes.chart.id);
        if (!covCold330.success || covCold330.fromCache || covCold330.notModified ||
            covCold330.localPath.empty() || !fs::is_regular_file(utf8ToFsPath(covCold330.localPath), ec330))
        {
            return failStep("V330FetchCoverCold",
                covCold330.errorMessage + " fromCache=" + std::to_string(covCold330.fromCache));
        }

        const auto covReval330 = api.FetchMarketChartCover(upRes.chart.id);
        if (!covReval330.success || !covReval330.notModified || !covReval330.fromCache ||
            covReval330.localPath != covCold330.localPath)
        {
            return failStep("V330FetchCover304",
                covReval330.errorMessage +
                " notModified=" + std::to_string(covReval330.notModified) +
                " fromCache=" + std::to_string(covReval330.fromCache));
        }

        const auto prevCold330 = api.FetchMarketChartPreview(upRes.chart.id);
        const fs::path prevFilePath330 = utf8ToFsPath(prevCold330.localPath);
        if (!prevCold330.success || prevCold330.localPath.empty() ||
            !fs::is_regular_file(prevFilePath330, ec330) ||
            fs::file_size(prevFilePath330, ec330) < 44U)
        {
            return failStep("V330FetchPreviewCold", prevCold330.errorMessage);
        }
        {
            std::ifstream prevIfs(prevFilePath330, std::ios::binary);
            char magic[12]{};
            prevIfs.read(magic, sizeof(magic));
            const std::string_view magicView(magic, static_cast<std::size_t>(prevIfs.gcount()));
            const bool validAudioMagic =
                (magicView.size() >= 12U && magicView.substr(0, 4) == "RIFF" && magicView.substr(8, 4) == "WAVE") ||
                (magicView.size() >= 4U && magicView.substr(0, 4) == "OggS");
            if (!validAudioMagic)
                return failStep("V330PreviewAudioMagic", "unexpected preview audio header");
        }

        auto rangeTransport330 = sakura::net::CreateDefaultHttpTransport();
        sakura::net::HttpRequest rangeReq330;
        rangeReq330.method    = "GET";
        rangeReq330.url       = baseUrl + "/api/v1/market/charts/" + sakura::net::UrlEncode(upRes.chart.id) + "/download";
        rangeReq330.timeoutMs = 15000;
        rangeReq330.headers.emplace_back("Range", "bytes=0-31");
        const auto rangeRes330 = rangeTransport330->Send(rangeReq330);
        if (rangeRes330.statusCode != 206 || rangeRes330.body.size() != 32U ||
            rangeRes330.body != pkgBytes330.substr(0, 32U))
        {
            return failStep("V330WinHttpRange206",
                "status=" + std::to_string(rangeRes330.statusCode) +
                " size=" + std::to_string(rangeRes330.body.size()) +
                " err=" + rangeRes330.error);
        }

        float dlProg330 = 0.0f;
        const auto dlInstall330 = api.DownloadAndInstallChart(
            upRes.chart,
            sakura::utils::PathToUtf8(install330),
            [&](float p) { dlProg330 = std::max(dlProg330, p); });
        if (!dlInstall330.ok || dlProg330 < 0.99f ||
            sakura::net::APIClient::GetInstalledMarketState(upRes.chart, sakura::utils::PathToUtf8(install330)) !=
                sakura::net::MarketInstallState::Installed)
        {
            return failStep("V330DownloadAndInstallChart",
                dlInstall330.error + " prog=" + std::to_string(dlProg330));
        }
    }

    const nlohmann::json report = {
        { "verified", true },
        { "username", uname },
        { "score_id", submitted.scoreId },
        { "market_chart_id", pubRes.chart.id },
        { "score", liveResult.score },
        { "rank", submitted.rank },
        { "pp", submitted.pp },
        { "replay_events", dlReplay->inputs.size() },
        { "cloud_restored_scores", syncPull.scoresPulled },
        { "cloud_restored_achievements", syncPull.achievementsPulled },
        { "daily_chart_id", dailyInfo.spec.chartId },
        { "dan_badge", profV140.user.danBadge },
        { "arena_room_code", roomCode }
    };
    sakura::utils::AtomicWrite(sakura::utils::Utf8ToPath(sakura::core::Paths::User("verify-online.json")), report.dump(2));
    api.Shutdown();
    fs::remove_all(e2eDir, tmpEc);
    return true;
}
}

int main(int argc, char* argv[])
{
    try
    {
        namespace fs = std::filesystem;
        fs::path capture;
        fs::path verifyAudio;
        fs::path recordScript, recordOutput;
        fs::path openPackage;
        std::string verifyOnlineUrl;
        int width = 1600, height = 900; bool verify = false, verifyImages = false, verify4k = false;
        for (int i = 1; i < argc; ++i)
        {
            const std::string arg = argv[i];
            if (arg == "--smoke-test" && i + 1 < argc) capture = Utf8ArgumentPath(argv[++i]);
            else if (arg == "--verify-play") verify = true;
            else if (arg == "--verify-4k") verify4k = true;
            else if (arg == "--verify-online" && i + 1 < argc) verifyOnlineUrl = argv[++i];
            else if (arg == "--verify-audio" && i+1<argc)verifyAudio=Utf8ArgumentPath(argv[++i]);
            else if (arg == "--verify-media" && i+1<argc){verifyAudio=Utf8ArgumentPath(argv[++i]);verifyImages=true;}
            else if (arg == "--size" && i + 2 < argc) { width = std::stoi(argv[++i]); height = std::stoi(argv[++i]); }
            else if (arg == "--record" && i + 1 < argc) recordScript = Utf8ArgumentPath(argv[++i]);
            else if (arg == "--record-out" && i + 1 < argc) recordOutput = Utf8ArgumentPath(argv[++i]);
            else if (!arg.starts_with("--") && openPackage.empty()) openPackage = Utf8ArgumentPath(argv[i]);
            else return 2;
        }
        // Offline recording owns its own isolated user directory and cannot be combined with QA modes.
        if (!recordOutput.empty() && recordScript.empty()) return 2;
        if (!recordScript.empty() && (!capture.empty() || !verifyAudio.empty() || verify || verify4k)) return 2;
        const fs::path original = fs::current_path();
        if(!verifyAudio.empty()&&capture.empty())capture=verifyAudio/"results";
        const char* rawBase = SDL_GetBasePath();
        const fs::path base = rawBase ? sakura::utils::Utf8ToPath(rawBase) : fs::path{};
        if (!base.empty() && fs::exists(base / "resources/fonts")) fs::current_path(base);
        if (!recordScript.empty()) return sakura::scene::RunRecordMode(recordScript, recordOutput);
        fs::path userRoot;
        if (!capture.empty()) userRoot = capture / "userdata";
        else if (const char* path = SDL_getenv("SAKURA_USER_DIR"); path && *path) userRoot = Utf8ArgumentPath(path);
        else if (!base.empty() && fs::exists(base / "portable.txt")) userRoot = base / "userdata";
        else
        {
            char* preference = SDL_GetPrefPath("Sakura", "Sakura");
            if (!preference) return 1;
            userRoot = sakura::utils::Utf8ToPath(preference);
            SDL_free(preference);
        }
        fs::create_directories(userRoot);
        sakura::core::Paths::SetUserRoot(userRoot);
        if (capture.empty() && verifyOnlineUrl.empty() && recordScript.empty())
            sakura::core::AuthStore::GetInstance().SetRoamingSyncEnabled(true);
        if (!verifyOnlineUrl.empty())
            return RunVerifyOnline(verifyOnlineUrl) ? 0 : 1;
        if (!openPackage.empty() && capture.empty())
        {
            std::error_code pkgEc;
            if (fs::is_regular_file(openPackage, pkgEc))
            {
                const fs::path stage = sakura::utils::Utf8ToPath(sakura::core::Paths::User("imports")) / ("assoc-" + std::to_string(SDL_GetTicksNS()));
                if (sakura::utils::ExtractZipArchive(openPackage, stage))
                {
                    sakura::game::ChartLoader loader;
                    if (auto info = loader.LoadChartInfo(sakura::utils::PathToUtf8(stage / "info.json")))
                    {
                        bool valid = fs::is_regular_file(stage / sakura::utils::Utf8ToPath(info->musicFile), pkgEc);
                        for (const auto& d : info->difficulties)
                            valid &= loader.LoadChartData(info->folderPath + "/" + d.chartFile).has_value();
                        if (valid)
                        {
                            const fs::path dest = sakura::utils::Utf8ToPath(sakura::core::Paths::User("charts")) / stage.filename();
                            fs::create_directories(dest.parent_path(), pkgEc);
                            fs::rename(stage, dest, pkgEc);
                        }
                    }
                }
                fs::remove_all(stage, pkgEc);
            }
        }
        // Preserve installations created before the per-user storage migration.
        if (capture.empty())
            for (const char* relative : {"config/settings.json", "config/auth_session.json", "data/sakura.db"})
            {
                if (!fs::exists(userRoot / relative) && fs::exists(original / relative))
                {
                    fs::create_directories((userRoot / relative).parent_path());
                    fs::copy_file(original / relative, userRoot / relative);
                }
            }
        if (!capture.empty())
        {
            auto& config = sakura::core::Config::GetInstance();
            config.Load(sakura::core::Paths::User("config/settings.json"));
            config.Set("display.window_width", std::clamp(width, 960, 7680));
            config.Set("display.window_height", std::clamp(height, 540, 4320));
            config.Set("audio.master_volume", 0.0f);
            config.Set("display.fullscreen", false);
            config.Set("online.auto_check_updates", false);
            config.Save();
            if(!verifyAudio.empty()){
                sakura::core::App app;if(!app.Initialize())return 1;
                auto& audio=sakura::audio::AudioManager::GetInstance();
                nlohmann::json checks=nlohmann::json::array();bool passed=true;
                for(const auto* extension:{"wav","mp3","flac","ogg"}){
                    const bool loaded=audio.PlayMusic(sakura::utils::PathToUtf8(verifyAudio/(std::string("fixture.")+extension)),0,0,true);
                    const double duration=audio.GetMusicDuration();
                    const bool seek=loaded&&audio.SetMusicPosition(0.5);
                    audio.ResumeMusic();SDL_Delay(35);audio.PauseMusic();
                    const double position=audio.GetMusicPosition();
                    auto& visualizer=sakura::audio::AudioVisualizer::GetInstance();
                    visualizer.Update(0.04f,0.5,true);
                    const auto& bands=visualizer.GetBands();
                    const bool analyzed=*std::max_element(bands.begin(),bands.end())>0.001f;
                    const bool ok=loaded&&seek&&duration>1.3&&position>=0.49&&position<0.7&&analyzed;
                    checks.push_back({{"format",extension},{"loaded",loaded},{"duration",duration},{"position_after_seek",position},{"spectrum",analyzed},{"verified",ok}});passed&=ok;
                    audio.StopMusic();
                }
                passed&=sakura::utils::AtomicWrite(capture/"audio-formats.json",checks.dump(2));
                if(verifyImages){
                    nlohmann::json images=nlohmann::json::array();
                    for(const auto* extension:{"png","jpg","webp","bmp"}){
                        auto* surface=IMG_Load(sakura::utils::PathToUtf8(verifyAudio/(std::string("fixture.")+extension)).c_str());
                        const bool ok=surface&&IMG_SavePNG(surface,sakura::utils::PathToUtf8(capture/(std::string(extension)+"-converted.png")).c_str());
                        images.push_back({{"format",extension},{"verified",ok}});passed&=ok;
                        if(surface)SDL_DestroySurface(surface);
                    }
                    passed&=sakura::utils::AtomicWrite(capture/"image-formats.json",images.dump(2));
                }
                app.Shutdown();return passed?0:1;
            }
            CaptureApp app(capture, verify, verify4k);
            if (!app.Initialize()) return 1;
            app.Run();
            app.ReleaseTarget4k();
            app.Shutdown();
            return app.succeeded ? 0 : 1;
        }
        sakura::core::App app;
        if (!app.Initialize())
        {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Sakura", "启动失败，请查看用户数据目录内 logs/sakura.log。", nullptr);
            return 1;
        }
        app.Run();
        app.Shutdown();
        return 0;
    }
    catch (const std::exception& error)
    {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Sakura", error.what(), nullptr);
        return 1;
    }
}
