// editor_core.cpp — 谱面编辑器核心状态实现

#include "editor_core.h"
#include "utils/encoding.h"
#include "utils/file_io.h"
#include "utils/utf8_path.h"
#include "game/chart_loader.h"
#if defined(SAKURA_APP_TARGET)
#include "audio/audio_manager.h"
#endif
#include "utils/logger.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <sstream>
#include <utility>

namespace fs   = std::filesystem;
using     json = nlohmann::json;

namespace sakura::editor
{

// ═════════════════════════════════════════════════════════════════════════════
// 辅助
// ═════════════════════════════════════════════════════════════════════════════

const char* EditorCore::NoteTypeToStr(sakura::game::NoteType t)
{
    switch (t)
    {
        case sakura::game::NoteType::Tap:    return "tap";
        case sakura::game::NoteType::Hold:   return "hold";
        case sakura::game::NoteType::Circle: return "circle";
        case sakura::game::NoteType::Slider: return "slider";
        default:                             return "tap";
    }
}

// ═════════════════════════════════════════════════════════════════════════════
// NewChart
// ═════════════════════════════════════════════════════════════════════════════

void EditorCore::NewChart(const std::string& chartId,
                          const std::string& title,
                          float  bpm,
                          int    offsetMs,
                          const std::string& diffName,
                          const std::string& diffFile,
                          const std::string& folderPath)
{
    m_chartInfo            = sakura::game::ChartInfo{};
    m_chartInfo.version    = 2;
    m_chartInfo.id         = chartId;
    m_chartInfo.title      = title;
    m_chartInfo.bpm        = bpm;
    m_chartInfo.offset     = offsetMs;
    const std::string normalizedFolder = folderPath.empty()
        ? std::string{}
        : sakura::utils::PathToUtf8(sakura::utils::Utf8ToPath(folderPath));
    m_chartInfo.folderPath = normalizedFolder;

    sakura::game::DifficultyInfo diff;
    diff.name      = diffName;
    diff.level     = 1.0f;
    diff.chartFile = diffFile;
    m_chartInfo.difficulties.push_back(diff);

    m_chartData           = sakura::game::ChartData{};
    m_chartData.version   = 2;

    sakura::game::TimingPoint tp;
    tp.time               = 0;
    tp.bpm                = bpm;
    tp.timeSigNumerator   = 4;
    tp.timeSigDenominator = 4;
    m_chartData.timingPoints.push_back(tp);

    m_folderPath        = normalizedFolder;
    m_diffFile          = diffFile;
    m_dirty             = false;
    ClearSelection();
    m_wipSliderActive   = false;
    m_wipSliderIndex    = -1;
    m_wipSlider         = {};
    m_currentTimeMs     = 0;
    m_playing           = false;
    m_history.Clear();

    LOG_INFO("[EditorCore] 新建谱面: id={} bpm={}", chartId, bpm);
}

// ═════════════════════════════════════════════════════════════════════════════
// LoadChart
// ═════════════════════════════════════════════════════════════════════════════

bool EditorCore::LoadChart(const std::string& folderPath,
                           const std::string& difficultyFile)
{
    const fs::path folderFs = sakura::utils::Utf8ToPath(folderPath);
    const std::string normalizedFolder = sakura::utils::PathToUtf8(folderFs);
    std::string infoPath = sakura::utils::PathToUtf8(folderFs / "info.json");
    std::string dataPath = sakura::utils::PathToUtf8(folderFs / sakura::utils::Utf8ToPath(difficultyFile));

    sakura::game::ChartLoader loader;
    auto infoOpt = loader.LoadChartInfo(infoPath);
    if (!infoOpt)
    {
        LOG_ERROR("[EditorCore] 无法加载 info.json: {}", infoPath);
        return false;
    }

    auto dataOpt = loader.LoadChartData(dataPath);
    if (!dataOpt)
    {
        LOG_ERROR("[EditorCore] 无法加载谱面数据: {}", dataPath);
        return false;
    }

    m_chartInfo            = std::move(*infoOpt);
    m_chartInfo.folderPath = normalizedFolder;
    m_chartData            = std::move(*dataOpt);
    m_folderPath           = normalizedFolder;
    m_diffFile            = difficultyFile;
    m_dirty               = false;
    ClearSelection();
    m_wipSliderActive     = false;
    m_wipSliderIndex      = -1;
    m_wipSlider           = {};
    m_currentTimeMs       = 0;
    m_playing             = false;
    m_history.Clear();

    LOG_INFO("[EditorCore] 已加载谱面: {} / {} ({} 个键盘音符)",
             m_chartInfo.title, difficultyFile,
             static_cast<int>(m_chartData.keyboardNotes.size()));
    return true;
}

// ═════════════════════════════════════════════════════════════════════════════
// SaveChart / SaveChartTo
// ═════════════════════════════════════════════════════════════════════════════

bool EditorCore::SaveChart()
{
    if (m_folderPath.empty() || m_diffFile.empty())
    {
        LOG_WARN("[EditorCore] SaveChart: 未设置路径");
        return false;
    }
    const fs::path targetPath = sakura::utils::Utf8ToPath(m_folderPath) / sakura::utils::Utf8ToPath(m_diffFile);
    return SaveChartTo(sakura::utils::PathToUtf8(targetPath));
}

bool EditorCore::SaveChartTo(const std::string& fullPath, bool activate)
{
    try
    {
        // 确保目录存在
        const fs::path p = sakura::utils::Utf8ToPath(fullPath);
        if (p.has_parent_path())
            fs::create_directories(p.parent_path());

        bool usesV3 = (m_chartData.version >= 3);
        for (const auto& n : m_chartData.keyboardNotes)
            if (n.lane >= 4 || n.linkId > 0) { usesV3 = true; break; }
        for (const auto& n : m_chartData.mouseNotes)
            if (n.linkId > 0 || n.requireLane >= 0) { usesV3 = true; break; }

        const bool usesV4 = (m_chartData.version >= 4)
                         || !m_chartData.stageEvents.empty()
                         || !m_chartData.lyrics.empty();

        json j;
        j["version"] = usesV4 ? 4 : (usesV3 ? 3 : m_chartData.version);

        // timing_points
        json tpArr = json::array();
        for (const auto& tp : m_chartData.timingPoints)
        {
            json t;
            t["time"]           = tp.time;
            t["bpm"]            = tp.bpm;
            t["time_signature"] = { tp.timeSigNumerator, tp.timeSigDenominator };
            tpArr.push_back(std::move(t));
        }
        j["timing_points"] = std::move(tpArr);

        // sv_points
        json svArr = json::array();
        for (const auto& sv : m_chartData.svPoints)
        {
            json s;
            s["time"]   = sv.time;
            s["speed"]  = sv.speed;
            s["easing"] = sv.easing;
            svArr.push_back(std::move(s));
        }
        j["sv_points"] = std::move(svArr);

        // keyboard_notes（按时间升序）
        json kbArr = json::array();
        auto sortedKb = m_chartData.keyboardNotes;
        std::sort(sortedKb.begin(), sortedKb.end(),
                  [](const auto& a, const auto& b){ return a.time < b.time; });
        for (const auto& n : sortedKb)
        {
            json note;
            note["time"]     = n.time;
            note["lane"]     = n.lane;
            note["type"]     = NoteTypeToStr(n.type);
            note["duration"] = n.duration;
            if (n.linkId > 0) note["link_id"] = n.linkId;
            kbArr.push_back(std::move(note));
        }
        j["keyboard_notes"] = std::move(kbArr);

        // mouse_notes
        json msArr = json::array();
        auto sortedMs = m_chartData.mouseNotes;
        std::sort(sortedMs.begin(), sortedMs.end(),
                  [](const auto& a, const auto& b){ return a.time < b.time; });
        for (const auto& n : sortedMs)
        {
            json note;
            note["time"] = n.time;
            note["x"]    = n.x;
            note["y"]    = n.y;
            note["type"] = NoteTypeToStr(n.type);
            note["slider_duration"] = n.sliderDuration;
            if (n.linkId > 0)       note["link_id"]      = n.linkId;
            if (n.requireLane >= 0) note["require_lane"] = n.requireLane;
            if (!n.sliderPath.empty())
            {
                json pathArr = json::array();
                for (const auto& pt : n.sliderPath)
                    pathArr.push_back({ pt.first, pt.second });
                note["slider_path"] = std::move(pathArr);
            }
            msArr.push_back(std::move(note));
        }
        j["mouse_notes"] = std::move(msArr);

        auto sortedStageEvents = m_chartData.stageEvents;
        if (!sortedStageEvents.empty())
        {
            std::stable_sort(sortedStageEvents.begin(), sortedStageEvents.end(),
                             [](const auto& a, const auto& b) { return a.time < b.time; });
            json evArr = json::array();
            for (const auto& ev : sortedStageEvents)
            {
                json item;
                item["time"]      = ev.time;
                item["duration"]  = ev.duration;
                item["type"]      = ev.type;
                item["intensity"] = ev.intensity;
                item["color"]     = { ev.colorR, ev.colorG, ev.colorB };
                evArr.push_back(std::move(item));
            }
            j["stage_events"] = std::move(evArr);
        }

        auto sortedLyrics = m_chartData.lyrics;
        if (!sortedLyrics.empty())
        {
            std::stable_sort(sortedLyrics.begin(), sortedLyrics.end(),
                             [](const auto& a, const auto& b) { return a.time < b.time; });
            json lyArr = json::array();
            for (const auto& line : sortedLyrics)
            {
                json item;
                item["time"]     = line.time;
                item["end_time"] = line.endTime;
                item["text"]     = line.text;
                item["sub_text"] = line.subText;
                lyArr.push_back(std::move(item));
            }
            j["lyrics"] = std::move(lyArr);
        }

        auto sortedBookmarks = m_chartData.bookmarks;
        if (!sortedBookmarks.empty())
        {
            std::stable_sort(sortedBookmarks.begin(), sortedBookmarks.end(),
                             [](const auto& a, const auto& b) { return a.timeMs < b.timeMs; });
            json bmArr = json::array();
            for (const auto& bm : sortedBookmarks)
            {
                json item;
                item["timeMs"]     = bm.timeMs;
                item["label"]      = bm.label;
                item["colorIndex"] = static_cast<int>(bm.colorIndex);
                bmArr.push_back(std::move(item));
            }
            j["bookmarks"] = std::move(bmArr);
        }

        auto checked = m_chartData;
        checked.version = j["version"].get<int>();
        checked.keyboardNotes = sortedKb;
        checked.mouseNotes = sortedMs;
        checked.stageEvents = std::move(sortedStageEvents);
        checked.lyrics = std::move(sortedLyrics);
        checked.bookmarks = std::move(sortedBookmarks);
        sakura::game::ChartLoader loader;
        if(!loader.ValidateChartData(checked)) return false;

        const int kbSorted=static_cast<int>(sortedKb.size()),mouseSorted=static_cast<int>(sortedMs.size());
        if(activate) {
            const auto file=sakura::utils::PathToUtf8(p.filename());
            auto info=m_chartInfo;
            auto it=std::find_if(info.difficulties.begin(),info.difficulties.end(),[&](const auto& d){return d.chartFile==file;});
            if(it==info.difficulties.end()){
                sakura::game::DifficultyInfo diff;diff.name=sakura::utils::PathToUtf8(p.stem());diff.chartFile=file;info.difficulties.push_back(diff);it=std::prev(info.difficulties.end());
            }
            it->noteCount=kbSorted;it->mouseNoteCount=mouseSorted;
            it->holdCount=static_cast<int>(std::count_if(sortedKb.begin(),sortedKb.end(),[](const auto& n){return n.type==sakura::game::NoteType::Hold;}));
            it->thumbCount=static_cast<int>(std::count_if(sortedKb.begin(),sortedKb.end(),[](const auto& n){return n.lane==sakura::game::kThumbLaneIndex;}));
            it->synergyCount=static_cast<int>(std::count_if(sortedKb.begin(),sortedKb.end(),[](const auto& n){return n.linkId>0;})) +
                             static_cast<int>(std::count_if(sortedMs.begin(),sortedMs.end(),[](const auto& n){return n.linkId>0 || n.requireLane>=0;}));
            const auto infoPath=p.parent_path()/"info.json";
            json meta;
            if(fs::exists(infoPath)){
                std::string rawMeta;
                if(!sakura::utils::ReadFileBytes(infoPath,rawMeta))return false;
                meta=json::parse(sakura::utils::NormalizeToUtf8(rawMeta));
            }
            else meta={{"version",usesV4?4:(usesV3?3:2)},{"id",info.id},{"title",info.title},{"artist",info.artist},{"charter",info.charter},
                {"bpm",info.bpm},{"offset",info.offset},{"music_file",info.musicFile},{"cover_file",info.coverFile},
                {"background_file",info.backgroundFile},{"preview_time",info.previewTime}};
            if(usesV4) meta["version"] = std::max(4, meta.value("version", 2));
            else if(usesV3) meta["version"] = std::max(3, meta.value("version", 2));
            info.version = meta.value("version", info.version);
            meta["bpm"]=info.bpm;meta["offset"]=info.offset;meta["title"]=info.title;meta["artist"]=info.artist;
            meta["difficulties"]=json::array();
            for(const auto& diff:info.difficulties)meta["difficulties"].push_back({{"name",diff.name},{"level",diff.level},
                {"chart_file",diff.chartFile},{"note_count",diff.noteCount},{"hold_count",diff.holdCount},
                {"mouse_note_count",diff.mouseNoteCount},{"thumb_count",diff.thumbCount},{"synergy_count",diff.synergyCount}});
            const bool existed=fs::exists(p);
            std::string previous;
            if(existed && !sakura::utils::ReadFileBytes(p,previous))return false;
            if(!sakura::utils::AtomicWrite(p,j.dump(2)))return false;
            if(!sakura::utils::AtomicWrite(infoPath,meta.dump(2))){
                if(existed)sakura::utils::AtomicWrite(p,previous);
                else {std::error_code ec;fs::remove(p,ec);}
                return false;
            }
            m_chartInfo=std::move(info);m_folderPath=sakura::utils::PathToUtf8(p.parent_path());m_chartInfo.folderPath=m_folderPath;m_diffFile=file;
            m_dirty=false;
        }
        else if(!sakura::utils::AtomicWrite(p,j.dump(2)))return false;
        LOG_INFO("[EditorCore] 已保存谱面到: {} (KB={}, Mouse={})",
                 fullPath, kbSorted, mouseSorted);
        return true;
    }
    catch (const std::exception& e)
    {
        LOG_ERROR("[EditorCore] 保存失败: {}", e.what());
        return false;
    }
}

// ═════════════════════════════════════════════════════════════════════════════
// 时间 / 节拍工具
// ═════════════════════════════════════════════════════════════════════════════

float EditorCore::GetBpmAt(int timeMs) const
{
    float bpm = 120.0f;
    for (const auto& tp : m_chartData.timingPoints)
    {
        if (tp.time <= timeMs)
            bpm = tp.bpm;
        else
            break;
    }
    return bpm > 0.0f ? bpm : 120.0f;
}

float EditorCore::GetBeatIntervalMs(int timeMs) const
{
    float bpm = GetBpmAt(timeMs);
    return 60000.0f / bpm;  // ms per beat
}

int EditorCore::QuantizeTime(int timeMs) const
{
    // 找当前 timing section 的起始时间
    int   sectionStart = 0;
    float sectionBpm   = GetBpmAt(0);

    for (const auto& tp : m_chartData.timingPoints)
    {
        if (tp.time <= timeMs)
        {
            sectionStart = tp.time;
            sectionBpm   = tp.bpm;
        }
        else
            break;
    }

    float beatMs      = 60000.0f / sectionBpm;
    float subdivMs    = beatMs / static_cast<float>(m_beatSnap);
    float offsetFromSection = static_cast<float>(timeMs - sectionStart);
    float snapped       = std::round(offsetFromSection / subdivMs) * subdivMs;
    return sectionStart + static_cast<int>(snapped);
}

void EditorCore::SetBeatSnap(int snap)
{
    // 合法值：1, 2, 4, 8, 16
    if (snap < 1) snap = 1;
    if (snap > 16) snap = 16;
    // 找最近的有效值
    const int valid[] = { 1, 2, 4, 8, 16 };
    int best = 4;
    int bestDist = 999;
    for (int v : valid)
    {
        int dist = std::abs(v - snap);
        if (dist < bestDist) { bestDist = dist; best = v; }
    }
    m_beatSnap = best;
}

// ═════════════════════════════════════════════════════════════════════════════
// 音符 CRUD
// ═════════════════════════════════════════════════════════════════════════════

bool EditorCore::PlaceKeyboardNote(int timeMs, int lane, int durationMs)
{
    if (lane < 0 || lane > 4) return false;

    // 判断是否与现有音符重叠（同 lane、时间差 ≤ 1ms）
    if (FindKeyboardNote(timeMs, lane, 1) != -1)
        return false;

    sakura::game::KeyboardNote note;
    note.time = timeMs;
    note.lane = lane;

    // 根据当前工具设置类型
    switch (m_noteTool)
    {
        case NoteToolType::Tap:
            note.type = sakura::game::NoteType::Tap;
            break;
        case NoteToolType::Hold:
            note.type     = sakura::game::NoteType::Hold;
            // 使用传入的 duration，否则默认 1 拍
            note.duration = (durationMs > 0)
                ? durationMs
                : static_cast<int>(GetBeatIntervalMs(timeMs));
            break;
        default:
            note.type = sakura::game::NoteType::Tap;
    }

    // 通过命令系统执行（支持撤销）
    m_history.Execute(std::make_unique<PlaceNoteCommand>(note), *this);
    m_dirty = true;

    LOG_DEBUG("[EditorCore] 放置音符: time={} lane={}", timeMs, lane);
    return true;
}

bool EditorCore::DeleteKeyboardNote(int index)
{
    if (index < 0 || index >= static_cast<int>(m_chartData.keyboardNotes.size()))
        return false;

    // 保存将被删除的音符数据，通过命令系统执行（支持撤销）
    const auto savedNote = m_chartData.keyboardNotes[index];
    m_history.Execute(std::make_unique<DeleteNoteCommand>(index, savedNote), *this);
    m_dirty = true;

    auto it = std::lower_bound(m_selectedKbNotes.begin(), m_selectedKbNotes.end(), index);
    if (it != m_selectedKbNotes.end() && *it == index)
        it = m_selectedKbNotes.erase(it);
    for (; it != m_selectedKbNotes.end(); ++it)
        --(*it);

    return true;
}

// ═════════════════════════════════════════════════════════════════════════════
// Raw 音符操作（供 EditorCommand 子类调用）
// ═════════════════════════════════════════════════════════════════════════════

int EditorCore::RawAddNote(const sakura::game::KeyboardNote& note)
{
    auto& notes = m_chartData.keyboardNotes;
    // 按时间（次按 lane）升序插入，保持有序
    auto it = std::lower_bound(notes.begin(), notes.end(), note,
        [](const sakura::game::KeyboardNote& a, const sakura::game::KeyboardNote& b) {
            return a.time < b.time || (a.time == b.time && a.lane < b.lane);
        });
    // 在 insert 之前计算索引，因为 insert 会使迭代器失效
    int index = static_cast<int>(it - notes.begin());
    notes.insert(notes.begin() + index, note);
    return index;
}

void EditorCore::RawInsertNoteAt(int index, const sakura::game::KeyboardNote& note)
{
    auto& notes = m_chartData.keyboardNotes;
    if (index < 0) index = 0;
    if (index > static_cast<int>(notes.size()))
        index = static_cast<int>(notes.size());
    notes.insert(notes.begin() + index, note);
}

void EditorCore::RawRemoveNote(int index)
{
    auto& notes = m_chartData.keyboardNotes;
    if (index < 0 || index >= static_cast<int>(notes.size())) return;
    notes.erase(notes.begin() + index);
}

void EditorCore::RawModifyNote(int index, const sakura::game::KeyboardNote& note)
{
    auto& notes = m_chartData.keyboardNotes;
    if (index < 0 || index >= static_cast<int>(notes.size())) return;
    notes[index] = note;
}

int EditorCore::FindKeyboardNote(int timeMs, int lane, int toleranceMs) const
{
    int bestIdx  = -1;
    int bestDist = toleranceMs + 1;

    for (int i = 0; i < static_cast<int>(m_chartData.keyboardNotes.size()); ++i)
    {
        const auto& n = m_chartData.keyboardNotes[i];
        if (n.lane != lane) continue;
        int dist = std::abs(n.time - timeMs);
        if (dist <= toleranceMs && dist < bestDist)
        {
            bestDist = dist;
            bestIdx  = i;
        }
    }
    return bestIdx;
}

// ═════════════════════════════════════════════════════════════════════════════
// 播放控制
// ═════════════════════════════════════════════════════════════════════════════

int EditorCore::GetTotalDurationMs() const
{
    int maxTime = 0;
    for (const auto& n : m_chartData.keyboardNotes)
        maxTime = std::max(maxTime, n.time + n.duration);
    for (const auto& n : m_chartData.mouseNotes)
        maxTime = std::max(maxTime, n.time + n.sliderDuration);
    for (const auto& ev : m_chartData.stageEvents)
        maxTime = std::max(maxTime, ev.time + std::max(0, ev.duration));
    for (const auto& line : m_chartData.lyrics)
        maxTime = std::max(maxTime, std::max(line.time, line.endTime));
    for (const auto& bm : m_chartData.bookmarks)
        maxTime = std::max(maxTime, bm.timeMs);
    return maxTime + 2000;
}

void EditorCore::SetCurrentTimeMs(int ms)
{
    m_currentTimeMs = std::max(0, ms);

#if defined(SAKURA_APP_TARGET)
    auto& audio = sakura::audio::AudioManager::GetInstance();
    if (audio.IsPlaying() || audio.IsPaused())
    {
        double musicSeconds = std::max(
            0.0,
            static_cast<double>(m_currentTimeMs - m_chartInfo.offset) / 1000.0);
        audio.SetMusicPosition(musicSeconds);
    }
#endif
}

void EditorCore::TogglePlayback()
{
    if (m_playing)
    {
        m_playing = false;
#if defined(SAKURA_APP_TARGET)
        sakura::audio::AudioManager::GetInstance().PauseMusic();
#endif
        LOG_DEBUG("[EditorCore] 暂停播放 @ {}ms", m_currentTimeMs);
    }
    else
    {
        m_playing = true;
#if defined(SAKURA_APP_TARGET)
        // 尝试跳转并播放
        auto& audio = sakura::audio::AudioManager::GetInstance();
        double musicSeconds = std::max(
            0.0,
            static_cast<double>(m_currentTimeMs - m_chartInfo.offset) / 1000.0);
        audio.SetMusicPosition(musicSeconds);
        audio.ResumeMusic();
#endif
        LOG_DEBUG("[EditorCore] 开始播放 @ {}ms", m_currentTimeMs);
    }
}

void EditorCore::StopPlayback()
{
    if (m_playing)
    {
        m_playing = false;
#if defined(SAKURA_APP_TARGET)
        sakura::audio::AudioManager::GetInstance().StopMusic();
#endif
    }
}

void EditorCore::Update(float dt)
{
    if (!m_playing) return;

#if defined(SAKURA_APP_TARGET)
    // 从音频管理器同步当前播放时间
    double posSec = sakura::audio::AudioManager::GetInstance().GetMusicPosition();
    if (posSec >= 0.0)
    {
        m_currentTimeMs = static_cast<int>(posSec * 1000.0)
                        + m_chartInfo.offset;
    }
    else
    {
        // 音频管理器不可用，手动推进
        m_currentTimeMs += static_cast<int>(dt * 1000.0f);
    }
#else
    m_currentTimeMs += static_cast<int>(dt * 1000.0f);
#endif
}

// ═════════════════════════════════════════════════════════════════════════════
// 撤销/重做
// ═════════════════════════════════════════════════════════════════════════════

void EditorCore::Undo()
{
    if (!m_history.CanUndo()) return;
    std::string desc = m_history.GetUndoDescription();
    m_history.Undo(*this);
    m_dirty = true;
    ClearSelection();
    LOG_DEBUG("[EditorCore] Undo: {}", desc);
}

void EditorCore::Redo()
{
    if (!m_history.CanRedo()) return;
    std::string desc = m_history.GetRedoDescription();
    m_history.Redo(*this);
    m_dirty = true;
    ClearSelection();
    LOG_DEBUG("[EditorCore] Redo: {}", desc);
}

void EditorCore::ExecuteCommand(std::unique_ptr<EditorCommand> cmd)
{
    if (!cmd) return;
    m_history.Execute(std::move(cmd), *this);
    m_dirty = true;
    LOG_DEBUG("[EditorCore] ExecuteCommand");
}

// ═════════════════════════════════════════════════════════════════════════════
// 鼠标音符 CRUD
// ═════════════════════════════════════════════════════════════════════════════

bool EditorCore::PlaceMouseNote(int timeMs, float nx, float ny, sakura::game::NoteType type)
{
    sakura::game::MouseNote note;
    note.time = timeMs;
    note.x    = std::clamp(nx, 0.0f, 1.0f);
    note.y    = std::clamp(ny, 0.0f, 1.0f);
    note.type = type;

    m_history.Execute(std::make_unique<PlaceMouseNoteCommand>(note), *this);
    m_dirty = true;

    LOG_DEBUG("[EditorCore] 放置鼠标音符: time={} ({:.2f},{:.2f})", timeMs, nx, ny);
    return true;
}

bool EditorCore::DeleteMouseNote(int index)
{
    if (index < 0 || index >= static_cast<int>(m_chartData.mouseNotes.size()))
        return false;

    const auto savedNote = m_chartData.mouseNotes[index];
    m_history.Execute(std::make_unique<DeleteMouseNoteCommand>(index, savedNote), *this);
    m_dirty = true;

    auto it = std::lower_bound(m_selectedMouseNotes.begin(), m_selectedMouseNotes.end(), index);
    if (it != m_selectedMouseNotes.end() && *it == index)
        it = m_selectedMouseNotes.erase(it);
    for (; it != m_selectedMouseNotes.end(); ++it)
        --(*it);

    return true;
}

int EditorCore::FindMouseNote(int timeMs, float nx, float ny, int toleranceMs, float toleranceXY) const
{
    const auto& notes = m_chartData.mouseNotes;
    int bestIdx  = -1;
    int bestDist = toleranceMs + 1;

    for (int i = 0; i < static_cast<int>(notes.size()); ++i)
    {
        const auto& n = notes[i];
        int timeDist = std::abs(n.time - timeMs);
        if (timeDist > toleranceMs) continue;

        float dx = n.x - nx;
        float dy = n.y - ny;
        float xyDist = std::sqrt(dx * dx + dy * dy);
        if (xyDist > toleranceXY) continue;

        if (timeDist < bestDist)
        {
            bestDist = timeDist;
            bestIdx  = i;
        }
    }
    return bestIdx;
}

bool EditorCore::StartSlider(int timeMs, float nx, float ny)
{
    if (m_wipSliderActive) return false;  // 已有进行中的 Slider

    m_wipSlider              = sakura::game::MouseNote{};
    m_wipSlider.time         = timeMs;
    m_wipSlider.x            = std::clamp(nx, 0.0f, 1.0f);
    m_wipSlider.y            = std::clamp(ny, 0.0f, 1.0f);
    m_wipSlider.type         = sakura::game::NoteType::Slider;
    m_wipSlider.sliderPath.push_back({ nx, ny });  // 第一个路径点

    m_wipSliderActive = true;
    m_wipSliderIndex  = -1;

    LOG_DEBUG("[EditorCore] 开始构建 Slider @ time={}", timeMs);
    return true;
}

void EditorCore::AddSliderPoint(float nx, float ny)
{
    if (!m_wipSliderActive) return;
    m_wipSlider.sliderPath.push_back({ std::clamp(nx, 0.0f, 1.0f),
                                        std::clamp(ny, 0.0f, 1.0f) });
    if (m_wipSlider.sliderPath.size() >= 2)
    {
        // 计算路径总长来估算 sliderDuration
        m_wipSlider.sliderDuration = static_cast<int>(m_wipSlider.sliderPath.size()) * 200;
    }
    LOG_DEBUG("[EditorCore] 添加 Slider 路径点: ({:.2f},{:.2f})", nx, ny);
}

void EditorCore::FinalizeSlider()
{
    if (!m_wipSliderActive) return;
    if (m_wipSlider.sliderPath.size() >= 2)
    {
        m_history.Execute(std::make_unique<PlaceMouseNoteCommand>(m_wipSlider), *this);
        m_dirty = true;
        LOG_DEBUG("[EditorCore] Slider 完成: {} 个路径点", static_cast<int>(m_wipSlider.sliderPath.size()));
    }
    m_wipSliderActive = false;
    m_wipSliderIndex  = -1;
    m_wipSlider       = {};
}

void EditorCore::CancelSlider()
{
    m_wipSliderActive = false;
    m_wipSliderIndex  = -1;
    m_wipSlider       = {};
    LOG_DEBUG("[EditorCore] 放弃 Slider 构建");
}

const sakura::game::MouseNote* EditorCore::GetWipSlider() const
{
    return m_wipSliderActive ? &m_wipSlider : nullptr;
}

// ═════════════════════════════════════════════════════════════════════════════
// Raw 鼠标音符操作
// ═════════════════════════════════════════════════════════════════════════════

int EditorCore::RawAddMouseNote(const sakura::game::MouseNote& note)
{
    auto& notes = m_chartData.mouseNotes;
    auto it = std::lower_bound(notes.begin(), notes.end(), note,
        [](const sakura::game::MouseNote& a, const sakura::game::MouseNote& b) {
            return a.time < b.time;
        });
    // 在 insert 之前计算索引，因为 insert 会使迭代器失效
    int index = static_cast<int>(it - notes.begin());
    notes.insert(notes.begin() + index, note);
    return index;
}

void EditorCore::RawInsertMouseNoteAt(int index, const sakura::game::MouseNote& note)
{
    auto& notes = m_chartData.mouseNotes;
    if (index < 0) index = 0;
    if (index > static_cast<int>(notes.size())) index = static_cast<int>(notes.size());
    notes.insert(notes.begin() + index, note);
}

void EditorCore::RawRemoveMouseNote(int index)
{
    auto& notes = m_chartData.mouseNotes;
    if (index < 0 || index >= static_cast<int>(notes.size())) return;
    notes.erase(notes.begin() + index);
}

void EditorCore::RawModifyMouseNote(int index, const sakura::game::MouseNote& note)
{
    auto& notes = m_chartData.mouseNotes;
    if (index < 0 || index >= static_cast<int>(notes.size())) return;
    notes[index] = note;
}

// ═════════════════════════════════════════════════════════════════════════════
// Chart v4 舞台演出事件与双语歌词操作
// ═════════════════════════════════════════════════════════════════════════════

void EditorCore::AddStageEvent(const sakura::game::StageEvent& ev)
{
    auto& events = m_chartData.stageEvents;
    auto it = std::upper_bound(events.begin(), events.end(), ev,
        [](const sakura::game::StageEvent& a, const sakura::game::StageEvent& b) {
            return a.time < b.time;
        });
    events.insert(it, ev);
    m_dirty = true;
    LOG_DEBUG("[EditorCore] 添加舞台演出事件: time={} type={}", ev.time, ev.type);
}

void EditorCore::AddLyricLine(const sakura::game::LyricLine& line)
{
    auto& lyrics = m_chartData.lyrics;
    auto it = std::upper_bound(lyrics.begin(), lyrics.end(), line,
        [](const sakura::game::LyricLine& a, const sakura::game::LyricLine& b) {
            return a.time < b.time;
        });
    lyrics.insert(it, line);
    m_dirty = true;
    LOG_DEBUG("[EditorCore] 添加双语歌词: time={} endTime={}", line.time, line.endTime);
}

// ═════════════════════════════════════════════════════════════════════════════
// 双区多选与矩形框选
// ═════════════════════════════════════════════════════════════════════════════

void EditorCore::SelectKeyboardNote(int index)
{
    if (index >= 0 && index < static_cast<int>(m_chartData.keyboardNotes.size()))
    {
        m_selectedKbNotes = { index };
        m_selectedMouseNotes.clear();
    }
    else
    {
        m_selectedKbNotes.clear();
    }
}

void EditorCore::SelectMouseNote(int index)
{
    if (index >= 0 && index < static_cast<int>(m_chartData.mouseNotes.size()))
    {
        m_selectedMouseNotes = { index };
        m_selectedKbNotes.clear();
    }
    else
    {
        m_selectedMouseNotes.clear();
    }
}

void EditorCore::ClearSelection()
{
    m_selectedKbNotes.clear();
    m_selectedMouseNotes.clear();
}

bool EditorCore::IsKbNoteSelected(int index) const noexcept
{
    return index >= 0 && std::binary_search(m_selectedKbNotes.begin(), m_selectedKbNotes.end(), index);
}

bool EditorCore::IsMouseNoteSelected(int index) const noexcept
{
    return index >= 0 && std::binary_search(m_selectedMouseNotes.begin(), m_selectedMouseNotes.end(), index);
}

void EditorCore::ToggleKeyboardNoteSelection(int index)
{
    if (index < 0 || index >= static_cast<int>(m_chartData.keyboardNotes.size()))
        return;

    auto it = std::lower_bound(m_selectedKbNotes.begin(), m_selectedKbNotes.end(), index);
    if (it != m_selectedKbNotes.end() && *it == index)
        m_selectedKbNotes.erase(it);
    else
        m_selectedKbNotes.insert(it, index);
}

void EditorCore::ToggleMouseNoteSelection(int index)
{
    if (index < 0 || index >= static_cast<int>(m_chartData.mouseNotes.size()))
        return;

    auto it = std::lower_bound(m_selectedMouseNotes.begin(), m_selectedMouseNotes.end(), index);
    if (it != m_selectedMouseNotes.end() && *it == index)
        m_selectedMouseNotes.erase(it);
    else
        m_selectedMouseNotes.insert(it, index);
}

void EditorCore::SelectKeyboardNotesInBox(int minTimeMs, int maxTimeMs,
                                          int minLane, int maxLane,
                                          bool additive)
{
    if (minTimeMs > maxTimeMs) std::swap(minTimeMs, maxTimeMs);
    if (minLane > maxLane)     std::swap(minLane, maxLane);

    if (!additive)
        m_selectedKbNotes.clear();

    const auto& notes = m_chartData.keyboardNotes;
    for (int i = 0; i < static_cast<int>(notes.size()); ++i)
    {
        const auto& n = notes[static_cast<size_t>(i)];
        if (n.lane < minLane || n.lane > maxLane) continue;
        if (n.time < minTimeMs || n.time > maxTimeMs) continue;

        auto it = std::lower_bound(m_selectedKbNotes.begin(), m_selectedKbNotes.end(), i);
        if (it == m_selectedKbNotes.end() || *it != i)
            m_selectedKbNotes.insert(it, i);
    }
}

void EditorCore::SelectMouseNotesInBox(int minTimeMs, int maxTimeMs,
                                       float minNX, float maxNX,
                                       float minNY, float maxNY,
                                       bool additive)
{
    if (minTimeMs > maxTimeMs) std::swap(minTimeMs, maxTimeMs);
    if (minNX > maxNX)         std::swap(minNX, maxNX);
    if (minNY > maxNY)         std::swap(minNY, maxNY);

    if (!additive)
        m_selectedMouseNotes.clear();

    const auto& notes = m_chartData.mouseNotes;
    for (int i = 0; i < static_cast<int>(notes.size()); ++i)
    {
        const auto& n = notes[static_cast<size_t>(i)];
        if (n.time < minTimeMs || n.time > maxTimeMs) continue;
        if (n.x < minNX || n.x > maxNX) continue;
        if (n.y < minNY || n.y > maxNY) continue;

        auto it = std::lower_bound(m_selectedMouseNotes.begin(), m_selectedMouseNotes.end(), i);
        if (it == m_selectedMouseNotes.end() || *it != i)
            m_selectedMouseNotes.insert(it, i);
    }
}

void EditorCore::SelectAllNotes()
{
    m_selectedKbNotes.resize(m_chartData.keyboardNotes.size());
    for (int i = 0; i < static_cast<int>(m_chartData.keyboardNotes.size()); ++i)
        m_selectedKbNotes[static_cast<size_t>(i)] = i;

    m_selectedMouseNotes.resize(m_chartData.mouseNotes.size());
    for (int i = 0; i < static_cast<int>(m_chartData.mouseNotes.size()); ++i)
        m_selectedMouseNotes[static_cast<size_t>(i)] = i;
}

int EditorCore::DeleteSelection()
{
    if (!HasAnySelection()) return 0;

    std::vector<sakura::game::KeyboardNote> newKbNotes;
    newKbNotes.reserve(m_chartData.keyboardNotes.size());
    int deletedCount = 0;

    for (int i = 0; i < static_cast<int>(m_chartData.keyboardNotes.size()); ++i)
    {
        if (IsKbNoteSelected(i))
            ++deletedCount;
        else
            newKbNotes.push_back(m_chartData.keyboardNotes[static_cast<size_t>(i)]);
    }

    std::vector<sakura::game::MouseNote> newMouseNotes;
    newMouseNotes.reserve(m_chartData.mouseNotes.size());
    for (int i = 0; i < static_cast<int>(m_chartData.mouseNotes.size()); ++i)
    {
        if (IsMouseNoteSelected(i))
            ++deletedCount;
        else
            newMouseNotes.push_back(m_chartData.mouseNotes[static_cast<size_t>(i)]);
    }

    if (deletedCount <= 0)
    {
        ClearSelection();
        return 0;
    }

    m_history.Execute(std::make_unique<ReplaceChartNotesCommand>(
        m_chartData.keyboardNotes, m_chartData.mouseNotes,
        std::move(newKbNotes), std::move(newMouseNotes),
        "批量删除选中音符"), *this);
    ClearSelection();
    m_dirty = true;
    return deletedCount;
}

// ═════════════════════════════════════════════════════════════════════════════
// 可撤销批处理操作与剪贴板
// ═════════════════════════════════════════════════════════════════════════════

int EditorCore::QuantizeToMeasure(int timeMs) const
{
    int   sectionStart = 0;
    float sectionBpm   = GetBpmAt(0);
    int   sigNum       = 4;
    int   sigDen       = 4;

    for (const auto& tp : m_chartData.timingPoints)
    {
        if (tp.time <= timeMs)
        {
            sectionStart = tp.time;
            sectionBpm   = tp.bpm > 0.0f ? tp.bpm : 120.0f;
            sigNum       = tp.timeSigNumerator > 0 ? tp.timeSigNumerator : 4;
            sigDen       = tp.timeSigDenominator > 0 ? tp.timeSigDenominator : 4;
        }
        else
        {
            break;
        }
    }

    const float beatMs    = 60000.0f / sectionBpm;
    const float measureMs = std::max(1.0f, beatMs * static_cast<float>(sigNum) * (4.0f / static_cast<float>(sigDen)));
    const float offsetFromSection = static_cast<float>(timeMs - sectionStart);
    const float snapped = std::round(offsetFromSection / measureMs) * measureMs;
    return std::max(0, sectionStart + static_cast<int>(std::lround(snapped)));
}

bool EditorCore::CopySelection()
{
    if (!HasAnySelection()) return false;

    std::vector<sakura::game::KeyboardNote> copiedKb;
    std::vector<sakura::game::MouseNote>    copiedMs;
    int anchorMs = std::numeric_limits<int>::max();

    for (int idx : m_selectedKbNotes)
    {
        if (idx >= 0 && idx < static_cast<int>(m_chartData.keyboardNotes.size()))
        {
            const auto& n = m_chartData.keyboardNotes[static_cast<size_t>(idx)];
            anchorMs = std::min(anchorMs, n.time);
            copiedKb.push_back(n);
        }
    }

    for (int idx : m_selectedMouseNotes)
    {
        if (idx >= 0 && idx < static_cast<int>(m_chartData.mouseNotes.size()))
        {
            const auto& n = m_chartData.mouseNotes[static_cast<size_t>(idx)];
            anchorMs = std::min(anchorMs, n.time);
            copiedMs.push_back(n);
        }
    }

    if (copiedKb.empty() && copiedMs.empty())
        return false;

    m_clipboard.hasData    = true;
    m_clipboard.anchorMs   = anchorMs;
    m_clipboard.kbNotes    = std::move(copiedKb);
    m_clipboard.mouseNotes = std::move(copiedMs);
    return true;
}

bool EditorCore::HasClipboard() const noexcept
{
    return m_clipboard.hasData && (!m_clipboard.kbNotes.empty() || !m_clipboard.mouseNotes.empty());
}

int EditorCore::PasteSelection(bool snapToMeasure)
{
    if (!HasClipboard()) return 0;

    constexpr int kMaxChartTimeMs = 3600000;
    const int baseMs = snapToMeasure
        ? QuantizeToMeasure(m_currentTimeMs)
        : std::max(0, QuantizeTime(m_currentTimeMs));

    int maxLinkId = 0;
    for (const auto& n : m_chartData.keyboardNotes)
        maxLinkId = std::max(maxLinkId, n.linkId);
    for (const auto& n : m_chartData.mouseNotes)
        maxLinkId = std::max(maxLinkId, n.linkId);

    std::map<int, int> linkRemap;
    auto remapLinkId = [&](int oldId) -> int {
        if (oldId <= 0) return 0;
        auto it = linkRemap.find(oldId);
        if (it != linkRemap.end()) return it->second;
        const int freshId = ++maxLinkId;
        linkRemap.emplace(oldId, freshId);
        return freshId;
    };

    struct TaggedKb { sakura::game::KeyboardNote note; bool selected = false; };
    struct TaggedMs { sakura::game::MouseNote    note; bool selected = false; };

    std::vector<TaggedKb> taggedKb;
    taggedKb.reserve(m_chartData.keyboardNotes.size() + m_clipboard.kbNotes.size());
    for (const auto& n : m_chartData.keyboardNotes)
        taggedKb.push_back({ n, false });

    std::vector<TaggedMs> taggedMs;
    taggedMs.reserve(m_chartData.mouseNotes.size() + m_clipboard.mouseNotes.size());
    for (const auto& n : m_chartData.mouseNotes)
        taggedMs.push_back({ n, false });

    int pastedCount = 0;
    for (const auto& src : m_clipboard.kbNotes)
    {
        auto cand = src;
        const long long shifted = static_cast<long long>(baseMs)
                                + static_cast<long long>(src.time - m_clipboard.anchorMs);
        cand.time = static_cast<int>(std::clamp<long long>(shifted, 0, kMaxChartTimeMs));
        if (cand.duration > kMaxChartTimeMs - cand.time)
            cand.duration = std::max(0, kMaxChartTimeMs - cand.time);

        const bool duplicate = std::any_of(taggedKb.begin(), taggedKb.end(),
            [&](const TaggedKb& item) {
                return item.note.lane == cand.lane && item.note.time == cand.time;
            });
        if (duplicate) continue;

        cand.linkId = remapLinkId(src.linkId);
        taggedKb.push_back({ cand, true });
        ++pastedCount;
    }

    for (const auto& src : m_clipboard.mouseNotes)
    {
        auto cand = src;
        const long long shifted = static_cast<long long>(baseMs)
                                + static_cast<long long>(src.time - m_clipboard.anchorMs);
        cand.time = static_cast<int>(std::clamp<long long>(shifted, 0, kMaxChartTimeMs));
        if (cand.sliderDuration > kMaxChartTimeMs - cand.time)
            cand.sliderDuration = std::max(0, kMaxChartTimeMs - cand.time);

        const bool duplicate = std::any_of(taggedMs.begin(), taggedMs.end(),
            [&](const TaggedMs& item) {
                return item.note.time == cand.time
                    && std::abs(item.note.x - cand.x) < 1e-4f
                    && std::abs(item.note.y - cand.y) < 1e-4f;
            });
        if (duplicate) continue;

        cand.linkId = remapLinkId(src.linkId);
        taggedMs.push_back({ std::move(cand), true });
        ++pastedCount;
    }

    if (pastedCount <= 0)
        return 0;

    std::stable_sort(taggedKb.begin(), taggedKb.end(),
        [](const TaggedKb& a, const TaggedKb& b) {
            return a.note.time < b.note.time
                || (a.note.time == b.note.time && a.note.lane < b.note.lane);
        });
    std::stable_sort(taggedMs.begin(), taggedMs.end(),
        [](const TaggedMs& a, const TaggedMs& b) {
            return a.note.time < b.note.time;
        });

    std::vector<sakura::game::KeyboardNote> newKbNotes;
    newKbNotes.reserve(taggedKb.size());
    std::vector<int> nextSelKb;
    for (int i = 0; i < static_cast<int>(taggedKb.size()); ++i)
    {
        if (taggedKb[static_cast<size_t>(i)].selected)
            nextSelKb.push_back(i);
        newKbNotes.push_back(std::move(taggedKb[static_cast<size_t>(i)].note));
    }

    std::vector<sakura::game::MouseNote> newMouseNotes;
    newMouseNotes.reserve(taggedMs.size());
    std::vector<int> nextSelMs;
    for (int i = 0; i < static_cast<int>(taggedMs.size()); ++i)
    {
        if (taggedMs[static_cast<size_t>(i)].selected)
            nextSelMs.push_back(i);
        newMouseNotes.push_back(std::move(taggedMs[static_cast<size_t>(i)].note));
    }

    m_history.Execute(std::make_unique<ReplaceChartNotesCommand>(
        m_chartData.keyboardNotes, m_chartData.mouseNotes,
        std::move(newKbNotes), std::move(newMouseNotes),
        "粘贴选中音符"), *this);
    m_selectedKbNotes    = std::move(nextSelKb);
    m_selectedMouseNotes = std::move(nextSelMs);
    m_dirty              = true;
    return pastedCount;
}

bool EditorCore::MirrorSelectionHorizontal()
{
    if (!HasAnySelection()) return false;

    struct TaggedKb { sakura::game::KeyboardNote note; bool selected = false; };
    std::vector<TaggedKb> taggedKb;
    taggedKb.reserve(m_chartData.keyboardNotes.size());
    bool anyValid = false;

    for (int i = 0; i < static_cast<int>(m_chartData.keyboardNotes.size()); ++i)
    {
        auto n = m_chartData.keyboardNotes[static_cast<size_t>(i)];
        const bool sel = IsKbNoteSelected(i);
        if (sel)
        {
            anyValid = true;
            if (n.lane >= 0 && n.lane <= 3)
                n.lane = 3 - n.lane;
        }
        taggedKb.push_back({ n, sel });
    }

    auto newMouseNotes = m_chartData.mouseNotes;
    for (int idx : m_selectedMouseNotes)
    {
        if (idx >= 0 && idx < static_cast<int>(newMouseNotes.size()))
        {
            anyValid = true;
            auto& mn = newMouseNotes[static_cast<size_t>(idx)];
            mn.x = std::clamp(1.0f - mn.x, 0.0f, 1.0f);
            for (auto& pt : mn.sliderPath)
                pt.first = std::clamp(1.0f - pt.first, 0.0f, 1.0f);
            if (mn.requireLane >= 0 && mn.requireLane <= 3)
                mn.requireLane = 3 - mn.requireLane;
        }
    }

    if (!anyValid) return false;

    std::stable_sort(taggedKb.begin(), taggedKb.end(),
        [](const TaggedKb& a, const TaggedKb& b) {
            return a.note.time < b.note.time
                || (a.note.time == b.note.time && a.note.lane < b.note.lane);
        });

    std::vector<sakura::game::KeyboardNote> newKbNotes;
    newKbNotes.reserve(taggedKb.size());
    std::vector<int> nextSelKb;
    for (int i = 0; i < static_cast<int>(taggedKb.size()); ++i)
    {
        if (taggedKb[static_cast<size_t>(i)].selected)
            nextSelKb.push_back(i);
        newKbNotes.push_back(std::move(taggedKb[static_cast<size_t>(i)].note));
    }

    m_history.Execute(std::make_unique<ReplaceChartNotesCommand>(
        m_chartData.keyboardNotes, m_chartData.mouseNotes,
        std::move(newKbNotes), std::move(newMouseNotes),
        "水平镜像选中音符"), *this);
    m_selectedKbNotes = std::move(nextSelKb);
    m_dirty           = true;
    return true;
}

bool EditorCore::MirrorSelectionVertical()
{
    if (m_selectedMouseNotes.empty()) return false;

    auto newMouseNotes = m_chartData.mouseNotes;
    bool anyValid = false;
    for (int idx : m_selectedMouseNotes)
    {
        if (idx >= 0 && idx < static_cast<int>(newMouseNotes.size()))
        {
            anyValid = true;
            auto& mn = newMouseNotes[static_cast<size_t>(idx)];
            mn.y = std::clamp(1.0f - mn.y, 0.0f, 1.0f);
            for (auto& pt : mn.sliderPath)
                pt.second = std::clamp(1.0f - pt.second, 0.0f, 1.0f);
        }
    }

    if (!anyValid) return false;

    m_history.Execute(std::make_unique<ReplaceChartNotesCommand>(
        m_chartData.keyboardNotes, m_chartData.mouseNotes,
        m_chartData.keyboardNotes, std::move(newMouseNotes),
        "垂直镜像选中鼠标音符"), *this);
    m_dirty = true;
    return true;
}

bool EditorCore::ScaleSelectionTime(float factor)
{
    if (!std::isfinite(factor) || factor <= 0.0f || !HasAnySelection())
        return false;

    constexpr int kMaxChartTimeMs = 3600000;
    int t0 = std::numeric_limits<int>::max();
    for (int idx : m_selectedKbNotes)
    {
        if (idx >= 0 && idx < static_cast<int>(m_chartData.keyboardNotes.size()))
            t0 = std::min(t0, m_chartData.keyboardNotes[static_cast<size_t>(idx)].time);
    }
    for (int idx : m_selectedMouseNotes)
    {
        if (idx >= 0 && idx < static_cast<int>(m_chartData.mouseNotes.size()))
            t0 = std::min(t0, m_chartData.mouseNotes[static_cast<size_t>(idx)].time);
    }
    if (t0 == std::numeric_limits<int>::max())
        return false;

    struct TaggedKb { sakura::game::KeyboardNote note; bool selected = false; };
    struct TaggedMs { sakura::game::MouseNote    note; bool selected = false; };

    std::vector<TaggedKb> taggedKb;
    taggedKb.reserve(m_chartData.keyboardNotes.size());
    for (int i = 0; i < static_cast<int>(m_chartData.keyboardNotes.size()); ++i)
    {
        auto n = m_chartData.keyboardNotes[static_cast<size_t>(i)];
        const bool sel = IsKbNoteSelected(i);
        if (sel)
        {
            const long scaledOffset = std::lround(static_cast<float>(n.time - t0) * factor);
            const long long scaledTime = static_cast<long long>(t0) + static_cast<long long>(scaledOffset);
            n.time = static_cast<int>(std::clamp<long long>(scaledTime, 0, kMaxChartTimeMs));
            if (n.type == sakura::game::NoteType::Hold || n.duration > 0)
            {
                const long scaledDur = std::lround(static_cast<float>(n.duration) * factor);
                const long long maxAllowed = std::max<long long>(30, kMaxChartTimeMs - n.time);
                n.duration = static_cast<int>(std::clamp<long long>(
                    std::max<long long>(30, static_cast<long long>(scaledDur)), 30, maxAllowed));
            }
        }
        taggedKb.push_back({ n, sel });
    }

    std::vector<TaggedMs> taggedMs;
    taggedMs.reserve(m_chartData.mouseNotes.size());
    for (int i = 0; i < static_cast<int>(m_chartData.mouseNotes.size()); ++i)
    {
        auto mn = m_chartData.mouseNotes[static_cast<size_t>(i)];
        const bool sel = IsMouseNoteSelected(i);
        if (sel)
        {
            const long scaledOffset = std::lround(static_cast<float>(mn.time - t0) * factor);
            const long long scaledTime = static_cast<long long>(t0) + static_cast<long long>(scaledOffset);
            mn.time = static_cast<int>(std::clamp<long long>(scaledTime, 0, kMaxChartTimeMs));
            if (mn.type == sakura::game::NoteType::Slider || mn.sliderDuration > 0)
            {
                const long scaledDur = std::lround(static_cast<float>(mn.sliderDuration) * factor);
                const long long maxAllowed = std::max<long long>(30, kMaxChartTimeMs - mn.time);
                mn.sliderDuration = static_cast<int>(std::clamp<long long>(
                    std::max<long long>(30, static_cast<long long>(scaledDur)), 30, maxAllowed));
            }
        }
        taggedMs.push_back({ std::move(mn), sel });
    }

    std::stable_sort(taggedKb.begin(), taggedKb.end(),
        [](const TaggedKb& a, const TaggedKb& b) {
            return a.note.time < b.note.time
                || (a.note.time == b.note.time && a.note.lane < b.note.lane);
        });
    std::stable_sort(taggedMs.begin(), taggedMs.end(),
        [](const TaggedMs& a, const TaggedMs& b) {
            return a.note.time < b.note.time;
        });

    std::vector<sakura::game::KeyboardNote> newKbNotes;
    newKbNotes.reserve(taggedKb.size());
    std::vector<int> nextSelKb;
    for (int i = 0; i < static_cast<int>(taggedKb.size()); ++i)
    {
        if (taggedKb[static_cast<size_t>(i)].selected)
            nextSelKb.push_back(i);
        newKbNotes.push_back(std::move(taggedKb[static_cast<size_t>(i)].note));
    }

    std::vector<sakura::game::MouseNote> newMouseNotes;
    newMouseNotes.reserve(taggedMs.size());
    std::vector<int> nextSelMs;
    for (int i = 0; i < static_cast<int>(taggedMs.size()); ++i)
    {
        if (taggedMs[static_cast<size_t>(i)].selected)
            nextSelMs.push_back(i);
        newMouseNotes.push_back(std::move(taggedMs[static_cast<size_t>(i)].note));
    }

    m_history.Execute(std::make_unique<ReplaceChartNotesCommand>(
        m_chartData.keyboardNotes, m_chartData.mouseNotes,
        std::move(newKbNotes), std::move(newMouseNotes),
        "缩放选区时间"), *this);
    m_selectedKbNotes    = std::move(nextSelKb);
    m_selectedMouseNotes = std::move(nextSelMs);
    m_dirty              = true;
    return true;
}

bool EditorCore::BindSelectionLinkChord()
{
    std::vector<int> validKb;
    for (int idx : m_selectedKbNotes)
    {
        if (idx >= 0 && idx < static_cast<int>(m_chartData.keyboardNotes.size()))
            validKb.push_back(idx);
    }

    std::vector<int> validMs;
    for (int idx : m_selectedMouseNotes)
    {
        if (idx >= 0 && idx < static_cast<int>(m_chartData.mouseNotes.size()))
            validMs.push_back(idx);
    }

    if (validKb.empty() || validMs.empty())
        return false;

    const int firstId = m_chartData.keyboardNotes[static_cast<size_t>(validKb.front())].linkId;
    bool allSameNonZero = (firstId > 0);
    if (allSameNonZero)
    {
        for (int idx : validKb)
        {
            if (m_chartData.keyboardNotes[static_cast<size_t>(idx)].linkId != firstId)
            {
                allSameNonZero = false;
                break;
            }
        }
    }
    if (allSameNonZero)
    {
        for (int idx : validMs)
        {
            if (m_chartData.mouseNotes[static_cast<size_t>(idx)].linkId != firstId)
            {
                allSameNonZero = false;
                break;
            }
        }
    }

    int targetLinkId = 0;
    if (!allSameNonZero)
    {
        int maxLinkId = 0;
        for (const auto& n : m_chartData.keyboardNotes)
            maxLinkId = std::max(maxLinkId, n.linkId);
        for (const auto& n : m_chartData.mouseNotes)
            maxLinkId = std::max(maxLinkId, n.linkId);
        targetLinkId = maxLinkId + 1;
    }

    auto newKbNotes    = m_chartData.keyboardNotes;
    auto newMouseNotes = m_chartData.mouseNotes;
    for (int idx : validKb)
        newKbNotes[static_cast<size_t>(idx)].linkId = targetLinkId;
    for (int idx : validMs)
        newMouseNotes[static_cast<size_t>(idx)].linkId = targetLinkId;

    m_history.Execute(std::make_unique<ReplaceChartNotesCommand>(
        m_chartData.keyboardNotes, m_chartData.mouseNotes,
        std::move(newKbNotes), std::move(newMouseNotes),
        targetLinkId > 0 ? "绑定跨区连携同押" : "解绑跨区连携同押"), *this);
    m_dirty = true;
    return true;
}

void EditorCore::SetChartOffsetWithUndo(int newOffsetMs)
{
    const int clamped = std::clamp(newOffsetMs, -60000, 60000);
    if (clamped == m_chartInfo.offset) return;
    m_history.Execute(std::make_unique<ModifyOffsetCommand>(m_chartInfo.offset, clamped), *this);
    m_dirty = true;
}

bool EditorCore::ApplyDetectedTempoWithUndo(float newBpm, int newOffsetMs)
{
    if (!std::isfinite(newBpm) || newBpm <= 0.0f)
        return false;

    const float clampedBpm    = std::clamp(newBpm, 20.0f, 1000.0f);
    const int   clampedOffset = std::clamp(newOffsetMs, -60000, 60000);

    const bool hadTp = !m_chartData.timingPoints.empty();
    const sakura::game::TimingPoint oldTp = hadTp
        ? m_chartData.timingPoints.front()
        : sakura::game::TimingPoint{ 0, m_chartInfo.bpm, 4, 4 };

    if (hadTp &&
        std::abs(m_chartInfo.bpm - clampedBpm) < 1e-4f &&
        std::abs(oldTp.bpm - clampedBpm) < 1e-4f &&
        m_chartInfo.offset == clampedOffset)
    {
        return false;
    }

    m_history.Execute(std::make_unique<ApplyDetectedTempoCommand>(
        m_chartInfo.bpm, m_chartInfo.offset, hadTp, oldTp, clampedBpm, clampedOffset), *this);
    m_dirty = true;
    return true;
}

void EditorCore::RawSetOffsetMs(int offsetMs)
{
    m_chartInfo.offset = std::clamp(offsetMs, -60000, 60000);
    m_dirty            = true;
}

void EditorCore::RawApplyInitialTempo(float bpm, int offsetMs)
{
    const float clampedBpm = std::clamp(bpm, 20.0f, 1000.0f);
    m_chartInfo.bpm        = clampedBpm;
    m_chartInfo.offset     = std::clamp(offsetMs, -60000, 60000);
    if (m_chartData.timingPoints.empty())
    {
        m_chartData.timingPoints.push_back({ 0, clampedBpm, 4, 4 });
    }
    else
    {
        m_chartData.timingPoints.front().bpm = clampedBpm;
    }
    m_dirty = true;
}

void EditorCore::RawRestoreInitialTempo(float oldInfoBpm,
                                        int oldOffsetMs,
                                        bool hadTimingPoint,
                                        const sakura::game::TimingPoint& oldTimingPoint)
{
    m_chartInfo.bpm    = oldInfoBpm;
    m_chartInfo.offset = oldOffsetMs;
    if (!hadTimingPoint)
    {
        if (!m_chartData.timingPoints.empty())
            m_chartData.timingPoints.erase(m_chartData.timingPoints.begin());
    }
    else if (m_chartData.timingPoints.empty())
    {
        m_chartData.timingPoints.push_back(oldTimingPoint);
    }
    else
    {
        m_chartData.timingPoints.front() = oldTimingPoint;
    }
    m_dirty = true;
}

int EditorCore::RawAddBookmark(const sakura::game::ChartBookmark& bookmark)
{
    sakura::game::ChartBookmark clamped = bookmark;
    clamped.timeMs = std::clamp(clamped.timeMs, 0, 3600000);
    auto& bms = m_chartData.bookmarks;
    auto it = std::upper_bound(bms.begin(), bms.end(), clamped,
        [](const sakura::game::ChartBookmark& a, const sakura::game::ChartBookmark& b) {
            return a.timeMs < b.timeMs;
        });
    const int idx = static_cast<int>(it - bms.begin());
    bms.insert(bms.begin() + idx, std::move(clamped));
    m_dirty = true;
    return idx;
}

void EditorCore::RawInsertBookmarkAt(int index, const sakura::game::ChartBookmark& bookmark)
{
    sakura::game::ChartBookmark clamped = bookmark;
    clamped.timeMs = std::clamp(clamped.timeMs, 0, 3600000);
    auto& bms = m_chartData.bookmarks;
    const int safeIdx = std::clamp(index, 0, static_cast<int>(bms.size()));
    bms.insert(bms.begin() + safeIdx, std::move(clamped));
    m_dirty = true;
}

void EditorCore::RawRemoveBookmark(int index)
{
    auto& bms = m_chartData.bookmarks;
    if (index < 0 || index >= static_cast<int>(bms.size())) return;
    bms.erase(bms.begin() + index);
    m_dirty = true;
}

void EditorCore::RawModifyBookmark(int index, const sakura::game::ChartBookmark& bookmark)
{
    auto& bms = m_chartData.bookmarks;
    if (index < 0 || index >= static_cast<int>(bms.size())) return;
    sakura::game::ChartBookmark clamped = bookmark;
    clamped.timeMs = std::clamp(clamped.timeMs, 0, 3600000);
    bms[static_cast<std::size_t>(index)] = std::move(clamped);
    m_dirty = true;
}

int EditorCore::FindBookmarkNear(int timeMs, int toleranceMs) const
{
    const int safeTol = std::max(0, toleranceMs);
    int bestIdx  = -1;
    int bestDist = safeTol + 1;
    const auto& bms = m_chartData.bookmarks;
    for (int i = 0; i < static_cast<int>(bms.size()); ++i)
    {
        const int dist = std::abs(bms[static_cast<std::size_t>(i)].timeMs - timeMs);
        if (dist <= safeTol && dist < bestDist)
        {
            bestDist = dist;
            bestIdx  = i;
        }
    }
    return bestIdx;
}

int EditorCore::FindPreviousBookmarkIndex(int timeMs) const
{
    const auto& bms = m_chartData.bookmarks;
    int bestIdx = -1;
    for (int i = 0; i < static_cast<int>(bms.size()); ++i)
    {
        if (bms[static_cast<std::size_t>(i)].timeMs < timeMs)
            bestIdx = i;
        else
            break;
    }
    return bestIdx;
}

int EditorCore::FindNextBookmarkIndex(int timeMs) const
{
    const auto& bms = m_chartData.bookmarks;
    for (int i = 0; i < static_cast<int>(bms.size()); ++i)
    {
        if (bms[static_cast<std::size_t>(i)].timeMs > timeMs)
            return i;
    }
    return -1;
}

bool EditorCore::AddBookmark(int timeMs, const std::string& label, std::uint8_t colorIndex)
{
    if (m_chartData.bookmarks.size() >= 5000)
        return false;
    sakura::game::ChartBookmark bm;
    bm.timeMs     = std::clamp(timeMs, 0, 3600000);
    bm.label      = label;
    bm.colorIndex = colorIndex;
    m_history.Execute(std::make_unique<AddBookmarkCommand>(bm), *this);
    m_dirty = true;
    return true;
}

bool EditorCore::UpdateBookmark(int index, const sakura::game::ChartBookmark& bookmark)
{
    if (index < 0 || index >= static_cast<int>(m_chartData.bookmarks.size()))
        return false;
    const auto oldBm = m_chartData.bookmarks[static_cast<std::size_t>(index)];
    sakura::game::ChartBookmark newBm = bookmark;
    newBm.timeMs = std::clamp(newBm.timeMs, 0, 3600000);
    m_history.Execute(std::make_unique<ModifyBookmarkCommand>(index, oldBm, newBm), *this);
    m_dirty = true;
    return true;
}

bool EditorCore::RemoveBookmark(int index)
{
    if (index < 0 || index >= static_cast<int>(m_chartData.bookmarks.size()))
        return false;
    const auto savedBm = m_chartData.bookmarks[static_cast<std::size_t>(index)];
    m_history.Execute(std::make_unique<RemoveBookmarkCommand>(index, savedBm), *this);
    m_dirty = true;
    return true;
}

std::string EditorCore::CycleSectionBookmarkAt(int timeMs, int toleranceMs)
{
    struct SectionPreset
    {
        const char*  label;
        std::uint8_t colorIndex;
    };
    static constexpr std::array<SectionPreset, 5> kPresets = {{
        { "Intro",  0 },
        { "Verse",  1 },
        { "Build",  2 },
        { "Drop",   3 },
        { "Finale", 4 }
    }};

    const int safeTime = std::clamp(timeMs, 0, 3600000);
    const int existingIdx = FindBookmarkNear(safeTime, toleranceMs);
    if (existingIdx < 0)
    {
        if (!AddBookmark(safeTime, kPresets[0].label, kPresets[0].colorIndex))
            return {};
        return std::string("已添加段落书签: ") + kPresets[0].label
             + " (" + std::to_string(safeTime) + " ms)";
    }

    const auto existing = m_chartData.bookmarks[static_cast<std::size_t>(existingIdx)];
    int stage = -1;
    for (int i = 0; i < static_cast<int>(kPresets.size()); ++i)
    {
        if (existing.label == kPresets[static_cast<std::size_t>(i)].label)
        {
            stage = i;
            break;
        }
    }

    if (stage == static_cast<int>(kPresets.size()) - 1)
    {
        RemoveBookmark(existingIdx);
        return "已移除段落书签: " + existing.label;
    }

    const int nextStage = (stage < 0) ? 0 : (stage + 1);
    sakura::game::ChartBookmark updated = existing;
    updated.label      = kPresets[static_cast<std::size_t>(nextStage)].label;
    updated.colorIndex = kPresets[static_cast<std::size_t>(nextStage)].colorIndex;
    UpdateBookmark(existingIdx, updated);
    return "段落书签切换为: " + updated.label;
}

void EditorCore::RawReplaceNotes(std::vector<sakura::game::KeyboardNote> kb,
                                 std::vector<sakura::game::MouseNote> ms)
{
    if (!std::is_sorted(kb.begin(), kb.end(),
                        [](const auto& a, const auto& b) { return a.time < b.time; }))
    {
        std::stable_sort(kb.begin(), kb.end(),
                         [](const auto& a, const auto& b) { return a.time < b.time; });
    }
    if (!std::is_sorted(ms.begin(), ms.end(),
                        [](const auto& a, const auto& b) { return a.time < b.time; }))
    {
        std::stable_sort(ms.begin(), ms.end(),
                         [](const auto& a, const auto& b) { return a.time < b.time; });
    }
    m_chartData.keyboardNotes = std::move(kb);
    m_chartData.mouseNotes    = std::move(ms);
    m_dirty                   = true;
}

// ═════════════════════════════════════════════════════════════════════════════
// 可玩性诊断医官 (Playability Doctor)
// ═════════════════════════════════════════════════════════════════════════════

std::vector<PlayabilityIssue> EditorCore::DiagnosePlayability() const
{
    return DiagnoseChartPlayability(m_chartData, m_chartInfo);
}

std::vector<PlayabilityIssue> DiagnoseChartPlayability(
    const sakura::game::ChartData& chart,
    const sakura::game::ChartInfo& info)
{
    (void)info;
    std::vector<PlayabilityIssue> issues;

    auto sortedKb = chart.keyboardNotes;
    std::stable_sort(sortedKb.begin(), sortedKb.end(),
        [](const sakura::game::KeyboardNote& a, const sakura::game::KeyboardNote& b) {
            return a.time < b.time;
        });

    auto sortedMs = chart.mouseNotes;
    std::stable_sort(sortedMs.begin(), sortedMs.end(),
        [](const sakura::game::MouseNote& a, const sakura::game::MouseNote& b) {
            return a.time < b.time;
        });

    // 1 & 2. 键盘分轨叠音冲突与极限纵连过载检查
    std::map<int, std::vector<const sakura::game::KeyboardNote*>> laneMap;
    for (const auto& n : sortedKb)
        laneMap[n.lane].push_back(&n);

    for (const auto& [lane, laneNotes] : laneMap)
    {
        std::vector<bool> flaggedDuplicate(laneNotes.size(), false);
        for (size_t i = 0; i + 1 < laneNotes.size(); ++i)
        {
            const auto* a = laneNotes[i];
            const auto* b = laneNotes[i + 1];
            const int dt  = std::abs(b->time - a->time);

            if (dt < 5)
            {
                flaggedDuplicate[i + 1] = true;
                issues.push_back({
                    IssueSeverity::Error,
                    PlayabilityIssueKind::DuplicateNoteOverlap,
                    b->time,
                    true,
                    "轨道 " + std::to_string(lane + 1) + " 在 " + std::to_string(b->time)
                        + "ms 存在重复叠音 (Δt=" + std::to_string(dt) + "ms)"
                });
            }
            else if (dt < 45)
            {
                issues.push_back({
                    IssueSeverity::Warning,
                    PlayabilityIssueKind::ExtremeJackStrain,
                    b->time,
                    true,
                    "轨道 " + std::to_string(lane + 1) + " 在 " + std::to_string(b->time)
                        + "ms 单指纵连过密 (Δt=" + std::to_string(dt) + "ms)"
                });
            }
        }

        // Hold 持续区间内部穿插检查: (hold.time + 2, hold.time + hold.duration - 2)
        for (size_t i = 0; i < laneNotes.size(); ++i)
        {
            const auto* h = laneNotes[i];
            if (h->type != sakura::game::NoteType::Hold || h->duration <= 4)
                continue;

            const int innerStart = h->time + 2;
            const int innerEnd   = h->time + h->duration - 2;
            for (size_t j = 0; j < laneNotes.size(); ++j)
            {
                if (j == i) continue;
                const auto* other = laneNotes[j];
                if (other->time >= innerEnd) break;
                if (other->time > innerStart && !flaggedDuplicate[j])
                {
                    flaggedDuplicate[j] = true;
                    issues.push_back({
                        IssueSeverity::Error,
                        PlayabilityIssueKind::DuplicateNoteOverlap,
                        other->time,
                        true,
                        "轨道 " + std::to_string(lane + 1) + " 在 " + std::to_string(other->time)
                            + "ms 落入同轨 Hold 持续区间内部"
                    });
                }
            }
        }
    }

    // 3, 4, 5. 鼠标圆重叠、跨屏光标速度过载与安全舞台边界检查
    constexpr float kSafeMin        = 0.06f;
    constexpr float kSafeMax        = 0.94f;
    constexpr float kOverlapDist    = 0.044f;
    constexpr float kVelWarnPerSec  = 4.5f;
    constexpr float kVelErrorPerSec = 6.8f;

    auto isCoordUnsafe = [](float v) -> bool {
        return !std::isfinite(v) || v < kSafeMin || v > kSafeMax;
    };

    for (size_t i = 0; i < sortedMs.size(); ++i)
    {
        const auto& mn = sortedMs[i];

        // 5) OutOfSafeBounds
        bool badBounds = isCoordUnsafe(mn.x) || isCoordUnsafe(mn.y);
        if (!badBounds)
        {
            for (const auto& pt : mn.sliderPath)
            {
                if (isCoordUnsafe(pt.first) || isCoordUnsafe(pt.second))
                {
                    badBounds = true;
                    break;
                }
            }
        }
        if (badBounds)
        {
            issues.push_back({
                IssueSeverity::Error,
                PlayabilityIssueKind::OutOfSafeBounds,
                mn.time,
                false,
                "鼠标音符在 " + std::to_string(mn.time)
                    + "ms 超出安全舞台区 [0.06, 0.94]"
            });
        }

        // 3) MouseOverlapCollision (dt < 120ms & center dist < 0.044f)
        for (size_t j = i + 1; j < sortedMs.size(); ++j)
        {
            const int dt = sortedMs[j].time - mn.time;
            if (dt >= 120) break;
            const float dx   = sortedMs[j].x - mn.x;
            const float dy   = sortedMs[j].y - mn.y;
            const float dist = std::sqrt(dx * dx + dy * dy);
            if (dist < kOverlapDist)
            {
                issues.push_back({
                    IssueSeverity::Warning,
                    PlayabilityIssueKind::MouseOverlapCollision,
                    sortedMs[j].time,
                    false,
                    "鼠标音符在 " + std::to_string(sortedMs[j].time)
                        + "ms 与前序音符位置重叠 (Δt=" + std::to_string(dt) + "ms)"
                });
            }
        }

        // 4) ExcessiveCursorVelocity (previous end -> next start)
        if (i + 1 < sortedMs.size())
        {
            const auto& next = sortedMs[i + 1];
            float endX    = mn.x;
            float endY    = mn.y;
            int   endTime = mn.time;
            if (mn.type == sakura::game::NoteType::Slider)
            {
                if (!mn.sliderPath.empty())
                {
                    endX = mn.sliderPath.back().first;
                    endY = mn.sliderPath.back().second;
                }
                endTime = mn.time + std::max(0, mn.sliderDuration);
            }

            const int   dt      = next.time - endTime;
            const float dx      = next.x - endX;
            const float dy      = next.y - endY;
            const float dist    = std::sqrt(dx * dx + dy * dy);
            const float vel     = dist / (static_cast<float>(std::max(dt, 1)) / 1000.0f);
            const int   velTenths = static_cast<int>(std::lround(vel * 10.0f));

            if (vel > kVelErrorPerSec)
            {
                issues.push_back({
                    IssueSeverity::Error,
                    PlayabilityIssueKind::ExcessiveCursorVelocity,
                    next.time,
                    false,
                    "鼠标音符在 " + std::to_string(next.time)
                        + "ms 跨屏跳点速度超限 (v=" + std::to_string(velTenths / 10)
                        + "." + std::to_string(velTenths % 10) + " 屏宽/s)"
                });
            }
            else if (vel > kVelWarnPerSec)
            {
                issues.push_back({
                    IssueSeverity::Warning,
                    PlayabilityIssueKind::ExcessiveCursorVelocity,
                    next.time,
                    false,
                    "鼠标音符在 " + std::to_string(next.time)
                        + "ms 光标移动速度偏高 (v=" + std::to_string(velTenths / 10)
                        + "." + std::to_string(velTenths % 10) + " 屏宽/s)"
                });
            }
        }
    }

    // 6. OrphanLinkId (linkId > 0 在另一操作区 150ms 内无同组伙伴)
    constexpr int kLinkPartnerToleranceMs = 150;
    for (const auto& kb : sortedKb)
    {
        if (kb.linkId <= 0) continue;
        const bool hasPartner = std::any_of(sortedMs.begin(), sortedMs.end(),
            [&](const sakura::game::MouseNote& mn) {
                return mn.linkId == kb.linkId
                    && std::abs(mn.time - kb.time) <= kLinkPartnerToleranceMs;
            });
        if (!hasPartner)
        {
            issues.push_back({
                IssueSeverity::Warning,
                PlayabilityIssueKind::OrphanLinkId,
                kb.time,
                true,
                "键盘音符连携组 #" + std::to_string(kb.linkId) + " 在 "
                    + std::to_string(kb.time) + "ms 缺少 150ms 内的鼠标端伙伴"
            });
        }
    }

    for (const auto& mn : sortedMs)
    {
        if (mn.linkId <= 0) continue;
        const bool hasPartner = std::any_of(sortedKb.begin(), sortedKb.end(),
            [&](const sakura::game::KeyboardNote& kb) {
                return kb.linkId == mn.linkId
                    && std::abs(kb.time - mn.time) <= kLinkPartnerToleranceMs;
            });
        if (!hasPartner)
        {
            issues.push_back({
                IssueSeverity::Warning,
                PlayabilityIssueKind::OrphanLinkId,
                mn.time,
                false,
                "鼠标音符连携组 #" + std::to_string(mn.linkId) + " 在 "
                    + std::to_string(mn.time) + "ms 缺少 150ms 内的键盘端伙伴"
            });
        }
    }

    std::stable_sort(issues.begin(), issues.end(),
        [](const PlayabilityIssue& a, const PlayabilityIssue& b) {
            if (a.timeMs != b.timeMs) return a.timeMs < b.timeMs;
            if (a.severity != b.severity)
                return static_cast<int>(a.severity) > static_cast<int>(b.severity);
            return static_cast<int>(a.kind) < static_cast<int>(b.kind);
        });

    return issues;
}

} // namespace sakura::editor
