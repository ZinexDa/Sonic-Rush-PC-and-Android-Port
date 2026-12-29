/* In-process wrapper around dreamcast/tools/dreamcast/audio/sseqrender.c.
 * Compiles the upstream C renderer directly without modifying dreamcast/,
 * adds proper state reset, leak-free teardown, and lazy/dynamic mix buffer
 * allocation for low peak RAM on both PC and Android. */
#include "audio_conv.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <pthread.h>
#endif

#define main srdc_sseqrender_unused_main
#include "../../dreamcast/tools/dreamcast/audio/sseqrender.c"
#undef main

void srdc_sseq_set_tables(const uint8_t tables_1304[1304]) {
    for (int i = 0; i < 128; i++) tblDecibelSq[i] = (int16_t)rd16(tables_1304 + 2 * i);
    for (int i = 0; i < 128; i++) tblDecibel[i]   = (int16_t)rd16(tables_1304 + 1048 + 2 * i);
    memcpy(tblVolume, tables_1304 + 256, 724);
    memcpy(tblAttack, tables_1304 + 980, 19);
    memcpy(tblSine,   tables_1304 + 999, 33);
    memcpy(tblOrder,  tables_1304 + 1032, 16);
}

static void sseq_reset_and_cleanup(void) {
    for (int i = 0; i < 4; i++) {
        if (swars[i].waves) {
            for (int j = 0; j < swars[i].count; j++) {
                if (swars[i].waves[j].pcm && swars[i].waves[j].pcm != (int16_t *)1)
                    free(swars[i].waves[j].pcm);
            }
            free(swars[i].waves);
        }
        memset(&swars[i], 0, sizeof(swars[i]));
    }
    for (int i = 0; i < 16; i++) {
        free(tracks[i].firstTick);
        free(tracks[i].snap);
        memset(&tracks[i], 0, sizeof(tracks[i]));
    }
    free(notes);
    notes = NULL;
    nNotes = 0;
    capNotes = 0;

    sdat = NULL; sdatLen = 0; fatOff = 0; fatCount = 0;
    bank = NULL; bankSize = 0;
    seqData = NULL; seqLen = 0;
    memset(ch, 0, sizeof(ch));
    memset(hw, 0, sizeof(hw));
    memset(&nns, 0, sizeof(nns));
    trackMask = 0;
    playerVolume = 127;
    playerFader = 0;
    playerPrio = 64;
    tempo = 120;
    tempoCounter = 240;
    for (int i = 0; i < 32; i++) vars[i] = -1;
    rnd = 0x12345678u;
    tickNo = 0;
    frameNo = 0;
    stealCount = 0;
    maxVoices = 0;
    chanMaskAllowed = 0xFFFF;
    instMissing = 0;
    waveMissing = 0;
    allocFail = 0;
    playerActive = 1;
    interp = 0;
    fullOut = 0;
}

int srdc_sseq_render_mem(const uint8_t *sdat_buf, uint32_t sdat_len,
                         int seq_file_id, uint32_t start_off,
                         int bank_file_id, const int swar_file_ids[4],
                         int vol, int ppr, int chan_mask,
                         double max_sec, int gain_tl,
                         SrdcRenderOut *out) {
    if (!sdat_buf || sdat_len < 0x28u || memcmp(sdat_buf, "SDAT", 4) != 0 || !out)
        return SRDC_ERR_ARG;

    memset(out, 0, sizeof(*out));
    out->rate = OUT_RATE;
    out->loop_start = -1;
    out->loop_end = -1;

    sseq_reset_and_cleanup();

    /* Point sseqrender's sdat globals at caller's read-only SDAT buffer */
    sdat     = (uint8_t *)(uintptr_t)sdat_buf;
    sdatLen  = (long)sdat_len;
    fatOff   = rd32(sdat + 0x20);
    fatCount = rd32(sdat + fatOff + 8);

    uint32_t fsz = 0;
    const uint8_t *sf = sdat_file(seq_file_id, &fsz);
    if (!sf || fsz < 0x1Cu || (memcmp(sf, "SSEQ", 4) != 0 && memcmp(sf, "SSAR", 4) != 0)) {
        sseq_reset_and_cleanup();
        return SRDC_ERR_FORMAT;
    }
    uint32_t dataOff = rd32(sf + 0x18);
    if (dataOff >= fsz) {
        sseq_reset_and_cleanup();
        return SRDC_ERR_FORMAT;
    }
    seqData = sf + dataOff;
    seqLen  = fsz - dataOff;

    if (bank_file_id >= 0) {
        bank = sdat_file(bank_file_id, &bankSize);
        if (bank && (bankSize < 0x3Cu || memcmp(bank, "SBNK", 4) != 0)) {
            bank = NULL;
            bankSize = 0;
        }
    }
    /* Fast path: if no bank or bank has 0 instruments, sequence is guaranteed silent. */
    if (!bank || rd32(bank + 0x38) == 0u) {
        sseq_reset_and_cleanup();
        return SRDC_OK;
    }

    for (int i = 0; i < 4; i++) load_swar(i, swar_file_ids ? swar_file_ids[i] : -1);

    chanMaskAllowed = chan_mask ? chan_mask : 0xFFFF;
    playerPrio = ppr;

    nns.fader.origin = nns.fader.target = 127 << 8;
    nns.fader.frame = 1;
    nns.status = 1;
    nns.volume1 = vol;
    nns.volume2 = 127;
    nns.playerVolume = 127;
    nns.volume = 0;
    playerFader = 0;
    long nnsAcc = 1919555;

    trackMask = 1;
    uint32_t pc = start_off;
    if (pc + 3u <= seqLen && seqData[pc] == 0xFEu) {
        trackMask = rd16(seqData + pc + 1) | 1;
        pc += 3u;
    }
    for (int i = 0; i < 16; i++) {
        if (i == 0 || (trackMask & (1 << i))) {
            tracks[i].firstTick = (int *)malloc(sizeof(int) * (seqLen + 1u));
            tracks[i].snap      = (int32_t (*)[SNAP_N])calloc(seqLen + 1u, sizeof(int32_t) * SNAP_N);
            if (!tracks[i].firstTick || !tracks[i].snap) {
                sseq_reset_and_cleanup();
                return SRDC_ERR_NOMEM;
            }
            for (uint32_t k = 0; k <= seqLen; k++) tracks[i].firstTick[k] = -1;
        }
        track_init(&tracks[i]);
        ch[i].nextInTrack = -1;
        ch[i].logIdx = -1;
    }
    track_start(&tracks[0], pc);

    long maxFrames = (long)(max_sec * 191.9555) + 1;
    float *mixbuf = NULL;
    long mixCap = 0;

    long tickCap = 65536;
    long *tickFrame = (long *)calloc((size_t)tickCap, sizeof(long));
    if (!tickFrame) {
        sseq_reset_and_cleanup();
        return SRDC_ERR_NOMEM;
    }

    long loopS = -1, loopL = -1, fS = -1, fE = -1, fE2 = -1, stopFrame = -1, D = 0;
    int converged = 1;
    int ended = 0, loopKnown = 0, lcmCapped = 0, firstPassDiffers = 0;
    long silentRun = 0;
    int anyAudio = 0;
    size_t peakMem = (size_t)tickCap * sizeof(long);

    for (frameNo = 0; frameNo < maxFrames; frameNo++) {
        if (nnsAcc >= 1919555) { nnsAcc -= 1919555; if (nns.status) nns_player_main(); }
        nnsAcc += 600000;
        update_hw();
        long t0 = tickNo;
        seq_main();
        if (tickNo > tickCap) {
            long nc = tickCap;
            while (nc < tickNo) nc *= 2;
            long *nt = (long *)realloc(tickFrame, (size_t)nc * sizeof(long));
            if (!nt) { free(mixbuf); free(tickFrame); sseq_reset_and_cleanup(); return SRDC_ERR_NOMEM; }
            memset(nt + tickCap, 0, (size_t)(nc - tickCap) * sizeof(long));
            tickFrame = nt;
            tickCap = nc;
        }
        for (long k = t0; k < tickNo; k++) tickFrame[k] = frameNo;
        exchannel_main();

        long s0 = sample_at_frame(frameNo), s1 = sample_at_frame(frameNo + 1);
        int anyHw = 0;
        for (int i = 0; i < 16; i++) {
            if (hw[i].active == 1) { anyHw = 1; break; }
        }
        if (anyHw) {
            anyAudio = 1;
            if (s1 > mixCap) {
                long nc = mixCap ? mixCap + 2097152L : 1048576L;
                while (nc < s1 + 1024L) nc += 2097152L;
                float *nb = (float *)realloc(mixbuf, (size_t)nc * 2u * sizeof(float));
                if (!nb) { free(mixbuf); free(tickFrame); sseq_reset_and_cleanup(); return SRDC_ERR_NOMEM; }
                memset(nb + (size_t)mixCap * 2u, 0, (size_t)(nc - mixCap) * 2u * sizeof(float));
                mixbuf = nb;
                mixCap = nc;
                size_t curMem = (size_t)mixCap * 2u * sizeof(float) + (size_t)tickCap * sizeof(long);
                if (curMem > peakMem) peakMem = curMem;
            }
            mix(mixbuf + 2 * s0, (int)(s1 - s0));
        }

        /* Loop detection (exact copy of sseqrender.c lines 937-966) */
        if (!loopKnown && playerActive) {
            int all = 1, any = 0; long S = 0, L = 1;
            for (int i = 0; i < 16; i++) {
                Track *t = &tracks[i];
                if (!t->alloc) continue;
                if (t->active && !t->looped) { all = 0; break; }
                if (t->looped) {
                    long p = t->loopEndTick - t->loopStartTick;
                    if (p <= 0) continue;
                    any = 1; if (t->loopStartTick > S) S = t->loopStartTick;
                    long g = gcdl(L, p);
                    if (L / g * p > 200000) { lcmCapped = 1; if (p > L) L = p; }
                    else L = L / g * p;
                }
            }
            if (all && any) {
                loopKnown = 1; loopS = S; loopL = L;
                for (int i = 0; i < 16; i++)
                    if (tracks[i].alloc && tracks[i].looped && tracks[i].stateDiffers)
                        firstPassDiffers = 1;
                if (firstPassDiffers) loopS = S + L;
            }
        }
        if (loopKnown && fS < 0 && tickNo > loopS + 2 * loopL) {
            fS = tickFrame[loopS]; fE = tickFrame[loopS + loopL]; fE2 = tickFrame[loopS + 2 * loopL];
            stopFrame = fE2 + 2 * 192 + 1;
        }
        if (stopFrame >= 0 && frameNo >= stopFrame) { frameNo++; break; }
        if (!playerActive) {
            int any = 0;
            for (int i = 0; i < 16; i++) if (ch[i].active || hw[i].active) any = 1;
            if (!any) { if (++silentRun > 2) { ended = 1; frameNo++; break; } }
        }
    }
    (void)ended; (void)lcmCapped;

    long totalFrames = frameNo;
    if (!anyAudio || !mixbuf) {
        free(mixbuf);
        free(tickFrame);
        sseq_reset_and_cleanup();
        out->peak_mem_bytes = peakMem;
        return SRDC_OK;
    }

    if (loopKnown && fS < 0 && loopS + loopL < tickNo) {
        fS = tickFrame[loopS]; fE = tickFrame[loopS + loopL]; fE2 = -1;
    }
    if (fS >= 0) D = loop_convergence(loopS, loopL, fS, fE, fE2, &converged);
    (void)converged;

    long nSamp = sample_at_frame(totalFrames);
    long lsSamp = -1, leSamp = -1;
    if (fS >= 0) {
        lsSamp = sample_at_frame(fS + D + 1);
        leSamp = sample_at_frame(fE + D + 1);
    }

    long outLen = (leSamp >= 0) ? leSamp : nSamp;
    /* Ensure mixbuf covers outLen (in case trailing frames had no active hw channels) */
    if (outLen > mixCap) {
        float *nb = (float *)realloc(mixbuf, (size_t)outLen * 2u * sizeof(float));
        if (!nb) { free(mixbuf); free(tickFrame); sseq_reset_and_cleanup(); return SRDC_ERR_NOMEM; }
        memset(nb + (size_t)mixCap * 2u, 0, (size_t)(outLen - mixCap) * 2u * sizeof(float));
        mixbuf = nb;
        mixCap = outLen;
    }

    if (lsSamp >= 0) {
        long xf = 2048, ramp;
        if (xf > lsSamp) xf = lsSamp;
        ramp = xf > LOOP_TAIL_EXACT ? xf - LOOP_TAIL_EXACT : xf;
        for (long k = 0; k < xf; k++) {
            float w = k >= ramp ? 1.0f : (float)(k + 1) / (float)(ramp + 1);
            for (int c = 0; c < 2; c++) {
                long a = 2 * (leSamp - xf + k) + c;
                long b = 2 * (lsSamp - xf + k) + c;
                mixbuf[a] = mixbuf[a] * (1.0f - w) + mixbuf[b] * w;
            }
        }
    }

    free(tickFrame);
    tickFrame = NULL;

    /* Convert float stereo -> int16_t stereo IN-PLACE to avoid allocating a second large buffer */
    double peak = 0.0;
    const double gain = pow(2.0, -(double)gain_tl / 16.0);
    int16_t *pcm = (int16_t *)mixbuf;
    for (long k = 0; k < outLen * 2; k++) {
        double v = (double)mixbuf[k] * (127.0 / 128.0) * 32768.0 * gain;
        double av = fabs(v);
        if (av > peak) peak = av;
        if (v > 32767.0) v = 32767.0;
        else if (v < -32768.0) v = -32768.0;
        int16_t sv = (int16_t)lrint(v);
        pcm[k] = sv;
    }

    if (lsSamp < 0) {
        while (outLen > 1 && pcm[2 * outLen - 1] == 0 && pcm[2 * outLen - 2] == 0) outLen--;
    }

    if (peak == 0.0 || outLen <= 0) {
        free(mixbuf);
        sseq_reset_and_cleanup();
        out->peak_mem_bytes = peakMem;
        return SRDC_OK;
    }

    /* Shrink allocation down to exact int16_t stereo size */
    int16_t *shrunk = (int16_t *)realloc(pcm, (size_t)outLen * 2u * sizeof(int16_t));
    if (shrunk) pcm = shrunk;

    out->pcm            = pcm;
    out->samples        = (uint32_t)outLen;
    out->loop           = (lsSamp >= 0) ? 1 : 0;
    out->loop_start     = (lsSamp >= 0) ? (int32_t)lsSamp : -1;
    out->loop_end       = (leSamp >= 0) ? (int32_t)leSamp : -1;
    out->peak           = peak;
    out->peak_mem_bytes = peakMem;

    sseq_reset_and_cleanup();
    return SRDC_OK;
}

int srdc_sseq_decode_swav(const uint8_t *swav, uint32_t avail, SrdcWaveOut *out) {
    if (!swav || avail < 12u || !out) return SRDC_ERR_ARG;
    memset(out, 0, sizeof(*out));
    Wave w;
    memset(&w, 0, sizeof(w));
    if (!decode_swav(swav, avail, &w)) {
        free(w.pcm);
        return SRDC_ERR_FORMAT;
    }
    out->pcm        = w.pcm;
    out->samples    = (uint32_t)w.len;
    out->loop_start = (uint32_t)w.loopStart;
    out->loop       = w.loop;
    out->timer      = (uint16_t)w.timer;
    out->rate       = (uint16_t)w.rate;
    out->fmt        = w.fmt;
    return SRDC_OK;
}

int srdc_sseq_decode_strm(const uint8_t *f, uint32_t sz, SrdcStrmOut *out) {
    if (!f || sz < 0x44u || memcmp(f, "STRM", 4) != 0 || memcmp(f + 0x10, "HEAD", 4) != 0 || !out)
        return SRDC_ERR_FORMAT;
    memset(out, 0, sizeof(*out));
    const uint8_t *h = f + 0x10;
    int type = h[8], loop = h[9], chans = h[10], rate = rd16(h + 12);
    uint32_t loopStart = rd32(h + 16), nsamp = rd32(h + 20), dataOff = rd32(h + 24), nblocks = rd32(h + 28);
    uint32_t blen = rd32(h + 32), bsamp = rd32(h + 36), lastLen = rd32(h + 40), lastSamp = rd32(h + 44);
    if (chans < 1 || chans > 2) return SRDC_ERR_FORMAT;

    size_t alloc_frames = (size_t)nblocks * bsamp + 16u;
    int16_t *pcm = (int16_t *)calloc(alloc_frames * (size_t)chans, sizeof(int16_t));
    if (!pcm) return SRDC_ERR_NOMEM;

    const uint8_t *p = f + dataOff;
    uint32_t pos = 0;
    for (uint32_t b = 0; b < nblocks; b++) {
        uint32_t L  = (b == nblocks - 1u) ? lastLen  : blen;
        uint32_t ns = (b == nblocks - 1u) ? lastSamp : bsamp;
        for (int c = 0; c < chans; c++) {
            if (p + L > f + sz) { free(pcm); return SRDC_ERR_FORMAT; }
            int16_t *o = pcm + (size_t)pos * (size_t)chans + c;
            if (type == 2) {
                ima_decode_block(p, L, o, ns, chans);
            } else if (type == 1) {
                for (uint32_t k = 0; k < ns && 2u * k + 1u < L; k++)
                    o[k * (uint32_t)chans] = (int16_t)rd16(p + 2u * k);
            } else {
                for (uint32_t k = 0; k < ns && k < L; k++)
                    o[k * (uint32_t)chans] = (int16_t)((int8_t)p[k] * 256);
            }
            p += L;
        }
        pos += ns;
    }
    if (pos > nsamp) pos = nsamp;

    out->pcm        = pcm;
    out->samples    = pos;
    out->channels   = chans;
    out->rate       = rate;
    out->loop       = loop ? 1 : 0;
    out->loop_start = loopStart;
    out->type       = type;
    return SRDC_OK;
}

typedef struct {
    int16_t *pcm;
    long     stride;
    long     n;
    long     ls;
    long     le;
    uint8_t *codes;
    char     rep[256];
} AicaChJob;

#ifdef _WIN32
static DWORD WINAPI aica_ch_thread(LPVOID arg) {
    AicaChJob *j = (AicaChJob *)arg;
    adpcm_encode_channel(j->pcm, j->stride, j->n, j->ls, j->le, j->codes, j->rep, sizeof(j->rep));
    return 0;
}
#else
static void *aica_ch_thread(void *arg) {
    AicaChJob *j = (AicaChJob *)arg;
    adpcm_encode_channel(j->pcm, j->stride, j->n, j->ls, j->le, j->codes, j->rep, sizeof(j->rep));
    return NULL;
}
#endif

int srdc_sseq_aica_encode_stereo(int16_t *pcm, uint32_t nsamp,
                                 int32_t loop_start, int32_t loop_end,
                                 int pad_even_sample,
                                 uint8_t **out_data, uint32_t *out_bytes) {
    if (!pcm || !nsamp || !out_data || !out_bytes) return SRDC_ERR_ARG;
    uint32_t nenc = (pad_even_sample && (nsamp & 1u)) ? (nsamp + 1u) : nsamp;
    int16_t *work = pcm;
    int16_t *padded = NULL;
    if (nenc > nsamp) {
        padded = (int16_t *)calloc((size_t)nenc * 2u, sizeof(int16_t));
        if (!padded) return SRDC_ERR_NOMEM;
        memcpy(padded, pcm, (size_t)nsamp * 2u * sizeof(int16_t));
        work = padded;
    }
    uint8_t *c0 = (uint8_t *)calloc((size_t)nenc + 1u, 1u);
    uint8_t *c1 = (uint8_t *)calloc((size_t)nenc + 1u, 1u);
    uint8_t *out = (uint8_t *)malloc(nenc);
    if (!c0 || !c1 || !out) {
        free(padded); free(c0); free(c1); free(out);
        return SRDC_ERR_NOMEM;
    }

    AicaChJob j0 = { work + 0, 2, (long)nenc, (long)loop_start, (long)loop_end, c0, {0} };
    AicaChJob j1 = { work + 1, 2, (long)nenc, (long)loop_start, (long)loop_end, c1, {0} };
    if (loop_start >= 0 && nenc >= 8192u) {
        /* Run L and R loop-seam searches concurrently (adpcm_encode_channel is 100% pure/reentrant) */
#ifdef _WIN32
        HANDLE th = CreateThread(NULL, 0, aica_ch_thread, &j1, 0, NULL);
        adpcm_encode_channel(j0.pcm, j0.stride, j0.n, j0.ls, j0.le, j0.codes, j0.rep, sizeof(j0.rep));
        if (th) {
            WaitForSingleObject(th, INFINITE);
            CloseHandle(th);
        } else {
            adpcm_encode_channel(j1.pcm, j1.stride, j1.n, j1.ls, j1.le, j1.codes, j1.rep, sizeof(j1.rep));
        }
#else
        pthread_t th;
        int ok = (pthread_create(&th, NULL, aica_ch_thread, &j1) == 0);
        adpcm_encode_channel(j0.pcm, j0.stride, j0.n, j0.ls, j0.le, j0.codes, j0.rep, sizeof(j0.rep));
        if (ok) pthread_join(th, NULL);
        else adpcm_encode_channel(j1.pcm, j1.stride, j1.n, j1.ls, j1.le, j1.codes, j1.rep, sizeof(j1.rep));
#endif
    } else {
        adpcm_encode_channel(j0.pcm, j0.stride, j0.n, j0.ls, j0.le, j0.codes, j0.rep, sizeof(j0.rep));
        adpcm_encode_channel(j1.pcm, j1.stride, j1.n, j1.ls, j1.le, j1.codes, j1.rep, sizeof(j1.rep));
    }

    for (uint32_t i = 0; i < nenc; i++)
        out[i] = (uint8_t)((c0[i] << 4) | (c1[i] & 0x0Fu));
    free(padded);
    free(c0);
    free(c1);
    *out_data = out;
    *out_bytes = nenc;
    return SRDC_OK;
}

int srdc_sseq_aica_encode_mono(const int16_t *pcm, uint32_t nsamp,
                               uint8_t **out_data, uint32_t *out_bytes) {
    if (!pcm || !out_data || !out_bytes) return SRDC_ERR_ARG;
    uint32_t n_even = (nsamp + 1u) & ~1u;
    uint32_t bytes = n_even / 2u;
    uint8_t *out   = (uint8_t *)calloc(bytes ? bytes : 1u, 1u);
    if (!out) return SRDC_ERR_NOMEM;

    /* Exact KOS utils/wav2adpcm quantiser (signed 32-bit numerator wrap when |diff| >= 32768
     * clamps unsigned code > 7 to 7), computed UB-free via uint32_t -> int32_t cast. */
    AdpcmState s = {0, 127};
    for (uint32_t i = 0; i < n_even; i++) {
        int x = (i < nsamp) ? (int)pcm[i] : 0;
        int d = (x & ~7) - s.hist;
        uint32_t ad = (uint32_t)(d < 0 ? -d : d);
        int32_t num = (int32_t)(ad << 16);
        int32_t den = (int32_t)((uint32_t)s.step << 14);
        int32_t q = num / den;
        uint32_t c = ((uint32_t)q > 7u) ? 7u : (uint32_t)q;
        int code = (int)c | (d < 0 ? 8 : 0);
        adpcm_apply(&s, code);
        if (i & 1u) out[i >> 1] |= (uint8_t)((code & 0x0F) << 4);
        else        out[i >> 1]  = (uint8_t)(code & 0x0F);
    }
    *out_data = out;
    *out_bytes = bytes;
    return SRDC_OK;
}

int srdc_write_aica_wav(const char *path, const uint8_t *data, uint32_t bytes,
                        int chans, uint32_t rate, int fmt) {
    uint8_t h[44];
    uint32_t v;
    uint16_t s;
    memcpy(h + 0, "RIFF", 4);
    v = 36u + bytes; memcpy(h + 4, &v, 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    v = 16u; memcpy(h + 16, &v, 4);
    s = (uint16_t)fmt; memcpy(h + 20, &s, 2);
    s = (uint16_t)chans; memcpy(h + 22, &s, 2);
    v = rate; memcpy(h + 24, &v, 4);
    v = rate * (uint32_t)chans / 2u; memcpy(h + 28, &v, 4);
    s = 1u; memcpy(h + 32, &s, 2);
    s = 4u; memcpy(h + 34, &s, 2);
    memcpy(h + 36, "data", 4);
    memcpy(h + 40, &bytes, 4);

    FILE *f = fopen(path, "wb");
    if (!f) return SRDC_ERR_IO;
    if (fwrite(h, 1, 44, f) != 44u || (bytes > 0 && fwrite(data, 1, bytes, f) != bytes)) {
        fclose(f);
        return SRDC_ERR_IO;
    }
    fclose(f);
    return SRDC_OK;
}
