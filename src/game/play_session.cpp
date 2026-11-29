#include "play_session.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace sakura::game
{

void PlaySession::Initialize(ChartData& chart, bool autoPlay, int startMs, int endMs)
{
    m_chart = &chart;
    m_judge.Initialize();
    m_autoPlay = autoPlay;
    m_total = JudgmentCount(chart);
    m_time = startMs - 10000;
    m_lastAdvanceMs = -100000;
    m_holds.clear();
    m_sliders.clear();
    m_recording.clear();
    m_recording.reserve(30000);
    m_recentLinks.clear();
    m_clickVectors.clear();
    m_lanes.fill(false);
    m_modifierDownMs.fill(-100000);
    m_mouseDown = false;
    m_rightMouseDown = false;
    m_abortReason = SessionAbortReason::None;
    m_keyboardCursor = m_mouseCursor = 0;
    for (auto& note : chart.keyboardNotes)
    {
        note.isJudged = note.time < startMs || (endMs > 0 && note.time + note.duration > endMs);
        note.result = note.isJudged ? JudgeResult::Miss : JudgeResult::None;
        note.alpha = note.isJudged ? 0.0f : 1.0f;
        if (note.isJudged) m_total -= note.type == NoteType::Hold ? 2 : 1;
    }
    for (auto& note : chart.mouseNotes)
    {
        note.isJudged = note.time < startMs || (endMs > 0 && note.time + note.sliderDuration > endMs);
        note.result = note.isJudged ? JudgeResult::Miss : JudgeResult::None;
        note.alpha = note.isJudged ? 0.0f : 1.0f;
        if (note.isJudged)
            m_total -= 1 + (note.type == NoteType::Slider ? static_cast<int>(note.sliderPath.size()) : 0);
    }
    m_score.Initialize(m_total);
}

void PlaySession::SetMods(std::uint32_t modFlags, std::uint32_t modSeed)
{
    m_modFlags = modFlags & ModBit(ModFlags::AllKnownMask);
    m_modSeed = HasMod(m_modFlags, ModFlags::Random) ? EnsureNonZeroModSeed(modSeed) : modSeed;
}

void PlaySession::Emit(JudgmentEvent event)
{
    if (IsAborted()) return;
    const bool isThumb = event.keyboard && event.lane == kThumbLaneIndex;
    const int eventTime = std::max(0, m_time);
    m_score.OnJudge(event.result, event.error, event.timed, event.synergy, isThumb,
                    eventTime, event.keyboard, event.lane, event.x, event.y);
    if (!event.keyboard && event.timed && event.result != JudgeResult::None)
    {
        const float cx = std::isfinite(m_x) ? std::clamp(m_x, 0.0f, 1.0f) : 0.5f;
        const float cy = std::isfinite(m_y) ? std::clamp(m_y, 0.0f, 1.0f) : 0.5f;
        const float tx = std::isfinite(event.x) ? std::clamp(event.x, 0.0f, 1.0f) : 0.5f;
        const float ty = std::isfinite(event.y) ? std::clamp(event.y, 0.0f, 1.0f) : 0.5f;
        m_clickVectors.push_back(ClickErrorSample{
            eventTime, cx, cy, tx, ty, event.result, event.error
        });
    }
    if (m_onJudge) m_onJudge(event);
    if (m_abortReason == SessionAbortReason::None && event.result != JudgeResult::None)
    {
        if (HasMod(m_modFlags, ModFlags::AllPerfectTrial) && event.result != JudgeResult::Perfect)
        {
            m_abortReason = SessionAbortReason::AllPerfectTrial;
            if (m_onAbort) m_onAbort(m_abortReason, event);
        }
        else if (HasMod(m_modFlags, ModFlags::SuddenDeath) &&
                 (event.result == JudgeResult::Bad || event.result == JudgeResult::Miss))
        {
            m_abortReason = SessionAbortReason::SuddenDeath;
            if (m_onAbort) m_onAbort(m_abortReason, event);
        }
    }
}

bool PlaySession::IsModifierSatisfied(int requireLane, int now) const
{
    if (requireLane < 0) return true;
    if (m_autoPlay) return true;
    if (requireLane >= 0 && requireLane < kTotalKeyboardLanes)
        return m_lanes[requireLane] || (now - m_modifierDownMs[requireLane] <= 110);
    if (requireLane == kSynergyRightClick)
        return m_rightMouseDown || (now - m_modifierDownMs[kSynergyRightClick] <= 110);
    return false;
}

bool PlaySession::TryConsumeLinkSynergy(int linkId, int now, bool fromKeyboard)
{
    if (linkId <= 0) return false;
    std::erase_if(m_recentLinks, [now](const LinkHitRecord& rec) { return now - rec.timeMs > 160; });
    for (auto it = m_recentLinks.begin(); it != m_recentLinks.end(); ++it)
    {
        if (it->linkId == linkId && it->fromKeyboard != fromKeyboard && std::abs(now - it->timeMs) <= 85)
        {
            m_recentLinks.erase(it);
            return true;
        }
    }
    m_recentLinks.push_back({linkId, now, fromKeyboard});
    return false;
}

void PlaySession::Submit(SessionInput input)
{
    if (!m_chart || IsAborted()) return;
    input.time = std::max(input.time, m_time);
    if (!m_recording.empty() && input.kind == InputKind::Tick && m_recording.back().kind == InputKind::Tick &&
        m_recording.back().time == input.time) return;
    if(input.kind == InputKind::Pointer && input.x == m_x && input.y == m_y) return;
    m_time = input.time;
    m_recording.push_back(input);
    switch (input.kind)
    {
    case InputKind::LaneDown:
        if (input.lane >= 0 && input.lane < kTotalKeyboardLanes && !m_lanes[input.lane])
        {
            m_lanes[input.lane] = true;
            m_modifierDownMs[input.lane] = input.time;
            PressLane(input.lane, input.time);
        }
        break;
    case InputKind::LaneUp:
        if (input.lane >= 0 && input.lane < kTotalKeyboardLanes)
        {
            m_lanes[input.lane] = false;
            for (auto& hold : m_holds)
                if (m_chart->keyboardNotes[hold.noteIndex].lane == input.lane)
                {
                    hold.isHeld = false;
                    hold.releaseTimeMs = input.time;
                }
        }
        break;
    case InputKind::Pointer:
        m_x = input.x;
        m_y = input.y;
        break;
    case InputKind::PointerScale:
        SetPointerScale(input.x,input.y);
        break;
    case InputKind::MouseDown:
        m_x = input.x;
        m_y = input.y;
        if (!m_mouseDown) PressMouse(input.time, false);
        m_mouseDown = true;
        break;
    case InputKind::MouseUp:
        m_mouseDown = false;
        break;
    case InputKind::RightMouseDown:
        m_x = input.x;
        m_y = input.y;
        m_modifierDownMs[kSynergyRightClick] = input.time;
        if (!m_rightMouseDown) PressMouse(input.time, true);
        m_rightMouseDown = true;
        break;
    case InputKind::RightMouseUp:
        m_rightMouseDown = false;
        break;
    case InputKind::Resume:
        for (auto& hold : m_holds)
        {
            hold.lastHeldTimeMs = input.time + 120;
            hold.releaseTimeMs = -1;
        }
        for (auto& slider : m_sliders) slider.lastDownTimeMs = input.time + 120;
        break;
    case InputKind::Tick:
        Advance(input.time);
        break;
    }
}

void PlaySession::PressLane(int lane, int now)
{
    auto& notes = m_chart->keyboardNotes;
    for (size_t i = m_keyboardCursor; i < notes.size(); ++i)
    {
        auto& note = notes[i];
        if (note.time > now + m_judge.GetWindows().miss) break;
        if (note.isJudged || note.lane != lane) continue;
        // Expired heads cannot steal a fresh input from the next note.
        if (note.time < now - m_judge.GetWindows().miss) { MissKeyboard(note); if (IsAborted()) return; continue; }
        const auto result = m_judge.JudgeKeyboardNote(note, now);
        if (result == JudgeResult::None) return;
        const bool linkSyn = (result != JudgeResult::Miss && result != JudgeResult::Bad)
            && TryConsumeLinkSynergy(note.linkId, now, true);
        const HitEventKind kind = linkSyn
            ? HitEventKind::LinkChord
            : (note.type == NoteType::Hold
                ? HitEventKind::HoldHead
                : (lane == kThumbLaneIndex ? HitEventKind::ThumbTap : HitEventKind::Tap));
        Emit({result, true, lane, 0, 0, note.time - now, true, linkSyn, kind});
        note.isJudged = true;
        if (IsAborted()) return;
        if (note.type == NoteType::Hold)
        {
            if (result == JudgeResult::Miss)
                Emit({JudgeResult::Miss, true, lane});
            else
            {
                note.result = JudgeResult::None;
                HoldState hold;
                hold.noteIndex = static_cast<int>(i);
                hold.isHeld = hold.headJudged = true;
                hold.headResult = result;
                hold.lastHeldTimeMs = now;
                m_holds.push_back(hold);
            }
        }
        return;
    }
}

void PlaySession::PressMouse(int now, bool rightButton)
{
    auto& notes = m_chart->mouseNotes;
    int best = -1;
    float bestDistance = std::numeric_limits<float>::max();
    for (size_t i = m_mouseCursor; i < notes.size(); ++i)
    {
        auto& note = notes[i];
        if (note.time > now + m_judge.GetWindows().bad) break;
        if (note.isJudged || std::abs(now - note.time) > m_judge.GetWindows().bad) continue;
        if (rightButton && note.requireLane != kSynergyRightClick) continue;
        const float dx = (m_x - note.x)*m_scaleX, dy = (m_y - note.y)*m_scaleY;
        const float distance = dx * dx + dy * dy;
        const float radius = Judge::GetMouseHitTolerance(note);
        if (distance <= radius * radius && distance < bestDistance)
        {
            best = static_cast<int>(i);
            bestDistance = distance;
        }
    }
    if (best < 0) return;
    auto& note = notes[best];
    auto result = m_judge.JudgeMouseNote(note, now, m_x, m_y);
    if (result == JudgeResult::None) return;
    bool synergy = false;
    if (note.requireLane >= 0)
    {
        if (rightButton && note.requireLane == kSynergyRightClick)
            synergy = (result != JudgeResult::Miss && result != JudgeResult::Bad);
        else if (IsModifierSatisfied(note.requireLane, now))
            synergy = (result != JudgeResult::Miss && result != JudgeResult::Bad);
        else
        {
            if (result == JudgeResult::Perfect)      result = JudgeResult::Great;
            else if (result == JudgeResult::Great)   result = JudgeResult::Good;
            else if (result == JudgeResult::Good)    result = JudgeResult::Bad;
            note.result = result;
        }
    }
    bool linkConsumed = false;
    if (result != JudgeResult::Miss && result != JudgeResult::Bad && TryConsumeLinkSynergy(note.linkId, now, false))
    {
        synergy = true;
        linkConsumed = true;
    }
    note.isJudged = true;
    const HitEventKind kind = (synergy && note.requireLane >= 0)
        ? HitEventKind::SynergyBurst
        : (linkConsumed
            ? HitEventKind::LinkChord
            : (note.type == NoteType::Slider ? HitEventKind::SliderHead : HitEventKind::Circle));
    Emit({result, false, 0, note.x, note.y, note.time - now, true, synergy, kind});
    if (IsAborted()) return;
    if (note.type == NoteType::Slider)
    {
        note.result = JudgeResult::None;
        SliderState slider;
        slider.noteIndex = best;
        slider.headJudged = true;
        slider.headResult = result;
        slider.lastDownTimeMs = now;
        m_sliders.push_back(slider);
    }
}

void PlaySession::MissKeyboard(KeyboardNote& note)
{
    note.isJudged = true;
    note.result = JudgeResult::Miss;
    Emit({JudgeResult::Miss, true, note.lane});
    if (IsAborted()) return;
    if (note.type == NoteType::Hold) Emit({JudgeResult::Miss, true, note.lane});
}

void PlaySession::MissMouse(MouseNote& note)
{
    note.isJudged = true;
    note.result = JudgeResult::Miss;
    Emit({JudgeResult::Miss, false, 0, note.x, note.y});
    if (IsAborted()) return;
    if (note.type == NoteType::Slider)
        for (const auto& point : note.sliderPath)
        {
            Emit({JudgeResult::Miss, false, 0, point.first, point.second});
            if (IsAborted()) return;
        }
}

void PlaySession::Advance(int now)
{
    if (!m_chart || IsAborted()) return;
    if (m_lastAdvanceMs > -90000 && now > m_lastAdvanceMs)
        m_score.AdvanceFeverMs(now - m_lastAdvanceMs);
    m_lastAdvanceMs = now;
    const int cutoff = now - m_judge.GetWindows().miss;
    auto& keyboard = m_chart->keyboardNotes;
    auto& mouse = m_chart->mouseNotes;
    if (m_autoPlay)
    {
        for (size_t i = m_keyboardCursor; i < keyboard.size() && keyboard[i].time <= now; ++i)
        {
            if (IsAborted()) return;
            if (!keyboard[i].isJudged) PressLane(keyboard[i].lane, keyboard[i].time);
        }
        for (size_t i = m_mouseCursor; i < mouse.size() && mouse[i].time <= now; ++i)
        {
            if (IsAborted()) return;
            if (!mouse[i].isJudged)
            {
                m_x = mouse[i].x;
                m_y = mouse[i].y;
                PressMouse(mouse[i].time);
            }
        }
        if (IsAborted()) return;
    }
    while (m_keyboardCursor < keyboard.size() && keyboard[m_keyboardCursor].time < cutoff)
    {
        if (IsAborted()) return;
        auto& note = keyboard[m_keyboardCursor++];
        if (!note.isJudged) MissKeyboard(note);
    }
    if (IsAborted()) return;
    while (m_mouseCursor < mouse.size() && mouse[m_mouseCursor].time < cutoff)
    {
        if (IsAborted()) return;
        auto& note = mouse[m_mouseCursor++];
        if (!note.isJudged) MissMouse(note);
    }
    if (IsAborted()) return;
    for (auto& hold : m_holds)
    {
        if (IsAborted()) return;
        auto& note = keyboard[hold.noteIndex];
        if (m_autoPlay || m_lanes[note.lane])
        {
            hold.isHeld = true;
            hold.lastHeldTimeMs = now;
            hold.releaseTimeMs = -1;
        }
        else if (now - hold.lastHeldTimeMs <= HoldState::INPUT_GAP_TOLERANCE_MS)
            hold.isHeld = true;
        else
        {
            hold.isHeld = false;
            if (hold.releaseTimeMs < 0) hold.releaseTimeMs = now;
        }
        const auto result = m_judge.UpdateHoldTick(hold, note, now);
        if (result != JudgeResult::None)
        {
            // The tail rewards holding; timing is measured only on the head.
            note.result = result == JudgeResult::Miss ? result : JudgeResult::Perfect;
            Emit({note.result, true, note.lane, 0.0f, 0.0f, 0, false, false, HitEventKind::HoldTail});
        }
    }
    std::erase_if(m_holds, [](const HoldState& hold) { return hold.finalized; });
    if (IsAborted()) return;
    for (auto& slider : m_sliders)
    {
        if (IsAborted()) return;
        auto& note = mouse[slider.noteIndex];
        if (m_mouseDown) slider.lastDownTimeMs = now;
        const bool down = m_autoPlay || m_mouseDown ||
            (slider.lastDownTimeMs >= 0 && now - slider.lastDownTimeMs <= SliderState::INPUT_GAP_TOLERANCE_MS);
        while (!slider.finalized)
        {
            if (IsAborted()) return;
            float x = m_x, y = m_y;
            if (m_autoPlay && slider.nextWaypointIndex < static_cast<int>(note.sliderPath.size()))
            {
                x = note.sliderPath[slider.nextWaypointIndex].first;
                y = note.sliderPath[slider.nextWaypointIndex].second;
                m_x = x; m_y = y;
            }
            const auto result = m_judge.UpdateSliderTracking(slider, note, now, x, y, down);
            if (result == JudgeResult::None) break;
            const auto& point = note.sliderPath[slider.nextWaypointIndex - 1];
            Emit({result, false, 0, point.first, point.second, 0, false, false, HitEventKind::SliderTick});
        }
        if (slider.finalized) note.result = slider.isMissed ? JudgeResult::Miss : slider.headResult;
    }
    std::erase_if(m_sliders, [](const SliderState& slider) { return slider.finalized; });
}

void PlaySession::Finish()
{
    if (!m_chart || IsAborted()) return;
    for (auto& note : m_chart->keyboardNotes)
    {
        if (IsAborted()) return;
        if (!note.isJudged) MissKeyboard(note);
    }
    for (auto& note : m_chart->mouseNotes)
    {
        if (IsAborted()) return;
        if (!note.isJudged) MissMouse(note);
    }
    for (const auto& hold : m_holds)
    {
        if (IsAborted()) return;
        auto& note = m_chart->keyboardNotes[hold.noteIndex];
        note.result = JudgeResult::Miss;
        Emit({JudgeResult::Miss, true, note.lane});
    }
    for (const auto& slider : m_sliders)
    {
        if (IsAborted()) return;
        auto& note = m_chart->mouseNotes[slider.noteIndex];
        note.result = JudgeResult::Miss;
        for (size_t i = slider.nextWaypointIndex; i < note.sliderPath.size(); ++i)
        {
            if (IsAborted()) return;
            Emit({JudgeResult::Miss, false, 0, note.sliderPath[i].first, note.sliderPath[i].second});
        }
    }
    m_holds.clear();
    m_sliders.clear();
}

PlaySessionSnapshot PlaySession::CaptureSnapshot() const
{
    PlaySessionSnapshot snapshot;
    snapshot.score = m_score.CaptureSnapshot();
    snapshot.holds = m_holds;
    snapshot.sliders = m_sliders;
    snapshot.recentLinks = m_recentLinks;
    snapshot.clickVectors = m_clickVectors;
    snapshot.hasLastInput = !m_recording.empty();
    if (snapshot.hasLastInput)
    {
        snapshot.lastInput = m_recording.back();
    }
    snapshot.modFlags = m_modFlags;
    snapshot.modSeed = m_modSeed;
    snapshot.abortReason = m_abortReason;
    snapshot.lanes = m_lanes;
    snapshot.modifierDownMs = m_modifierDownMs;
    snapshot.x = m_x;
    snapshot.y = m_y;
    snapshot.scaleX = m_scaleX;
    snapshot.scaleY = m_scaleY;
    snapshot.mouseDown = m_mouseDown;
    snapshot.rightMouseDown = m_rightMouseDown;
    snapshot.autoPlay = m_autoPlay;
    snapshot.time = m_time;
    snapshot.lastAdvanceMs = m_lastAdvanceMs;
    snapshot.total = m_total;
    snapshot.keyboardCursor = m_keyboardCursor;
    snapshot.mouseCursor = m_mouseCursor;

    if (m_chart)
    {
        snapshot.keyboardNotes.reserve(m_chart->keyboardNotes.size());
        for (const auto& note : m_chart->keyboardNotes)
        {
            snapshot.keyboardNotes.push_back(NoteJudgeState{ note.isJudged, note.result });
        }
        snapshot.mouseNotes.reserve(m_chart->mouseNotes.size());
        for (const auto& note : m_chart->mouseNotes)
        {
            snapshot.mouseNotes.push_back(NoteJudgeState{ note.isJudged, note.result });
        }
    }
    return snapshot;
}

void PlaySession::RestoreSnapshot(const PlaySessionSnapshot& snapshot)
{
    m_score.RestoreSnapshot(snapshot.score);
    m_holds = snapshot.holds;
    m_sliders = snapshot.sliders;
    m_recentLinks = snapshot.recentLinks;
    m_clickVectors = snapshot.clickVectors;
    m_recording.clear();
    if (snapshot.hasLastInput)
    {
        m_recording.push_back(snapshot.lastInput);
    }
    m_modFlags = snapshot.modFlags;
    m_modSeed = snapshot.modSeed;
    m_abortReason = snapshot.abortReason;
    m_lanes = snapshot.lanes;
    m_modifierDownMs = snapshot.modifierDownMs;
    m_x = snapshot.x;
    m_y = snapshot.y;
    SetPointerScale(snapshot.scaleX, snapshot.scaleY);
    m_mouseDown = snapshot.mouseDown;
    m_rightMouseDown = snapshot.rightMouseDown;
    m_autoPlay = snapshot.autoPlay;
    m_time = snapshot.time;
    m_lastAdvanceMs = snapshot.lastAdvanceMs;
    m_total = snapshot.total;
    m_keyboardCursor = snapshot.keyboardCursor;
    m_mouseCursor = snapshot.mouseCursor;

    if (m_chart)
    {
        const std::size_t kbCount = std::min(m_chart->keyboardNotes.size(), snapshot.keyboardNotes.size());
        for (std::size_t i = 0; i < kbCount; ++i)
        {
            auto& note = m_chart->keyboardNotes[i];
            note.isJudged = snapshot.keyboardNotes[i].isJudged;
            note.result = snapshot.keyboardNotes[i].result;
            note.renderY = 0.0f;
            note.alpha = (note.isJudged && note.result != JudgeResult::None) ? 0.0f : 1.0f;
        }
        const std::size_t msCount = std::min(m_chart->mouseNotes.size(), snapshot.mouseNotes.size());
        for (std::size_t i = 0; i < msCount; ++i)
        {
            auto& note = m_chart->mouseNotes[i];
            note.isJudged = snapshot.mouseNotes[i].isJudged;
            note.result = snapshot.mouseNotes[i].result;
            note.approachScale = 2.0f;
            note.alpha = (note.isJudged && note.result != JudgeResult::None) ? 0.0f : 1.0f;
        }
    }
}

} // namespace sakura::game
