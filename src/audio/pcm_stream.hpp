// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <SDL2/SDL.h>
#include <string>

// Plays WAV and FLAC through SDL_mixer's streaming WAV player.
//
// The console's SDL2_mixer has no FLAC decoder, only knows 8/16-bit WAV, cannot seek in WAV, and
// spins forever in the audio thread when a WAV file is shorter than its header claims. PcmStream
// decodes both formats itself and hands the mixer a well-formed 16-bit WAV that always ends.
namespace pcm {

struct Info {
    double durationSec = -1.0;   // < 0 = unknown
};

// nullptr if the file is missing, damaged or in an unsupported variant. Give it to
// Mix_LoadMUSType_RW(rw, MUS_WAV, 1), which closes it together with the music.
SDL_RWops* open(const std::string& path, bool flac, Info& info);

// Jumps to `seconds`; safe while the audio thread is reading. False if the file cannot seek.
bool seek(SDL_RWops* rw, double seconds);

} // namespace pcm
