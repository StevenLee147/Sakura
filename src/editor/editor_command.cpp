// editor_command.cpp — EditorCommand 系列实现 + CommandHistory

#include "editor_command.h"
#include "core/config.h"
#include "editor_core.h"
#include "utils/logger.h"

#include <algorithm>

namespace sakura::editor
{

namespace
{
int GetHistoryLimit()
{
    return std::max(
        1,
        sakura::core::Config::GetInstance().Get<int>(
            std::string(sakura::core::ConfigKeys::kEditorMaxHistory),
            CommandHistory::DEFAULT_MAX_HISTORY));
}
}

// ═════════════════════════════════════════════════════════════════════════════
// PlaceNoteCommand
// ═════════════════════════════════════════════════════════════════════════════

PlaceNoteCommand::PlaceNoteCommand(const sakura::game::KeyboardNote& note)
    : m_note(note)
{
}

void PlaceNoteCommand::Execute(EditorCore& core)
{
    m_insertedIndex = core.RawAddNote(m_note);
    LOG_TRACE("[Cmd] PlaceNote Execute: idx={} time={} lane={}",
              m_insertedIndex, m_note.time, m_note.lane);
}

void PlaceNoteCommand::Undo(EditorCore& core)
{
    if (m_insertedIndex >= 0)
    {
        core.RawRemoveNote(m_insertedIndex);
        LOG_TRACE("[Cmd] PlaceNote Undo: removed idx={}", m_insertedIndex);
        m_insertedIndex = -1;
    }
}

std::string PlaceNoteCommand::GetDescription() const
{
    return "放置音符 (lane=" + std::to_string(m_note.lane)
         + ", time=" + std::to_string(m_note.time) + "ms)";
}

// ═════════════════════════════════════════════════════════════════════════════
// DeleteNoteCommand
// ═════════════════════════════════════════════════════════════════════════════

DeleteNoteCommand::DeleteNoteCommand(int index,
                                     const sakura::game::KeyboardNote& savedNote)
    : m_originalIndex(index)
    , m_savedNote(savedNote)
{
}

void DeleteNoteCommand::Execute(EditorCore& core)
{
    core.RawRemoveNote(m_originalIndex);
    LOG_TRACE("[Cmd] DeleteNote Execute: idx={} time={} lane={}",
              m_originalIndex, m_savedNote.time, m_savedNote.lane);
}

void DeleteNoteCommand::Undo(EditorCore& core)
{
    core.RawInsertNoteAt(m_originalIndex, m_savedNote);
    LOG_TRACE("[Cmd] DeleteNote Undo: restored idx={}", m_originalIndex);
}

std::string DeleteNoteCommand::GetDescription() const
{
    return "删除音符 (lane=" + std::to_string(m_savedNote.lane)
         + ", time=" + std::to_string(m_savedNote.time) + "ms)";
}

// ═════════════════════════════════════════════════════════════════════════════
// MoveNoteCommand
// ═════════════════════════════════════════════════════════════════════════════

MoveNoteCommand::MoveNoteCommand(int oldIndex,
                                 const sakura::game::KeyboardNote& oldNote,
                                 int newTimeMs, int newLane)
    : m_oldIndex(oldIndex)
    , m_oldNote(oldNote)
    , m_newNote(oldNote)
{
    m_newNote.time = newTimeMs;
    m_newNote.lane = newLane;
}

void MoveNoteCommand::Execute(EditorCore& core)
{
    core.RawRemoveNote(m_oldIndex);
    m_newIndex = core.RawAddNote(m_newNote);
    LOG_TRACE("[Cmd] MoveNote Execute: old=({},{}) → new=({},{})",
              m_oldNote.lane, m_oldNote.time, m_newNote.lane, m_newNote.time);
}

void MoveNoteCommand::Undo(EditorCore& core)
{
    if (m_newIndex >= 0)
    {
        core.RawRemoveNote(m_newIndex);
        m_newIndex = -1;
    }
    m_oldIndex = core.RawAddNote(m_oldNote);
    LOG_TRACE("[Cmd] MoveNote Undo: restored to lane={} time={}",
              m_oldNote.lane, m_oldNote.time);
}

std::string MoveNoteCommand::GetDescription() const
{
    return "移动音符 → lane=" + std::to_string(m_newNote.lane)
         + ", time=" + std::to_string(m_newNote.time) + "ms";
}

// ═════════════════════════════════════════════════════════════════════════════
// ModifyNoteCommand
// ═════════════════════════════════════════════════════════════════════════════

ModifyNoteCommand::ModifyNoteCommand(int index,
                                     const sakura::game::KeyboardNote& oldNote,
                                     const sakura::game::KeyboardNote& newNote)
    : m_index(index)
    , m_oldNote(oldNote)
    , m_newNote(newNote)
{
}

void ModifyNoteCommand::Execute(EditorCore& core)
{
    if (m_oldNote.time == m_newNote.time)
    {
        core.RawModifyNote(m_index, m_newNote);
        m_appliedIndex = m_index;
    }
    else
    {
        core.RawRemoveNote(m_index);
        m_appliedIndex = core.RawAddNote(m_newNote);
    }
    LOG_TRACE("[Cmd] ModifyNote Execute: idx={} appliedIdx={}", m_index, m_appliedIndex);
}

void ModifyNoteCommand::Undo(EditorCore& core)
{
    if (m_oldNote.time == m_newNote.time)
    {
        core.RawModifyNote(m_index, m_oldNote);
        m_appliedIndex = -1;
    }
    else
    {
        if (m_appliedIndex >= 0)
        {
            core.RawRemoveNote(m_appliedIndex);
            m_appliedIndex = -1;
        }
        core.RawInsertNoteAt(m_index, m_oldNote);
    }
    LOG_TRACE("[Cmd] ModifyNote Undo: idx={}", m_index);
}

std::string ModifyNoteCommand::GetDescription() const
{
    return "修改音符 #" + std::to_string(m_index);
}

// ═════════════════════════════════════════════════════════════════════════════
// BatchCommand
// ═════════════════════════════════════════════════════════════════════════════

BatchCommand::BatchCommand(std::string description)
    : m_description(std::move(description))
{
}

void BatchCommand::Add(std::unique_ptr<EditorCommand> cmd)
{
    m_commands.push_back(std::move(cmd));
}

void BatchCommand::Execute(EditorCore& core)
{
    for (auto& cmd : m_commands)
        cmd->Execute(core);
}

void BatchCommand::Undo(EditorCore& core)
{
    // 逆序撤销
    for (auto it = m_commands.rbegin(); it != m_commands.rend(); ++it)
        (*it)->Undo(core);
}

std::string BatchCommand::GetDescription() const
{
    return m_description;
}

// ═════════════════════════════════════════════════════════════════════════════
// PlaceMouseNoteCommand
// ═════════════════════════════════════════════════════════════════════════════

PlaceMouseNoteCommand::PlaceMouseNoteCommand(const sakura::game::MouseNote& note)
    : m_note(note)
{
}

void PlaceMouseNoteCommand::Execute(EditorCore& core)
{
    m_insertedIndex = core.RawAddMouseNote(m_note);
    LOG_TRACE("[Cmd] PlaceMouseNote Execute: idx={} time={}", m_insertedIndex, m_note.time);
}

void PlaceMouseNoteCommand::Undo(EditorCore& core)
{
    if (m_insertedIndex >= 0)
    {
        core.RawRemoveMouseNote(m_insertedIndex);
        LOG_TRACE("[Cmd] PlaceMouseNote Undo: removed idx={}", m_insertedIndex);
        m_insertedIndex = -1;
    }
}

std::string PlaceMouseNoteCommand::GetDescription() const
{
    const char* typeName = (m_note.type == sakura::game::NoteType::Slider) ? "Slider" : "Circle";
    return std::string("放置鼠标音符 ") + typeName
         + " (time=" + std::to_string(m_note.time) + "ms)";
}

// ═════════════════════════════════════════════════════════════════════════════
// DeleteMouseNoteCommand
// ═════════════════════════════════════════════════════════════════════════════

DeleteMouseNoteCommand::DeleteMouseNoteCommand(int index,
                                                const sakura::game::MouseNote& savedNote)
    : m_originalIndex(index)
    , m_savedNote(savedNote)
{
}

void DeleteMouseNoteCommand::Execute(EditorCore& core)
{
    core.RawRemoveMouseNote(m_originalIndex);
    LOG_TRACE("[Cmd] DeleteMouseNote Execute: idx={}", m_originalIndex);
}

void DeleteMouseNoteCommand::Undo(EditorCore& core)
{
    core.RawInsertMouseNoteAt(m_originalIndex, m_savedNote);
    LOG_TRACE("[Cmd] DeleteMouseNote Undo: restored idx={}", m_originalIndex);
}

std::string DeleteMouseNoteCommand::GetDescription() const
{
    const char* typeName = (m_savedNote.type == sakura::game::NoteType::Slider) ? "Slider" : "Circle";
    return std::string("删除鼠标音符 ") + typeName
         + " (time=" + std::to_string(m_savedNote.time) + "ms)";
}

// ═════════════════════════════════════════════════════════════════════════════
// ModifyMouseNoteCommand
// ═════════════════════════════════════════════════════════════════════════════

ModifyMouseNoteCommand::ModifyMouseNoteCommand(int index,
                                               const sakura::game::MouseNote& oldNote,
                                               const sakura::game::MouseNote& newNote)
    : m_index(index)
    , m_oldNote(oldNote)
    , m_newNote(newNote)
{
}

void ModifyMouseNoteCommand::Execute(EditorCore& core)
{
    if (m_oldNote.time == m_newNote.time)
    {
        core.RawModifyMouseNote(m_index, m_newNote);
        m_appliedIndex = m_index;
    }
    else
    {
        core.RawRemoveMouseNote(m_index);
        m_appliedIndex = core.RawAddMouseNote(m_newNote);
    }
    LOG_TRACE("[Cmd] ModifyMouseNote Execute: idx={} appliedIdx={}", m_index, m_appliedIndex);
}

void ModifyMouseNoteCommand::Undo(EditorCore& core)
{
    if (m_oldNote.time == m_newNote.time)
    {
        core.RawModifyMouseNote(m_index, m_oldNote);
        m_appliedIndex = -1;
    }
    else
    {
        if (m_appliedIndex >= 0)
        {
            core.RawRemoveMouseNote(m_appliedIndex);
            m_appliedIndex = -1;
        }
        core.RawInsertMouseNoteAt(m_index, m_oldNote);
    }
    LOG_TRACE("[Cmd] ModifyMouseNote Undo: idx={}", m_index);
}

std::string ModifyMouseNoteCommand::GetDescription() const
{
    return "修改鼠标音符 #" + std::to_string(m_index);
}

// ═════════════════════════════════════════════════════════════════════════════
// ReplaceChartNotesCommand
// ═════════════════════════════════════════════════════════════════════════════

ReplaceChartNotesCommand::ReplaceChartNotesCommand(
    std::vector<sakura::game::KeyboardNote> oldKbNotes,
    std::vector<sakura::game::MouseNote>    oldMouseNotes,
    std::vector<sakura::game::KeyboardNote> newKbNotes,
    std::vector<sakura::game::MouseNote>    newMouseNotes,
    std::string description)
    : m_oldKbNotes(std::move(oldKbNotes))
    , m_oldMouseNotes(std::move(oldMouseNotes))
    , m_newKbNotes(std::move(newKbNotes))
    , m_newMouseNotes(std::move(newMouseNotes))
    , m_description(std::move(description))
{
}

void ReplaceChartNotesCommand::Execute(EditorCore& core)
{
    core.RawReplaceNotes(m_newKbNotes, m_newMouseNotes);
    LOG_TRACE("[Cmd] ReplaceChartNotes Execute: {} (kb={}, ms={})",
              m_description, m_newKbNotes.size(), m_newMouseNotes.size());
}

void ReplaceChartNotesCommand::Undo(EditorCore& core)
{
    core.RawReplaceNotes(m_oldKbNotes, m_oldMouseNotes);
    LOG_TRACE("[Cmd] ReplaceChartNotes Undo: {} (kb={}, ms={})",
              m_description, m_oldKbNotes.size(), m_oldMouseNotes.size());
}

std::string ReplaceChartNotesCommand::GetDescription() const
{
    return m_description;
}

// ═════════════════════════════════════════════════════════════════════════════
// ModifyOffsetCommand
// ═════════════════════════════════════════════════════════════════════════════

ModifyOffsetCommand::ModifyOffsetCommand(int oldOffsetMs, int newOffsetMs)
    : m_oldOffsetMs(oldOffsetMs)
    , m_newOffsetMs(newOffsetMs)
{
}

void ModifyOffsetCommand::Execute(EditorCore& core)
{
    core.RawSetOffsetMs(m_newOffsetMs);
    LOG_TRACE("[Cmd] ModifyOffset Execute: {}ms -> {}ms", m_oldOffsetMs, m_newOffsetMs);
}

void ModifyOffsetCommand::Undo(EditorCore& core)
{
    core.RawSetOffsetMs(m_oldOffsetMs);
    LOG_TRACE("[Cmd] ModifyOffset Undo: {}ms -> {}ms", m_newOffsetMs, m_oldOffsetMs);
}

std::string ModifyOffsetCommand::GetDescription() const
{
    return "调整首拍偏移 (" + std::to_string(m_oldOffsetMs)
         + "ms -> " + std::to_string(m_newOffsetMs) + "ms)";
}

// ═════════════════════════════════════════════════════════════════════════════
// AddBookmarkCommand
// ═════════════════════════════════════════════════════════════════════════════

AddBookmarkCommand::AddBookmarkCommand(const sakura::game::ChartBookmark& bookmark)
    : m_bookmark(bookmark)
{
}

void AddBookmarkCommand::Execute(EditorCore& core)
{
    m_insertedIndex = core.RawAddBookmark(m_bookmark);
}

void AddBookmarkCommand::Undo(EditorCore& core)
{
    if (m_insertedIndex >= 0)
    {
        core.RawRemoveBookmark(m_insertedIndex);
        m_insertedIndex = -1;
    }
}

std::string AddBookmarkCommand::GetDescription() const
{
    return "添加段落书签 " + m_bookmark.label + " (" + std::to_string(m_bookmark.timeMs) + "ms)";
}

// ═════════════════════════════════════════════════════════════════════════════
// ModifyBookmarkCommand
// ═════════════════════════════════════════════════════════════════════════════

ModifyBookmarkCommand::ModifyBookmarkCommand(int index,
                                             const sakura::game::ChartBookmark& oldBookmark,
                                             const sakura::game::ChartBookmark& newBookmark)
    : m_index(index)
    , m_oldBookmark(oldBookmark)
    , m_newBookmark(newBookmark)
{
}

void ModifyBookmarkCommand::Execute(EditorCore& core)
{
    if (m_oldBookmark.timeMs == m_newBookmark.timeMs)
    {
        core.RawModifyBookmark(m_index, m_newBookmark);
        m_appliedIndex = m_index;
    }
    else
    {
        core.RawRemoveBookmark(m_index);
        m_appliedIndex = core.RawAddBookmark(m_newBookmark);
    }
}

void ModifyBookmarkCommand::Undo(EditorCore& core)
{
    if (m_oldBookmark.timeMs == m_newBookmark.timeMs)
    {
        core.RawModifyBookmark(m_index, m_oldBookmark);
        m_appliedIndex = -1;
    }
    else
    {
        if (m_appliedIndex >= 0)
        {
            core.RawRemoveBookmark(m_appliedIndex);
            m_appliedIndex = -1;
        }
        core.RawInsertBookmarkAt(m_index, m_oldBookmark);
    }
}

std::string ModifyBookmarkCommand::GetDescription() const
{
    return "更新段落书签 " + m_newBookmark.label + " (" + std::to_string(m_newBookmark.timeMs) + "ms)";
}

// ═════════════════════════════════════════════════════════════════════════════
// RemoveBookmarkCommand
// ═════════════════════════════════════════════════════════════════════════════

RemoveBookmarkCommand::RemoveBookmarkCommand(int index,
                                             const sakura::game::ChartBookmark& savedBookmark)
    : m_originalIndex(index)
    , m_savedBookmark(savedBookmark)
{
}

void RemoveBookmarkCommand::Execute(EditorCore& core)
{
    core.RawRemoveBookmark(m_originalIndex);
}

void RemoveBookmarkCommand::Undo(EditorCore& core)
{
    core.RawInsertBookmarkAt(m_originalIndex, m_savedBookmark);
}

std::string RemoveBookmarkCommand::GetDescription() const
{
    return "删除段落书签 " + m_savedBookmark.label + " (" + std::to_string(m_savedBookmark.timeMs) + "ms)";
}

// ═════════════════════════════════════════════════════════════════════════════
// ApplyDetectedTempoCommand
// ═════════════════════════════════════════════════════════════════════════════

ApplyDetectedTempoCommand::ApplyDetectedTempoCommand(
    float oldInfoBpm,
    int   oldOffsetMs,
    bool  hadInitialTimingPoint,
    const sakura::game::TimingPoint& oldInitialTimingPoint,
    float newBpm,
    int   newOffsetMs)
    : m_oldInfoBpm(oldInfoBpm)
    , m_oldOffsetMs(oldOffsetMs)
    , m_hadInitialTimingPoint(hadInitialTimingPoint)
    , m_oldInitialTimingPoint(oldInitialTimingPoint)
    , m_newBpm(newBpm)
    , m_newOffsetMs(newOffsetMs)
{
}

void ApplyDetectedTempoCommand::Execute(EditorCore& core)
{
    core.RawApplyInitialTempo(m_newBpm, m_newOffsetMs);
}

void ApplyDetectedTempoCommand::Undo(EditorCore& core)
{
    core.RawRestoreInitialTempo(m_oldInfoBpm, m_oldOffsetMs,
                                m_hadInitialTimingPoint, m_oldInitialTimingPoint);
}

std::string ApplyDetectedTempoCommand::GetDescription() const
{
    return "智能测速应用 (BPM " + std::to_string(static_cast<int>(m_newBpm + 0.5f))
         + ", Offset " + std::to_string(m_newOffsetMs) + "ms)";
}

// ═════════════════════════════════════════════════════════════════════════════
// CommandHistory
// ═════════════════════════════════════════════════════════════════════════════

void CommandHistory::Execute(std::unique_ptr<EditorCommand> cmd, EditorCore& core)
{
    const int historyLimit = GetHistoryLimit();

    cmd->Execute(core);

    // 新操作发生时清空 redo 栈
    m_redoStack.clear();

    // 压入 undo 栈
    m_undoStack.push_back(std::move(cmd));

    // 超出上限时从头部移除最旧的记录
    while (static_cast<int>(m_undoStack.size()) > historyLimit)
        m_undoStack.pop_front();
}

void CommandHistory::Undo(EditorCore& core)
{
    if (m_undoStack.empty()) return;

    auto cmd = std::move(m_undoStack.back());
    m_undoStack.pop_back();

    cmd->Undo(core);

    m_redoStack.push_back(std::move(cmd));
}

void CommandHistory::Redo(EditorCore& core)
{
    const int historyLimit = GetHistoryLimit();

    if (m_redoStack.empty()) return;

    auto cmd = std::move(m_redoStack.back());
    m_redoStack.pop_back();

    cmd->Execute(core);

    m_undoStack.push_back(std::move(cmd));

    // 保持上限
    while (static_cast<int>(m_undoStack.size()) > historyLimit)
        m_undoStack.pop_front();
}

void CommandHistory::Clear()
{
    m_undoStack.clear();
    m_redoStack.clear();
}

std::string CommandHistory::GetUndoDescription() const
{
    if (m_undoStack.empty()) return "";
    return m_undoStack.back()->GetDescription();
}

std::string CommandHistory::GetRedoDescription() const
{
    if (m_redoStack.empty()) return "";
    return m_redoStack.back()->GetDescription();
}

} // namespace sakura::editor
