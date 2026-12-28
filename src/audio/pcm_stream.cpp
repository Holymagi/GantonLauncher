// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/pcm_stream.hpp"

#include <FLAC/stream_decoder.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

namespace pcm {

namespace {

constexpr Sint64 kHeaderBytes = 44;
constexpr Uint32 kEndlessBytes = 0x7FFFFF00u; // announced when the real length is unknown

uint32_t le16(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
uint32_t le32(const uint8_t* p) { return le16(p) | le16(p + 2) << 16; }

void putLe(uint8_t* p, uint32_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) p[i] = (uint8_t)(v >> (8 * i));
}

int16_t clip16(int32_t v) { return (int16_t)std::max(-32768, std::min(32767, v)); }

class Stream {
public:
    ~Stream() {
        if (dec_) FLAC__stream_decoder_delete(dec_); // also finishes it and closes its file
        if (file_) fclose(file_);
        if (lock_) SDL_DestroyMutex(lock_);
    }

    bool open(const std::string& path, bool flac) {
        lock_ = SDL_CreateMutex();
        if (!lock_ || !(flac ? openFlac(path) : openWav(path))) return false;
        if (rate_ < 4000 || rate_ > 768000) return false;
        frameBytes_ = outChannels_ * 2;
        const int64_t bytes = frames_ > 0 ? frames_ * frameBytes_ : (int64_t)kEndlessBytes;
        dataBytes_ = std::min<int64_t>(bytes, kEndlessBytes) / frameBytes_ * frameBytes_;
        makeHeader();
        return true;
    }

    double duration() const { return frames_ > 0 ? (double)frames_ / rate_ : -1.0; }

    // ---- SDL_RWops side: a virtual file of 44 header bytes followed by 16-bit samples ----
    Sint64 size() const { return kHeaderBytes + dataBytes_; }
    Sint64 tell() const { return pos_; }

    size_t read(uint8_t* out, size_t want) {
        SDL_LockMutex(lock_);
        size_t done = 0;
        while (done < want && pos_ < size()) {
            if (pos_ < kHeaderBytes) {
                const size_t n = std::min(want - done, (size_t)(kHeaderBytes - pos_));
                std::memcpy(out + done, header_ + pos_, n);
                done += n;
                pos_ += (Sint64)n;
                continue;
            }
            if (bufAt_ >= buf_.size() && !fill()) {
                pos_ = size(); // tells the mixer that the song is over, whatever the header said
                break;
            }
            const size_t n = std::min({want - done, buf_.size() - bufAt_, (size_t)(size() - pos_)});
            std::memcpy(out + done, buf_.data() + bufAt_, n);
            bufAt_ += n;
            done += n;
            pos_ += (Sint64)n;
        }
        SDL_UnlockMutex(lock_);
        return done;
    }

    Sint64 seekTo(Sint64 target) {
        SDL_LockMutex(lock_);
        target = std::max<Sint64>(0, std::min(target, size()));
        if (target != pos_) {
            // Inside the header or at the very end no sample position is needed yet.
            const Sint64 frame = std::max<Sint64>(0, target - kHeaderBytes) / frameBytes_;
            if (target >= size() || seekFrame(frame)) pos_ = target;
            else target = -1;
        }
        SDL_UnlockMutex(lock_);
        return target;
    }

    bool seekSeconds(double sec) {
        const int64_t frame = std::max<int64_t>(0, (int64_t)(sec * rate_));
        if (frames_ > 0 && frame >= frames_) return false;
        return seekTo(kHeaderBytes + frame * frameBytes_) >= 0;
    }

private:
    void makeHeader() {
        std::memcpy(header_, "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\x01\0", 22);
        putLe(header_ + 4, (uint32_t)(dataBytes_ + kHeaderBytes - 8), 4);
        putLe(header_ + 22, (uint32_t)outChannels_, 2);
        putLe(header_ + 24, (uint32_t)rate_, 4);
        putLe(header_ + 28, (uint32_t)(rate_ * frameBytes_), 4);
        putLe(header_ + 32, (uint32_t)frameBytes_, 2);
        putLe(header_ + 34, 16, 2);
        std::memcpy(header_ + 36, "data", 4);
        putLe(header_ + 40, (uint32_t)dataBytes_, 4);
    }

    void setBuffer(size_t frames) {
        buf_.resize(frames * (size_t)frameBytesFor(outChannels_));
        bufAt_ = 0;
    }
    static int frameBytesFor(int channels) { return channels * 2; }

    bool fill() {
        buf_.clear();
        bufAt_ = 0;
        return dec_ ? fillFlac() : fillWav();
    }

    bool seekFrame(int64_t frame) {
        buf_.clear();
        bufAt_ = 0;
        if (!dec_) return fseek(file_, dataAt_ + (long)(frame * inFrameBytes_), SEEK_SET) == 0;
        if (frame == decoded_) return true;
        if (FLAC__stream_decoder_seek_absolute(dec_, (FLAC__uint64)frame)) { // fills buf_ itself
            return true;
        }
        FLAC__stream_decoder_flush(dec_); // the decoder stops after a failed seek
        buf_.clear();
        if (frame != 0 || !FLAC__stream_decoder_reset(dec_)) return false;
        decoded_ = 0;
        return FLAC__stream_decoder_process_until_end_of_metadata(dec_);
    }

    // ---- WAV ----
    bool openWav(const std::string& path) {
        file_ = fopen(path.c_str(), "rb");
        uint8_t b[40];
        if (!file_ || fread(b, 1, 12, file_) != 12 || std::memcmp(b, "RIFF", 4) != 0 ||
            std::memcmp(b + 8, "WAVE", 4) != 0) {
            return false;
        }
        fseek(file_, 0, SEEK_END);
        const int64_t fileSize = ftell(file_);
        int64_t at = 12;
        bool haveFmt = false;
        for (int i = 0; i < 64; ++i) {
            if (fseek(file_, (long)at, SEEK_SET) != 0 || fread(b, 1, 8, file_) != 8) return false;
            const int64_t len = le32(b + 4);
            at += 8;
            if (std::memcmp(b, "fmt ", 4) == 0) {
                const size_t n = (size_t)std::min<int64_t>(len, sizeof(b));
                if (n < 16 || fread(b, 1, n, file_) != n) return false;
                uint32_t tag = le16(b);
                if (tag == 0xFFFE && n >= 26) tag = le16(b + 24); // WAVE_FORMAT_EXTENSIBLE
                inChannels_ = (int)le16(b + 2);
                rate_ = (int)std::min<uint32_t>(le32(b + 4), 1000000);
                bits_ = (int)le16(b + 14);
                float_ = tag == 3;
                const bool known = (tag == 1 && (bits_ == 8 || bits_ == 16 || bits_ == 24 || bits_ == 32)) ||
                                   (tag == 3 && bits_ == 32);
                if (!known || inChannels_ < 1 || inChannels_ > 8) return false;
                haveFmt = true;
            } else if (std::memcmp(b, "data", 4) == 0) {
                if (!haveFmt) return false;
                inFrameBytes_ = inChannels_ * bits_ / 8;
                outChannels_ = std::min(inChannels_, 2);
                // Never trust the header: recorders that were cut off leave 0 or too much here.
                frames_ = (len > 0 ? std::min(len, fileSize - at) : fileSize - at) / inFrameBytes_;
                dataAt_ = (long)at;
                return frames_ > 0 && fseek(file_, dataAt_, SEEK_SET) == 0;
            }
            at += len + (len & 1);
        }
        return false;
    }

    int32_t wavSample(const uint8_t* p) const {
        if (float_) {
            float f = 0.f;
            std::memcpy(&f, p, 4);
            if (!(f > -1.f)) f = -1.f; // also catches NaN
            if (f > 1.f) f = 1.f;
            return (int32_t)(f * 32767.f);
        }
        if (bits_ == 8) return ((int32_t)p[0] - 128) * 256;
        return (int16_t)le16(p + bits_ / 8 - 2); // the top 16 bits
    }

    bool fillWav() {
        raw_.resize((size_t)inFrameBytes_ * 1024);
        const size_t got = fread(raw_.data(), (size_t)inFrameBytes_, 1024, file_);
        if (got == 0) return false;
        setBuffer(got);
        int16_t* out = (int16_t*)buf_.data();
        const int step = bits_ / 8;
        for (size_t i = 0; i < got; ++i) {
            const uint8_t* p = raw_.data() + i * (size_t)inFrameBytes_;
            for (int c = 0; c < outChannels_; ++c) *out++ = clip16(wavSample(p + c * step));
        }
        return true;
    }

    // ---- FLAC ----
    bool openFlac(const std::string& path) {
        FILE* f = fopen(path.c_str(), "rb");
        if (!f) return false;
        dec_ = FLAC__stream_decoder_new();
        if (!dec_ || FLAC__stream_decoder_init_FILE(dec_, f, onFrame, onMeta, onError, this) !=
                         FLAC__STREAM_DECODER_INIT_STATUS_OK) {
            fclose(f);
            return false;
        }
        if (!FLAC__stream_decoder_process_until_end_of_metadata(dec_) || inChannels_ < 1) return false;
        outChannels_ = std::min(inChannels_, 2);
        return fillFlac(); // proves that the file really decodes
    }

    bool fillFlac() {
        // A few damaged frames are skipped; a file made only of those is given up on.
        for (int tries = 0; tries < 200 && buf_.empty(); ++tries) {
            const FLAC__StreamDecoderState st = FLAC__stream_decoder_get_state(dec_);
            if (st == FLAC__STREAM_DECODER_END_OF_STREAM || st >= FLAC__STREAM_DECODER_OGG_ERROR) return false;
            if (!FLAC__stream_decoder_process_single(dec_)) return false;
        }
        return !buf_.empty();
    }

    static FLAC__StreamDecoderWriteStatus onFrame(const FLAC__StreamDecoder*, const FLAC__Frame* frame,
                                                  const FLAC__int32* const in[], void* user) {
        Stream& s = *(Stream*)user;
        const unsigned n = frame->header.blocksize;
        const int channels = (int)frame->header.channels;
        const int shift = (int)frame->header.bits_per_sample - 16;
        s.setBuffer(n);
        int16_t* out = (int16_t*)s.buf_.data();
        for (unsigned i = 0; i < n; ++i) {
            for (int c = 0; c < s.outChannels_; ++c) {
                const FLAC__int32 v = in[c < channels ? c : 0][i];
                *out++ = clip16(shift > 0 ? v >> shift : v * (1 << -shift));
            }
        }
        const FLAC__uint64 first = frame->header.number_type == FLAC__FRAME_NUMBER_TYPE_SAMPLE_NUMBER
                                       ? frame->header.number.sample_number
                                       : (FLAC__uint64)frame->header.number.frame_number * n;
        s.decoded_ = (int64_t)(first + n);
        return FLAC__STREAM_DECODER_WRITE_STATUS_CONTINUE;
    }

    static void onMeta(const FLAC__StreamDecoder*, const FLAC__StreamMetadata* m, void* user) {
        if (m->type != FLAC__METADATA_TYPE_STREAMINFO) return;
        Stream& s = *(Stream*)user;
        s.rate_ = (int)m->data.stream_info.sample_rate;
        s.inChannels_ = (int)m->data.stream_info.channels;
        s.outChannels_ = std::min(s.inChannels_, 2);
        s.frames_ = (int64_t)m->data.stream_info.total_samples;
    }

    static void onError(const FLAC__StreamDecoder*, FLAC__StreamDecoderErrorStatus, void*) {}

    SDL_mutex* lock_ = nullptr;     // the UI seeks while the audio thread reads
    FILE* file_ = nullptr;          // WAV only; the FLAC decoder owns its own file
    FLAC__StreamDecoder* dec_ = nullptr;

    int rate_ = 0;
    int inChannels_ = 0, outChannels_ = 0;
    int bits_ = 16;
    bool float_ = false;
    int inFrameBytes_ = 0;
    long dataAt_ = 0;
    int64_t frames_ = 0;            // 0 = unknown
    int64_t decoded_ = 0;           // FLAC: sample that the next decoded frame starts with

    int frameBytes_ = 4;
    int64_t dataBytes_ = 0;
    uint8_t header_[kHeaderBytes] = {};
    Sint64 pos_ = 0;
    std::vector<uint8_t> raw_, buf_;
    size_t bufAt_ = 0;
};

Stream* self(SDL_RWops* rw) { return (Stream*)rw->hidden.unknown.data1; }

Sint64 rwSize(SDL_RWops* rw) { return self(rw)->size(); }

Sint64 rwSeek(SDL_RWops* rw, Sint64 off, int whence) {
    Stream* s = self(rw);
    if (whence == RW_SEEK_CUR) off += s->tell();
    else if (whence == RW_SEEK_END) off += s->size();
    return s->seekTo(off);
}

size_t rwRead(SDL_RWops* rw, void* ptr, size_t size, size_t maxnum) {
    return size ? self(rw)->read((uint8_t*)ptr, size * maxnum) / size : 0;
}

size_t rwWrite(SDL_RWops*, const void*, size_t, size_t) { return 0; }

int rwClose(SDL_RWops* rw) {
    delete self(rw);
    SDL_FreeRW(rw);
    return 0;
}

} // namespace

SDL_RWops* open(const std::string& path, bool flac, Info& info) {
    Stream* s = new Stream();
    SDL_RWops* rw = s->open(path, flac) ? SDL_AllocRW() : nullptr;
    if (!rw) {
        delete s;
        return nullptr;
    }
    rw->type = SDL_RWOPS_UNKNOWN;
    rw->size = rwSize;
    rw->seek = rwSeek;
    rw->read = rwRead;
    rw->write = rwWrite;
    rw->close = rwClose;
    rw->hidden.unknown.data1 = s;
    info.durationSec = s->duration();
    return rw;
}

bool seek(SDL_RWops* rw, double seconds) { return rw && self(rw)->seekSeconds(seconds); }

} // namespace pcm
