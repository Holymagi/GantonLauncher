// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "config/settings.hpp"

#include <SDL2/SDL_mixer.h>
#include <cstdint>
#include <string>
#include <vector>

enum class AudioFmt {
    MP3 = 0,
    OGG,
    WAV,
    FLAC,
    OPUS,
    Other,
};

enum class PlayerState {
    Stopped = 0,
    Playing,
    Paused,
};

enum class RepeatMode {
    Off = 0,
    All,
    One,
};

struct UserTrackEntry {
    std::string path;
    std::string filename;
    std::string title;     // filename without extension
    AudioFmt fmt = AudioFmt::Other;
    int64_t sizeBytes = 0;
    double durationSec = -1.0; // probed lazily when played (<0 = unknown)
    bool playable = false;
};

struct UserTracksStats {
    std::string scannedPath;
    bool folderExists = false;
    int totalFiles = 0;
    int64_t totalBytes = 0;
    int mp3Count = 0;
    int oggCount = 0;
    int wavCount = 0;
    int flacCount = 0;
    int otherCount = 0;
};

class AudioManager {
public:
    static constexpr const char* kMenuBgmPath = "romfs:/audio/menu_bgm.mp3";
    static constexpr const char* kPrimaryTracksDir  = "sdmc:/switch/CarlNX/user/User Tracks";
    static constexpr const char* kFallbackTracksDir = "sdmc:/switch/CarlNX/User Tracks";

    bool init(const Settings& settings);
    // Cleanly halts all playback, frees Mix_Music handles, and closes the audio device
    // so chainloaded games (gta_sa.nro) never suffer audio device lockups.
    void shutdown();

    void update(float dt);

    // ---- Menu BGM ----
    void applyBgmSettings(bool enabled, int volumePct);
    bool isBgmPlaying() const { return bgmPlaying_; }
    void fadeOutForLaunch(int fadeMs = 140);

    // ---- User Tracks Scanner (Read-Only) ----
    void scanUserTracks();
    const UserTracksStats& stats() const { return stats_; }
    const std::vector<UserTrackEntry>& tracks() const { return tracks_; }

    // ---- Built-in User Tracks Music Player ----
    PlayerState playerState() const { return userState_; }
    bool hasActiveUserTrack() const {
        return userState_ != PlayerState::Stopped && activeTrack_ >= 0 &&
               (size_t)activeTrack_ < tracks_.size();
    }
    int activeTrackIndex() const { return activeTrack_; }
    const UserTrackEntry* activeTrack() const;

    bool playTrack(int index);
    void togglePlayPause();
    void stopUserTrack();          // Stops User Track and auto-resumes Menu BGM (if enabled)
    bool nextTrack(bool manual = true);
    bool prevTrack();

    bool seekTo(double seconds);
    bool seekRelative(double deltaSeconds);

    double elapsedSec() const { return userElapsedSec_; }
    double durationSec() const { return userDurationSec_; }

    bool shuffle() const { return shuffle_; }
    void toggleShuffle();

    RepeatMode repeatMode() const { return repeat_; }
    void cycleRepeat();

    int playerVolume() const { return playerVolume_; }
    void setPlayerVolume(int volumePct);

    static const char* formatBadge(AudioFmt fmt);

private:
    void startOrResumeBgm(bool fadeIn);
    void pauseBgmForUserTrack();
    void freeUserMusic();
    void rebuildShuffleOrder(int keepFirstIdx);
    int pickAdjacentTrack(int step, bool allowWrap) const;

    static int pctToMixVol(int pct);
    static double probeDurationSec(const std::string& path, AudioFmt fmt);

    bool sdlAudioInit_ = false;
    bool audioOpen_ = false;
    bool mpg123Ready_ = false;

    // Menu BGM state
    Mix_Music* bgmMusic_ = nullptr;
    bool bgmEnabled_ = true;
    int bgmVolume_ = 70;
    bool bgmPlaying_ = false;
    double bgmElapsedSec_ = 0.0;
    double bgmDurationSec_ = -1.0;

    // User Tracks scanner + player state
    UserTracksStats stats_;
    std::vector<UserTrackEntry> tracks_;
    std::vector<int> shuffleOrder_;

    Mix_Music* userMusic_ = nullptr;
    PlayerState userState_ = PlayerState::Stopped;
    int activeTrack_ = -1;
    int playerVolume_ = 85;
    bool shuffle_ = false;
    RepeatMode repeat_ = RepeatMode::Off;
    double userElapsedSec_ = 0.0;
    double userDurationSec_ = -1.0;
    uint32_t rngState_ = 0x67414E54u;
};
