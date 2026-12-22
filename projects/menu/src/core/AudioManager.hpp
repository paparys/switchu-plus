#pragma once
#include <SDL2/SDL_mixer.h>
#include <string>
#include <vector>
#include <unordered_map>
#include <mutex>
#include <atomic>
#include <cstdint>

enum class Sfx {
    Navigate,
    Activate,
    PageChange,
    ModalShow,
    ModalHide,
    LaunchGame,
    ThemeToggle,
    ToggleOff,
    SliderUp,
    SliderDown,
    ConfirmPositive,
    Volume,
    CartridgeClick,
};

enum class MusicRepeatMode {
    Off = 0,
    All = 1,
    One = 2,
};

struct MusicTrackInfo {
    std::string path;
    std::string filename;
    std::string relativeKey; // "track.mp3" or "Album/track.mp3" — stable playlist id
    std::string albumFolder; // empty = loose track at music root
    std::string title;
    std::string artist;
    float durationSeconds = 0.f;
    // True when duration comes from Xing/Info frames, ID3 TLEN, or a
    // non-MP3 container. False for bitrate-guessed MP3 lengths — those are
    // unsafe inputs for Mix_SetMusicPosition on Switch.
    bool seekReliable = false;
    // JPEG/PNG bytes from the first ID3 APIC frame. Loaded on demand: a music
    // library can hold hundreds of tracks, and keeping every embedded cover in
    // RAM cost up to 2 MB per track for art nobody was looking at.
    mutable std::vector<uint8_t> coverArt;
    mutable bool coverArtLoaded = false;

    std::string displayTitle() const {
        if (!title.empty() && !artist.empty())
            return artist + " - " + title;
        if (!title.empty())
            return title;
        return filename;
    }
};

class AudioManager {
public:
    AudioManager() = default;
    ~AudioManager();

    bool initialize();
    void shutdown();

    bool loadTrack(const std::string& path, const std::string& albumFolder = {});
    void clearTracks();
    void applyPlaylistOrder(const std::vector<std::string>& orderedKeys);
    void setFolderCover(const std::string& albumFolder, std::vector<uint8_t> bytes);
    const std::vector<MusicTrackInfo>& tracks() const { return m_trackInfos; }
    int trackCount() const { return static_cast<int>(m_trackInfos.size()); }
    int currentIndex() const { return m_current; }
    std::string currentDisplayTitle() const;
    std::vector<std::string> playlistFilenames() const;
    std::vector<std::string> playlistOrderKeys() const;
    bool hasAlbumFolders() const;
    std::uint64_t playlistRevision() const { return m_playlistRevision.load(); }
    const std::vector<uint8_t>* trackCoverArt(int index) const;
    const std::vector<uint8_t>* folderCoverArt(const std::string& albumFolder) const;

    void play();
    void pause();
    void stop();
    void togglePlayPause();
    void nextTrack();
    void prevTrack();
    void playTrackAt(int index);
    bool moveTrack(int from, int to);

    void setVolume(float vol);
    float volume() const { return m_volume; }
    bool  isPlaying() const { return m_playing.load(); }
    bool  isPaused() const { return m_paused; }

    void setMusicFade(float fade);
    float musicFade() const { return m_musicFade; }

    void setShuffle(bool enabled);
    bool shuffle() const { return m_shuffle; }
    void setRepeatMode(MusicRepeatMode mode);
    MusicRepeatMode repeatMode() const { return m_repeat; }

    /// When false, HOME/boot restore always starts the track at 0.
    /// When true, mid-track resume is attempted (MP3 only with safety caps).
    void setResumePositionEnabled(bool enabled) { m_resumePositionEnabled = enabled; }
    bool resumePositionEnabled() const { return m_resumePositionEnabled; }

    void update(float dt);
    float positionSeconds() const { return m_positionSeconds; }
    float durationSeconds() const;
    void setPositionSeconds(float seconds);
    void seekTo(float seconds);
    const std::vector<uint8_t>& currentCoverArt() const;

    /// Resume by stable track key when possible. If the saved track is gone
    /// (user deleted/renamed files), starts from the first remaining track at 0
    /// instead of seeking into a different file at the old index/position —
    /// Mix_SetMusicPosition into the wrong MP3 can hang SDL_mixer on Switch.
    void restorePlaybackState(int trackIndex,
                              float positionSeconds,
                              bool playing,
                              const std::string& trackKey = {});
    /// Apply a deferred Mix_SetMusicPosition after HOME is interactive.
    /// No-ops while warm-up frames remain or nothing is pending.
    void updateDeferredSeek();
    bool hasDeferredSeek() const { return m_deferredSeekSeconds >= 0.f; }

    /// Current track's playlist key, or empty if none.
    std::string currentTrackKey() const;
    /// Drop stale playlist keys and rewrite index/key/position when the saved
    /// resume target is no longer on disk. Returns true if config fields changed.
    bool reconcileResumeConfig(int& trackIndex,
                               float& positionSeconds,
                               std::string& trackKey,
                               std::vector<std::string>& playlistOrder) const;

    void loadSfx(Sfx id, const std::string& path);
    void clearSfx();
    // pitchBias (0 = random variant) steers variable-pitch cues to an
    // absolute shade, e.g. >1 brighter for right/up focus moves.
    void playSfx(Sfx id, float pitchBias = 0.f);
    void loadNamedSfx(const std::string& id, const std::string& path, float volumeScale = 1.f);
    void playNamedSfx(const std::string& id);
    // Unload clips that have not been played for a while. Registration is kept,
    // so a trimmed clip simply reloads on its next play.
    void trimSfx(float idleSeconds = 30.f);
    void setSfxVolume(float vol);
    float sfxVolume() const { return m_sfxVolume; }

private:
    static std::atomic<AudioManager*> s_instance;
    static void onTrackFinished();

    void applyMusicVolume();
    void playCurrentInternal(bool fromStart);
    void rebuildShuffleOrder(bool keepCurrent);
    int nextIndexInOrder(int from) const;
    int prevIndexInOrder(int from) const;
    int findTrackIndexByKeyUnlocked(const std::string& trackKey) const;
    float sanitizeSeekSecondsForDuration(float positionSeconds, float durationSeconds) const;
    float sanitizeSeekSecondsUnlocked(float positionSeconds) const;
    /// Resume-only sanitizer: drops unreliable / deep MP3 hard-seeks that can
    /// freeze SDL_mixer on Switch, while keeping shallow mid-track resume.
    float sanitizeResumeSeekUnlocked(float positionSeconds) const;
    bool currentTrackFileExistsUnlocked() const;
    bool currentTrackIsMp3Unlocked() const;
    static std::string cleanedFilenameTitle(const std::string& filename);
    static void readMp3Metadata(const std::string& path, MusicTrackInfo& info);
    static void readMp3CoverArt(const std::string& path, std::vector<uint8_t>& out);
    static bool pathLooksLikeMp3(const std::string& path);
    /// Reject MP4/AAC (ftyp…) and other non-decodable-on-Switch containers that
    /// are often mislabeled .mp3 — Mix_PlayMusic can soft-lock the console.
    static bool audioContainerLooksSafe(const std::string& path);

    std::mutex m_trackMutex;
    std::vector<Mix_Music*> m_tracks;
    std::vector<MusicTrackInfo> m_trackInfos;
    std::unordered_map<std::string, std::vector<uint8_t>> m_folderCovers;
    std::vector<int> m_shuffleOrder;
    std::atomic<std::uint64_t> m_playlistRevision{0};
    int   m_current = 0;
    float m_volume  = 0.5f;
    float m_musicFade = 1.f;
    float m_positionSeconds = 0.f;
    float m_deferredSeekSeconds = -1.f;
    int   m_deferredSeekWarmupFrames = 0;
    bool  m_restoreFadeIn = false;
    bool  m_resumePositionEnabled = true;
    std::atomic<bool> m_playing{false};
    bool  m_paused = false;
    bool  m_shuffle = false;
    MusicRepeatMode m_repeat = MusicRepeatMode::All;
    bool  m_initialized = false;
    bool  m_suppressFinishedHook = false;

    /// True for clips that repeat with focus movement, so they are detuned a
    /// little on each play instead of sounding like one looped sample.
    static bool sfxVariesPitch(int key);
    /// Pitch variants for a registered clip, rendered on first use.
    Mix_Chunk* selectPitchVariantUnlocked(int key, float pitchBias = 0.f);
    static Mix_Chunk* renderPitchVariant(const Mix_Chunk& src, float pitch,
                                         float lowPassHz, int srcChannels,
                                         float srcRate);
    void freeSfxVariantsUnlocked();

    std::mutex m_sfxMutex;
    // Registered path per clip; the PCM is decoded on first play (Mix_LoadWAV)
    // rather than at startup, then trimmed once idle.
    std::unordered_map<int, std::string> m_sfxPaths;
    std::unordered_map<std::string, std::string> m_namedSfxPaths;
    std::unordered_map<int, Mix_Chunk*> m_sfx;
    std::unordered_map<int, std::vector<Mix_Chunk*>> m_sfxVariants;
    std::unordered_map<int, int> m_sfxLastVariant;
    std::unordered_map<std::string, Mix_Chunk*> m_namedSfx;
    std::unordered_map<std::string, float> m_namedSfxVolumeScales;
    std::unordered_map<int, float> m_sfxLastUse;
    std::unordered_map<std::string, float> m_namedSfxLastUse;
    float m_sfxClock = 0.f;
    float m_sfxTrimTimer = 0.f;
    float m_sfxVolume = 0.7f;
};
