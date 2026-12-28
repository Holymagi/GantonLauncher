// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "config/settings.hpp"

#include <SDL2/SDL_mixer.h>
#include <cstdint>
#include <string>
#include <vector>

enum class AudioFmt { MP3 = 0, OGG, WAV, FLAC, OPUS, Other };
enum class PlayerState { Stopped = 0, Playing, Paused };
enum class RepeatMode { Off = 0, All, One };
enum class Sfx { Move = 0, Confirm, Back, Count };

// Launcher: music/ on SD, played as background music. UserTracks: the CarlNX radio folder.
enum class MusicSource { Launcher = 0, UserTracks = 1 };

struct TrackEntry {
    std::string path;
    std::string id;            // path relative to its music folder
    std::string title;         // file name without extension
    AudioFmt fmt = AudioFmt::Other;
    int64_t sizeBytes = 0;
    double durationSec = -1.0; // probed lazily when played (<0 = unknown)
    bool playable = false;     // format supported
    bool failed = false;       // turned out to be unreadable; skipped until the next scan
};

struct TrackStats {
    std::string folder;
    bool folderExists = false;
    int64_t totalBytes = 0;
};

class AudioManager {
public:
    static constexpr const char* kMenuBgmPath = "romfs:/audio/menu_bgm.mp3";
    static constexpr const char* kLauncherMusicDir  = "sdmc:/switch/GantonLauncher/music";
    static constexpr const char* kFallbackTracksDir = "sdmc:/switch/CarlNX/User Tracks";

    bool init(const Settings& settings);
    // Halts all playback, frees every music handle and closes the audio device, so the next
    // program (any game or the launcher itself) finds the audio service untouched.
    void shutdown();
    void update(float dt);

    // Fades out and stops starting songs: from here on only shutdown() follows.
    void fadeOutForExit(int fadeMs);

    // ---- Libraries (read-only scans of the SD card) ----
    void scan(MusicSource src);
    void setUserTracksDir(const std::string& dir) { userTracksDir_ = dir; }
    const TrackStats& stats(MusicSource src) const { return lib(src).stats; }
    const std::vector<TrackEntry>& tracks(MusicSource src) const { return lib(src).tracks; }

    // ---- What is loaded right now ----
    PlayerState state() const { return state_; }
    bool builtInActive() const { return state_ != PlayerState::Stopped && now_ == Now::BuiltIn; }
    bool trackActive() const { return state_ != PlayerState::Stopped && now_ == Now::Track; }
    MusicSource source() const { return src_; }
    int activeIndex(MusicSource src) const { return trackActive() && src_ == src ? lib(src).active : -1; }
    const TrackEntry* activeTrack() const;   // nullptr for the built-in track or silence
    double elapsedSec() const { return elapsed_; }
    double durationSec() const { return duration_; }

    // Last launcher track, also while something else is playing. Saved by the app.
    std::string launcherTrackId() const;

    // ---- Transport ----
    // False if the file cannot be played; whatever was playing carries on.
    bool play(MusicSource src, int index);
    void togglePlayPause();
    void stopUserTracks();                   // hands over to the background music
    bool next();
    bool prev();
    bool seekTo(double seconds);
    bool seekRelative(double delta) { return seekTo(elapsed_ + delta); }

    bool shuffle() const { return shuffle_; }
    void toggleShuffle();
    RepeatMode repeatMode() const { return repeat_; }
    void cycleRepeat();

    // ---- Volumes ----
    void applyBgmSettings(bool enabled, int volumePct);
    void setPlayerVolume(int volumePct);
    int bgmVolume() const { return bgmVolume_; }
    int playerVolume() const { return playerVolume_; }
    bool userVolumeActive() const { return trackActive() && src_ == MusicSource::UserTracks; }

    void setSfxVolume(int volumePct);
    void playSfx(Sfx fx);

    static const char* formatBadge(AudioFmt fmt);

private:
    enum class Now { None, BuiltIn, Track };
    struct Library {
        TrackStats stats;
        std::vector<TrackEntry> tracks;
        std::vector<int> order;              // shuffled playable tracks
        int active = -1;
    };

    Library& lib(MusicSource s) { return libs_[(int)s]; }
    const Library& lib(MusicSource s) const { return libs_[(int)s]; }

    void collect(Library& l, const std::string& dir, const std::string& prefix, int depth);
    void reshuffle(MusicSource src);
    int adjacent(MusicSource src, int from, int step, bool wrap) const;

    bool startTrack(MusicSource src, int index, double atSec, int fadeMs);
    // Starts the first playable track from `index` on, in direction `step`.
    bool startFrom(MusicSource src, int index, int step, int fadeMs);
    void startBuiltIn(int fadeMs);
    void startBackground(int fadeMs);        // launcher music, else the built-in track
    void leaveCurrent();                     // stops output and remembers the background position
    void applyMusicVolume();
    void buildSfx();

    bool sdlAudioInit_ = false;
    bool audioOpen_ = false;
    bool mpg123Ready_ = false;
    bool closing_ = false;

    Library libs_[2];
    std::string userTracksDir_;

    Now now_ = Now::None;
    MusicSource src_ = MusicSource::Launcher;
    PlayerState state_ = PlayerState::Stopped;
    double elapsed_ = 0.0;
    double duration_ = -1.0;

    Mix_Music* music_ = nullptr;             // current file from either library
    SDL_RWops* pcm_ = nullptr;               // its WAV/FLAC decoder, owned by music_
    Mix_Music* builtIn_ = nullptr;
    double builtInDuration_ = -1.0;

    // Background music
    bool bgmEnabled_ = true;                 // the setting
    bool bgmWanted_ = true;                  // also true after choosing a launcher track by hand
    bool bgmPaused_ = false;                 // paused by the user, so it must not resume by itself
    double launcherPos_ = 0.0;
    double builtInPos_ = 0.0;

    int bgmVolume_ = 70;
    int playerVolume_ = 85;
    bool shuffle_ = false;
    RepeatMode repeat_ = RepeatMode::Off;
    uint32_t rng_ = 0x67414E54u;

    // UI sounds are synthesised at start-up; no audio files are involved.
    std::vector<int16_t> sfxPcm_[(int)Sfx::Count];
    Mix_Chunk* sfx_[(int)Sfx::Count] = {};
    int sfxVolume_ = 0;
    uint32_t lastMoveMs_ = 0;
};
