#pragma once

// chart.h — 谱面相关数据结构（元信息 + 谱面数据）

#include "note.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace sakura::game
{

// ── 时间点 ─────────────────────────────────────────────────────────────────────

// TimingPoint — BPM/拍号变化点
struct TimingPoint
{
    int   time              = 0;    // 时间（毫秒）
    float bpm               = 120.0f;
    int   timeSigNumerator  = 4;    // 拍号分子（如 4/4 中的 4）
    int   timeSigDenominator = 4;   // 拍号分母（如 4/4 中的 4）
};

// SVPoint — 滚动速度变化点（Scroll Velocity）
struct SVPoint
{
    int         time   = 0;        // 时间（毫秒）
    float       speed  = 1.0f;     // 速度倍率（相对于 NoteSpeed 配置）
    std::string easing = "linear"; // 缓动方式（linear/ease_in/ease_out 等）
};

// StageEvent — 舞台镜头/氛围演出事件 (Chart v4)
struct StageEvent
{
    int         time      = 0;       // 触发时间（毫秒）
    int         duration  = 600;     // 持续时长（毫秒）
    std::string type      = "pulse"; // pulse | vignette | tint | petal_burst
    float       intensity = 0.5f;    // 强度（0.0 ~ 2.0）
    int         colorR    = 246;
    int         colorG    = 178;
    int         colorB    = 206;
};

// LyricLine — 双语时间轴同步歌词 (Chart v4)
struct LyricLine
{
    int         time    = 0;   // 起始时间（毫秒）
    int         endTime = 0;   // 结束时间（毫秒）
    std::string text;          // 原文歌词
    std::string subText;       // 副行译文/注音（可选）
};

// ChartBookmark — 制谱工坊段落书签旗标 (v4.8.0，不影响谱面竞技哈希)
struct ChartBookmark
{
    int          timeMs     = 0;
    std::string  label;
    std::uint8_t colorIndex = 0;
};

// ── 难度信息 ──────────────────────────────────────────────────────────────────

struct DifficultyInfo
{
    std::string name           = "Normal"; // 难度名称
    float       level          = 5.0f;     // 难度等级（1.0~15.0，支持小数）
    std::string chartFile;                 // 谱面数据文件名（相对于谱面目录）
    int         noteCount      = 0;        // 键盘音符总数
    int         holdCount      = 0;        // Hold 音符总数
    int         mouseNoteCount = 0;        // 鼠标音符总数
    int         thumbCount     = 0;        // 空格樱枝横梁音符数 (Chart v3)
    int         synergyCount   = 0;        // 连携/组合技音符数 (Chart v3)
};

// ── 谱面元信息 ────────────────────────────────────────────────────────────────

struct ChartInfo
{
    int         version          = 2;
    std::string id;                        // 唯一标识符（与文件夹名一致）
    std::string title;                     // 曲目名称
    std::string artist;                    // 曲师/歌手
    std::string charter;                   // 谱面作者
    std::string source;                    // 来源信息（可选）
    std::vector<std::string> tags;         // 标签列表

    std::string musicFile;                 // 音乐文件名
    std::string coverFile;                 // 封面图片文件名
    std::string backgroundFile;            // 背景图片文件名
    std::string videoFile;                 // 背景视频文件名（可选 MP4/WebM）
    int         previewTime      = 0;      // 预览起始时间（毫秒）

    float       bpm              = 120.0f; // 基础 BPM
    int         offset           = 0;      // 音频偏移（毫秒）

    std::string folderPath;                // 谱面文件夹完整路径（运行时填充）
    std::vector<DifficultyInfo> difficulties;
};

// ── 谱面完整数据 ──────────────────────────────────────────────────────────────

struct ChartData
{
    int         version        = 2;
    std::vector<TimingPoint>  timingPoints;   // 时间变化点列表（按 time 升序）
    std::vector<SVPoint>      svPoints;       // SV 变化点列表（按 time 升序）
    std::vector<KeyboardNote> keyboardNotes;  // 键盘端音符（按 time 升序）
    std::vector<MouseNote>    mouseNotes;     // 鼠标端音符（按 time 升序）
    std::vector<StageEvent>    stageEvents;    // 舞台演出事件列表 (Chart v4)
    std::vector<LyricLine>     lyrics;         // 时间轴双语歌词列表 (Chart v4)
    std::vector<ChartBookmark> bookmarks;      // 编辑器段落书签列表 (v4.8.0)
};

// ── 游戏结果 ──────────────────────────────────────────────────────────────────

// 单次判定遥测采样（用于全屏深度结算分析报告）
struct JudgmentSample
{
    int         timeMs     = 0;
    int         hitErrorMs = 0;
    JudgeResult result     = JudgeResult::None;
    bool        isKeyboard = true;
    int         lane       = 0;
    bool        isSynergy  = false;
    int         comboAfter = 0;
    bool        timed      = false;
    float       x          = 0.5f;
    float       y          = 0.5f;
};

// GameResult — 一局游戏的完整结果，用于传递给结算界面和数据库
struct GameResult
{
    std::string chartHash;
    std::string chartId;            // 谱面 ID
    std::string chartTitle;         // 曲目名称（显示用）
    std::string difficulty;         // 难度名称
    int         difficultyIndex = 0;
    float       difficultyLevel = 0.0f;

    int     score       = 0;        // 最终分数（0~1,000,000+）
    float   accuracy    = 0.0f;     // 准确率（0.0~100.0%）
    int     maxCombo    = 0;        // 最大连击
    Grade   grade       = Grade::D; // 评级

    int     perfectCount = 0;
    int     greatCount   = 0;
    int     goodCount    = 0;
    int     badCount     = 0;
    int     missCount    = 0;

    bool    isFullCombo  = false;   // 全连击（0 Miss + 0 Bad）
    bool    isAllPerfect = false;   // 全完美
    double  playTimeSeconds = 0.0;  // 本次游玩时长（秒）

    long long playedAt   = 0;       // Unix 时间戳（秒）
    std::vector<int> hitErrors;     // 每个音符的判定偏差（毫秒）
    std::vector<JudgmentSample> samples; // 逐判定遥测（详细结算报告）
    int totalJudgments = 0;
    int synergyCount   = 0;        // 本局触发的跨区连携/樱绽组合技次数
    int thumbHitCount  = 0;        // 本局命中的樱枝空格横梁次数
    int feverCount     = 0;        // 本局触发的樱满开 Fever 次数
    int feverBonus     = 0;        // Fever 附加表现分
    bool assisted = false;         // demonstration / practice / replay never enter personal records
    float playbackRate = 1.0f;
    std::string replayFile;
    std::uint32_t modFlags = 0;
    std::uint32_t modSeed = 0;
    bool failedByMod = false;
};

} // namespace sakura::game
