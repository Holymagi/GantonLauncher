// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/audio_manager.hpp"

#include "util/fs.hpp"

#include <FLAC/metadata.h>
#include <SDL2/SDL.h>
#include <mpg123.h>
#include <opus/opusfile.h>
#include <tremor/ivorbisfile.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>

namespace {

std::string toLower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::string extLower(const std::string& filename) {
    size_t dot = filename.find_last_of('.');
    if (dot == std::string::npos || dot + 1 >= filename.size()) return {};
    return toLower(filename.substr(dot + 1));
}

std::string stripExt(const std::string& filename) {
    size_t dot = filename.find_last_of('.');
    if (dot == std::string::npos || dot == 0) return filename;
    return filename.substr(0, dot);
}

bool isIgnoredMetaFile(const std::string& name) {
    if (name.empty() || name[0] == '.') return true;
    std::string low = toLower(name);
    return low == "desktop.ini" || low == "thumbs.db" || low == ".ds_store" ||
           low == "readme.txt";
}

uint16_t readLE16(const uint8_t* p) {
    return (uint16_t)(p[0] | (uint16_t(p[1]) << 8));
}

uint32_t readLE32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

double probeWavDuration(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return -1.0;

    uint8_t riff[12];
    if (std::fread(riff, 1, 12, f) != 12 || std::memcmp(riff, "RIFF", 4) != 0 ||
        std::memcmp(riff + 8, "WAVE", 4) != 0) {
        std::fclose(f);
        return -1.0;
    }

    uint32_t byteRate = 0;
    uint32_t dataBytes = 0;
    for (int iter = 0; iter < 16; ++iter) {
        uint8_t chdr[8];
        if (std::fread(chdr, 1, 8, f) != 8) break;
        uint32_t csize = readLE32(chdr + 4);
        long nextPos = std::ftell(f) + (long)csize + (long)(csize & 1u);

        if (std::memcmp(chdr, "fmt ", 4) == 0 && csize >= 16) {
            uint8_t fmt[16];
            if (std::fread(fmt, 1, 16, f) == 16) {
                (void)readLE16(fmt);
                byteRate = readLE32(fmt + 8);
            }
        } else if (std::memcmp(chdr, "data", 4) == 0) {
            dataBytes = csize;
        }

        if (byteRate > 0 && dataBytes > 0) break;
        if (std::fseek(f, nextPos, SEEK_SET) != 0) break;
    }

    std::fclose(f);
    if (byteRate > 0 && dataBytes > 0) {
        return (double)dataBytes / (double)byteRate;
    }
    return -1.0;
}

} // namespace

int AudioManager::pctToMixVol(int pct) {
    pct = std::max(0, std::min(100, pct));
    return (pct * MIX_MAX_VOLUME + 50) / 100;
}

const char* AudioManager::formatBadge(AudioFmt fmt) {
    switch (fmt) {
        case AudioFmt::MP3:   return "MP3";
        case AudioFmt::OGG:   return "OGG";
        case AudioFmt::WAV:   return "WAV";
        case AudioFmt::FLAC:  return "FLAC";
        case AudioFmt::OPUS:  return "OPUS";
        case AudioFmt::Other: return "OTHER";
    }
    return "OTHER";
}

double AudioManager::probeDurationSec(const std::string& path, AudioFmt fmt) {
    switch (fmt) {
        case AudioFmt::WAV:
            return probeWavDuration(path);

        case AudioFmt::FLAC: {
            FLAC__StreamMetadata meta;
            if (FLAC__metadata_get_streaminfo(path.c_str(), &meta) &&
                meta.data.stream_info.sample_rate > 0 &&
                meta.data.stream_info.total_samples > 0) {
                return (double)meta.data.stream_info.total_samples /
                       (double)meta.data.stream_info.sample_rate;
            }
            return -1.0;
        }

        case AudioFmt::OGG: {
            FILE* f = std::fopen(path.c_str(), "rb");
            if (!f) return -1.0;
            OggVorbis_File vf;
            if (ov_open(f, &vf, nullptr, 0) != 0) {
                std::fclose(f);
                return -1.0;
            }
            ogg_int64_t ms = ov_time_total(&vf, -1);
            ov_clear(&vf); // closes `f`
            return ms > 0 ? ((double)ms / 1000.0) : -1.0;
        }

        case AudioFmt::OPUS: {
            int err = 0;
            OggOpusFile* of = op_open_file(path.c_str(), &err);
            if (!of) return -1.0;
            ogg_int64_t pcm = op_pcm_total(of, -1);
            op_free(of);
            return pcm > 0 ? ((double)pcm / 48000.0) : -1.0;
        }

        case AudioFmt::MP3: {
            mpg123_handle* mh = mpg123_new(nullptr, nullptr);
            if (!mh) return -1.0;
            double dur = -1.0;
            if (mpg123_open(mh, path.c_str()) == MPG123_OK) {
                long rate = 0;
                int ch = 0, enc = 0;
                if (mpg123_getformat(mh, &rate, &ch, &enc) == MPG123_OK && rate > 0) {
                    off_t samples = mpg123_length(mh);
                    if (samples > 0) {
                        dur = (double)samples / (double)rate;
                    }
                }
                mpg123_close(mh);
            }
            mpg123_delete(mh);
            return dur;
        }

        case AudioFmt::Other:
            break;
    }
    return -1.0;
}

bool AudioManager::init(const Settings& settings) {
    bgmEnabled_ = settings.bgmEnabled;
    bgmVolume_ = std::max(0, std::min(100, settings.bgmVolume));
    playerVolume_ = std::max(0, std::min(100, settings.playerVolume));
    rngState_ ^= (uint32_t)SDL_GetPerformanceCounter();

    if (SDL_InitSubSystem(SDL_INIT_AUDIO) < 0) {
        sdlAudioInit_ = false;
        return false;
    }
    sdlAudioInit_ = true;

    mpg123Ready_ = (mpg123_init() == MPG123_OK);

    Mix_Init(MIX_INIT_MP3 | MIX_INIT_OGG | MIX_INIT_FLAC | MIX_INIT_OPUS);
    if (Mix_OpenAudio(48000, MIX_DEFAULT_FORMAT, 2, 2048) < 0) {
        audioOpen_ = false;
        return false;
    }
    audioOpen_ = true;

    if (fsx::isFile(kMenuBgmPath)) {
        bgmMusic_ = Mix_LoadMUS(kMenuBgmPath);
        if (bgmMusic_ && mpg123Ready_) {
            bgmDurationSec_ = probeDurationSec(kMenuBgmPath, AudioFmt::MP3);
        }
    }

    if (bgmEnabled_ && bgmMusic_) {
        startOrResumeBgm(false);
    }
    return true;
}

void AudioManager::shutdown() {
    if (audioOpen_) {
        Mix_HookMusicFinished(nullptr);
        Mix_HaltChannel(-1);
        Mix_HaltMusic();
    }
    freeUserMusic();
    if (bgmMusic_) {
        Mix_FreeMusic(bgmMusic_);
        bgmMusic_ = nullptr;
    }
    bgmPlaying_ = false;
    userState_ = PlayerState::Stopped;
    activeTrack_ = -1;

    if (audioOpen_) {
        Mix_CloseAudio();
        audioOpen_ = false;
    }
    Mix_Quit();
    if (mpg123Ready_) {
        mpg123_exit();
        mpg123Ready_ = false;
    }
    if (sdlAudioInit_) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        sdlAudioInit_ = false;
    }
}

void AudioManager::fadeOutForLaunch(int fadeMs) {
    if (!audioOpen_) return;
    if (Mix_PlayingMusic()) {
        if (fadeMs > 0) Mix_FadeOutMusic(fadeMs);
        else Mix_HaltMusic();
    }
}

void AudioManager::freeUserMusic() {
    if (userMusic_) {
        Mix_FreeMusic(userMusic_);
        userMusic_ = nullptr;
    }
}

void AudioManager::startOrResumeBgm(bool fadeIn) {
    if (!audioOpen_ || !bgmMusic_ || !bgmEnabled_ || userState_ != PlayerState::Stopped) return;

    Mix_VolumeMusic(pctToMixVol(bgmVolume_));
    if (bgmPlaying_ && Mix_PlayingMusic()) {
        if (Mix_PausedMusic()) Mix_ResumeMusic();
        return;
    }

    double resumePos = bgmElapsedSec_;
    if (bgmDurationSec_ > 1.0 && resumePos >= bgmDurationSec_) {
        resumePos = std::fmod(resumePos, bgmDurationSec_);
    }

    int rc = -1;
    if (fadeIn && resumePos > 0.25) {
        rc = Mix_FadeInMusicPos(bgmMusic_, -1, 350, resumePos);
    }
    if (rc != 0) {
        if (fadeIn) rc = Mix_FadeInMusic(bgmMusic_, -1, 350);
        else rc = Mix_PlayMusic(bgmMusic_, -1);
    }
    bgmPlaying_ = (rc == 0);
}

void AudioManager::pauseBgmForUserTrack() {
    if (!audioOpen_) return;
    if (bgmPlaying_) {
        if (bgmDurationSec_ > 1.0 && bgmElapsedSec_ >= bgmDurationSec_) {
            bgmElapsedSec_ = std::fmod(bgmElapsedSec_, bgmDurationSec_);
        }
        Mix_HaltMusic();
        bgmPlaying_ = false;
    }
}

void AudioManager::applyBgmSettings(bool enabled, int volumePct) {
    bgmEnabled_ = enabled;
    bgmVolume_ = std::max(0, std::min(100, volumePct));
    if (!audioOpen_) return;

    // Never interrupt an active User Track; BGM resumes automatically once User Track stops.
    if (userState_ != PlayerState::Stopped) return;

    if (bgmEnabled_) {
        if (!bgmPlaying_) {
            startOrResumeBgm(true);
        } else {
            Mix_VolumeMusic(pctToMixVol(bgmVolume_));
        }
    } else if (bgmPlaying_) {
        Mix_HaltMusic();
        bgmPlaying_ = false;
    }
}

void AudioManager::scanUserTracks() {
    std::string activePath;
    if (activeTrack_ >= 0 && (size_t)activeTrack_ < tracks_.size()) {
        activePath = tracks_[(size_t)activeTrack_].path;
    }

    stats_ = UserTracksStats{};
    tracks_.clear();

    if (fsx::isDir(kPrimaryTracksDir)) {
        stats_.scannedPath = kPrimaryTracksDir;
        stats_.folderExists = true;
    } else if (fsx::isDir(kFallbackTracksDir)) {
        stats_.scannedPath = kFallbackTracksDir;
        stats_.folderExists = true;
    } else {
        stats_.scannedPath = kPrimaryTracksDir;
        stats_.folderExists = false;
        if (userState_ != PlayerState::Stopped) stopUserTrack();
        return;
    }

    DIR* d = opendir(stats_.scannedPath.c_str());
    if (!d) {
        stats_.folderExists = false;
        return;
    }

    while (struct dirent* e = readdir(d)) {
        std::string fname = e->d_name;
        if (isIgnoredMetaFile(fname)) continue;

        std::string full = stats_.scannedPath + "/" + fname;
        struct stat st;
        if (stat(full.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;

        std::string ext = extLower(fname);
        UserTrackEntry trk;
        trk.path = full;
        trk.filename = fname;
        trk.title = stripExt(fname);
        trk.sizeBytes = (int64_t)st.st_size;

        if (ext == "mp3") {
            trk.fmt = AudioFmt::MP3;
            trk.playable = true;
            ++stats_.mp3Count;
        } else if (ext == "ogg" || ext == "oga") {
            trk.fmt = AudioFmt::OGG;
            trk.playable = true;
            ++stats_.oggCount;
        } else if (ext == "wav") {
            trk.fmt = AudioFmt::WAV;
            trk.playable = true;
            ++stats_.wavCount;
        } else if (ext == "flac") {
            trk.fmt = AudioFmt::FLAC;
            trk.playable = true;
            ++stats_.flacCount;
        } else if (ext == "opus") {
            trk.fmt = AudioFmt::OPUS;
            trk.playable = true;
            ++stats_.otherCount;
        } else {
            trk.fmt = AudioFmt::Other;
            trk.playable = false;
            ++stats_.otherCount;
        }

        stats_.totalFiles += 1;
        stats_.totalBytes += trk.sizeBytes;
        tracks_.push_back(std::move(trk));
    }
    closedir(d);

    std::sort(tracks_.begin(), tracks_.end(), [](const UserTrackEntry& a, const UserTrackEntry& b) {
        std::string la = toLower(a.filename);
        std::string lb = toLower(b.filename);
        if (la != lb) return la < lb;
        return a.filename < b.filename;
    });

    int newActive = -1;
    if (!activePath.empty()) {
        for (size_t i = 0; i < tracks_.size(); ++i) {
            if (tracks_[i].path == activePath) {
                newActive = (int)i;
                if (userDurationSec_ > 0.0) tracks_[i].durationSec = userDurationSec_;
                break;
            }
        }
    }
    if (!activePath.empty() && newActive < 0 && userState_ != PlayerState::Stopped) {
        stopUserTrack();
    } else {
        activeTrack_ = newActive;
    }

    rebuildShuffleOrder(activeTrack_);
}

void AudioManager::rebuildShuffleOrder(int keepFirstIdx) {
    shuffleOrder_.clear();
    shuffleOrder_.reserve(tracks_.size());
    for (int i = 0; i < (int)tracks_.size(); ++i) {
        if (tracks_[(size_t)i].playable) shuffleOrder_.push_back(i);
    }
    if (shuffleOrder_.size() <= 1) return;

    // Xorshift32 Fisher-Yates shuffle (no <random> bloat needed).
    for (size_t i = shuffleOrder_.size() - 1; i > 0; --i) {
        rngState_ ^= rngState_ << 13;
        rngState_ ^= rngState_ >> 17;
        rngState_ ^= rngState_ << 5;
        size_t j = (size_t)(rngState_ % (uint32_t)(i + 1));
        std::swap(shuffleOrder_[i], shuffleOrder_[j]);
    }

    if (keepFirstIdx >= 0) {
        auto it = std::find(shuffleOrder_.begin(), shuffleOrder_.end(), keepFirstIdx);
        if (it != shuffleOrder_.end() && it != shuffleOrder_.begin()) {
            std::iter_swap(shuffleOrder_.begin(), it);
        }
    }
}

const UserTrackEntry* AudioManager::activeTrack() const {
    if (activeTrack_ < 0 || (size_t)activeTrack_ >= tracks_.size()) return nullptr;
    return &tracks_[(size_t)activeTrack_];
}

bool AudioManager::playTrack(int index) {
    if (!audioOpen_ || index < 0 || (size_t)index >= tracks_.size()) return false;
    UserTrackEntry& trk = tracks_[(size_t)index];
    if (!trk.playable) return false;

    // Auto-pause Menu BGM before loading & playing the User Track.
    pauseBgmForUserTrack();
    Mix_HaltMusic();
    freeUserMusic();

    Mix_Music* mus = Mix_LoadMUS(trk.path.c_str());
    if (!mus) {
        userState_ = PlayerState::Stopped;
        activeTrack_ = -1;
        startOrResumeBgm(true);
        return false;
    }

    if (trk.durationSec < 0.0) {
        trk.durationSec = probeDurationSec(trk.path, trk.fmt);
    }

    userMusic_ = mus;
    activeTrack_ = index;
    userElapsedSec_ = 0.0;
    userDurationSec_ = trk.durationSec;

    Mix_VolumeMusic(pctToMixVol(playerVolume_));
    if (Mix_PlayMusic(userMusic_, 1) != 0) {
        freeUserMusic();
        userState_ = PlayerState::Stopped;
        activeTrack_ = -1;
        startOrResumeBgm(true);
        return false;
    }

    userState_ = PlayerState::Playing;
    return true;
}

void AudioManager::togglePlayPause() {
    if (!audioOpen_) return;
    if (userState_ == PlayerState::Playing) {
        Mix_PauseMusic();
        userState_ = PlayerState::Paused;
    } else if (userState_ == PlayerState::Paused) {
        Mix_VolumeMusic(pctToMixVol(playerVolume_));
        Mix_ResumeMusic();
        userState_ = PlayerState::Playing;
    } else if (!tracks_.empty()) {
        // Start first playable track.
        for (size_t i = 0; i < tracks_.size(); ++i) {
            if (tracks_[i].playable) {
                playTrack((int)i);
                break;
            }
        }
    }
}

void AudioManager::stopUserTrack() {
    if (userState_ == PlayerState::Stopped && !userMusic_) return;
    if (audioOpen_) Mix_HaltMusic();
    freeUserMusic();
    userState_ = PlayerState::Stopped;
    activeTrack_ = -1;
    userElapsedSec_ = 0.0;
    userDurationSec_ = -1.0;

    // Auto-resume Menu BGM when User Track stops (if Menu BGM is enabled).
    startOrResumeBgm(true);
}

int AudioManager::pickAdjacentTrack(int step, bool allowWrap) const {
    if (tracks_.empty()) return -1;

    if (shuffle_ && !shuffleOrder_.empty()) {
        int n = (int)shuffleOrder_.size();
        int curPos = 0;
        for (int i = 0; i < n; ++i) {
            if (shuffleOrder_[(size_t)i] == activeTrack_) {
                curPos = i;
                break;
            }
        }
        int nextPos = curPos + step;
        if (nextPos < 0 || nextPos >= n) {
            if (!allowWrap) return -1;
            nextPos = ((nextPos % n) + n) % n;
        }
        return shuffleOrder_[(size_t)nextPos];
    }

    int n = (int)tracks_.size();
    int cur = activeTrack_ >= 0 ? activeTrack_ : (step > 0 ? -1 : n);
    for (int tries = 0; tries < n; ++tries) {
        cur += step;
        if (cur < 0 || cur >= n) {
            if (!allowWrap) return -1;
            cur = ((cur % n) + n) % n;
        }
        if (tracks_[(size_t)cur].playable) return cur;
    }
    return -1;
}

bool AudioManager::nextTrack(bool manual) {
    bool wrap = manual || (repeat_ == RepeatMode::All);
    int next = pickAdjacentTrack(1, wrap);
    if (next < 0) {
        if (!manual) stopUserTrack();
        return false;
    }
    return playTrack(next);
}

bool AudioManager::prevTrack() {
    if (userState_ != PlayerState::Stopped && userElapsedSec_ > 3.0) {
        if (seekTo(0.0)) return true;
    }
    int prev = pickAdjacentTrack(-1, true);
    if (prev < 0) return false;
    return playTrack(prev);
}

bool AudioManager::seekTo(double seconds) {
    if (!audioOpen_ || userState_ == PlayerState::Stopped || !userMusic_) return false;
    if (seconds < 0.0) seconds = 0.0;
    if (userDurationSec_ > 0.5 && seconds > userDurationSec_ - 0.2) {
        seconds = std::max(0.0, userDurationSec_ - 0.2);
    }

    bool wasPaused = (userState_ == PlayerState::Paused);
    if (seconds <= 0.05) {
        Mix_RewindMusic();
        if (wasPaused) Mix_PauseMusic();
        userElapsedSec_ = 0.0;
        return true;
    }

    const UserTrackEntry* cur = activeTrack();
    if (cur && cur->fmt == AudioFmt::WAV) {
        // Uncompressed WAV streams in SDL2_mixer 2.0.4 only support rewinding to 0:00.
        return false;
    }

    // Standard SDL2_mixer idiom for MP3 (mpg123), OGG, FLAC, and OPUS absolute seek:
    Mix_RewindMusic();
    if (Mix_SetMusicPosition(seconds) == 0) {
        if (wasPaused) Mix_PauseMusic();
        userElapsedSec_ = seconds;
        return true;
    }

    if (wasPaused) Mix_PauseMusic();
    return false;
}

bool AudioManager::seekRelative(double deltaSeconds) {
    if (userState_ == PlayerState::Stopped) return false;
    return seekTo(userElapsedSec_ + deltaSeconds);
}

void AudioManager::toggleShuffle() {
    shuffle_ = !shuffle_;
    if (shuffle_) rebuildShuffleOrder(activeTrack_);
}

void AudioManager::cycleRepeat() {
    if (repeat_ == RepeatMode::Off) repeat_ = RepeatMode::All;
    else if (repeat_ == RepeatMode::All) repeat_ = RepeatMode::One;
    else repeat_ = RepeatMode::Off;
}

void AudioManager::setPlayerVolume(int volumePct) {
    playerVolume_ = std::max(0, std::min(100, volumePct));
    if (audioOpen_ && userState_ != PlayerState::Stopped) {
        Mix_VolumeMusic(pctToMixVol(playerVolume_));
    }
}

void AudioManager::update(float dt) {
    if (!audioOpen_) return;

    if (userState_ == PlayerState::Playing) {
        if (Mix_PlayingMusic()) {
            if (!Mix_PausedMusic()) {
                userElapsedSec_ += (double)dt;
                if (userDurationSec_ > 0.0 && userElapsedSec_ > userDurationSec_) {
                    userElapsedSec_ = userDurationSec_;
                }
            }
        } else {
            // Track finished naturally -> honor Repeat One / Repeat All / Shuffle / Stop -> BGM.
            if (repeat_ == RepeatMode::One && activeTrack_ >= 0) {
                playTrack(activeTrack_);
            } else {
                nextTrack(false);
            }
        }
    } else if (userState_ == PlayerState::Stopped && bgmPlaying_) {
        if (Mix_PlayingMusic() && !Mix_PausedMusic()) {
            bgmElapsedSec_ += (double)dt;
            if (bgmDurationSec_ > 1.0 && bgmElapsedSec_ >= bgmDurationSec_) {
                bgmElapsedSec_ = std::fmod(bgmElapsedSec_, bgmDurationSec_);
            }
        }
    }
}
