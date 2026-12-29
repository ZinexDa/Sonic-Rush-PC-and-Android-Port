/* SDL2 Audio backend for Sonic Rush native port (PC x86_64 + Android).
 * Replaces dreamcast/game/engine/audio.c and dreamcast/game/sound/snd_out_kos.c.
 *
 * Features:
 * - Yamaha / AICA 4-bit ADPCM decoder (mono fmt 0x14 / .srb waves, stereo fmt 0x20 / .lyr streams)
 * - Streaming music (.wav + 2-layer .lyr in 0-sample lockstep) with exact loop seams and per-layer faders
 * - 2 RAM-resident jingle slots with sample-exact pause/resume and loop
 * - 16-channel SFX software mixer for snd_drv.c (pre-decoded .srb ADPCM / PCM16 / PCM8 waves)
 * - Preserves MIX_GAIN_TL = 24 (-9.03 dB) shared headroom across music, jingles, and SFX
 * - Drives snd_drv.c at native DS ARM7 rate (~191.9555 Hz) inside the SDL2 audio thread via --wrap locking
 * - Supports Options MUSIC / SOUND volumes, Pause menu player pausing, and offline --dump-wav verification
 */
#include "sdl_compat.h"
#include "platform.h"
#include "../dreamcast/dreamcast/game/engine/audio.h"
#include "../dreamcast/dreamcast/game/engine/pak.h"
#include "../dreamcast/dreamcast/game/sound/snd_internal.h"
#include "../dreamcast/dreamcast/game/sound/sound.h"

#include <kos/fs.h>
#include <arch/timer.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AUDIO_OUT_RATE     44100
#define AUDIO_DEV_SAMPLES  512
#define AUDIO_MAX_LAYERS   2
#define AUDIO_RING_BYTES   (256 * 1024) /* per layer */
#define AUDIO_READ_CHUNK   (32 * 1024)
#define AUDIO_JCACHE_MAX   4
#define AUDIO_MAX_BANKS    4

/* ============================================================================
 * Yamaha / AICA 4-bit ADPCM decoder (matches KOS wav2adpcm & sseqrender.c)
 * ============================================================================ */
static const int k_aica_step[8] = { 230, 230, 230, 230, 307, 409, 512, 614 };

static inline int16_t aica_step(int *hist, int *step, int nib) {
    int d = nib & 7;
    int diff = ((1 + (d << 1)) * (*step)) >> 3;
    int h;
    if (diff > 32767)
        diff = 32767;
    h = (nib & 8) ? (*hist - diff) : (*hist + diff);
    if (h > 32767) h = 32767;
    else if (h < -32768) h = -32768;
    *hist = h;
    d = (k_aica_step[d] * (*step)) >> 8;
    *step = d < 127 ? 127 : (d > 24576 ? 24576 : d);
    return (int16_t)h;
}

/* Mono AICA ADPCM (low nibble first, high nibble second) */
static void aica_decode_mono(const uint8_t *src, uint32_t nsamp, int16_t *dst) {
    int hist = 0, step = 127;
    uint32_t i;
    for (i = 0; i < nsamp; i++) {
        int b = src[i >> 1];
        int nib = (i & 1) ? ((b >> 4) & 15) : (b & 15);
        dst[i] = aica_step(&hist, &step, nib);
    }
}

/* Stereo interleaved fmt 0x20 AICA ADPCM (1 byte = L high nibble | R low nibble) */
static void aica_decode_stereo_0x20(const uint8_t *src, uint32_t frames, int16_t *dst) {
    int h0 = 0, s0 = 127, h1 = 0, s1 = 127;
    uint32_t i;
    for (i = 0; i < frames; i++) {
        uint8_t b = src[i];
        dst[2 * i + 0] = aica_step(&h0, &s0, (b >> 4) & 15);
        dst[2 * i + 1] = aica_step(&h1, &s1, b & 15);
    }
}

/* ============================================================================
 * Audio device, locking, and offline WAV dump state
 * ============================================================================ */
static SDL_AudioDeviceID s_dev = 0;
static int s_audio_ready = 0;
static int s_out_rate = AUDIO_OUT_RATE;
static int s_drv_in_callback = 0; /* 1 when live SDL audio callback drives snd_drv at 191.96 Hz */
static int s_headless_audio = 0;

/* The launcher mix is independent of the game's saved Options and faders.
 * Read it once before starting the callback. Keep advancing muted channels:
 * the game also uses their playback state to time transitions. */
static float s_launcher_music = 1.0f;
static float s_launcher_sfx = 1.0f;

static int volume_percent(const char *name) {
    const char *p = getenv(name);
    int value = 0;
    if (!p || !*p) return 100;
    for (; *p; ++p) {
        if (*p < '0' || *p > '9') return 100;
        value = value * 10 + (*p - '0');
        if (value > 100) return 100;
    }
    return value;
}

static AudioStats s_stats;
static volatile uint32_t s_streamed_bytes = 0;
static volatile uint32_t s_stream_loops = 0;
static volatile uint32_t s_stream_underruns = 0;
static volatile uint32_t s_clipped_samples = 0;

/* Optional offline WAV dump for automated audio verification */
static FILE *s_dump_fp = NULL;
static uint32_t s_dump_data_bytes = 0;
static double s_dump_sum_sq = 0.0;
static int s_dump_peak = 0;
static uint64_t s_dump_samples = 0;
static uint32_t s_dump_clipped = 0;
static uint64_t s_dump_frac = 0;

/* Subtle 7 Hz high-pass DC blocker (mirrors hardware DAC coupling capacitor for AICA ADPCM) */
static float s_dc_in_l = 0.0f, s_dc_out_l = 0.0f;
static float s_dc_in_r = 0.0f, s_dc_out_r = 0.0f;

static inline void audio_lock(void) {
    if (s_dev)
        SDL_LockAudioDevice(s_dev);
}

static inline void audio_unlock(void) {
    if (s_dev)
        SDL_UnlockAudioDevice(s_dev);
}

/* ============================================================================
 * Linear volume fader (NNSi_SndFader semantics: 0..127 over 60 Hz frames)
 * Evaluated smoothly in output samples inside the mixer!
 * ============================================================================ */
typedef struct {
    float cur;
    float target;
    float step_per_sample;
    uint32_t samples_left;
} MixFader;

static void fader_init(MixFader *f, int val) {
    if (val < 0) val = 0; else if (val > 127) val = 127;
    f->cur = (float)val;
    f->target = (float)val;
    f->step_per_sample = 0.0f;
    f->samples_left = 0;
}

static void fader_move(MixFader *f, int to, int frames) {
    if (to < 0) to = 0; else if (to > 127) to = 127;
    f->target = (float)to;
    if (frames <= 0) {
        f->cur = (float)to;
        f->step_per_sample = 0.0f;
        f->samples_left = 0;
    } else {
        uint32_t ns = (uint32_t)((uint64_t)frames * (uint64_t)s_out_rate / 60ULL);
        if (ns == 0) ns = 1;
        f->step_per_sample = (f->target - f->cur) / (float)ns;
        f->samples_left = ns;
    }
}

static inline float fader_advance(MixFader *f, uint32_t n) {
    if (f->samples_left > 0) {
        if (n >= f->samples_left) {
            f->cur = f->target;
            f->samples_left = 0;
            f->step_per_sample = 0.0f;
        } else {
            f->cur += f->step_per_sample * (float)n;
            f->samples_left -= n;
        }
    }
    return f->cur;
}

static inline int fader_done(const MixFader *f) {
    return f->samples_left == 0;
}

/* ============================================================================
 * WAV & SRLY (.lyr) header parsing + KSlot file cache
 * ============================================================================ */
static int read_wav_header(file_t f, int *fmt_tag, int *rate, int *ch, uint32_t *doff, uint32_t *dlen) {
    uint8_t h[12];
    if (fs_read(f, h, 12) != 12 || memcmp(h, "RIFF", 4) != 0 || memcmp(h + 8, "WAVE", 4) != 0)
        return -1;
    *fmt_tag = 0;
    *rate = 0;
    *ch = 0;
    for (;;) {
        uint8_t c[8];
        uint32_t sz;
        if (fs_read(f, c, 8) != 8)
            return -1;
        sz = (uint32_t)c[4] | ((uint32_t)c[5] << 8) | ((uint32_t)c[6] << 16) | ((uint32_t)c[7] << 24);
        if (memcmp(c, "fmt ", 4) == 0 && sz >= 16) {
            uint8_t fmt[16];
            if (fs_read(f, fmt, 16) != 16)
                return -1;
            *fmt_tag = fmt[0] | (fmt[1] << 8);
            *ch = fmt[2] | (fmt[3] << 8);
            *rate = (int)((uint32_t)fmt[4] | ((uint32_t)fmt[5] << 8) |
                          ((uint32_t)fmt[6] << 16) | ((uint32_t)fmt[7] << 24));
            if (sz > 16)
                fs_seek(f, (off_t)(sz - 16), SEEK_CUR);
        } else if (memcmp(c, "data", 4) == 0) {
            *doff = (uint32_t)fs_tell(f);
            *dlen = sz;
            return (*rate > 0 && (*ch == 1 || *ch == 2)) ? 0 : -1;
        } else {
            fs_seek(f, (off_t)(sz + (sz & 1u)), SEEK_CUR);
        }
    }
}

#define KSLOTS 2
typedef struct {
    file_t fd;
    char path[96];
    int ok, fmt_tag, rate, ch, nl, srly;
    uint32_t doff, dlen, block, ls, le, used;
} KSlot;

static KSlot s_k[KSLOTS] = {
    { FILEHND_INVALID, "", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { FILEHND_INVALID, "", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }
};
static uint32_t s_kclock = 0;

/* ============================================================================
 * Streaming music state (.wav and 2-layer .lyr)
 * ============================================================================ */
typedef struct {
    int active;
    file_t fd;
    int fmt_tag;            /* 0x20 stereo ADPCM, 0x14 mono ADPCM, 1 PCM16 */
    int nl;                 /* 1 or 2 layers */
    int ch;                 /* 1 or 2 */
    int rate;               /* 32728 or 37403 */
    uint32_t data_off;
    uint32_t data_len;      /* bytes per layer */
    uint32_t lyr_block;     /* 32768 for .lyr, 0 for plain WAV */
    uint32_t loop_start_b;  /* byte offset per layer */
    uint32_t loop_end_b;    /* byte offset per layer (0 = play once) */
    int once;
    int eof;
    uint32_t file_pos;      /* read cursor in bytes per layer */

    /* Ring buffer (written by reader thread or sync fallback, read by mixer) */
    uint8_t ring[AUDIO_MAX_LAYERS][AUDIO_RING_BYTES];
    volatile uint32_t wr;
    volatile uint32_t rd;

    /* Per-layer AICA ADPCM decoder state (lockstep across both layers!) */
    int hist[AUDIO_MAX_LAYERS][2];
    int step[AUDIO_MAX_LAYERS][2];
    int mono_nibble;        /* for mono 0x14 */
    uint8_t mono_byte;

    /* Resampler state (linear interpolation track_rate -> s_out_rate) */
    int16_t prev[AUDIO_MAX_LAYERS][2];
    int16_t cur[AUDIO_MAX_LAYERS][2];
    int primed;
    uint64_t phase;         /* 32.32 fixed-point */
    uint64_t phase_inc;

    /* Per-layer NNS volume faders & fade-stop */
    MixFader fader[AUDIO_MAX_LAYERS];
    int stop_at_zero;
} MusicState;

static MusicState s_mus;
static SDL_mutex *s_file_mtx = NULL;
static SDL_Thread *s_reader_thd = NULL;
static volatile int s_reader_run = 0;

static volatile int s_music_master = 10; /* Options MUSIC: 0..10 */
static float s_load_vol = 1.0f;
static float s_load_target = 1.0f;
static int s_load_depth = 0;
static int s_load_frames = 0;
static volatile uint32_t s_slot_gen[3];
static int s_trace = 0;

static int k_holds(file_t f) {
    int i;
    for (i = 0; i < KSLOTS; i++)
        if (s_k[i].ok && s_k[i].fd == f)
            return 1;
    return 0;
}

static KSlot *k_get(const char *path) {
    KSlot *k = NULL;
    file_t f;
    int i;
    uint8_t h[40];
    uint32_t v[9];
    for (i = 0; i < KSLOTS; i++) {
        if (s_k[i].ok && strcmp(s_k[i].path, path) == 0) {
            s_k[i].used = ++s_kclock;
            return &s_k[i];
        }
    }
    if (strlen(path) >= sizeof(s_k[0].path))
        return NULL;
    for (i = 0; i < KSLOTS; i++) {
        if (!(s_k[i].ok && s_mus.active && s_k[i].fd == s_mus.fd) && (!k || s_k[i].used < k->used))
            k = &s_k[i];
    }
    if (!k)
        return NULL;
    if (k->ok) {
        if (k->fd == s_mus.fd)
            s_mus.fd = FILEHND_INVALID;
        fs_close(k->fd);
    }
    k->ok = 0;
    k->fd = FILEHND_INVALID;

    f = fs_open(path, O_RDONLY);
    if (f == FILEHND_INVALID)
        return NULL;
    k->ls = k->le = 0;
    if (fs_read(f, h, 40) == 40 && memcmp(h, "SRLY", 4) == 0) {
        memcpy(v, h + 4, sizeof(v));
        if (v[0] != 1 || v[1] < 1 || v[1] > AUDIO_MAX_LAYERS || v[6] == 0 || v[6] > AUDIO_READ_CHUNK) {
            fs_close(f);
            return NULL;
        }
        k->nl = (int)v[1];
        k->rate = (int)v[2];
        k->ch = 2;
        k->fmt_tag = 0x20;
        k->dlen = v[3];
        k->ls = v[4];
        k->le = v[5];
        k->block = v[6];
        k->doff = v[7];
        k->srly = 1;
    } else {
        fs_seek(f, 0, SEEK_SET);
        k->nl = 1;
        k->block = 0;
        if (read_wav_header(f, &k->fmt_tag, &k->rate, &k->ch, &k->doff, &k->dlen) != 0) {
            fs_close(f);
            return NULL;
        }
        k->srly = 0;
    }
    strcpy(k->path, path);
    k->fd = f;
    k->ok = 1;
    k->used = ++s_kclock;
    return k;
}

/* Fill music ring buffer from disk (caller holds s_file_mtx) */
static uint8_t s_read_tmp[AUDIO_READ_CHUNK * AUDIO_MAX_LAYERS];

static uint32_t music_fill_ring_locked(uint32_t max_bytes) {
    uint32_t done = 0;
    uint32_t end;
    if (s_mus.fd == FILEHND_INVALID || s_mus.eof)
        return 0;
    end = (s_mus.loop_end_b && s_mus.loop_end_b <= s_mus.data_len) ? s_mus.loop_end_b : s_mus.data_len;

    while (done < max_bytes) {
        uint32_t wr = __atomic_load_n(&s_mus.wr, __ATOMIC_RELAXED);
        uint32_t rd = __atomic_load_n(&s_mus.rd, __ATOMIC_ACQUIRE);
        uint32_t used = wr - rd;
        uint32_t room = AUDIO_RING_BYTES - used;
        uint32_t n, avail, at, first;
        int L;
        if (room < 1024)
            break;
        if (s_mus.file_pos >= end) {
            if (s_mus.once) {
                s_mus.eof = 1;
                break;
            }
            s_mus.file_pos = (s_mus.loop_start_b < end) ? s_mus.loop_start_b : 0;
            s_stream_loops++;
        }

        if (s_mus.lyr_block) {
            uint32_t k = s_mus.file_pos / s_mus.lyr_block;
            uint32_t skip = s_mus.file_pos % s_mus.lyr_block;
            uint32_t blk_off = s_mus.data_off + k * (uint32_t)s_mus.nl * s_mus.lyr_block;
            uint32_t want = s_mus.lyr_block * (uint32_t)s_mus.nl;
            ssize_t r;
            fs_seek(s_mus.fd, (off_t)blk_off, SEEK_SET);
            r = fs_read(s_mus.fd, s_read_tmp, want);
            if (r < (ssize_t)want)
                break;
            avail = s_mus.lyr_block - skip;
            n = avail;
            if (n > max_bytes - done) n = max_bytes - done;
            if (n > room) n = room;
            if (n > end - s_mus.file_pos) n = end - s_mus.file_pos;
            at = wr % AUDIO_RING_BYTES;
            first = (AUDIO_RING_BYTES - at < n) ? (AUDIO_RING_BYTES - at) : n;
            for (L = 0; L < s_mus.nl; L++) {
                const uint8_t *src = s_read_tmp + (uint32_t)L * s_mus.lyr_block + skip;
                memcpy(s_mus.ring[L] + at, src, first);
                if (n > first)
                    memcpy(s_mus.ring[L], src + first, n - first);
            }
        } else {
            uint32_t want = AUDIO_READ_CHUNK;
            ssize_t r;
            if (want > room) want = room;
            if (want > max_bytes - done) want = max_bytes - done;
            if (want > end - s_mus.file_pos) want = end - s_mus.file_pos;
            fs_seek(s_mus.fd, (off_t)(s_mus.data_off + s_mus.file_pos), SEEK_SET);
            r = fs_read(s_mus.fd, s_read_tmp, want);
            if (r <= 0)
                break;
            n = (uint32_t)r;
            at = wr % AUDIO_RING_BYTES;
            first = (AUDIO_RING_BYTES - at < n) ? (AUDIO_RING_BYTES - at) : n;
            memcpy(s_mus.ring[0] + at, s_read_tmp, first);
            if (n > first)
                memcpy(s_mus.ring[0], s_read_tmp + first, n - first);
        }

        __atomic_store_n(&s_mus.wr, wr + n, __ATOMIC_RELEASE);
        s_mus.file_pos += n;
        done += n;
        s_stats.reads++;
        s_stats.read_bytes += n * (uint32_t)s_mus.nl;
    }
    return done;
}

static int SDLCALL music_reader_thread(void *arg) {
    (void)arg;
    while (s_reader_run) {
        uint32_t got = 0;
        SDL_LockMutex(s_file_mtx);
        if (s_mus.active && !s_mus.eof) {
            uint32_t wr = __atomic_load_n(&s_mus.wr, __ATOMIC_RELAXED);
            uint32_t rd = __atomic_load_n(&s_mus.rd, __ATOMIC_ACQUIRE);
            uint32_t used = wr - rd;
            if (AUDIO_RING_BYTES - used >= AUDIO_READ_CHUNK)
                got = music_fill_ring_locked(AUDIO_READ_CHUNK * 2);
        }
        SDL_UnlockMutex(s_file_mtx);
        if (!got)
            SDL_Delay(5);
    }
    return 0;
}

/* Decode one stereo source frame for all layers in lockstep */
static int music_decode_one_frame(int16_t out[AUDIO_MAX_LAYERS][2]) {
    uint32_t wr = __atomic_load_n(&s_mus.wr, __ATOMIC_ACQUIRE);
    uint32_t rd = __atomic_load_n(&s_mus.rd, __ATOMIC_RELAXED);
    uint32_t avail = wr - rd;
    int L;

    if (s_mus.fmt_tag == 0x20 || s_mus.lyr_block) {
        if (avail < 1) {
            /* In headless / offline dump mode, refill synchronously */
            if (!s_reader_run && s_file_mtx) {
                SDL_LockMutex(s_file_mtx);
                music_fill_ring_locked(AUDIO_READ_CHUNK);
                SDL_UnlockMutex(s_file_mtx);
                wr = __atomic_load_n(&s_mus.wr, __ATOMIC_ACQUIRE);
                avail = wr - rd;
            }
            if (avail < 1) {
                if (s_mus.eof)
                    return 0;
                s_stream_underruns++;
                for (L = 0; L < s_mus.nl; L++) out[L][0] = out[L][1] = 0;
                return 1;
            }
        }
        {
            uint32_t idx = rd % AUDIO_RING_BYTES;
            for (L = 0; L < s_mus.nl; L++) {
                uint8_t b = s_mus.ring[L][idx];
                out[L][0] = aica_step(&s_mus.hist[L][0], &s_mus.step[L][0], (b >> 4) & 15);
                out[L][1] = aica_step(&s_mus.hist[L][1], &s_mus.step[L][1], b & 15);
            }
            __atomic_store_n(&s_mus.rd, rd + 1, __ATOMIC_RELEASE);
            s_streamed_bytes++;
            return 1;
        }
    } else if (s_mus.fmt_tag == 0x14 && s_mus.ch == 1) {
        int nib;
        if (s_mus.mono_nibble == 0) {
            if (avail < 1) {
                if (s_mus.eof) return 0;
                s_stream_underruns++;
                out[0][0] = out[0][1] = 0;
                return 1;
            }
            s_mus.mono_byte = s_mus.ring[0][rd % AUDIO_RING_BYTES];
            __atomic_store_n(&s_mus.rd, rd + 1, __ATOMIC_RELEASE);
            s_streamed_bytes++;
            nib = s_mus.mono_byte & 15;
            s_mus.mono_nibble = 1;
        } else {
            nib = (s_mus.mono_byte >> 4) & 15;
            s_mus.mono_nibble = 0;
        }
        out[0][0] = out[0][1] = aica_step(&s_mus.hist[0][0], &s_mus.step[0][0], nib);
        return 1;
    } else if (s_mus.fmt_tag == 1) {
        uint32_t need = (uint32_t)(s_mus.ch * 2);
        uint8_t tmp[4];
        uint32_t i;
        if (avail < need) {
            if (s_mus.eof) return 0;
            out[0][0] = out[0][1] = 0;
            return 1;
        }
        for (i = 0; i < need; i++) {
            tmp[i] = s_mus.ring[0][(rd + i) % AUDIO_RING_BYTES];
        }
        __atomic_store_n(&s_mus.rd, rd + need, __ATOMIC_RELEASE);
        s_streamed_bytes += need;
        out[0][0] = (int16_t)(tmp[0] | (tmp[1] << 8));
        out[0][1] = (s_mus.ch == 2) ? (int16_t)(tmp[2] | (tmp[3] << 8)) : out[0][0];
        return 1;
    }
    return 0;
}

/* ============================================================================
 * 2 RAM Jingle slots (pre-decoded PCM16 cache -> sample-exact pause/resume)
 * ============================================================================ */
typedef struct {
    char path[96];
    int16_t *pcm;       /* interleaved stereo PCM16 [frames * 2] */
    uint32_t frames;
    uint32_t rate;
} JEntry;

typedef struct {
    JEntry *e;
    int active;
    int paused;
    uint32_t ls, le;
    uint64_t pos;       /* 32.32 fixed-point frame index */
    uint64_t inc;       /* 32.32 fixed-point step per output sample */
    MixFader fader;
    int stop_at_zero;
} JSlot;

static JEntry s_jcache[AUDIO_JCACHE_MAX];
static JSlot s_jslots[AUDIO_JINGLES];

static JEntry *jcache_find(const char *path) {
    int i;
    for (i = 0; i < AUDIO_JCACHE_MAX; i++)
        if (s_jcache[i].pcm && strcmp(s_jcache[i].path, path) == 0)
            return &s_jcache[i];
    return NULL;
}

static int jentry_in_use(const JEntry *e) {
    int i;
    for (i = 0; i < AUDIO_JINGLES; i++)
        if (s_jslots[i].active && s_jslots[i].e == e)
            return 1;
    return 0;
}

static void jentry_free(JEntry *e) {
    free(e->pcm);
    memset(e, 0, sizeof(*e));
}

static JEntry *jcache_load(const char *path) {
    JEntry *e = jcache_find(path), *slot = NULL;
    file_t f;
    int fmt = 0, rate = 0, ch = 0, i;
    uint32_t doff = 0, dlen = 0, frames = 0;
    uint8_t *raw;
    int16_t *pcm;

    if (e)
        return e;
    audio_lock();
    for (i = 0; i < AUDIO_JCACHE_MAX && !slot; i++)
        if (!s_jcache[i].pcm) slot = &s_jcache[i];
    for (i = 0; i < AUDIO_JCACHE_MAX && !slot; i++)
        if (!jentry_in_use(&s_jcache[i])) {
            jentry_free(&s_jcache[i]);
            slot = &s_jcache[i];
        }
    audio_unlock();
    if (!slot)
        return NULL;

    f = fs_open(path, O_RDONLY);
    if (f == FILEHND_INVALID)
        return NULL;
    if (read_wav_header(f, &fmt, &rate, &ch, &doff, &dlen) != 0) {
        fs_close(f);
        return NULL;
    }
    raw = (uint8_t *)malloc(dlen ? dlen : 1);
    if (!raw || fs_read(f, raw, dlen) != (ssize_t)dlen) {
        free(raw);
        fs_close(f);
        return NULL;
    }
    fs_close(f);

    if (fmt == 0x20 && ch == 2) {
        frames = dlen;
        pcm = (int16_t *)malloc((size_t)frames * 4);
        if (pcm)
            aica_decode_stereo_0x20(raw, frames, pcm);
    } else if (fmt == 1 && ch == 2) {
        frames = dlen / 4;
        pcm = (int16_t *)malloc((size_t)frames * 4);
        if (pcm)
            memcpy(pcm, raw, (size_t)frames * 4);
    } else if (fmt == 0x14 && ch == 1) {
        uint32_t k;
        int16_t *mono;
        frames = dlen * 2;
        mono = (int16_t *)malloc((size_t)frames * 2);
        pcm = (int16_t *)malloc((size_t)frames * 4);
        if (mono && pcm) {
            aica_decode_mono(raw, frames, mono);
            for (k = 0; k < frames; k++)
                pcm[2 * k] = pcm[2 * k + 1] = mono[k];
        }
        free(mono);
    } else {
        pcm = NULL;
    }
    free(raw);
    if (!pcm || frames == 0) {
        free(pcm);
        return NULL;
    }

    strncpy(slot->path, path, sizeof(slot->path) - 1);
    slot->path[sizeof(slot->path) - 1] = '\0';
    slot->pcm = pcm;
    slot->frames = frames;
    slot->rate = (uint32_t)rate;
    return slot;
}

/* ============================================================================
 * 16-Channel SFX Software Mixer (backs sound/snd_internal.h snd_out_*)
 * ============================================================================ */
typedef struct {
    uint32_t data_off;
    uint32_t samples;
    int fmt;
    int16_t *pcm;
} DecWave;

typedef struct {
    const SndBank *bank;
    uint32_t aram_base;
    uint32_t blob_size;
    uint32_t n_waves;
    DecWave *waves;
} BankSlot;

typedef struct {
    int active;
    const int16_t *pcm;
    const SndBank *owner;
    uint32_t samples;
    uint32_t loop_start;
    int loop;
    int interp;             /* 0 for PSG/noise (crisp DS sound), 1 for ADPCM waves */
    uint64_t pos;           /* 32.32 fixed-point */
    uint64_t inc;           /* 32.32 fixed-point step per output sample */
    int vol;                /* 0..65535 linear (already includes MIX_GAIN_TL & masterDb) */
    int pan;                /* 0..255 KOS pan (0x80 = center, 3 dB steps per 8) */
    float gain_l, gain_r;
} MixChan;

static BankSlot s_banks[AUDIO_MAX_BANKS];
static MixChan s_chans[SND_CH_NUM];
static uint32_t s_next_aram_slot = 1;
static char s_pak_path[128];
static void *s_pak_buf = NULL;
static uint32_t s_pak_size = 0;

/* Precomputed AICA 3 dB pan attenuation table for pan 0..255 */
static float s_pan_l[256], s_pan_r[256];
static int s_pan_ready = 0;

static void init_pan_tables(void) {
    int p;
    if (s_pan_ready)
        return;
    for (p = 0; p < 256; p++) {
        if (p == 0x80) {
            s_pan_l[p] = 1.0f;
            s_pan_r[p] = 1.0f;
        } else if (p < 0x80) {
            /* Panned left: right side attenuated by (0x7F - p) / 8 steps of 3 dB */
            float steps = (float)(0x7F - p) / 8.0f;
            if (steps < 0.0f) steps = 0.0f;
            s_pan_l[p] = 1.0f;
            s_pan_r[p] = (steps >= 15.0f) ? 0.0f : powf(0.5f, steps * 0.5f);
        } else {
            /* Panned right: left side attenuated by (p - 0x80) / 8 steps of 3 dB */
            float steps = (float)(p - 0x80) / 8.0f;
            s_pan_r[p] = 1.0f;
            s_pan_l[p] = (steps >= 15.0f) ? 0.0f : powf(0.5f, steps * 0.5f);
        }
    }
    s_pan_ready = 1;
}

static inline void chan_recalc_gains(MixChan *c) {
    float v = (float)c->vol * (1.0f / 65535.0f) * s_launcher_sfx;
    int p = c->pan & 255;
    c->gain_l = v * s_pan_l[p];
    c->gain_r = v * s_pan_r[p];
}

static void bank_slot_free(BankSlot *bs) {
    uint32_t i;
    if (bs->waves) {
        for (i = 0; i < bs->n_waves; i++)
            free(bs->waves[i].pcm);
        free(bs->waves);
    }
    memset(bs, 0, sizeof(*bs));
}

/* ============================================================================
 * 191.9555 Hz DS ARM7 driver wrapper & synchronization
 * ============================================================================ */
void __real_snd_drv_init(const SndBank *bank);
void __real_snd_drv_prepare_seq(int player, const uint8_t *seq, uint32_t seq_len, uint32_t offset, int bank_no);
void __real_snd_drv_start_prepared(int player);
void __real_snd_drv_stop_seq(int player);
void __real_snd_drv_pause_seq(int player, int flag);
void __real_snd_drv_player_notes(int player, int *tries, int *ok);
int  __real_snd_drv_player_active(int player);
void __real_snd_drv_set_master(int level);
void __real_snd_drv_set_player_volume(int player, int db);
void __real_snd_drv_set_player_prio(int player, int prio);
void __real_snd_drv_set_track_pan(int player, uint32_t mask, int pan);
void __real_snd_drv_set_tempo_ratio(int player, int ratio);
void __real_snd_drv_set_next_bank(const SndBank *bank);
void __real_snd_drv_forget_bank(const SndBank *bank);
void __real_snd_drv_set_alloc_mask(int player, uint16_t mask);
void __real_snd_drv_frame(void);
void __real_snd_drv_flush(void);
void __real_snd_drv_stop_all(void);
void __real_snd_drv_set_fade(uint32_t q16);
void __real_snd_drv_trace(uint32_t frame);

static const SndBank *s_drv_main_bank = NULL;
static volatile int s_drv_ready = 0;
static uint64_t s_drv_sample_acc = 0;

/* Mix `nframes` stereo PCM16 frames into `out_pcm` (caller holds audio lock). */
static void mix_block(int16_t *out_pcm, uint32_t nframes) {
    uint32_t i;
    int L, c;
    float master_mus = (float)s_music_master * 0.1f * s_launcher_music;

    /* Load fade ramp (~80 ms fade-in / ~30 ms fade-out) */
    float load_step = (s_load_target > s_load_vol) ? (1.0f / (0.08f * (float)s_out_rate))
                    : (s_load_target < s_load_vol) ? (-1.0f / (0.03f * (float)s_out_rate))
                                                   : 0.0f;

    /* Evaluate music & jingle faders over this sub-block */
    float mvol[AUDIO_MAX_LAYERS] = { 0.0f, 0.0f };
    float jvol[AUDIO_JINGLES] = { 0.0f, 0.0f };
    if (s_mus.active) {
        int all_zero = 1;
        for (L = 0; L < s_mus.nl; L++) {
            float fv = fader_advance(&s_mus.fader[L], nframes);
            mvol[L] = (fv * (1.0f / 127.0f)) * master_mus;
            if (!fader_done(&s_mus.fader[L]) || fv > 0.01f)
                all_zero = 0;
        }
        if (s_mus.stop_at_zero && all_zero) {
            s_mus.active = 0;
            s_mus.stop_at_zero = 0;
        }
    }
    for (c = 0; c < AUDIO_JINGLES; c++) {
        JSlot *j = &s_jslots[c];
        if (j->active && !j->paused) {
            float fv = fader_advance(&j->fader, nframes);
            jvol[c] = (fv * (1.0f / 127.0f)) * master_mus;
            if (j->stop_at_zero && fader_done(&j->fader) && fv <= 0.01f) {
                j->active = 0;
                j->stop_at_zero = 0;
            }
        }
    }

    for (i = 0; i < nframes; i++) {
        float acc_l = 0.0f, acc_r = 0.0f;

        if (load_step != 0.0f) {
            s_load_vol += load_step;
            if ((load_step > 0.0f && s_load_vol >= s_load_target) ||
                (load_step < 0.0f && s_load_vol <= s_load_target)) {
                s_load_vol = s_load_target;
                load_step = 0.0f;
            }
        }

        /* 1. Streaming music (1 or 2 lockstep layers) */
        if (s_mus.active) {
            if (!s_mus.primed) {
                if (music_decode_one_frame(s_mus.prev) && music_decode_one_frame(s_mus.cur)) {
                    s_mus.primed = 1;
                    s_mus.phase = 0;
                } else {
                    s_mus.active = 0;
                }
            }
            if (s_mus.active && s_mus.primed) {
                float frac = (float)(s_mus.phase & 0xFFFFFFFFULL) * (1.0f / 4294967296.0f);
                for (L = 0; L < s_mus.nl; L++) {
                    float lv = mvol[L] * s_load_vol;
                    if (lv > 0.0f) {
                        float sl = (float)s_mus.prev[L][0] + ((float)s_mus.cur[L][0] - (float)s_mus.prev[L][0]) * frac;
                        float sr = (float)s_mus.prev[L][1] + ((float)s_mus.cur[L][1] - (float)s_mus.prev[L][1]) * frac;
                        acc_l += sl * lv;
                        acc_r += sr * lv;
                    }
                }
                s_mus.phase += s_mus.phase_inc;
                while (s_mus.phase >= (1ULL << 32)) {
                    s_mus.phase -= (1ULL << 32);
                    for (L = 0; L < s_mus.nl; L++) {
                        s_mus.prev[L][0] = s_mus.cur[L][0];
                        s_mus.prev[L][1] = s_mus.cur[L][1];
                    }
                    if (!music_decode_one_frame(s_mus.cur)) {
                        s_mus.active = 0;
                        break;
                    }
                }
            }
        }

        /* 2. RAM jingles (2 slots) */
        for (c = 0; c < AUDIO_JINGLES; c++) {
            JSlot *j = &s_jslots[c];
            if (!j->active || j->paused || !j->e)
                continue;
            uint32_t p0 = (uint32_t)(j->pos >> 32);
            if (p0 >= j->e->frames) {
                if (j->le > j->ls) {
                    uint32_t len = j->le - j->ls;
                    p0 = j->ls + ((p0 - j->ls) % len);
                    j->pos = ((uint64_t)p0 << 32) | (j->pos & 0xFFFFFFFFULL);
                } else {
                    j->active = 0;
                    continue;
                }
            }
            uint32_t p1 = p0 + 1;
            if (j->le > j->ls && p1 >= j->le)
                p1 = j->ls;
            else if (p1 >= j->e->frames)
                p1 = j->e->frames - 1;
            {
                float frac = (float)(j->pos & 0xFFFFFFFFULL) * (1.0f / 4294967296.0f);
                float jg = jvol[c] * s_load_vol;
                if (jg > 0.0f) {
                    float sl = (float)j->e->pcm[2 * p0 + 0] +
                               ((float)j->e->pcm[2 * p1 + 0] - (float)j->e->pcm[2 * p0 + 0]) * frac;
                    float sr = (float)j->e->pcm[2 * p0 + 1] +
                               ((float)j->e->pcm[2 * p1 + 1] - (float)j->e->pcm[2 * p0 + 1]) * frac;
                    acc_l += sl * jg;
                    acc_r += sr * jg;
                }
            }
            j->pos += j->inc;
            if (j->le > j->ls) {
                uint32_t np = (uint32_t)(j->pos >> 32);
                if (np >= j->le) {
                    uint32_t len = j->le - j->ls;
                    np = j->ls + ((np - j->ls) % len);
                    j->pos = ((uint64_t)np << 32) | (j->pos & 0xFFFFFFFFULL);
                }
            } else if ((uint32_t)(j->pos >> 32) >= j->e->frames) {
                j->active = 0;
            }
        }

        /* 3. 16-channel SFX mixer (driven by snd_drv.c) */
        for (c = 0; c < SND_CH_NUM; c++) {
            MixChan *ch = &s_chans[c];
            uint32_t p0;
            float s;
            if (!ch->active || !ch->pcm)
                continue;
            p0 = (uint32_t)(ch->pos >> 32);
            if (p0 >= ch->samples) {
                if (ch->loop && ch->samples > ch->loop_start) {
                    uint32_t ll = ch->samples - ch->loop_start;
                    p0 = ch->loop_start + ((p0 - ch->loop_start) % ll);
                    ch->pos = ((uint64_t)p0 << 32) | (ch->pos & 0xFFFFFFFFULL);
                } else {
                    ch->active = 0;
                    continue;
                }
            }
            if (ch->interp) {
                uint32_t p1 = p0 + 1;
                if (p1 >= ch->samples)
                    p1 = (ch->loop && ch->samples > ch->loop_start) ? ch->loop_start : (ch->samples - 1);
                float frac = (float)(ch->pos & 0xFFFFFFFFULL) * (1.0f / 4294967296.0f);
                s = (float)ch->pcm[p0] + ((float)ch->pcm[p1] - (float)ch->pcm[p0]) * frac;
            } else {
                s = (float)ch->pcm[p0];
            }
            acc_l += s * ch->gain_l;
            acc_r += s * ch->gain_r;

            ch->pos += ch->inc;
            if ((uint32_t)(ch->pos >> 32) >= ch->samples) {
                if (ch->loop && ch->samples > ch->loop_start) {
                    uint32_t ll = ch->samples - ch->loop_start;
                    uint32_t np = (uint32_t)(ch->pos >> 32);
                    np = ch->loop_start + ((np - ch->loop_start) % ll);
                    ch->pos = ((uint64_t)np << 32) | (ch->pos & 0xFFFFFFFFULL);
                } else {
                    ch->active = 0;
                }
            }
        }

        /* Subtle 7 Hz DC blocker + clamp to signed 16-bit PCM */
        {
            float out_l = acc_l - s_dc_in_l + 0.999f * s_dc_out_l;
            float out_r = acc_r - s_dc_in_r + 0.999f * s_dc_out_r;
            int il, ir;
            s_dc_in_l = acc_l;
            s_dc_out_l = out_l;
            s_dc_in_r = acc_r;
            s_dc_out_r = out_r;
            il = (int)lrintf(out_l);
            ir = (int)lrintf(out_r);
            if (il > 32767) { il = 32767; s_clipped_samples++; }
            else if (il < -32768) { il = -32768; s_clipped_samples++; }
            if (ir > 32767) { ir = 32767; s_clipped_samples++; }
            else if (ir < -32768) { ir = -32768; s_clipped_samples++; }
            out_pcm[2 * i + 0] = (int16_t)il;
            out_pcm[2 * i + 1] = (int16_t)ir;
        }
    }
}

static void dump_write_pcm(const int16_t *pcm, uint32_t nframes) {
    uint32_t i;
    if (!s_dump_fp || !nframes)
        return;
    fwrite(pcm, 4, nframes, s_dump_fp);
    s_dump_data_bytes += nframes * 4;
    for (i = 0; i < nframes * 2; i++) {
        int v = pcm[i];
        int av = v < 0 ? -v : v;
        if (av > s_dump_peak) s_dump_peak = av;
        if (av >= 32767) s_dump_clipped++;
        s_dump_sum_sq += (double)v * (double)v;
        s_dump_samples++;
    }
}

/* SDL2 Audio callback (runs on dedicated audio thread; SDL holds device lock).
 * Ticks snd_drv.c at exact DS ARM7 rate (~191.9555 Hz = 1 tick per ~229.74 samples @ 44100 Hz). */
static void SDLCALL sdl_audio_cb(void *userdata, Uint8 *stream, int len) {
    int16_t *out = (int16_t *)stream;
    uint32_t total_frames = (uint32_t)len / 4;
    uint32_t done = 0;
    uint64_t u0 = timer_us_gettime64();
    (void)userdata;

    while (done < total_frames) {
        /* Samples until next 191.9555 Hz DS driver frame */
        uint64_t rate_x10000 = (uint64_t)s_out_rate * 10000ULL;
        uint32_t step;
        if (s_drv_sample_acc >= rate_x10000) {
            s_drv_sample_acc -= rate_x10000;
            if (s_drv_ready) {
                __real_snd_drv_frame();
                __real_snd_drv_flush();
            }
        }
        {
            uint64_t rem = rate_x10000 - s_drv_sample_acc;
            uint32_t until_tick = (uint32_t)((rem + SND_FRAME_HZ_X10000 - 1) / SND_FRAME_HZ_X10000);
            if (until_tick == 0) until_tick = 1;
            step = total_frames - done;
            if (step > until_tick) step = until_tick;
        }
        mix_block(out + 2 * done, step);
        s_drv_sample_acc += (uint64_t)step * (uint64_t)SND_FRAME_HZ_X10000;
        done += step;
    }

    if (s_dump_fp)
        dump_write_pcm(out, total_frames);

    {
        uint32_t us = (uint32_t)(timer_us_gettime64() - u0);
        if (us > s_stats.fill_max_us) s_stats.fill_max_us = us;
        s_stats.fills++;
    }
}

/* ============================================================================
 * Platform lifecycle & offline WAV dump helpers (platform.h)
 * ============================================================================ */
void platform_audio_set_headless(int headless) {
    s_headless_audio = headless;
}

void platform_audio_pause(int paused) {
    if (s_dev)
        SDL_PauseAudioDevice(s_dev, paused ? 1 : 0);
}

int platform_audio_set_dump_wav(const char *path) {
    uint8_t hdr[44];
    if (!path || !path[0])
        return 0;
    s_dump_fp = fopen(path, "wb");
    if (!s_dump_fp)
        return -1;
    memset(hdr, 0, sizeof(hdr));
    fwrite(hdr, 1, 44, s_dump_fp);
    s_dump_data_bytes = 0;
    s_dump_sum_sq = 0.0;
    s_dump_peak = 0;
    s_dump_samples = 0;
    s_dump_clipped = 0;
    s_dump_frac = 0;
    return 0;
}

static void dump_wav_close(void) {
    uint8_t hdr[44];
    uint32_t riff_sz, byte_rate;
    if (!s_dump_fp)
        return;
    riff_sz = 36u + s_dump_data_bytes;
    byte_rate = (uint32_t)s_out_rate * 4u;
    memcpy(hdr + 0, "RIFF", 4);
    hdr[4]  = (uint8_t)(riff_sz);       hdr[5]  = (uint8_t)(riff_sz >> 8);
    hdr[6]  = (uint8_t)(riff_sz >> 16); hdr[7]  = (uint8_t)(riff_sz >> 24);
    memcpy(hdr + 8, "WAVEfmt ", 8);
    hdr[16] = 16; hdr[17] = 0; hdr[18] = 0; hdr[19] = 0;
    hdr[20] = 1;  hdr[21] = 0;          /* PCM */
    hdr[22] = 2;  hdr[23] = 0;          /* stereo */
    hdr[24] = (uint8_t)(s_out_rate);       hdr[25] = (uint8_t)(s_out_rate >> 8);
    hdr[26] = (uint8_t)(s_out_rate >> 16); hdr[27] = (uint8_t)(s_out_rate >> 24);
    hdr[28] = (uint8_t)(byte_rate);       hdr[29] = (uint8_t)(byte_rate >> 8);
    hdr[30] = (uint8_t)(byte_rate >> 16); hdr[31] = (uint8_t)(byte_rate >> 24);
    hdr[32] = 4;  hdr[33] = 0;          /* block align */
    hdr[34] = 16; hdr[35] = 0;          /* bits per sample */
    memcpy(hdr + 36, "data", 4);
    hdr[40] = (uint8_t)(s_dump_data_bytes);       hdr[41] = (uint8_t)(s_dump_data_bytes >> 8);
    hdr[42] = (uint8_t)(s_dump_data_bytes >> 16); hdr[43] = (uint8_t)(s_dump_data_bytes >> 24);
    fseek(s_dump_fp, 0, SEEK_SET);
    fwrite(hdr, 1, 44, s_dump_fp);
    fclose(s_dump_fp);
    s_dump_fp = NULL;

    {
        double rms = s_dump_samples ? sqrt(s_dump_sum_sq / (double)s_dump_samples) : 0.0;
        double rms_db = rms > 0.5 ? 20.0 * log10(rms / 32768.0) : -99.0;
        double pk_db = s_dump_peak > 0 ? 20.0 * log10((double)s_dump_peak / 32768.0) : -99.0;
        printf("audio_dump: %.2f s (%u B), RMS %.1f dBFS, peak %d (%.1f dBFS), clipped %u\n",
               (double)s_dump_data_bytes / (4.0 * (double)s_out_rate), s_dump_data_bytes,
               rms_db, s_dump_peak, pk_db, s_dump_clipped);
    }
}

void platform_audio_shutdown(void) {
    int i;
    s_reader_run = 0;
    if (s_reader_thd) {
        SDL_WaitThread(s_reader_thd, NULL);
        s_reader_thd = NULL;
    }
    if (s_dev) {
        SDL_PauseAudioDevice(s_dev, 1);
        SDL_CloseAudioDevice(s_dev);
        s_dev = 0;
    }
    s_drv_in_callback = 0;
    dump_wav_close();

    if (s_mus.fd != FILEHND_INVALID && !k_holds(s_mus.fd))
        fs_close(s_mus.fd);
    s_mus.fd = FILEHND_INVALID;
    s_mus.active = 0;

    for (i = 0; i < KSLOTS; i++) {
        if (s_k[i].ok && s_k[i].fd != FILEHND_INVALID)
            fs_close(s_k[i].fd);
        s_k[i].ok = 0;
        s_k[i].fd = FILEHND_INVALID;
    }
    for (i = 0; i < AUDIO_JCACHE_MAX; i++)
        jentry_free(&s_jcache[i]);
    for (i = 0; i < AUDIO_MAX_BANKS; i++)
        bank_slot_free(&s_banks[i]);
    free(s_pak_buf);
    s_pak_buf = NULL;
    s_pak_size = 0;
    s_pak_path[0] = '\0';

    if (s_file_mtx) {
        SDL_DestroyMutex(s_file_mtx);
        s_file_mtx = NULL;
    }
    s_audio_ready = 0;
}

/* ============================================================================
 * Public engine/audio.h implementation
 * ============================================================================ */
void audio_init(void) {
    SDL_AudioSpec want, have;
    if (s_audio_ready)
        return;

    int music = volume_percent("RUSH_MUSIC_VOLUME");
    int sfx = volume_percent("RUSH_SFX_VOLUME");
    s_launcher_music = music / 100.0f;
    s_launcher_sfx = sfx / 100.0f;
    diagnostics_write("Launcher audio music=%d%% sfx=%d%%", music, sfx);

    init_pan_tables();
    memset(&s_mus, 0, sizeof(s_mus));
    s_mus.fd = FILEHND_INVALID;
    memset(s_jslots, 0, sizeof(s_jslots));
    memset(s_chans, 0, sizeof(s_chans));
    s_load_vol = 1.0f;
    s_load_target = 1.0f;
    s_file_mtx = SDL_CreateMutex();

    {
        file_t t = fs_open("/cd/debug/sndtrace.txt", O_RDONLY);
        s_trace = (t != FILEHND_INVALID);
        if (t != FILEHND_INVALID) fs_close(t);
    }

    if (!s_headless_audio && !s_dump_fp) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0) {
            memset(&want, 0, sizeof(want));
            want.freq = AUDIO_OUT_RATE;
            want.format = AUDIO_S16SYS;
            want.channels = 2;
            want.samples = AUDIO_DEV_SAMPLES;
            want.callback = sdl_audio_cb;
            s_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
            if (s_dev != 0) {
                s_out_rate = have.freq > 0 ? have.freq : AUDIO_OUT_RATE;
                s_drv_in_callback = 1;
                s_reader_run = 1;
                s_reader_thd = SDL_CreateThread(music_reader_thread, "srdc_audio_rd", NULL);
                SDL_PauseAudioDevice(s_dev, 0);
                SRPC_LOGI("audio_sdl: SDL2 audio ready (%d Hz, %d ch, %d samples/buf, 191.96 Hz DS driver)",
                          s_out_rate, have.channels, have.samples);
            } else {
                SRPC_LOGE("audio_sdl: SDL_OpenAudioDevice failed: %s", SDL_GetError());
            }
        } else {
            SRPC_LOGE("audio_sdl: SDL_InitSubSystem(AUDIO) failed: %s", SDL_GetError());
        }
    }
    s_audio_ready = 1;
}

int audio_music_prefetch(const char *path) {
    KSlot *k;
    if (!s_file_mtx)
        return -1;
    SDL_LockMutex(s_file_mtx);
    k = k_get(path);
    SDL_UnlockMutex(s_file_mtx);
    return k ? 0 : -1;
}

int audio_music_play_layers(const char *path, uint32_t loop_start, uint32_t loop_end, int vol0, int vol1) {
    KSlot *k;
    int L;
    if (!s_audio_ready)
        audio_init();

    audio_lock();
    s_mus.active = 0;
    s_mus.stop_at_zero = 0;
    s_slot_gen[0]++;
    audio_unlock();

    SDL_LockMutex(s_file_mtx);
    if (s_mus.fd != FILEHND_INVALID && !k_holds(s_mus.fd))
        fs_close(s_mus.fd);
    s_mus.fd = FILEHND_INVALID;

    k = k_get(path);
    if (!k) {
        SDL_UnlockMutex(s_file_mtx);
        return -1;
    }

    if (k->srly) {
        loop_start = k->ls;
        loop_end = k->le;
    }

    audio_lock();
    s_mus.fd = k->fd;
    s_mus.fmt_tag = k->fmt_tag;
    s_mus.nl = k->nl;
    s_mus.ch = k->ch;
    s_mus.rate = k->rate;
    s_mus.data_off = k->doff;
    s_mus.data_len = k->dlen;
    s_mus.lyr_block = k->block;
    if (k->fmt_tag == 0x20 || k->srly) {
        s_mus.loop_start_b = loop_start;
        s_mus.loop_end_b = loop_end;
    } else if (k->fmt_tag == 0x14 && k->ch == 1) {
        s_mus.loop_start_b = loop_start / 2;
        s_mus.loop_end_b = loop_end / 2;
    } else {
        s_mus.loop_start_b = loop_start * (uint32_t)(k->ch * 2);
        s_mus.loop_end_b = loop_end * (uint32_t)(k->ch * 2);
    }
    s_mus.once = (loop_end == 0);
    s_mus.eof = 0;
    s_mus.file_pos = 0;
    s_mus.wr = 0;
    s_mus.rd = 0;
    for (L = 0; L < AUDIO_MAX_LAYERS; L++) {
        s_mus.hist[L][0] = s_mus.hist[L][1] = 0;
        s_mus.step[L][0] = s_mus.step[L][1] = 127;
        s_mus.prev[L][0] = s_mus.prev[L][1] = 0;
        s_mus.cur[L][0] = s_mus.cur[L][1] = 0;
    }
    s_mus.mono_nibble = 0;
    s_mus.primed = 0;
    s_mus.phase = 0;
    s_mus.phase_inc = ((uint64_t)(uint32_t)k->rate << 32) / (uint64_t)(uint32_t)s_out_rate;
    fader_init(&s_mus.fader[0], vol0);
    fader_init(&s_mus.fader[1], vol1);
    s_mus.stop_at_zero = 0;
    audio_unlock();

    /* Prefill initial chunk synchronously BEFORE enabling playback -> zero initial underruns */
    music_fill_ring_locked(AUDIO_READ_CHUNK * 2);

    audio_lock();
    s_mus.active = 1;
    s_stats.starts++;
    audio_unlock();
    SDL_UnlockMutex(s_file_mtx);

    if (s_trace)
        printf("audio_sdl: play %s (%d layer(s), %d Hz, loop %u-%u, vol %d/%d)\n",
               path, k->nl, k->rate, loop_start, loop_end, vol0, vol1);
    return 0;
}

int audio_music_play(const char *path, uint32_t loop_start, uint32_t loop_end) {
    int i;
    audio_lock();
    for (i = 0; i < AUDIO_JINGLES; i++) {
        s_jslots[i].active = 0;
        s_slot_gen[1 + i]++;
    }
    audio_unlock();
    return audio_music_play_layers(path, loop_start, loop_end, 127, 0);
}

void audio_set_music_master(int level) {
    s_music_master = level < 0 ? 0 : (level > 10 ? 10 : level);
}

void audio_music_layer_volume(int layer, int vol, int frames) {
    if (layer < 0 || layer >= AUDIO_MAX_LAYERS)
        return;
    audio_lock();
    fader_move(&s_mus.fader[layer], vol, frames);
    audio_unlock();
}

void audio_music_fade_stop(int frames) {
    int L;
    audio_lock();
    s_slot_gen[0]++;
    if (frames <= 0 || !s_mus.active) {
        s_mus.active = 0;
        s_mus.stop_at_zero = 0;
    } else {
        for (L = 0; L < AUDIO_MAX_LAYERS; L++)
            fader_move(&s_mus.fader[L], 0, frames);
        s_mus.stop_at_zero = 1;
    }
    audio_unlock();
}

int audio_music_active(void) {
    return s_mus.active;
}

void audio_music_stop(void) {
    int i;
    audio_lock();
    s_mus.active = 0;
    s_mus.stop_at_zero = 0;
    s_slot_gen[0]++;
    for (i = 0; i < AUDIO_JINGLES; i++) {
        s_jslots[i].active = 0;
        s_slot_gen[1 + i]++;
    }
    audio_unlock();
}

int audio_jingle_preload(const char *path) {
    return jcache_load(path) ? 0 : -1;
}

void audio_jingle_flush(void) {
    int i;
    audio_lock();
    for (i = 0; i < AUDIO_JINGLES; i++) {
        s_jslots[i].active = 0;
        s_jslots[i].e = NULL;
        s_slot_gen[1 + i]++;
    }
    for (i = 0; i < AUDIO_JCACHE_MAX; i++)
        jentry_free(&s_jcache[i]);
    audio_unlock();
}

int audio_jingle_play(int slot, const char *path, uint32_t loop_start, uint32_t loop_end, int vol) {
    JEntry *e;
    JSlot *j;
    if (slot < 0 || slot >= AUDIO_JINGLES)
        return -1;
    audio_lock();
    s_jslots[slot].active = 0;
    s_slot_gen[1 + slot]++;
    audio_unlock();

    e = jcache_load(path);
    if (!e)
        return -1;

    audio_lock();
    j = &s_jslots[slot];
    j->e = e;
    j->ls = loop_start;
    j->le = (loop_end <= e->frames) ? loop_end : e->frames;
    if (j->le <= j->ls)
        j->ls = j->le = 0;
    j->pos = 0;
    j->inc = ((uint64_t)e->rate << 32) / (uint64_t)(uint32_t)s_out_rate;
    j->paused = 0;
    j->stop_at_zero = 0;
    fader_init(&j->fader, vol);
    j->active = 1;
    s_stats.jingle_starts++;
    audio_unlock();
    return 0;
}

void audio_jingle_stop(int slot, int frames) {
    JSlot *j;
    if (slot < 0 || slot >= AUDIO_JINGLES)
        return;
    audio_lock();
    j = &s_jslots[slot];
    s_slot_gen[1 + slot]++;
    if (j->active) {
        if (frames <= 0 || j->paused) {
            j->active = 0;
            j->stop_at_zero = 0;
        } else {
            fader_move(&j->fader, 0, frames);
            j->stop_at_zero = 1;
        }
    }
    audio_unlock();
}

void audio_jingle_pause(int slot, int on) {
    if (slot < 0 || slot >= AUDIO_JINGLES)
        return;
    audio_lock();
    if (s_jslots[slot].active)
        s_jslots[slot].paused = on ? 1 : 0;
    audio_unlock();
}

void audio_jingle_volume(int slot, int vol, int frames) {
    if (slot < 0 || slot >= AUDIO_JINGLES)
        return;
    audio_lock();
    fader_move(&s_jslots[slot].fader, vol, frames);
    audio_unlock();
}

int audio_jingle_active(int slot) {
    return (slot >= 0 && slot < AUDIO_JINGLES) ? s_jslots[slot].active : 0;
}

uint32_t audio_slot_gen(int slot) {
    return (slot >= 0 && slot < 3) ? s_slot_gen[slot] : 0;
}

void audio_load_begin(void) {
    if (s_load_depth++)
        return;
    s_load_frames = 0;
    audio_lock();
    s_load_target = 0.0f;
    if (s_headless_audio || s_dump_fp || !s_dev)
        s_load_vol = 0.0f;
    audio_unlock();
    if (s_dev && !s_headless_audio && !s_dump_fp && s_mus.active)
        SDL_Delay(25); /* brief anti-click fade out */
    sound_stop_all();
    sound_set_fade(65536);
}

void audio_load_end(void) {
    if (s_load_depth == 0)
        return;
    if (--s_load_depth == 0) {
        audio_lock();
        s_load_target = 1.0f;
        if (s_headless_audio || s_dump_fp || !s_dev)
            s_load_vol = 1.0f;
        audio_unlock();
    }
}

void audio_update(void) {
    if (s_load_depth && ++s_load_frames > 120) {
        s_load_depth = 0;
        audio_lock();
        s_load_target = 1.0f;
        audio_unlock();
    }
}

int audio_sfx_load(const char *path) { (void)path; return -1; }
void audio_sfx_play(int h, int vol, int pan) { (void)h; (void)vol; (void)pan; }
uint32_t audio_stream_bytes(void) { return s_streamed_bytes; }
uint32_t audio_stream_loops(void) { return s_stream_loops; }
uint32_t audio_stream_underruns(void) { return s_stream_underruns; }
const AudioStats *audio_stats(void) { return &s_stats; }

/* ============================================================================
 * sound/snd_internal.h output backend (snd_out_*)
 * ============================================================================ */
void snd_out_init(void) {
    init_pan_tables();
}

void snd_out_shutdown(void) {
    int i;
    audio_lock();
    s_drv_ready = 0;
    memset(s_chans, 0, sizeof(s_chans));
    audio_unlock();
    for (i = 0; i < AUDIO_MAX_BANKS; i++)
        bank_slot_free(&s_banks[i]);
    free(s_pak_buf);
    s_pak_buf = NULL;
    s_pak_size = 0;
    s_pak_path[0] = '\0';
}

int snd_out_upload(SndBank *b, const void *blob, uint32_t size) {
    int slot = -1, i;
    uint32_t w, aram_base;
    DecWave *dw;
    const uint8_t *raw = (const uint8_t *)blob;

    if (!b || !b->hdr)
        return -1;

    audio_lock();
    for (i = 0; i < AUDIO_MAX_BANKS; i++) {
        if (s_banks[i].bank == NULL) {
            slot = i;
            break;
        }
    }
    audio_unlock();
    if (slot < 0)
        return -1;

    dw = (DecWave *)calloc(b->hdr->n_waves ? b->hdr->n_waves : 1, sizeof(DecWave));
    if (!dw)
        return -1;

    for (w = 0; w < b->hdr->n_waves; w++) {
        const SrbWave *sw = &b->waves[w];
        uint32_t ns = sw->samples;
        int16_t *pcm;
        dw[w].data_off = sw->data_off;
        dw[w].samples = ns;
        dw[w].fmt = sw->format;
        if (ns == 0 || sw->data_off >= size)
            continue;
        pcm = (int16_t *)calloc(ns, sizeof(int16_t));
        if (!pcm)
            continue;

        if (sw->format == SRB_FMT_ADPCM) {
            uint32_t max_samp = (size - sw->data_off) * 2u;
            uint32_t n = ns < max_samp ? ns : max_samp;
            aica_decode_mono(raw + sw->data_off, n, pcm);
        } else if (sw->format == SRB_FMT_PCM16) {
            uint32_t max_samp = (size - sw->data_off) / 2u;
            uint32_t n = ns < max_samp ? ns : max_samp;
            memcpy(pcm, raw + sw->data_off, n * 2u);
        } else if (sw->format == SRB_FMT_PCM8) {
            uint32_t max_samp = size - sw->data_off;
            uint32_t n = ns < max_samp ? ns : max_samp;
            uint32_t k;
            for (k = 0; k < n; k++)
                pcm[k] = (int16_t)((int8_t)raw[sw->data_off + k] * 256);
        }
        dw[w].pcm = pcm;
    }

    aram_base = (s_next_aram_slot++) * 0x01000000u;
    if (s_next_aram_slot > 0x70u)
        s_next_aram_slot = 1;

    audio_lock();
    s_banks[slot].bank = b;
    s_banks[slot].aram_base = aram_base;
    s_banks[slot].blob_size = size;
    s_banks[slot].n_waves = b->hdr->n_waves;
    s_banks[slot].waves = dw;
    b->aram = aram_base;
    b->blob_size = size;
    b->host_blob = NULL;
    audio_unlock();
    return 0;
}

void snd_out_release(SndBank *b) {
    int i;
    if (!b)
        return;
    audio_lock();
    if (b == s_drv_main_bank) {
        s_drv_ready = 0;
        s_drv_main_bank = NULL;
    }
    for (i = 0; i < SND_CH_NUM; i++) {
        if (s_chans[i].owner == b) {
            s_chans[i].active = 0;
            s_chans[i].pcm = NULL;
            s_chans[i].owner = NULL;
        }
    }
    for (i = 0; i < AUDIO_MAX_BANKS; i++) {
        if (s_banks[i].bank == b) {
            bank_slot_free(&s_banks[i]);
            break;
        }
    }
    b->aram = 0;
    audio_unlock();
}

static const DecWave *find_wave_by_aram(uint32_t aram, const SndBank **owner_out) {
    int i;
    for (i = 0; i < AUDIO_MAX_BANKS; i++) {
        const BankSlot *bs = &s_banks[i];
        if (!bs->bank)
            continue;
        if (aram >= bs->aram_base && aram < bs->aram_base + bs->blob_size) {
            uint32_t off = aram - bs->aram_base;
            uint32_t w;
            for (w = 0; w < bs->n_waves; w++) {
                if (bs->waves[w].data_off == off) {
                    if (owner_out) *owner_out = bs->bank;
                    return &bs->waves[w];
                }
            }
        }
    }
    return NULL;
}

void snd_out_start(int ch, uint32_t aram, int fmt, uint32_t samples, int loop, uint32_t loop_start,
                   uint32_t freq, int vol, int pan) {
    const SndBank *owner = NULL;
    const DecWave *dw;
    MixChan *c;
    if (ch < 0 || ch >= SND_CH_NUM)
        return;
    dw = find_wave_by_aram(aram, &owner);
    c = &s_chans[ch];
    if (!dw || !dw->pcm || samples == 0) {
        c->active = 0;
        c->pcm = NULL;
        c->owner = NULL;
        return;
    }
    c->pcm = dw->pcm;
    c->owner = owner;
    c->samples = samples < dw->samples ? samples : dw->samples;
    c->loop = loop != 0;
    c->loop_start = loop_start < c->samples ? loop_start : 0;
    c->interp = (fmt == SRB_FMT_ADPCM) ? 1 : 0;
    c->pos = 0;
    c->inc = ((uint64_t)freq << 32) / (uint64_t)(uint32_t)s_out_rate;
    c->vol = vol < 0 ? 0 : (vol > 65535 ? 65535 : vol);
    c->pan = pan & 255;
    chan_recalc_gains(c);
    c->active = 1;
}

void snd_out_update(int ch, unsigned what, uint32_t freq, int vol, int pan) {
    MixChan *c;
    if (ch < 0 || ch >= SND_CH_NUM)
        return;
    c = &s_chans[ch];
    if (!c->active)
        return;
    if (what & SND_OUT_FREQ)
        c->inc = ((uint64_t)freq << 32) / (uint64_t)(uint32_t)s_out_rate;
    if (what & SND_OUT_VOL)
        c->vol = vol < 0 ? 0 : (vol > 65535 ? 65535 : vol);
    if (what & SND_OUT_PAN)
        c->pan = pan & 255;
    if (what & (SND_OUT_VOL | SND_OUT_PAN))
        chan_recalc_gains(c);
}

void snd_out_stop(int ch) {
    if (ch < 0 || ch >= SND_CH_NUM)
        return;
    s_chans[ch].active = 0;
}

/* Cached .srb read from data.pak / loose filesystem */
static int pak_cached(const char *path) {
    void *b;
    uint32_t n;
    if (s_pak_buf && strcmp(s_pak_path, path) == 0)
        return 1;
    if (pak_load(path, &b, &n) != PAK_FOUND)
        return 0;
    free(s_pak_buf);
    s_pak_buf = b;
    s_pak_size = n;
    strncpy(s_pak_path, path, sizeof(s_pak_path) - 1);
    s_pak_path[sizeof(s_pak_path) - 1] = '\0';
    return 1;
}

void *snd_out_read_file(const char *path, uint32_t off, uint32_t size) {
    file_t f;
    void *buf;
    if (pak_cached(path)) {
        if (off > s_pak_size || size > s_pak_size - off)
            return NULL;
        buf = malloc(size ? size : 1);
        if (buf && size)
            memcpy(buf, (const uint8_t *)s_pak_buf + off, size);
        return buf;
    }
    f = fs_open(path, O_RDONLY);
    if (f == FILEHND_INVALID)
        return NULL;
    buf = malloc(size ? size : 1);
    if (!buf || fs_seek(f, (off_t)off, SEEK_SET) < 0 || fs_read(f, buf, size) != (ssize_t)size) {
        free(buf);
        fs_close(f);
        return NULL;
    }
    fs_close(f);
    return buf;
}

int snd_out_file_size(const char *path) {
    file_t f;
    int n;
    if (pak_cached(path))
        return (int)s_pak_size;
    f = fs_open(path, O_RDONLY);
    if (f == FILEHND_INVALID)
        return -1;
    n = (int)fs_total(f);
    fs_close(f);
    return n;
}

/* ============================================================================
 * Linker --wrap synchronization around snd_drv_* (191.96 Hz audio-thread tick)
 * ============================================================================ */
void __wrap_snd_drv_init(const SndBank *bank) {
    audio_lock();
    __real_snd_drv_init(bank);
    s_drv_main_bank = bank;
    s_drv_ready = (bank != NULL);
    audio_unlock();
}

void __wrap_snd_drv_prepare_seq(int player, const uint8_t *seq, uint32_t seq_len, uint32_t offset, int bank_no) {
    audio_lock();
    __real_snd_drv_prepare_seq(player, seq, seq_len, offset, bank_no);
    audio_unlock();
}

void __wrap_snd_drv_start_prepared(int player) {
    audio_lock();
    __real_snd_drv_start_prepared(player);
    audio_unlock();
}

void __wrap_snd_drv_stop_seq(int player) {
    audio_lock();
    __real_snd_drv_stop_seq(player);
    audio_unlock();
}

void __wrap_snd_drv_pause_seq(int player, int flag) {
    audio_lock();
    __real_snd_drv_pause_seq(player, flag);
    audio_unlock();
}

void __wrap_snd_drv_player_notes(int player, int *tries, int *ok) {
    audio_lock();
    __real_snd_drv_player_notes(player, tries, ok);
    audio_unlock();
}

int __wrap_snd_drv_player_active(int player) {
    int r;
    audio_lock();
    r = __real_snd_drv_player_active(player);
    audio_unlock();
    return r;
}

void __wrap_snd_drv_set_master(int level) {
    audio_lock();
    __real_snd_drv_set_master(level);
    audio_unlock();
}

void __wrap_snd_drv_set_player_volume(int player, int db) {
    audio_lock();
    __real_snd_drv_set_player_volume(player, db);
    audio_unlock();
}

void __wrap_snd_drv_set_player_prio(int player, int prio) {
    audio_lock();
    __real_snd_drv_set_player_prio(player, prio);
    audio_unlock();
}

void __wrap_snd_drv_set_track_pan(int player, uint32_t mask, int pan) {
    audio_lock();
    __real_snd_drv_set_track_pan(player, mask, pan);
    audio_unlock();
}

void __wrap_snd_drv_set_tempo_ratio(int player, int ratio) {
    audio_lock();
    __real_snd_drv_set_tempo_ratio(player, ratio);
    audio_unlock();
}

void __wrap_snd_drv_set_next_bank(const SndBank *bank) {
    audio_lock();
    __real_snd_drv_set_next_bank(bank);
    audio_unlock();
}

void __wrap_snd_drv_forget_bank(const SndBank *bank) {
    audio_lock();
    __real_snd_drv_forget_bank(bank);
    audio_unlock();
}

void __wrap_snd_drv_set_alloc_mask(int player, uint16_t mask) {
    audio_lock();
    __real_snd_drv_set_alloc_mask(player, mask);
    audio_unlock();
}

void __wrap_snd_drv_stop_all(void) {
    audio_lock();
    __real_snd_drv_stop_all();
    audio_unlock();
}

void __wrap_snd_drv_set_fade(uint32_t q16) {
    audio_lock();
    __real_snd_drv_set_fade(q16);
    audio_unlock();
}

void __wrap_snd_drv_trace(uint32_t frame) {
    audio_lock();
    __real_snd_drv_trace(frame);
    audio_unlock();
}

void __wrap_snd_drv_frame(void) {
    if (s_drv_in_callback)
        return; /* Driven at 191.9555 Hz directly inside sdl_audio_cb */
    __real_snd_drv_frame();
    if (s_dump_fp) {
        /* Render one exact 191.9555 Hz DS driver frame (~229.74 samples @ 44100 Hz) to WAV dump */
        static int16_t tmp[512 * 2];
        uint32_t n;
        __real_snd_drv_flush();
        s_dump_frac += (uint64_t)s_out_rate * 10000ULL;
        n = (uint32_t)(s_dump_frac / (uint64_t)SND_FRAME_HZ_X10000);
        s_dump_frac %= (uint64_t)SND_FRAME_HZ_X10000;
        if (n > 512) n = 512;
        mix_block(tmp, n);
        dump_write_pcm(tmp, n);
    }
}

void __wrap_snd_drv_flush(void) {
    if (s_drv_in_callback) {
        audio_lock();
        __real_snd_drv_flush();
        audio_unlock();
        return;
    }
    __real_snd_drv_flush();
}
