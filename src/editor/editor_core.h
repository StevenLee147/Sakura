#pragma once

// editor_core.h — 谱面编辑器核心状态管理
// 持有谱面数据、播放状态、BeatSnap、音符 CRUD 操作
// 所有写操作均通过 CommandHistory 记录，支持 Ctrl+Z/Y 撤销/重做。

#include "game/chart.h"
#include "game/note.h"
#include "editor/editor_command.h"

#include <optional>
#include <string>
#include <vector>

namespace sakura::editor
{

// ── 音符放置工具类型 ──────────────────────────────────────────────────────────
enum class NoteToolType
{
    Tap    = 0,   // 键盘端单击（快捷键 1）
    Hold   = 1,   // 键盘端长按（快捷键 2）
    Circle = 2,   // 鼠标端圆圈（快捷键 3）
    Slider = 3    // 鼠标端滑条（快捷键 4）
};

// ── 可玩性诊断医官 (Playability Doctor) ────────────────────────────────────────
enum class IssueSeverity
{
    Info    = 0,
    Warning = 1,
    Error   = 2
};

enum class PlayabilityIssueKind
{
    DuplicateNoteOverlap    = 0,
    ExtremeJackStrain       = 1,
    MouseOverlapCollision   = 2,
    ExcessiveCursorVelocity = 3,
    OutOfSafeBounds         = 4,
    OrphanLinkId            = 5
};

struct PlayabilityIssue
{
    IssueSeverity        severity   = IssueSeverity::Warning;
    PlayabilityIssueKind kind       = PlayabilityIssueKind::DuplicateNoteOverlap;
    int                  timeMs     = 0;
    bool                 isKeyboard = true;
    std::string          message;
};

std::vector<PlayabilityIssue> DiagnoseChartPlayability(
    const sakura::game::ChartData& chart,
    const sakura::game::ChartInfo& info = {});

// ── EditorCore ────────────────────────────────────────────────────────────────
// 单一谱面的编辑状态，不涉及渲染。
// SceneEditor 持有一个 EditorCore 实例，EditorTimeline 持有引用。
class EditorCore
{
public:
    EditorCore()  = default;
    ~EditorCore() = default;

    EditorCore(const EditorCore&)            = delete;
    EditorCore& operator=(const EditorCore&) = delete;

    // ── 生命周期 ──────────────────────────────────────────────────────────────

    // 创建一个空白谱面（仅包含一个 TimingPoint）
    void NewChart(const std::string& chartId = "new-chart",
                  const std::string& title   = "新谱面",
                  float  bpm       = 120.0f,
                  int    offsetMs  = 0,
                  const std::string& diffName  = "Normal",
                  const std::string& diffFile  = "normal.json",
                  const std::string& folderPath = "");

    // 从 JSON 文件载入已有谱面数据（info.json + 难度文件）
    // folderPath：谱面根目录；difficultyFile：难度文件名（如 "normal.json"）
    bool LoadChart(const std::string& folderPath,
                   const std::string& difficultyFile = "normal.json");

    // 保存到当前路径（原来的 diffFile）
    bool SaveChart();

    // 保存到指定路径（另存为）
    bool SaveChartTo(const std::string& fullPath, bool activate = true);

    // ── 谱面数据访问 ──────────────────────────────────────────────────────────

    const sakura::game::ChartInfo& GetChartInfo() const { return m_chartInfo; }
          sakura::game::ChartInfo& GetChartInfo()       { return m_chartInfo; }
    const sakura::game::ChartData& GetChartData() const { return m_chartData; }
          sakura::game::ChartData& GetChartData()       { return m_chartData; }

    bool        IsDirty()       const { return m_dirty; }
    void        ClearDirty()          { m_dirty = false; }
    std::string GetFolderPath() const { return m_folderPath; }
    std::string GetDiffFile()   const { return m_diffFile; }

    // ── 时间/节拍工具 ─────────────────────────────────────────────────────────

    // 返回 timeMs 处的 BPM
    float GetBpmAt(int timeMs = 0) const;

    // 一拍的时长（毫秒）
    float GetBeatIntervalMs(int timeMs = 0) const;

    // 将 timeMs 量化到最近的 BeatSnap 网格点
    int QuantizeTime(int timeMs) const;

    // BeatSnap 表示每拍的细分数（1/n 拍，n=1,2,4,8,16）
    // snap=4 → 每拍 4 个放置点 (1/4 拍)
    void SetBeatSnap(int snap);
    int  GetBeatSnap() const { return m_beatSnap; }

    // ── 音符工具 ──────────────────────────────────────────────────────────────

    void         SetNoteTool(NoteToolType t) { m_noteTool = t; }
    NoteToolType GetNoteTool()         const { return m_noteTool; }

    // 放置一个键盘音符（timeMs 已量化）；若在相同位置(±1ms)的同 lane 有音符则忽略
    // durationMs=-1 时使用默认 1 拍时长（Hold），Tap 忽略此参数
    // 返回 true = 成功放置；false = 重复或越界
    bool PlaceKeyboardNote(int timeMs, int lane, int durationMs = -1);

    // 删除指定索引的键盘音符；成功返回 true
    bool DeleteKeyboardNote(int index);

    // 查找最近的键盘音符：在 lane 上离 timeMs 最近的、偏差 ≤ toleranceMs 的音符索引
    // 未找到返回 -1
    int FindKeyboardNote(int timeMs, int lane, int toleranceMs = 80) const;

    // 选中/取消选中键盘音符
    void SelectKeyboardNote(int index);
    void ClearSelection();
    int  GetSelectedKbNote() const { return m_selectedKbNotes.empty() ? -1 : m_selectedKbNotes.front(); }

    // ── 鼠标音符工具 ─────────────────────────────────────────────────────────

    // 在鼠标编辑区放置 Circle 音符
    // nx, ny：相对于鼠标编辑区的归一化坐标（0.0~1.0）
    bool PlaceMouseNote(int timeMs, float nx, float ny,
                        sakura::game::NoteType type = sakura::game::NoteType::Circle);

    // 删除鼠标音符
    bool DeleteMouseNote(int index);

    // 查找最近的鼠标音符（时间偏差 ≤ toleranceMs，位置偏差 ≤ toleranceXY 归一化）
    int FindMouseNote(int timeMs, float nx, float ny,
                      int toleranceMs = 80, float toleranceXY = 0.05f) const;

    void SelectMouseNote(int index);
    int  GetSelectedMouseNote() const { return m_selectedMouseNotes.empty() ? -1 : m_selectedMouseNotes.front(); }

    // ── 双区多选与矩形框选 API ───────────────────────────────────────────────

    const std::vector<int>& GetSelectedKbNotes() const noexcept { return m_selectedKbNotes; }
    const std::vector<int>& GetSelectedMouseNotes() const noexcept { return m_selectedMouseNotes; }
    bool IsKbNoteSelected(int index) const noexcept;
    bool IsMouseNoteSelected(int index) const noexcept;
    void ToggleKeyboardNoteSelection(int index);
    void ToggleMouseNoteSelection(int index);
    void SelectKeyboardNotesInBox(int minTimeMs, int maxTimeMs, int minLane, int maxLane, bool additive = false);
    void SelectMouseNotesInBox(int minTimeMs, int maxTimeMs, float minNX, float maxNX, float minNY, float maxNY, bool additive = false);
    void SelectAllNotes();
    bool HasAnySelection() const noexcept { return !m_selectedKbNotes.empty() || !m_selectedMouseNotes.empty(); }
    int  DeleteSelection();

    // ── 可撤销批处理操作与剪贴板 ─────────────────────────────────────────────

    bool CopySelection();
    bool HasClipboard() const noexcept;
    int  PasteSelection(bool snapToMeasure = false);
    bool MirrorSelectionHorizontal();
    bool MirrorSelectionVertical();
    bool ScaleSelectionTime(float factor);
    bool BindSelectionLinkChord();
    void SetChartOffsetWithUndo(int newOffsetMs);
    bool ApplyDetectedTempoWithUndo(float newBpm, int newOffsetMs);
    void RawSetOffsetMs(int offsetMs);
    void RawApplyInitialTempo(float bpm, int offsetMs);
    void RawRestoreInitialTempo(float oldInfoBpm,
                                int oldOffsetMs,
                                bool hadTimingPoint,
                                const sakura::game::TimingPoint& oldTimingPoint);
    void RawReplaceNotes(std::vector<sakura::game::KeyboardNote> kb,
                         std::vector<sakura::game::MouseNote> ms);

    // ── 段落书签 CRUD 与导航 (v4.8.0，支持撤销/重做) ─────────────────────────
    const std::vector<sakura::game::ChartBookmark>& GetBookmarks() const noexcept { return m_chartData.bookmarks; }
    int  FindBookmarkNear(int timeMs, int toleranceMs = 25) const;
    int  FindPreviousBookmarkIndex(int timeMs) const;
    int  FindNextBookmarkIndex(int timeMs) const;
    bool AddBookmark(int timeMs, const std::string& label, std::uint8_t colorIndex = 0);
    bool UpdateBookmark(int index, const sakura::game::ChartBookmark& bookmark);
    bool RemoveBookmark(int index);
    std::string CycleSectionBookmarkAt(int timeMs, int toleranceMs = 25);

    // ── 可玩性体检便捷入口 ───────────────────────────────────────────────────
    std::vector<PlayabilityIssue> DiagnosePlayability() const;

    // ── Slider 构建 ───────────────────────────────────────────────────────────

    // 开始构建 Slider（放置第一个路径点，返回 true=成功）
    bool StartSlider(int timeMs, float nx, float ny);

    // 追加路径点到当前进行中的 Slider
    void AddSliderPoint(float nx, float ny);

    // 完成 Slider（将 WIP Slider 提交为正常音符）
    void FinalizeSlider();

    // 放弃 WIP Slider
    void CancelSlider();

    bool HasWipSlider()     const { return m_wipSliderActive; }
    int  GetWipSliderIndex() const { return m_wipSliderIndex; }
    const sakura::game::MouseNote* GetWipSlider() const;

    // ── 播放控制 ──────────────────────────────────────────────────────────────

    void SetCurrentTimeMs(int ms);
    int  GetCurrentTimeMs()   const { return m_currentTimeMs; }
    int  GetTotalDurationMs() const;   // 最后一个音符后 2000ms

    bool IsPlaying() const { return m_playing; }

    // Update 在编辑器每帧调用：若正在播放，则推进 m_currentTimeMs
    void Update(float dt);

    // 切换播放/暂停
    void TogglePlayback();
    void StopPlayback();

    // ── 撤销/重做 ─────────────────────────────────────────────────────────────

    void Undo();
    void Redo();

    // 执行并记录任意命令（供批量操作使用，如 Ctrl+M 镜像）
    void ExecuteCommand(std::unique_ptr<EditorCommand> cmd);
    bool CanUndo() const { return m_history.CanUndo(); }
    bool CanRedo() const { return m_history.CanRedo(); }
    std::string GetUndoDescription() const { return m_history.GetUndoDescription(); }
    std::string GetRedoDescription() const { return m_history.GetRedoDescription(); }
    int GetUndoCount() const { return m_history.GetUndoCount(); }
    int GetRedoCount() const { return m_history.GetRedoCount(); }

    // ── 原始音符操作（供 EditorCommand 子类专用，外部慎用）─────────────────────
    // 按时间升序插入音符，返回插入后的索引
    int  RawAddNote(const sakura::game::KeyboardNote& note);
    // 在指定索引处强制插入（用于 DeleteNoteCommand::Undo 精确恢复）
    void RawInsertNoteAt(int index, const sakura::game::KeyboardNote& note);
    // 移除指定索引处的音符（m_dirty 由调用方处理）
    void RawRemoveNote(int index);
    // 直接覆盖指定索引处的音符数据（用于 ModifyNoteCommand）
    void RawModifyNote(int index, const sakura::game::KeyboardNote& note);

    // 鼠标音符 raw 操作
    int  RawAddMouseNote(const sakura::game::MouseNote& note);
    void RawInsertMouseNoteAt(int index, const sakura::game::MouseNote& note);
    void RawRemoveMouseNote(int index);
    void RawModifyMouseNote(int index, const sakura::game::MouseNote& note);

    // 段落书签 raw 操作（供 EditorCommand 子类专用）
    int  RawAddBookmark(const sakura::game::ChartBookmark& bookmark);
    void RawInsertBookmarkAt(int index, const sakura::game::ChartBookmark& bookmark);
    void RawRemoveBookmark(int index);
    void RawModifyBookmark(int index, const sakura::game::ChartBookmark& bookmark);

    // Chart v4 舞台演出事件与双语歌词操作
    void AddStageEvent(const sakura::game::StageEvent& ev);
    void AddLyricLine(const sakura::game::LyricLine& line);

private:
    sakura::game::ChartInfo m_chartInfo;
    sakura::game::ChartData m_chartData;

    std::string m_folderPath;
    std::string m_diffFile = "normal.json";
    bool        m_dirty    = false;

    int          m_beatSnap         = 4;
    NoteToolType m_noteTool         = NoteToolType::Tap;
    std::vector<int> m_selectedKbNotes;
    std::vector<int> m_selectedMouseNotes;

    struct EditorClipboard
    {
        bool hasData  = false;
        int  anchorMs = 0;
        std::vector<sakura::game::KeyboardNote> kbNotes;
        std::vector<sakura::game::MouseNote>    mouseNotes;
    };
    EditorClipboard m_clipboard;

    int QuantizeToMeasure(int timeMs) const;

    // Slider 构建状态
    bool m_wipSliderActive = false;
    int  m_wipSliderIndex  = -1;  // 进行中的 slider 在 mouseNotes 中的临时索引
    sakura::game::MouseNote m_wipSlider;  // 临时存储; FinalizeSlider 后移入 mouseNotes

    int  m_currentTimeMs = 0;
    bool m_playing       = false;

    // 命令历史（撤销/重做）
    CommandHistory m_history;

    // NoteType 枚举 → 序列化字符串
    static const char* NoteTypeToStr(sakura::game::NoteType t);
};

} // namespace sakura::editor
