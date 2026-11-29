#pragma once

#include "chart_utils.h"
#include "gameplay_mods.h"
#include "judge.h"
#include "score.h"

#include <array>
#include <concepts>
#include <cstdint>
#include <functional>

namespace sakura::game
{

enum class PlayMode { Standard, Practice, AutoPlay, Replay };
enum class GhostMode { Off = 0, PersonalBest = 1, OnlineRival = 2 };
enum class SessionAbortReason { None = 0, SuddenDeath = 1, AllPerfectTrial = 2 };

struct PlayOptions
{
    PlayMode mode = PlayMode::Standard;
    float rate = 1.0f;
    int startMs = 0;
    int endMs = 0; // 0 = entire song
    bool loop = false;
    bool returnToEditor = false;
    bool isCourseMode = false;
    bool isDailyChallenge = false;
    std::string dailyDate;
    GhostMode ghostMode = GhostMode::Off;
    std::string ghostReplayFile;
    std::string ghostRivalName;
    bool isArenaMatch = false;
    std::string arenaRoomCode;
    bool isSeasonMatch = false;
    std::string seasonId;
    int seasonSlotIndex = -1;
    std::string replayFile;
    std::uint32_t modFlags = 0;
    std::uint32_t modSeed = 0;
};

enum class InputKind { Tick, LaneDown, LaneUp, Pointer, MouseDown, MouseUp, Resume, PointerScale, RightMouseDown, RightMouseUp };

struct SessionInput
{
    int time = 0;
    InputKind kind = InputKind::Tick;
    int lane = 0;
    float x = 0.5f;
    float y = 0.5f;
};

enum class HitEventKind
{
    Tap,
    HoldHead,
    HoldTail,
    ThumbTap,
    Circle,
    SliderHead,
    SliderTick,
    LinkChord,
    SynergyBurst
};

struct JudgmentEvent
{
    JudgeResult result = JudgeResult::None;
    bool keyboard = true;
    int lane = 0;
    float x = 0.0f;
    float y = 0.0f;
    int error = 0;
    bool timed = false;
    bool synergy = false;
    HitEventKind noteKind = HitEventKind::Tap;
};

struct ClickErrorSample
{
    int timeMs = 0;
    float clickX = 0.5f;
    float clickY = 0.5f;
    float targetX = 0.5f;
    float targetY = 0.5f;
    JudgeResult result = JudgeResult::Perfect;
    int hitErrorMs = 0;
};

struct LinkHitRecord
{
    int linkId = 0;
    int timeMs = -100000;
    bool fromKeyboard = true;
};

struct NoteJudgeState
{
    bool isJudged = false;
    JudgeResult result = JudgeResult::None;
};

struct PlaySessionSnapshot
{
    ScoreSnapshot score;
    std::vector<HoldState> holds;
    std::vector<SliderState> sliders;
    std::vector<LinkHitRecord> recentLinks;
    std::vector<ClickErrorSample> clickVectors;
    bool hasLastInput = false;
    SessionInput lastInput{};
    std::uint32_t modFlags = 0;
    std::uint32_t modSeed = 0;
    SessionAbortReason abortReason = SessionAbortReason::None;
    std::array<bool, kTotalKeyboardLanes> lanes{};
    std::array<int, 6> modifierDownMs{-100000, -100000, -100000, -100000, -100000, -100000};
    float x = 0.5f;
    float y = 0.5f;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    bool mouseDown = false;
    bool rightMouseDown = false;
    bool autoPlay = false;
    int time = -10000;
    int lastAdvanceMs = -100000;
    int total = 0;
    std::size_t keyboardCursor = 0;
    std::size_t mouseCursor = 0;
    std::vector<NoteJudgeState> keyboardNotes;
    std::vector<NoteJudgeState> mouseNotes;
};

// The same deterministic engine drives human play, demonstration, replay and tests.
// It owns no audio, window, filesystem, or rendering resources.
class PlaySession
{
public:
    void Initialize(ChartData& chart, bool autoPlay = false, int startMs = 0, int endMs = 0);
    void SetMods(std::uint32_t modFlags, std::uint32_t modSeed = 0);
    template <typename T>
        requires std::same_as<T, ModFlags>
    void SetMods(T modFlags, std::uint32_t modSeed = 0)
    {
        SetMods(ModBit(modFlags), modSeed);
    }
    std::uint32_t GetModFlags() const { return m_modFlags; }
    std::uint32_t GetModSeed() const { return m_modSeed; }
    bool IsAborted() const { return m_abortReason != SessionAbortReason::None; }
    SessionAbortReason AbortReason() const { return m_abortReason; }
    void SetOnAbort(std::function<void(SessionAbortReason, const JudgmentEvent&)> cb) { m_onAbort = std::move(cb); }
    void SetPointerScale(float x, float y) { m_scaleX=x; m_scaleY=y; m_judge.SetPointerScale(x,y); }
    void Submit(SessionInput input);
    void Finish();
    PlaySessionSnapshot CaptureSnapshot() const;
    void RestoreSnapshot(const PlaySessionSnapshot& snapshot);
    void SetOnJudge(std::function<void(const JudgmentEvent&)> callback) { m_onJudge = std::move(callback); }
    const ScoreCalculator& Score() const { return m_score; }
    const std::vector<HoldState>& Holds() const { return m_holds; }
    const std::vector<SliderState>& Sliders() const { return m_sliders; }
    const std::vector<SessionInput>& Recording() const { return m_recording; }
    const std::vector<ClickErrorSample>& ClickVectors() const { return m_clickVectors; }
    bool Complete() const { return m_score.GetJudgedCount() == m_total; }
    int Total() const { return m_total; }
    int CurrentTimeMs() const { return m_time; }
    std::array<bool, kTotalKeyboardLanes> Lanes() const { return m_lanes; }
    bool MouseDown() const { return m_mouseDown; }
    bool RightMouseDown() const { return m_rightMouseDown; }
    float MouseX() const { return m_x; }
    float MouseY() const { return m_y; }

private:
    void Advance(int now);
    void PressLane(int lane, int now);
    void PressMouse(int now, bool rightButton = false);
    bool IsModifierSatisfied(int requireLane, int now) const;
    bool TryConsumeLinkSynergy(int linkId, int now, bool fromKeyboard);
    void Emit(JudgmentEvent event);
    void MissKeyboard(KeyboardNote& note);
    void MissMouse(MouseNote& note);

    ChartData* m_chart = nullptr;
    Judge m_judge;
    ScoreCalculator m_score;
    std::vector<HoldState> m_holds;
    std::vector<SliderState> m_sliders;
    std::vector<SessionInput> m_recording;
    std::vector<LinkHitRecord> m_recentLinks;
    std::vector<ClickErrorSample> m_clickVectors;
    std::function<void(const JudgmentEvent&)> m_onJudge;
    std::function<void(SessionAbortReason, const JudgmentEvent&)> m_onAbort;
    std::uint32_t m_modFlags = 0;
    std::uint32_t m_modSeed = 0;
    SessionAbortReason m_abortReason = SessionAbortReason::None;
    std::array<bool, kTotalKeyboardLanes> m_lanes{};
    std::array<int, 6> m_modifierDownMs{-100000, -100000, -100000, -100000, -100000, -100000};
    float m_x = 0.5f;
    float m_y = 0.5f;
    float m_scaleX = 1, m_scaleY = 1;
    bool m_mouseDown = false;
    bool m_rightMouseDown = false;
    bool m_autoPlay = false;
    int m_time = -10000;
    int m_lastAdvanceMs = -100000;
    int m_total = 0;
    size_t m_keyboardCursor = 0;
    size_t m_mouseCursor = 0;
};

} // namespace sakura::game
