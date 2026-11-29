#pragma once

// audio_manager.h — 音频管理器（基于 miniaudio ma_engine 高层API）
// 单例，管理背景音乐和音效播放

#include "core/resource_manager.h"
#include "game/note.h"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <array>
#include <unordered_map>
#include <vector>

// 前向声明 miniaudio 类型（避免在头文件中包含大型单文件库）
struct ma_context;
struct ma_device;
struct ma_engine;
struct ma_sound;
struct ma_decoder;

namespace sakura::audio
{

// ── UI 音效类型 ────────────────────────────────────────────────────────────────

enum class UISFXType
{
    ButtonHover,    // 鼠标悬停
    ButtonClick,    // 按钮点击
    Transition,     // 场景切换
    ResultScore,    // 分数滚动 tick
    ResultGrade,    // 评级出现
    Toast,          // Toast 通知
    CalibrationBeat,// 延迟校准节拍
    CalibrationHit, // 延迟校准按键反馈
    DrawerSlide,    // 账号抽屉与名片浮层开合
    TabSwitch,      // 设置页/选歌三标签/竞技场切页
    RouletteTick,   // 选歌 F2 随机轮盘跳格
    RankPromote,    // 赛季排位晋升与段位通关
    Count
};

// ── Hitsound 类型 (v3.5.0: 双区演奏音 + 舞台反馈音 + 连击里程碑华彩) ───────────

enum class HitsoundType
{
    Tap,
    HoldStart,
    HoldTick,
    HoldEnd,
    ThumbBar,
    Circle,
    SliderStart,
    SliderTick,
    LinkChord,
    SynergyBurst,
    FeverTrigger,
    ComboBreak,
    ComboMilestone,
    Count
};

struct AudioDeviceInfo
{
    std::string id;
    std::string name;
    bool        isDefault = false;
};

// AudioManager — 单例音频管理器
class AudioManager
{
public:
    static AudioManager& GetInstance();

    // 禁止拷贝
    AudioManager(const AudioManager&)            = delete;
    AudioManager& operator=(const AudioManager&) = delete;

    // ── 生命周期 ──────────────────────────────────────────────────────────────

    // 初始化 miniaudio engine，从 Config 读取音量设置
    bool Initialize();

    // 关闭并释放所有音频资源
    void Shutdown();

    // ── 离线时钟（录制模式）────────────────────────────────────────────────────
    // 必须在 Initialize() 之前设置。启用后不打开任何音频设备，音乐播放头由
    // Update(dt) 按虚拟时间推进，音效不发声但保留可视化冲击效果。
    void SetOfflineClock(bool enabled);
    bool IsOfflineClock() const { return m_offlineClock; }

    // ── 背景音乐 ──────────────────────────────────────────────────────────────

    // 播放音乐（path 相对于工作目录）
    // loops: -1 = 无限循环, 0 = 播放一次, n = 循环 n 次
    // startPositionSeconds: 起播位置（秒），在 ma_sound_start 前 seek，避免竞争
    bool PlayMusic(const std::string& path, int loops = 0, double startPositionSeconds = 0.0,
                   bool startPaused = false);
    bool CrossfadeMusic(const std::string& path,
                        double startSec = 0.0,
                        double loopStartSec = 0.0,
                        double loopEndSec = 0.0,
                        int fadeMs = 280);
    void EnsureMenuBgm();
    void Update(float dt);

    // 使用已加载的 MusicHandle 播放（通过句柄反查原始路径）
    bool PlayMusicFromHandle(sakura::core::MusicHandle handle, int loops = 0);

    void PauseMusic();
    void ResumeMusic();
    void StopMusic();

    // 淡出停止（ms: 淡出时长毫秒）
    void FadeOutMusic(int ms);

    // 跳转到指定位置（秒，需要 miniaudio 支持）
    bool SetMusicPosition(double seconds);

    // 获取当前播放位置（秒）
    double GetMusicPosition() const;

    // 获取总时长（秒，-1 = 未知）
    double GetMusicDuration() const;

    bool IsPlaying() const;
    bool IsPaused()  const;

    // 当前音乐文件路径（未播放时为空）
    const std::string& GetMusicPath() const { return m_musicPath; }

    // ── 音效 ──────────────────────────────────────────────────────────────────

    // 一次性播放音效（不循环）
    void PlaySFX(const std::string& path);
    // 使用已加载的 SoundHandle 播放（通过句柄反查原始路径）
    void PlaySFXFromHandle(sakura::core::SoundHandle handle);

    // ── 音量控制 ──────────────────────────────────────────────────────────────

    // 设置各通道音量（0.0~1.0），自动与 MasterVolume 相乘
    void SetMasterVolume(float vol);
    void SetMusicVolume(float vol);
    void SetSFXVolume(float vol);
    void SetHitsoundVolume(float vol);
    void SetUISFXVolume(float vol);

    float GetMasterVolume()   const { return m_masterVolume;   }
    float GetMusicVolume()    const { return m_musicVolume;    }
    float GetSFXVolume()      const { return m_sfxVolume;      }
    float GetHitsoundVolume() const { return m_hitsoundVolume; }
    float GetUISFXVolume()    const { return m_uiSfxVolume;    }

    // 低延迟缓冲与输出设备热插拔接口 (v2.4.0)
    bool SetLatencyMode(std::string_view mode);
    const std::string& GetLatencyMode() const { return m_latencyMode; }
    std::vector<AudioDeviceInfo> GetPlaybackDevices() const;
    bool SetOutputDevice(std::string_view deviceId);
    const std::string& GetOutputDevice() const { return m_outputDeviceId; }
    int GetActualSampleRate() const { return m_actualSampleRate; }
    int GetPeriodFrames() const { return m_periodFrames; }
    float GetEstimatedOutputLatencyMs() const;
    void NotifyDeviceReroute();

    // ── 播放速度（编辑器/练习/回放剧场用）────────────────────────────────────

    // 设置音乐播放速度（1.0 = 正常，支持 0.25x ~ 2.0x，安全钳制 [0.25, 4.0]）
    void SetPlaybackSpeed(float speed);
    // 动态切换播放速度并保持当前播放位置、暂停状态与 WSOLA 锁调（0.25x ~ 2.0x）
    bool ChangePlaybackSpeedPreservePosition(float speed);
    float GetPlaybackSpeed() const { return m_playbackSpeed; }

    // ── Hitsound 系统 ─────────────────────────────────────────────────────────

    // 加载 hitsound 集（从 resources/sound/sfx/{name}/ 读取）
    // 若文件不存在，先调用 SfxGenerator 生成合成文件
    bool LoadHitsoundSet(std::string_view name);

    // 播放 hitsound（直接指定 HitsoundType）
    void PlayHitsound(HitsoundType type);
    void PlayHitsoundSpatial(HitsoundType type, float pan);

    static float ComputeKeyboardLanePan(int lane);
    static float ComputeMouseHitPan(float normX);

    // 连续滑条追踪跟随音效与零爆音释放
    void UpdateSliderLoop(bool trackingActive, float normX = 0.5f, float normSpeed = 0.0f);
    void StopSliderLoopImmediate();

    // 连击里程碑风铃华彩
    void PlayComboMilestone();

    // 全曲库响度自动均衡
    float GetActiveTrackLoudnessGain() const noexcept;
    void RefreshLoudnessNormalization();

    // 根据 NoteType 自动推断并播放 hitsound
    void PlayHitsoundForNote(sakura::game::NoteType noteType);

    // 播放判定音效（JudgeResult → perfect/great/good/bad/miss.wav）
    void PlayJudgeSFX(sakura::game::JudgeResult result);

    // 播放 UI 音效
    void PlayUISFX(UISFXType type);

    // 当前 hitsound set 名称
    const std::string& GetHitsoundSetName() const { return m_hitsoundSetName; }

    // ── 引擎访问 ──────────────────────────────────────────────────────────────

    ma_engine* GetEngine() const { return m_engine; }

private:
    AudioManager() = default;
    ~AudioManager();

    static constexpr std::size_t kVoicesPerSfx = 12;

    struct SfxVoiceSlot
    {
        ma_sound*     sound     = nullptr;
        std::uint64_t playOrder = 0;
    };

    struct MusicDeck
    {
        ma_sound*                  sound             = nullptr;
        ma_decoder*                decoder           = nullptr;
        void*                      stretchedBuffer   = nullptr;
        std::vector<float>         stretchedPcm;
        std::vector<unsigned char> compressedMusic;
        float                      activeStretchRate = 1.0f;
        float                      loudnessGain      = 1.0f;
        std::string                path;
        double                     loopStartSec      = 0.0;
        double                     loopEndSec        = 0.0;
        bool                       fadingOut         = false;
        float                      fadeOutTimer      = 0.0f;
        float                      fadeOutDuration   = 0.0f;
    };

    // 更新音乐 ma_sound 的实际音量（master * music * loudnessGain）
    void ApplyMusicVolume();
    void ApplySfxVolumes();
    void ClearDeck(MusicDeck& deck);
    bool InitDeckFromFile(MusicDeck& deck, const std::string& path, bool shouldLoop, double startSec, bool startPaused, int fadeInMs);
    bool RebuildAudioBackend();
    void PlaySFXInternal(const std::string& path, bool isUiSfx, bool allowHumanize, float pan = 0.0f);
    bool EnsureSliderLoopSound();
    void CleanupSliderLoopSound();

    ma_context* m_context      = nullptr;
    ma_device*  m_device       = nullptr;
    ma_engine*  m_engine       = nullptr;
    std::array<MusicDeck, 2> m_decks{};
    int         m_activeDeck   = 0;
    ma_sound*   m_sfxGroup     = nullptr;
    ma_sound*   m_uiSfxGroup   = nullptr;
    std::unordered_map<std::string, std::array<SfxVoiceSlot, kVoicesPerSfx>> m_sfxCache;
    std::unordered_map<std::string, std::array<SfxVoiceSlot, 6>> m_uiSfxCache;
    std::uint64_t m_voicePlayCounter = 0;
    std::uint32_t m_humanizeRng      = 0xA341316Cu;
    std::deque<std::uint64_t> m_recentHitTimestampsMs;
    void CacheSFX(const std::string& path, bool isUi = false);
    std::string m_musicPath;
    std::string m_cachedWsolaPath;
    std::vector<float> m_cachedWsolaRawPcm;

    std::string m_latencyMode      = "balanced";
    std::string m_outputDeviceId   = "default";
    int         m_actualSampleRate = 48000;
    int         m_periodFrames     = 256;
    std::atomic<bool> m_deviceRebuildPending{ false };
    float       m_rebuildCooldown  = 0.0f;

    float m_masterVolume   = 1.0f;
    float m_musicVolume    = 0.8f;
    float m_sfxVolume      = 0.8f;
    float m_hitsoundVolume = 0.85f;
    float m_uiSfxVolume    = 0.75f;
    float m_playbackSpeed  = 1.0f;

    bool  m_initialized    = false;
    bool  m_musicPaused    = false;

    // 离线时钟：虚拟播放头（秒）与播放状态，仅 m_offlineClock 时使用
    bool   m_offlineClock    = false;
    double m_virtualCursor   = 0.0;
    double m_virtualDuration = -1.0;
    double m_virtualLoopStart = 0.0;
    double m_virtualLoopEnd   = 0.0;
    bool   m_virtualPlaying  = false;
    bool   m_virtualAtEnd    = false;
    bool   m_virtualLooping  = false;

    // 淡出状态
    bool  m_fadingOut      = false;
    float m_fadeTimer      = 0.0f;
    float m_fadeDuration   = 0.0f;

    // Hitsound 文件路径缓存（按类型索引）
    std::string m_hitsoundSetName;
    std::string m_sliderLoopPath;
    ma_sound*   m_sliderLoopSound     = nullptr;
    bool        m_sliderLoopTracking  = false;
    bool        m_sliderLoopFadingOut = false;
    float       m_sliderLoopFadeTimer = 0.0f;
    std::array<std::string, static_cast<std::size_t>(HitsoundType::Count)> m_hitsoundPaths;
    std::array<std::string, 5>  m_judgeSFXPaths;   // Perfect/Great/Good/Bad/Miss
    std::array<std::string, static_cast<std::size_t>(UISFXType::Count)> m_uiSFXPaths;
};

} // namespace sakura::audio
