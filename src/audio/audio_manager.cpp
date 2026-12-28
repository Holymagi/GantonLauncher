// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/audio_manager.hpp"

#include "audio/pcm_stream.hpp"
#include "util/fs.hpp"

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

constexpr size_t kMaxTracks = 2000;
constexpr int kMaxFolderDepth = 3;     // music/Artist/Album/Disc

std::string toLower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

int toMixVol(int pct) {
    return (std::max(0, std::min(100, pct)) * MIX_MAX_VOLUME + 50) / 100;
}

// False for files that are not music at all (covers, playlists, lyrics...).
bool audioFormat(const std::string& name, AudioFmt& fmt) {
    const size_t dot = name.find_last_of('.');
    if (dot == std::string::npos || dot == 0) return false;
    const std::string ext = toLower(name.substr(dot + 1));
    if (ext == "mp3") fmt = AudioFmt::MP3;
    else if (ext == "ogg" || ext == "oga") fmt = AudioFmt::OGG;
    else if (ext == "wav") fmt = AudioFmt::WAV;
    else if (ext == "flac") fmt = AudioFmt::FLAC;
    else if (ext == "opus") fmt = AudioFmt::OPUS;
    else if (ext == "m4a" || ext == "aac" || ext == "wma" || ext == "aiff" || ext == "aif") fmt = AudioFmt::Other;
    else return false;
    return true;
}

// Reads the length of a compressed file. False if it contains no decodable audio at all, which
// the mixer itself only notices while playing (it opens any .mp3 without looking inside).
bool probeCompressed(const std::string& path, AudioFmt fmt, double& sec) {
    sec = -1.0;
    if (fmt == AudioFmt::OGG) {
        FILE* f = fopen(path.c_str(), "rb");
        if (!f) return false;
        OggVorbis_File vf;
        if (ov_open(f, &vf, nullptr, 0) != 0) {
            fclose(f);
            return false;
        }
        const ogg_int64_t ms = ov_time_total(&vf, -1);
        ov_clear(&vf); // closes `f`
        if (ms > 0) sec = (double)ms / 1000.0;
        return true;
    }
    if (fmt == AudioFmt::OPUS) {
        int err = 0;
        OggOpusFile* of = op_open_file(path.c_str(), &err);
        if (!of) return false;
        const ogg_int64_t pcm = op_pcm_total(of, -1);
        op_free(of);
        if (pcm > 0) sec = (double)pcm / 48000.0;
        return true;
    }
    mpg123_handle* mh = mpg123_new(nullptr, nullptr);
    if (!mh) return false;
    long rate = 0;
    int ch = 0, enc = 0;
    const bool ok = mpg123_open(mh, path.c_str()) == MPG123_OK &&
                    mpg123_getformat(mh, &rate, &ch, &enc) == MPG123_OK && rate > 0;
    if (ok) {
        const off_t samples = mpg123_length(mh);
        if (samples > 0) sec = (double)samples / (double)rate;
    }
    mpg123_close(mh);
    mpg123_delete(mh);
    return ok;
}

// The mixer closes the stream itself when loading fails.
Mix_Music* loadAs(const std::string& path, Mix_MusicType type) {
    SDL_RWops* rw = SDL_RWFromFile(path.c_str(), "rb");
    return rw ? Mix_LoadMUSType_RW(rw, type, 1) : nullptr;
}

Mix_Music* openMusic(const std::string& path, AudioFmt fmt, SDL_RWops*& pcm, double& sec) {
    pcm = nullptr;
    sec = -1.0;
    if (fmt == AudioFmt::WAV || fmt == AudioFmt::FLAC) {
        pcm::Info info;
        SDL_RWops* rw = pcm::open(path, fmt == AudioFmt::FLAC, info);
        Mix_Music* m = rw ? Mix_LoadMUSType_RW(rw, MUS_WAV, 1) : nullptr;
        if (m) {
            pcm = rw;
            sec = info.durationSec;
        }
        return m;
    }
    if (fmt == AudioFmt::MP3) {
        return probeCompressed(path, fmt, sec) ? loadAs(path, MUS_MP3) : nullptr;
    }
    // .ogg files may contain Opus and the other way round
    const AudioFmt other = fmt == AudioFmt::OGG ? AudioFmt::OPUS : AudioFmt::OGG;
    for (AudioFmt f : {fmt, other}) {
        if (!probeCompressed(path, f, sec)) continue;
        return loadAs(path, f == AudioFmt::OGG ? MUS_OGG : MUS_OPUS);
    }
    return nullptr;
}

// Accepts "/switch/x/", "switch\\x" or "sdmc:/switch/x" from launcher.ini.
std::string normalizedDir(std::string d) {
    for (char& c : d) {
        if (c == '\\') c = '/';
    }
    if (d.find(":/") == std::string::npos) d = (d[0] == '/' ? "sdmc:" : "sdmc:/") + d;
    while (d.size() > 1 && d.back() == '/' && d[d.size() - 2] != ':') d.pop_back();
    return d;
}

} // namespace

const char* AudioManager::formatBadge(AudioFmt fmt) {
    switch (fmt) {
        case AudioFmt::MP3:   return "MP3";
        case AudioFmt::OGG:   return "OGG";
        case AudioFmt::WAV:   return "WAV";
        case AudioFmt::FLAC:  return "FLAC";
        case AudioFmt::OPUS:  return "OPUS";
        case AudioFmt::Other: break;
    }
    return "?";
}

// ---------------------------------------------------------------- Start & stop

bool AudioManager::init(const Settings& settings) {
    bgmEnabled_ = bgmWanted_ = settings.bgmEnabled;
    bgmVolume_ = settings.bgmVolume;
    playerVolume_ = settings.playerVolume;
    userTracksDir_ = settings.userTracksDir;
    rng_ ^= (uint32_t)SDL_GetPerformanceCounter();
    if (rng_ == 0) rng_ = 1;

    fsx::mkdirs(kLauncherMusicDir); // so the folder is easy to find
    scan(MusicSource::Launcher);
    Library& l = lib(MusicSource::Launcher);
    for (size_t i = 0; i < l.tracks.size(); ++i) {
        if (l.tracks[i].id == settings.lastBgmTrack && l.tracks[i].playable) l.active = (int)i;
    }

    if (SDL_InitSubSystem(SDL_INIT_AUDIO) < 0) return false;
    sdlAudioInit_ = true;
    mpg123Ready_ = (mpg123_init() == MPG123_OK);
    Mix_Init(MIX_INIT_MP3 | MIX_INIT_OGG | MIX_INIT_OPUS);
    if (Mix_OpenAudio(48000, MIX_DEFAULT_FORMAT, 2, 2048) < 0) return false;
    audioOpen_ = true;
    buildSfx();
    setSfxVolume(settings.uiSfxVolume);

    if (fsx::isFile(kMenuBgmPath)) {
        SDL_RWops* unused = nullptr;
        builtIn_ = openMusic(kMenuBgmPath, AudioFmt::MP3, unused, builtInDuration_);
    }
    startBackground(0);
    return true;
}

void AudioManager::shutdown() {
    closing_ = true;
    if (audioOpen_) {
        Mix_HaltChannel(-1);
        Mix_HaltMusic();
    }
    for (Mix_Chunk*& c : sfx_) {
        if (c) Mix_FreeChunk(c);
        c = nullptr;
    }
    if (music_) Mix_FreeMusic(music_);
    if (builtIn_) Mix_FreeMusic(builtIn_);
    music_ = builtIn_ = nullptr;
    pcm_ = nullptr;
    now_ = Now::None;
    state_ = PlayerState::Stopped;

    if (audioOpen_) Mix_CloseAudio();
    audioOpen_ = false;
    Mix_Quit();
    if (mpg123Ready_) mpg123_exit();
    mpg123Ready_ = false;
    if (sdlAudioInit_) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    sdlAudioInit_ = false;
}

void AudioManager::fadeOutForExit(int fadeMs) {
    closing_ = true; // the end of the fade must not start the next song
    if (!audioOpen_ || !Mix_PlayingMusic()) return;
    if (state_ != PlayerState::Playing || Mix_FadeOutMusic(fadeMs) == 0) Mix_HaltMusic();
}

// ---------------------------------------------------------------- Libraries

void AudioManager::collect(Library& l, const std::string& dir, const std::string& prefix, int depth) {
    DIR* d = opendir(dir.c_str());
    if (!d) return;
    std::vector<std::string> folders;
    while (struct dirent* e = readdir(d)) {
        const std::string name = e->d_name;
        if (name.empty() || name[0] == '.') continue; // also skips macOS "._song.mp3" files
        if (l.tracks.size() >= kMaxTracks) break;
        TrackEntry t;
        t.path = dir + "/" + name;
        struct stat st;
        if (stat(t.path.c_str(), &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth < kMaxFolderDepth) folders.push_back(name);
            continue;
        }
        if (!S_ISREG(st.st_mode) || !audioFormat(name, t.fmt)) continue;
        t.id = prefix + name;
        t.title = name.substr(0, name.find_last_of('.'));
        t.sizeBytes = (int64_t)st.st_size;
        t.playable = t.fmt != AudioFmt::Other;
        l.stats.totalBytes += t.sizeBytes;
        l.tracks.push_back(std::move(t));
    }
    closedir(d);
    for (const std::string& f : folders) collect(l, dir + "/" + f, prefix + f + "/", depth + 1);
}

void AudioManager::scan(MusicSource src) {
    Library& l = lib(src);
    const bool wasPlaying = trackActive() && src_ == src;
    TrackEntry old;
    if (l.active >= 0 && (size_t)l.active < l.tracks.size()) old = l.tracks[(size_t)l.active];

    l = Library{};
    if (src == MusicSource::Launcher) {
        l.stats.folder = kLauncherMusicDir;
    } else {
        l.stats.folder = normalizedDir(userTracksDir_.empty() ? Settings::kDefaultTrackDir : userTracksDir_);
        // Older CarlNX versions kept the folder elsewhere; a folder set by hand is taken literally.
        if (l.stats.folder == Settings::kDefaultTrackDir && !fsx::isDir(l.stats.folder) &&
            fsx::isDir(kFallbackTracksDir)) {
            l.stats.folder = kFallbackTracksDir;
        }
    }
    l.stats.folderExists = fsx::isDir(l.stats.folder);
    if (l.stats.folderExists) collect(l, l.stats.folder, "", 0);

    std::vector<std::pair<std::string, size_t>> keys;
    keys.reserve(l.tracks.size());
    for (size_t i = 0; i < l.tracks.size(); ++i) keys.push_back({toLower(l.tracks[i].id), i});
    std::sort(keys.begin(), keys.end());
    std::vector<TrackEntry> sorted;
    sorted.reserve(keys.size());
    for (const auto& k : keys) sorted.push_back(std::move(l.tracks[k.second]));
    l.tracks = std::move(sorted);

    for (size_t i = 0; i < l.tracks.size() && !old.path.empty(); ++i) {
        if (l.tracks[i].path != old.path) continue;
        l.active = (int)i;
        l.tracks[i].durationSec = old.durationSec;
    }
    reshuffle(src);

    if (wasPlaying && l.active < 0) { // the file is gone
        if (src == MusicSource::UserTracks) {
            stopUserTracks();
        } else {
            leaveCurrent();
            launcherPos_ = 0.0;
            startBackground(350);
        }
    } else if (src == MusicSource::Launcher && now_ == Now::BuiltIn && state_ == PlayerState::Playing &&
               adjacent(src, -1, 1, false) >= 0) {
        startBackground(350); // songs were added while the built-in track was playing
    }
}

void AudioManager::reshuffle(MusicSource src) {
    Library& l = lib(src);
    l.order.clear();
    for (size_t i = 0; i < l.tracks.size(); ++i) {
        if (l.tracks[i].playable) l.order.push_back((int)i);
    }
    for (size_t i = l.order.size(); i > 1; --i) { // Fisher-Yates with xorshift32
        rng_ ^= rng_ << 13;
        rng_ ^= rng_ >> 17;
        rng_ ^= rng_ << 5;
        std::swap(l.order[i - 1], l.order[rng_ % i]);
    }
    const auto it = std::find(l.order.begin(), l.order.end(), l.active);
    if (it != l.order.end()) std::iter_swap(l.order.begin(), it);
}

int AudioManager::adjacent(MusicSource src, int from, int step, bool wrap) const {
    const Library& l = lib(src);
    const int n = shuffle_ ? (int)l.order.size() : (int)l.tracks.size();
    int pos = step > 0 ? -1 : n;
    if (shuffle_) {
        const auto it = std::find(l.order.begin(), l.order.end(), from);
        if (it != l.order.end()) pos = (int)(it - l.order.begin());
    } else if (from >= 0) {
        pos = from;
    }
    for (int i = 0; i < n; ++i) {
        pos += step;
        if (pos < 0 || pos >= n) {
            if (!wrap) return -1;
            pos = (pos + n) % n;
        }
        const int idx = shuffle_ ? l.order[(size_t)pos] : pos;
        const TrackEntry& t = l.tracks[(size_t)idx];
        if (t.playable && !t.failed) return idx;
    }
    return -1;
}

// ---------------------------------------------------------------- Playback core

void AudioManager::applyMusicVolume() {
    if (audioOpen_) Mix_VolumeMusic(toMixVol(userVolumeActive() ? playerVolume_ : bgmVolume_));
}

void AudioManager::leaveCurrent() {
    if (now_ == Now::BuiltIn) builtInPos_ = elapsed_;
    else if (now_ == Now::Track && src_ == MusicSource::Launcher) launcherPos_ = elapsed_;
    if (audioOpen_) Mix_HaltMusic();
    if (music_) Mix_FreeMusic(music_);
    music_ = nullptr;
    pcm_ = nullptr;
    now_ = Now::None;
    state_ = PlayerState::Stopped;
    elapsed_ = 0.0;
    duration_ = -1.0;
}

bool AudioManager::startTrack(MusicSource src, int index, double atSec, int fadeMs) {
    Library& l = lib(src);
    if (!audioOpen_ || closing_ || index < 0 || (size_t)index >= l.tracks.size()) return false;
    TrackEntry& t = l.tracks[(size_t)index];
    if (!t.playable || t.failed) return false;

    // Open the new file first, so an unreadable one does not interrupt the current song.
    SDL_RWops* pcm = nullptr;
    double sec = -1.0;
    Mix_Music* m = openMusic(t.path, t.fmt, pcm, sec);
    if (!m) {
        t.failed = true;
        return false;
    }
    leaveCurrent();
    Mix_VolumeMusic(toMixVol(src == MusicSource::UserTracks ? playerVolume_ : bgmVolume_));
    if (Mix_FadeInMusic(m, 1, fadeMs) != 0) {
        Mix_FreeMusic(m);
        t.failed = true;
        return false;
    }
    music_ = m;
    pcm_ = pcm;
    now_ = Now::Track;
    src_ = src;
    state_ = PlayerState::Playing;
    l.active = index;
    t.durationSec = duration_ = sec;
    elapsed_ = 0.0;
    if (atSec > 0.5 && atSec < sec - 1.0) seekTo(atSec);
    return true;
}

bool AudioManager::startFrom(MusicSource src, int index, int step, int fadeMs) {
    // Ends because every failed attempt marks its track, and marked tracks are never returned.
    for (; index >= 0; index = adjacent(src, index, step, true)) {
        if (startTrack(src, index, 0.0, fadeMs)) return true;
    }
    return false;
}

void AudioManager::startBuiltIn(int fadeMs) {
    leaveCurrent();
    if (!builtIn_ || !audioOpen_ || closing_) return;
    Mix_VolumeMusic(toMixVol(bgmVolume_));
    double at = builtInPos_;
    if (builtInDuration_ > 1.0) at = std::fmod(at, builtInDuration_);
    if (at < 0.5 || Mix_FadeInMusicPos(builtIn_, -1, fadeMs, at) != 0) {
        at = 0.0;
        if (Mix_FadeInMusic(builtIn_, -1, fadeMs) != 0) return;
    }
    now_ = Now::BuiltIn;
    state_ = PlayerState::Playing;
    elapsed_ = at;
    duration_ = builtInDuration_;
}

void AudioManager::startBackground(int fadeMs) {
    if (!audioOpen_ || closing_ || !bgmWanted_ || bgmPaused_) return;
    const int last = lib(MusicSource::Launcher).active;
    if (last >= 0 && startTrack(MusicSource::Launcher, last, launcherPos_, fadeMs)) return;
    const int first = adjacent(MusicSource::Launcher, last, 1, true);
    if (first >= 0 && startFrom(MusicSource::Launcher, first, 1, fadeMs)) return;
    if (now_ != Now::BuiltIn) startBuiltIn(fadeMs);
}

void AudioManager::update(float dt) {
    if (!audioOpen_ || closing_ || state_ != PlayerState::Playing) return;
    if (Mix_PlayingMusic()) {
        elapsed_ += (double)dt;
        if (now_ == Now::BuiltIn && duration_ > 1.0) elapsed_ = std::fmod(elapsed_, duration_);
        else if (duration_ > 0.0) elapsed_ = std::min(elapsed_, duration_);
        return;
    }
    if (now_ != Now::Track) {
        leaveCurrent();
        return;
    }

    const MusicSource src = src_;
    const int cur = lib(src).active;
    // A song that ends at once although it should be longer has no usable audio data.
    const bool broken = elapsed_ < 0.3 && !(duration_ > 0.0 && duration_ < 1.0);
    if (broken) lib(src).tracks[(size_t)cur].failed = true;
    if (!broken && repeat_ == RepeatMode::One && startTrack(src, cur, 0.0, 0)) return;

    if (src == MusicSource::Launcher) { // background music goes round and round
        const int nx = adjacent(src, cur, 1, true);
        if (nx < 0 || !startFrom(src, nx, 1, 0)) startBuiltIn(350);
        return;
    }
    const bool wrap = repeat_ == RepeatMode::All;
    for (int nx = adjacent(src, cur, 1, wrap); nx >= 0; nx = adjacent(src, nx, 1, wrap)) {
        if (startTrack(src, nx, 0.0, 0)) return;
    }
    stopUserTracks();
}

// ---------------------------------------------------------------- Transport

const TrackEntry* AudioManager::activeTrack() const {
    if (!trackActive()) return nullptr;
    const Library& l = lib(src_);
    return l.active >= 0 && (size_t)l.active < l.tracks.size() ? &l.tracks[(size_t)l.active] : nullptr;
}

std::string AudioManager::launcherTrackId() const {
    const Library& l = lib(MusicSource::Launcher);
    return l.active >= 0 && (size_t)l.active < l.tracks.size() ? l.tracks[(size_t)l.active].id : std::string();
}

bool AudioManager::play(MusicSource src, int index) {
    Library& l = lib(src);
    if (index < 0 || (size_t)index >= l.tracks.size()) return false;
    l.tracks[(size_t)index].failed = false; // chosen by hand: give it another chance
    if (!startTrack(src, index, 0.0, 0)) return false;
    if (src == MusicSource::Launcher) {
        bgmWanted_ = true;
        bgmPaused_ = false;
    }
    return true;
}

void AudioManager::togglePlayPause() {
    if (!audioOpen_ || closing_) return;
    const bool background = !userVolumeActive();
    if (state_ == PlayerState::Playing) {
        Mix_PauseMusic();
        state_ = PlayerState::Paused;
        if (background) bgmPaused_ = true;
    } else if (state_ == PlayerState::Paused) {
        Mix_ResumeMusic();
        state_ = PlayerState::Playing;
        if (background) bgmPaused_ = false;
    } else {
        bgmWanted_ = true;
        bgmPaused_ = false;
        startBackground(200);
    }
}

void AudioManager::stopUserTracks() {
    if (!userVolumeActive()) return;
    leaveCurrent();
    startBackground(350);
}

bool AudioManager::next() {
    const MusicSource src = trackActive() ? src_ : MusicSource::Launcher;
    const int nx = adjacent(src, lib(src).active, 1, true);
    if (nx < 0 || !startFrom(src, nx, 1, 0)) return false;
    if (src == MusicSource::Launcher) {
        bgmWanted_ = true;
        bgmPaused_ = false;
    }
    return true;
}

bool AudioManager::prev() {
    if (trackActive() && elapsed_ > 3.0 && seekTo(0.0)) return true;
    const MusicSource src = trackActive() ? src_ : MusicSource::Launcher;
    const int nx = adjacent(src, lib(src).active, -1, true);
    if (nx < 0 || !startFrom(src, nx, -1, 0)) return false;
    if (src == MusicSource::Launcher) {
        bgmWanted_ = true;
        bgmPaused_ = false;
    }
    return true;
}

bool AudioManager::seekTo(double seconds) {
    if (!audioOpen_ || !trackActive() || !music_ || !Mix_PlayingMusic()) return false;
    seconds = std::max(0.0, seconds);
    if (duration_ > 0.5) seconds = std::min(seconds, duration_ - 0.2);
    if (pcm_) {
        if (!pcm::seek(pcm_, seconds)) return false;
    } else {
        Mix_RewindMusic(); // some decoders seek relative to where they are
        const bool ok = seconds <= 0.05 || Mix_SetMusicPosition(seconds) == 0;
        if (state_ == PlayerState::Paused) Mix_PauseMusic();
        if (!ok) seconds = 0.0;
    }
    elapsed_ = seconds;
    return true;
}

void AudioManager::toggleShuffle() {
    shuffle_ = !shuffle_;
    if (!shuffle_) return;
    reshuffle(MusicSource::Launcher);
    reshuffle(MusicSource::UserTracks);
}

void AudioManager::cycleRepeat() {
    repeat_ = repeat_ == RepeatMode::Off ? RepeatMode::All
              : repeat_ == RepeatMode::All ? RepeatMode::One : RepeatMode::Off;
}

// ---------------------------------------------------------------- Volumes & UI sounds

void AudioManager::applyBgmSettings(bool enabled, int volumePct) {
    bgmVolume_ = std::max(0, std::min(100, volumePct));
    applyMusicVolume();
    if (enabled == bgmEnabled_) return;
    bgmEnabled_ = bgmWanted_ = enabled;
    bgmPaused_ = false;
    if (userVolumeActive()) return; // user tracks carry on; the change applies when they stop
    if (!enabled) leaveCurrent();
    else if (state_ == PlayerState::Stopped) startBackground(350);
}

void AudioManager::setPlayerVolume(int volumePct) {
    playerVolume_ = std::max(0, std::min(100, volumePct));
    applyMusicVolume();
}

void AudioManager::buildSfx() {
    int freq = 0, channels = 0;
    Uint16 format = 0;
    if (!Mix_QuerySpec(&freq, &format, &channels) || format != AUDIO_S16SYS || channels != 2) return;
    struct Tone { double from, to, sec, level; };
    static constexpr Tone kTones[(int)Sfx::Count] = {
        {1250.0, 1100.0, 0.030, 0.16},   // Move
        {760.0, 1180.0, 0.090, 0.20},    // Confirm
        {720.0, 430.0, 0.080, 0.18},     // Back
    };
    for (int i = 0; i < (int)Sfx::Count; ++i) {
        const Tone& t = kTones[i];
        const int n = (int)(t.sec * freq);
        std::vector<int16_t>& pcm = sfxPcm_[i];
        pcm.resize((size_t)n * 2);
        double phase = 0.0;
        for (int k = 0; k < n; ++k) {
            const double x = (double)k / n;
            phase += 6.283185307 * (t.from + (t.to - t.from) * x) / freq;
            const double attack = std::min(1.0, k / (0.002 * freq));
            const double env = attack * (1.0 - x) * (1.0 - x);
            const double v = (std::sin(phase) + 0.25 * std::sin(2.0 * phase)) * env * t.level;
            pcm[(size_t)k * 2] = pcm[(size_t)k * 2 + 1] = (int16_t)(v * 32000.0);
        }
        sfx_[i] = Mix_QuickLoad_RAW((Uint8*)pcm.data(), (Uint32)(pcm.size() * sizeof(int16_t)));
    }
}

void AudioManager::setSfxVolume(int volumePct) {
    sfxVolume_ = std::max(0, std::min(100, volumePct));
    for (Mix_Chunk* c : sfx_) {
        if (c) Mix_VolumeChunk(c, toMixVol(sfxVolume_));
    }
}

void AudioManager::playSfx(Sfx fx) {
    Mix_Chunk* c = sfx_[(int)fx];
    if (!audioOpen_ || closing_ || sfxVolume_ == 0 || !c) return;
    const uint32_t now = SDL_GetTicks();
    if (fx == Sfx::Move && now - lastMoveMs_ < 60) return;
    lastMoveMs_ = now;
    Mix_PlayChannel(0, c, 0);
}
