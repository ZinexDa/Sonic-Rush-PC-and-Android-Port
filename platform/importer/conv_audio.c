/* Pure-C11 Sonic Rush audio converter.
 * Direct port of:
 *   - tools/dreamcast/audio/sdatlib.py  (SDAT parser + ARM7/ARM9 driver table locator)
 *   - tools/dreamcast/audio/sfxbank.py  (SRSB v2 sound banks: sys, z*, sys_a05..07)
 *   - dreamcast/game/cutscene/tools/csbank.py (sys_a02..04, sys_a08..15)
 *   - dreamcast/game/special/tools/spdata.py  (ss.srb)
 *   - tools/dreamcast/audio/sdat2dc.py  (SSEQ render + STRM decode + AICA ADPCM)
 *   - tools/dreamcast/audio/musictab.py (music/st/ wav, lyr, sNN.wav, streams.txt, sys.txt)
 * Uses dreamcast/tools/dreamcast/audio/sseqrender.c directly via sseqrender_lib.c. */
#include "audio_conv.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define SRB_VERSION   2u
#define BGM_TABLE_VA  0x02074850u
#define LYR_BLOCK     32768u
#define LYR_HDR_SIZE  2048u

static inline void wr32_at(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static inline void wr16_at(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

/* ============================================================================
 * 1. Structural NitroSDK driver table extraction (arm7.bin + arm9.bin)
 * ============================================================================ */
typedef struct {
    uint8_t  sseq_tables[1304];  /* dbsq(256) + vol(724) + att(19) + sine(33) + ord(16) + nns_db(256) */
    uint8_t  srb_tables[2840];   /* dbsq(256) + nns_db(256) + vol(724) + att(19) + sine(33) + ord(16) + pitch(1536) */
    int16_t  nns_db[128];
} DriverTables;

static int extract_driver_tables(const uint8_t *a7, uint32_t a7len,
                                 const uint8_t *a9, uint32_t a9len,
                                 DriverTables *out) {
    memset(out, 0, sizeof(*out));

    /* 1. LFO sine table (33 bytes in arm7.bin) */
    uint8_t sine[33];
    for (int i = 0; i < 33; i++)
        sine[i] = (uint8_t)lrint(127.0 * sin(M_PI / 2.0 * (double)i / 32.0));
    int sine_pos = -1;
    for (uint32_t o = 0; o + 33u <= a7len; o++) {
        if (memcmp(a7 + o, sine, 33) == 0) { sine_pos = (int)o; break; }
    }
    if (sine_pos < 0) return SRDC_ERR_FORMAT;

    /* 2. Decibel-square table (128 x s16 in arm7.bin) */
    int16_t approx_sq[128];
    approx_sq[0] = -723;
    for (int i = 1; i < 128; i++) {
        long v = lrint(400.0 * log10((double)i / 127.0));
        if (v < -723) v = -723;
        approx_sq[i] = (int16_t)v;
    }
    int dbsq_pos = -1;
    for (uint32_t o = 0; o + 256u <= a7len; o += 2u) {
        if (ds_rds16(a7 + o) != -723 || ds_rds16(a7 + o + 6) != approx_sq[3]) continue;
        if (ds_rds16(a7 + o + 254) != 0) continue;
        int err = 0;
        for (int i = 0; i < 128; i++) err += abs((int)ds_rds16(a7 + o + 2 * i) - (int)approx_sq[i]);
        if (err < 8) { dbsq_pos = (int)o; break; }
    }
    if (dbsq_pos < 0) return SRDC_ERR_FORMAT;

    /* 3. Channel order (16 B) + attack table (19 B) in arm7.bin */
    int att_pos = -1;
    for (uint32_t o = 16; o + 19u <= a7len; o++) {
        if (a7[o] != 0) continue;
        int inc = 1;
        for (int i = 0; i < 18; i++) {
            if (a7[o + (uint32_t)i] >= a7[o + (uint32_t)i + 1u]) { inc = 0; break; }
        }
        if (!inc) continue;
        uint32_t mask = 0;
        for (int i = 0; i < 16; i++) {
            uint8_t v = a7[o - 16u + (uint32_t)i];
            if (v < 16u) mask |= (1u << v);
        }
        if (mask == 0xFFFFu) { att_pos = (int)o; break; }
    }
    if (att_pos < 0) return SRDC_ERR_FORMAT;

    /* 4. Channel volume table (724 B in arm9.bin) */
    uint8_t vol_approx[724];
    for (int i = 0; i < 724; i++) {
        int db = i - 723;
        int div = (db < -240) ? 16 : (db < -120) ? 4 : (db < -60) ? 2 : 1;
        long v = lrint(pow(10.0, (double)db / 200.0) * 128.0 * (double)div);
        if (v > 127) v = 127;
        vol_approx[i] = (uint8_t)v;
    }
    int vol_pos = -1;
    for (uint32_t o = 0; o + 724u <= a9len; o++) {
        if (a9[o + 723u] != 127u || a9[o] != vol_approx[0]) continue;
        int diff = 0;
        for (int i = 0; i < 724; i++) if (a9[o + (uint32_t)i] != vol_approx[i]) diff++;
        if (diff <= 8) { vol_pos = (int)o; break; }
    }
    if (vol_pos < 0) return SRDC_ERR_FORMAT;

    /* 5. ARM9 SNDi_DecibelTable (128 x s16 in arm9.bin) */
    int16_t approx_db[128];
    approx_db[0] = -723;
    for (int i = 1; i < 128; i++)
        approx_db[i] = (int16_t)lrint(200.0 * log10((double)i / 127.0));
    int nns_pos = -1;
    for (uint32_t o = 0; o + 256u <= a9len; o += 2u) {
        if (ds_rds16(a9 + o) != -723 || ds_rds16(a9 + o + 2) != approx_db[1]) continue;
        if (ds_rds16(a9 + o + 254) != 0) continue;
        int err = 0;
        for (int i = 0; i < 128; i++) err += abs((int)ds_rds16(a9 + o + 2 * i) - (int)approx_db[i]);
        if (err < 16) { nns_pos = (int)o; break; }
    }
    if (nns_pos < 0) return SRDC_ERR_FORMAT;

    const uint8_t *p_dbsq = a7 + dbsq_pos;
    const uint8_t *p_vol  = a9 + vol_pos;
    const uint8_t *p_att  = a7 + att_pos;
    const uint8_t *p_sine = a7 + sine_pos;
    const uint8_t *p_ord  = a7 + att_pos - 16;
    const uint8_t *p_nns  = a9 + nns_pos;

    /* Pack sseqrender layout (1304 B) */
    memcpy(out->sseq_tables + 0,    p_dbsq, 256);
    memcpy(out->sseq_tables + 256,  p_vol,  724);
    memcpy(out->sseq_tables + 980,  p_att,  19);
    memcpy(out->sseq_tables + 999,  p_sine, 33);
    memcpy(out->sseq_tables + 1032, p_ord,  16);
    memcpy(out->sseq_tables + 1048, p_nns,  256);

    /* Pack .srb layout (2840 B) */
    memcpy(out->srb_tables + 0,    p_dbsq, 256);
    memcpy(out->srb_tables + 256,  p_nns,  256);
    memcpy(out->srb_tables + 512,  p_vol,  724);
    memcpy(out->srb_tables + 1236, p_att,  19);
    memcpy(out->srb_tables + 1255, p_sine, 33);
    memcpy(out->srb_tables + 1288, p_ord,  16);
    for (int i = 0; i < 768; i++) {
        uint16_t pv = (uint16_t)lrint(65536.0 * (pow(2.0, (double)i / 768.0) - 1.0));
        wr16_at(out->srb_tables + 1304 + 2 * i, pv);
    }

    for (int i = 0; i < 128; i++) out->nns_db[i] = ds_rds16(p_nns + 2 * i);
    return SRDC_OK;
}

/* ============================================================================
 * 2. Pure-C SDAT parser (port of sdatlib.py)
 * ============================================================================ */
typedef struct {
    int      valid;
    uint16_t file;
    uint16_t bank;
    uint8_t  vol, cpr, ppr, player;
    char     name[64];
} SdatSeq;

typedef struct {
    int      valid;
    uint16_t file;
} SdatSeqArc;

typedef struct {
    int      valid;
    uint16_t file;
    uint16_t wavearc[4];
} SdatBank;

typedef struct {
    int      valid;
    uint16_t file;
} SdatWaveArc;

typedef struct {
    int      valid;
    uint8_t  max_seq;
    uint16_t mask;
    uint32_t heap;
} SdatPlayer;

typedef struct {
    int      valid;
    uint16_t file;
    uint8_t  vol, pri, player;
    char     name[64];
} SdatStrm;

typedef struct {
    uint32_t off;
    uint32_t size;
} SdatFat;

typedef struct {
    uint8_t     *data;
    uint32_t     len;
    SdatFat     *fat;
    uint32_t     nfat;
    SdatSeq     *seqs;     uint32_t nseqs;
    SdatSeqArc  *seqarcs;  uint32_t nseqarcs;
    SdatBank    *banks;    uint32_t nbanks;
    SdatWaveArc *wavearcs; uint32_t nwavearcs;
    SdatPlayer  *players;  uint32_t nplayers;
    SdatStrm    *strms;    uint32_t nstrms;
} Sdat;

static void sdat_free(Sdat *sd) {
    free(sd->data);
    free(sd->fat);
    free(sd->seqs);
    free(sd->seqarcs);
    free(sd->banks);
    free(sd->wavearcs);
    free(sd->players);
    free(sd->strms);
    memset(sd, 0, sizeof(*sd));
}

static void sdat_read_str(const uint8_t *d, uint32_t len, uint32_t off, char *out, size_t cap) {
    size_t i = 0;
    while (off + i < len && i + 1u < cap && d[off + i] != 0) {
        out[i] = (char)d[off + i];
        i++;
    }
    out[i] = '\0';
}

static int sdat_parse(uint8_t *owned_buf, uint32_t len, Sdat *sd) {
    memset(sd, 0, sizeof(*sd));
    if (!owned_buf || len < 0x30u || memcmp(owned_buf, "SDAT", 4) != 0) {
        free(owned_buf);
        return SRDC_ERR_FORMAT;
    }
    sd->data = owned_buf;
    sd->len  = len;

    uint32_t symb_off  = ds_rd32(owned_buf + 0x10);
    uint32_t symb_size = ds_rd32(owned_buf + 0x14);
    uint32_t info_off  = ds_rd32(owned_buf + 0x18);
    uint32_t fat_off   = ds_rd32(owned_buf + 0x20);

    if (fat_off + 12u > len || info_off + 40u > len) { sdat_free(sd); return SRDC_ERR_FORMAT; }

    /* FAT */
    sd->nfat = ds_rd32(owned_buf + fat_off + 8);
    if (fat_off + 12u + 16u * sd->nfat > len) { sdat_free(sd); return SRDC_ERR_FORMAT; }
    sd->fat = (SdatFat *)calloc(sd->nfat ? sd->nfat : 1u, sizeof(SdatFat));
    if (!sd->fat) { sdat_free(sd); return SRDC_ERR_NOMEM; }
    for (uint32_t i = 0; i < sd->nfat; i++) {
        sd->fat[i].off  = ds_rd32(owned_buf + fat_off + 12u + 16u * i);
        sd->fat[i].size = ds_rd32(owned_buf + fat_off + 16u + 16u * i);
    }

    uint32_t recs[8];
    for (int k = 0; k < 8; k++) recs[k] = ds_rd32(owned_buf + info_off + 8u + 4u * (uint32_t)k);

    /* 0: seq */
    {
        uint32_t o = info_off + recs[0];
        sd->nseqs = ds_rd32(owned_buf + o);
        sd->seqs = (SdatSeq *)calloc(sd->nseqs ? sd->nseqs : 1u, sizeof(SdatSeq));
        if (!sd->seqs) { sdat_free(sd); return SRDC_ERR_NOMEM; }
        for (uint32_t i = 0; i < sd->nseqs; i++) {
            uint32_t eo = ds_rd32(owned_buf + o + 4u + 4u * i);
            snprintf(sd->seqs[i].name, sizeof(sd->seqs[i].name), "SEQ_%03u", i);
            if (!eo) continue;
            const uint8_t *p = owned_buf + info_off + eo;
            sd->seqs[i].valid  = 1;
            sd->seqs[i].file   = ds_rd16(p + 0);
            sd->seqs[i].bank   = ds_rd16(p + 4);
            sd->seqs[i].vol    = p[6];
            sd->seqs[i].cpr    = p[7];
            sd->seqs[i].ppr    = p[8];
            sd->seqs[i].player = p[9];
        }
    }
    /* 1: seqarc */
    {
        uint32_t o = info_off + recs[1];
        sd->nseqarcs = ds_rd32(owned_buf + o);
        sd->seqarcs = (SdatSeqArc *)calloc(sd->nseqarcs ? sd->nseqarcs : 1u, sizeof(SdatSeqArc));
        if (!sd->seqarcs) { sdat_free(sd); return SRDC_ERR_NOMEM; }
        for (uint32_t i = 0; i < sd->nseqarcs; i++) {
            uint32_t eo = ds_rd32(owned_buf + o + 4u + 4u * i);
            if (!eo) continue;
            sd->seqarcs[i].valid = 1;
            sd->seqarcs[i].file  = ds_rd16(owned_buf + info_off + eo);
        }
    }
    /* 2: bank */
    {
        uint32_t o = info_off + recs[2];
        sd->nbanks = ds_rd32(owned_buf + o);
        sd->banks = (SdatBank *)calloc(sd->nbanks ? sd->nbanks : 1u, sizeof(SdatBank));
        if (!sd->banks) { sdat_free(sd); return SRDC_ERR_NOMEM; }
        for (uint32_t i = 0; i < sd->nbanks; i++) {
            uint32_t eo = ds_rd32(owned_buf + o + 4u + 4u * i);
            if (!eo) continue;
            const uint8_t *p = owned_buf + info_off + eo;
            sd->banks[i].valid = 1;
            sd->banks[i].file  = ds_rd16(p + 0);
            for (int w = 0; w < 4; w++) sd->banks[i].wavearc[w] = ds_rd16(p + 4 + 2 * w);
        }
    }
    /* 3: wavearc */
    {
        uint32_t o = info_off + recs[3];
        sd->nwavearcs = ds_rd32(owned_buf + o);
        sd->wavearcs = (SdatWaveArc *)calloc(sd->nwavearcs ? sd->nwavearcs : 1u, sizeof(SdatWaveArc));
        if (!sd->wavearcs) { sdat_free(sd); return SRDC_ERR_NOMEM; }
        for (uint32_t i = 0; i < sd->nwavearcs; i++) {
            uint32_t eo = ds_rd32(owned_buf + o + 4u + 4u * i);
            if (!eo) continue;
            sd->wavearcs[i].valid = 1;
            sd->wavearcs[i].file  = ds_rd16(owned_buf + info_off + eo);
        }
    }
    /* 4: player */
    {
        uint32_t o = info_off + recs[4];
        sd->nplayers = ds_rd32(owned_buf + o);
        sd->players = (SdatPlayer *)calloc(sd->nplayers ? sd->nplayers : 1u, sizeof(SdatPlayer));
        if (!sd->players) { sdat_free(sd); return SRDC_ERR_NOMEM; }
        for (uint32_t i = 0; i < sd->nplayers; i++) {
            uint32_t eo = ds_rd32(owned_buf + o + 4u + 4u * i);
            if (!eo) continue;
            const uint8_t *p = owned_buf + info_off + eo;
            sd->players[i].valid   = 1;
            sd->players[i].max_seq = p[0];
            sd->players[i].mask    = ds_rd16(p + 2);
            sd->players[i].heap    = ds_rd32(p + 4);
        }
    }
    /* 7: strm */
    {
        uint32_t o = info_off + recs[7];
        sd->nstrms = ds_rd32(owned_buf + o);
        sd->strms = (SdatStrm *)calloc(sd->nstrms ? sd->nstrms : 1u, sizeof(SdatStrm));
        if (!sd->strms) { sdat_free(sd); return SRDC_ERR_NOMEM; }
        for (uint32_t i = 0; i < sd->nstrms; i++) {
            uint32_t eo = ds_rd32(owned_buf + o + 4u + 4u * i);
            snprintf(sd->strms[i].name, sizeof(sd->strms[i].name), "STRM_%03u", i);
            if (!eo) continue;
            const uint8_t *p = owned_buf + info_off + eo;
            sd->strms[i].valid  = 1;
            sd->strms[i].file   = ds_rd16(p + 0);
            sd->strms[i].vol    = p[4];
            sd->strms[i].pri    = p[5];
            sd->strms[i].player = p[6];
        }
    }

    /* SYMB (names for seq & strm) */
    if (symb_off && symb_size && symb_off + 40u <= len) {
        uint32_t so_seq = symb_off + ds_rd32(owned_buf + symb_off + 8u);
        uint32_t cnt = ds_rd32(owned_buf + so_seq);
        for (uint32_t i = 0; i < cnt && i < sd->nseqs; i++) {
            uint32_t no = ds_rd32(owned_buf + so_seq + 4u + 4u * i);
            if (no) sdat_read_str(owned_buf, len, symb_off + no, sd->seqs[i].name, sizeof(sd->seqs[i].name));
        }
        uint32_t so_strm = symb_off + ds_rd32(owned_buf + symb_off + 8u + 7u * 4u);
        cnt = ds_rd32(owned_buf + so_strm);
        for (uint32_t i = 0; i < cnt && i < sd->nstrms; i++) {
            uint32_t no = ds_rd32(owned_buf + so_strm + 4u + 4u * i);
            if (no) sdat_read_str(owned_buf, len, symb_off + no, sd->strms[i].name, sizeof(sd->strms[i].name));
        }
    }
    return SRDC_OK;
}

static const uint8_t *sdat_get_file(const Sdat *sd, uint32_t fid, uint32_t *out_sz) {
    if (fid >= sd->nfat) return NULL;
    if (sd->fat[fid].off + sd->fat[fid].size > sd->len) return NULL;
    if (out_sz) *out_sz = sd->fat[fid].size;
    return sd->data + sd->fat[fid].off;
}

static void sdat_bank_swars(const Sdat *sd, uint32_t bank_idx, int out[4]) {
    for (int i = 0; i < 4; i++) out[i] = -1;
    if (bank_idx >= sd->nbanks || !sd->banks[bank_idx].valid) return;
    for (int i = 0; i < 4; i++) {
        uint16_t w = sd->banks[bank_idx].wavearc[i];
        if (w != 0xFFFFu && w < sd->nwavearcs && sd->wavearcs[w].valid)
            out[i] = (int)sd->wavearcs[w].file;
    }
}

/* ============================================================================
 * 3. SRB sound-effect bank builder (sfxbank.py + csbank.py + spdata.py ss.srb)
 * ============================================================================ */
typedef struct {
    uint32_t fid;
    uint32_t wi;
    uint8_t *adpcm;
    uint32_t adpcm_len;
    uint32_t samples;
    uint32_t loop_start;
    uint16_t timer;
    uint8_t  loop;
    int      ok;
} CachedWave;

typedef struct {
    CachedWave *items;
    uint32_t    n;
    uint32_t    cap;
} WaveCache;

static void wave_cache_free(WaveCache *wc) {
    for (uint32_t i = 0; i < wc->n; i++) free(wc->items[i].adpcm);
    free(wc->items);
    memset(wc, 0, sizeof(*wc));
}

static const CachedWave *wave_cache_get(WaveCache *wc, const Sdat *sd, uint32_t fid, uint32_t wi) {
    for (uint32_t i = 0; i < wc->n; i++) {
        if (wc->items[i].fid == fid && wc->items[i].wi == wi) return &wc->items[i];
    }
    if (wc->n == wc->cap) {
        uint32_t nc = wc->cap ? wc->cap * 2u : 128u;
        CachedWave *ni = (CachedWave *)realloc(wc->items, nc * sizeof(CachedWave));
        if (!ni) return NULL;
        wc->items = ni; wc->cap = nc;
    }
    CachedWave *cw = &wc->items[wc->n++];
    memset(cw, 0, sizeof(*cw));
    cw->fid = fid; cw->wi = wi; cw->timer = 1;

    uint32_t sw_sz = 0;
    const uint8_t *sw = sdat_get_file(sd, fid, &sw_sz);
    if (!sw || sw_sz < 0x3Cu || memcmp(sw, "SWAR", 4) != 0) return cw;
    uint32_t nw = ds_rd32(sw + 0x38);
    if (wi >= nw || 0x3Cu + 4u * (wi + 1u) > sw_sz) return cw;
    uint32_t off = ds_rd32(sw + 0x3Cu + 4u * wi);
    uint32_t end = (wi + 1u < nw) ? ds_rd32(sw + 0x40u + 4u * wi) : sw_sz;
    if (off >= sw_sz || end <= off || end > sw_sz) return cw;

    SrdcWaveOut wo;
    if (srdc_sseq_decode_swav(sw + off, end - off, &wo) != SRDC_OK) return cw;
    uint8_t *adpcm = NULL;
    uint32_t adpcm_len = 0;
    int rc = srdc_sseq_aica_encode_mono(wo.pcm, wo.samples, &adpcm, &adpcm_len);
    free(wo.pcm);
    if (rc != SRDC_OK) return cw;

    cw->adpcm      = adpcm;
    cw->adpcm_len  = adpcm_len;
    cw->samples    = wo.samples;
    cw->loop_start = wo.loop ? wo.loop_start : 0u;
    cw->timer      = wo.timer;
    cw->loop       = wo.loop ? 1u : 0u;
    cw->ok         = 1;
    return cw;
}

typedef struct {
    int  mode; /* 0 = all SSARs, 1 = sys menu subset, 2 = explicit ssar mask */
    uint32_t ssar_mask;
} SrbSelect;

static int srb_want_ssar(const SrbSelect *sel, uint32_t ai) {
    if (sel->mode == 0) return 1;
    if (sel->mode == 1) return (ai == 0 || ai == 1 || ai == 2 || ai == 3 || ai == 0xA || ai == 0x11);
    return (ai < 32u) && ((sel->ssar_mask & (1u << ai)) != 0u);
}

static int srb_want_seq(const SrbSelect *sel, uint32_t ai, uint32_t si) {
    if (sel->mode != 1) return 1;
    if (ai == 2 || ai == 3) return (si <= 8u) || (si >= 10u && si <= 16u);
    if (ai == 0xA) return (si <= 2u);
    return 1;
}

static uint32_t srb_put(DsBuf *out, const void *data, uint32_t len) {
    ds_buf_align(out, 4);
    uint32_t o = out->len;
    if (len) ds_buf_append(out, data, len);
    return o;
}

typedef struct {
    uint32_t data_off, samples, loop_start;
    uint16_t timer;
    uint8_t  fmt, loop;
} SrbWaveRec;

static uint32_t srb_add_wave(DsBuf *blob, SrbWaveRec **wtab, uint32_t *nw, uint32_t *wcap,
                             const uint8_t *data, uint32_t dlen,
                             uint32_t samples, uint32_t loop_start, uint16_t timer,
                             uint8_t fmt, uint8_t loop) {
    ds_buf_align(blob, 32);
    if (*nw == *wcap) {
        uint32_t nc = *wcap ? *wcap * 2u : 64u;
        SrbWaveRec *nt = (SrbWaveRec *)realloc(*wtab, nc * sizeof(SrbWaveRec));
        if (!nt) return 0xFFFFFFFFu;
        *wtab = nt; *wcap = nc;
    }
    uint32_t idx = (*nw)++;
    (*wtab)[idx].data_off   = blob->len;
    (*wtab)[idx].samples    = samples;
    (*wtab)[idx].loop_start = loop_start;
    (*wtab)[idx].timer      = timer;
    (*wtab)[idx].fmt        = fmt;
    (*wtab)[idx].loop       = loop;
    if (dlen) ds_buf_append(blob, data, dlen);
    return idx;
}

static int build_srb_file(const Sdat *sd, const char *sdname, const SrbSelect *sel,
                          const DriverTables *dt, WaveCache *wc, const char *out_path) {
    int rc = SRDC_OK;
    DsBuf players = {0};
    for (uint32_t i = 0; i < sd->nplayers; i++) {
        ds_buf_u8(&players, sd->players[i].valid ? sd->players[i].max_seq : 0);
        ds_buf_u8(&players, 0);
        ds_buf_u16(&players, sd->players[i].valid ? sd->players[i].mask : 0);
        ds_buf_u32(&players, sd->players[i].valid ? sd->players[i].heap : 0);
    }

    /* SSARs + used_banks */
    typedef struct { uint32_t n_seq; uint8_t *recs; uint32_t recs_len; const uint8_t *data; uint32_t data_len; } SsOut;
    SsOut *ssars = (SsOut *)calloc(sd->nseqarcs ? sd->nseqarcs : 1u, sizeof(SsOut));
    uint8_t *used_bank = (uint8_t *)calloc(sd->nbanks ? sd->nbanks : 1u, 1u);
    if (!ssars || !used_bank) { free(ssars); free(used_bank); ds_buf_free(&players); return SRDC_ERR_NOMEM; }

    for (uint32_t ai = 0; ai < sd->nseqarcs; ai++) {
        if (!sd->seqarcs[ai].valid || !srb_want_ssar(sel, ai)) continue;
        uint32_t fsz = 0;
        const uint8_t *f = sdat_get_file(sd, sd->seqarcs[ai].file, &fsz);
        if (!f || fsz < 0x20u || memcmp(f, "SSAR", 4) != 0) continue;
        uint32_t n = ds_rd32(f + 0x1C);
        uint32_t data_off = ds_rd32(f + 0x18);
        if (0x20u + 12u * n > fsz || data_off > fsz) continue;

        uint8_t *recs = (uint8_t *)malloc(n ? 12u * n : 1u);
        if (!recs) { rc = SRDC_ERR_NOMEM; goto cleanup_ss; }
        if (n) memcpy(recs, f + 0x20, 12u * n);

        for (uint32_t si = 0; si < n; si++) {
            uint32_t off = ds_rd32(recs + 12u * si);
            if (off == 0xFFFFFFFFu) continue;
            if (!srb_want_seq(sel, ai, si)) {
                wr32_at(recs + 12u * si, 0xFFFFFFFFu);
                continue;
            }
            uint16_t bank = ds_rd16(recs + 12u * si + 4u);
            if (bank < sd->nbanks) used_bank[bank] = 1;
        }
        ssars[ai].n_seq    = n;
        ssars[ai].recs     = recs;
        ssars[ai].recs_len = 12u * n;
        ssars[ai].data     = f + data_off;
        ssars[ai].data_len = fsz - data_off;
    }

    /* Banks + waves */
    SrbWaveRec *wtab = NULL;
    uint32_t nw = 0, wcap = 0;
    DsBuf blob = {0};

    typedef struct { uint32_t fid; int16_t first; uint16_t count; } SwarMap;
    SwarMap smap[128];
    uint32_t nsmap = 0;

    typedef struct { int active; int16_t base[4]; uint16_t count[4]; const uint8_t *data; uint32_t size; } BkOut;
    BkOut *banks = (BkOut *)calloc(sd->nbanks ? sd->nbanks : 1u, sizeof(BkOut));
    if (!banks) { rc = SRDC_ERR_NOMEM; goto cleanup_all; }

    for (uint32_t bi = 0; bi < sd->nbanks; bi++) {
        if (!sd->banks[bi].valid || !used_bank[bi]) continue;
        int slots[4];
        sdat_bank_swars(sd, bi, slots);
        banks[bi].active = 1;
        for (int s = 0; s < 4; s++) {
            int fid = slots[s];
            if (fid < 0) { banks[bi].base[s] = -1; banks[bi].count[s] = 0; continue; }
            int found = -1;
            for (uint32_t m = 0; m < nsmap; m++) {
                if (smap[m].fid == (uint32_t)fid) { found = (int)m; break; }
            }
            if (found < 0) {
                uint32_t sw_sz = 0;
                const uint8_t *sw = sdat_get_file(sd, (uint32_t)fid, &sw_sz);
                uint32_t nsw = (sw && sw_sz >= 0x3Cu) ? ds_rd32(sw + 0x38) : 0u;
                uint32_t first = nw;
                for (uint32_t wi = 0; wi < nsw; wi++) {
                    const CachedWave *cw = wave_cache_get(wc, sd, (uint32_t)fid, wi);
                    if (!cw || !cw->ok) {
                        srb_add_wave(&blob, &wtab, &nw, &wcap, NULL, 0, 0, 0, 1, 0, 0);
                    } else {
                        srb_add_wave(&blob, &wtab, &nw, &wcap,
                                     cw->adpcm, cw->adpcm_len, cw->samples, cw->loop_start, cw->timer, 0, cw->loop);
                    }
                }
                if (nsmap < 128u) {
                    smap[nsmap].fid = (uint32_t)fid;
                    smap[nsmap].first = (int16_t)first;
                    smap[nsmap].count = (uint16_t)nsw;
                    found = (int)(nsmap++);
                }
            }
            banks[bi].base[s]  = smap[found].first;
            banks[bi].count[s] = smap[found].count;
        }
        banks[bi].data = sdat_get_file(sd, sd->banks[bi].file, &banks[bi].size);
    }

    /* 8 PSG duty waves (PCM16, 8 samples each) */
    uint32_t psg_idx = 0;
    for (int duty = 0; duty < 8; duty++) {
        uint8_t pw[16];
        for (int s = 0; s < 8; s++) {
            int16_t v = (duty != 7 && s >= 7 - duty) ? 32767 : -32767;
            wr16_at(pw + 2 * s, (uint16_t)v);
        }
        uint32_t idx = srb_add_wave(&blob, &wtab, &nw, &wcap, pw, 16, 8, 0, 1, 1, 1);
        if (duty == 0) psg_idx = idx;
    }
    /* DS noise wave (32767 steps, PCM8, rotated last byte first) */
    uint32_t noise_idx = 0;
    {
        uint8_t *nw_buf = (uint8_t *)malloc(32767u);
        if (!nw_buf) { rc = SRDC_ERR_NOMEM; goto cleanup_all; }
        uint32_t lfsr = 0x7FFFu;
        for (uint32_t i = 0; i < 32767u; i++) {
            uint32_t carry = lfsr & 1u;
            lfsr >>= 1;
            if (carry) { lfsr ^= 0x6000u; nw_buf[i] = 0x81u; }
            else nw_buf[i] = 0x7Fu;
        }
        uint8_t last = nw_buf[32766u];
        memmove(nw_buf + 1, nw_buf, 32766u);
        nw_buf[0] = last;
        noise_idx = srb_add_wave(&blob, &wtab, &nw, &wcap, nw_buf, 32767u, 32767u, 0, 1, 2, 1);
        free(nw_buf);
    }
    ds_buf_align(&blob, 32);

    /* Serialize SRSB v2 */
    {
        DsBuf out = {0};
        ds_buf_zeros(&out, 0x48u);

        uint32_t off_players  = srb_put(&out, players.data, players.len);
        uint32_t ssar_tab_off = srb_put(&out, NULL, 0);
        ds_buf_zeros(&out, 16u * sd->nseqarcs);
        for (uint32_t k = 0; k < sd->nseqarcs; k++) {
            uint32_t ro = srb_put(&out, ssars[k].recs, ssars[k].recs_len);
            uint32_t dd = srb_put(&out, ssars[k].data, ssars[k].data_len);
            uint8_t *e = out.data + ssar_tab_off + 16u * k;
            wr32_at(e + 0,  ssars[k].n_seq);
            wr32_at(e + 4,  ro);
            wr32_at(e + 8,  dd);
            wr32_at(e + 12, ssars[k].data_len);
        }

        uint32_t bank_tab_off = srb_put(&out, NULL, 0);
        ds_buf_zeros(&out, 24u * sd->nbanks);
        for (uint32_t k = 0; k < sd->nbanks; k++) {
            uint8_t *e = out.data + bank_tab_off + 24u * k;
            if (!banks[k].active) {
                wr32_at(e + 0, 0); wr32_at(e + 4, 0);
                for (int s = 0; s < 4; s++) {
                    wr16_at(e + 8 + 2 * s, (uint16_t)(int16_t)-1);
                    wr16_at(e + 16 + 2 * s, 0);
                }
            } else {
                uint32_t bo = srb_put(&out, banks[k].data, banks[k].size);
                e = out.data + bank_tab_off + 24u * k; /* re-fetch after realloc */
                wr32_at(e + 0, bo);
                wr32_at(e + 4, banks[k].size);
                for (int s = 0; s < 4; s++) {
                    wr16_at(e + 8 + 2 * s, (uint16_t)banks[k].base[s]);
                    wr16_at(e + 16 + 2 * s, banks[k].count[s]);
                }
            }
        }

        DsBuf wbuf = {0};
        for (uint32_t i = 0; i < nw; i++) {
            ds_buf_u32(&wbuf, wtab[i].data_off);
            ds_buf_u32(&wbuf, wtab[i].samples);
            ds_buf_u32(&wbuf, wtab[i].loop_start);
            ds_buf_u16(&wbuf, wtab[i].timer);
            ds_buf_u8(&wbuf, wtab[i].fmt);
            ds_buf_u8(&wbuf, wtab[i].loop);
        }
        uint32_t off_waves  = srb_put(&out, wbuf.data, wbuf.len);
        ds_buf_free(&wbuf);
        uint32_t off_tables = srb_put(&out, dt->srb_tables, sizeof(dt->srb_tables));

        ds_buf_align(&out, 32);
        uint32_t off_wavedata = out.len;
        if (blob.len) ds_buf_append(&out, blob.data, blob.len);

        uint8_t *h = out.data;
        memcpy(h + 0, "SRSB", 4);
        wr32_at(h + 4, SRB_VERSION);
        {
            size_t nl = strlen(sdname);
            if (nl > 8u) nl = 8u;
            memcpy(h + 8, sdname, nl);
        }
        wr32_at(h + 0x10, sd->nplayers);
        wr32_at(h + 0x14, off_players);
        wr32_at(h + 0x18, sd->nseqarcs);
        wr32_at(h + 0x1C, ssar_tab_off);
        wr32_at(h + 0x20, sd->nbanks);
        wr32_at(h + 0x24, bank_tab_off);
        wr32_at(h + 0x28, nw);
        wr32_at(h + 0x2C, off_waves);
        wr32_at(h + 0x30, psg_idx);
        wr32_at(h + 0x34, noise_idx);
        wr32_at(h + 0x38, off_tables);
        wr32_at(h + 0x3C, off_wavedata);
        wr32_at(h + 0x40, blob.len);
        wr32_at(h + 0x44, SRDC_MIX_GAIN_TL);

        rc = ds_write_file(out_path, out.data, out.len);
        ds_buf_free(&out);
    }

cleanup_all:
    free(banks);
    free(wtab);
    ds_buf_free(&blob);
cleanup_ss:
    for (uint32_t i = 0; i < sd->nseqarcs; i++) free(ssars[i].recs);
    free(ssars);
    free(used_bank);
    ds_buf_free(&players);
    return rc;
}

/* ============================================================================
 * 4. Music + STRM + .lyr + streams.txt + sys.txt (sdat2dc.py + musictab.py)
 * ============================================================================ */
typedef struct {
    char sdat_name[32];
    char nitro_path[128];
} SdatEntry;

static int cmp_sdat_entry(const void *a, const void *b) {
    return strcmp(((const SdatEntry *)a)->sdat_name, ((const SdatEntry *)b)->sdat_name);
}

static const char *const kStageSdat[9][3] = {
    {"z1s", "z1s", "z1es"}, {"z2s", "z2s", "z2es"}, {"z3s", "z3s", "z3es"},
    {"z4s", "z4s", "z4es"}, {"z5s", "z5s", "z5es"}, {"z6s", "z6s", "z6es"},
    {"z7s", "z7s", "z7es"}, {"z1s", "z3s", "zfes"}, {"z4s", "z5s", NULL}
};

static void stage_sdat_name(int z, int act, int ch, char out[16]) {
    const char *base = kStageSdat[z][act];
    if (!base) { out[0] = '\0'; return; }
    size_t l = strlen(base);
    memcpy(out, base, l);
    out[l - 1u] = (ch == 0) ? 's' : 'b';
    out[l] = '\0';
}

typedef struct {
    uint8_t  sha1[20];
    char     canon_sdat[32];
    uint32_t canon_seq;
} SeenPcm;

typedef struct {
    char     sdat[32];
    uint32_t seq;
    uint32_t sseq_file;
    uint8_t  player;
    int      silent;
    int      loop;
    int32_t  loop_start;
    int32_t  loop_end;
    char     file[64];
    int      layer;
    int      ram;
    char     name[64];
} StreamRow;

typedef struct {
    char     sdat[32];
    uint32_t s0, s1;
} LayerPair;

static void pcm_sha1(const int16_t *pcm, uint32_t samples, int chans, uint32_t rate, uint8_t digest[20]) {
    SrdcSha1 sh;
    uint8_t tail[5];
    tail[0] = (uint8_t)chans;
    wr32_at(tail + 1, rate);
    srdc_sha1_init(&sh);
    srdc_sha1_update(&sh, pcm, (size_t)samples * (size_t)chans * 2u);
    srdc_sha1_update(&sh, tail, 5);
    srdc_sha1_final(&sh, digest);
}

static int write_lyr_file(const char *path, uint32_t rate,
                          const uint8_t *d0, const uint8_t *d1,
                          uint32_t le, uint32_t ls) {
    uint32_t nblk = (le + LYR_BLOCK - 1u) / LYR_BLOCK;
    uint8_t hdr[LYR_HDR_SIZE];
    memset(hdr, 0, sizeof(hdr));
    memcpy(hdr + 0, "SRLY", 4);
    wr32_at(hdr + 4,  1u);
    wr32_at(hdr + 8,  2u);
    wr32_at(hdr + 12, rate);
    wr32_at(hdr + 16, le);
    wr32_at(hdr + 20, ls);
    wr32_at(hdr + 24, le);
    wr32_at(hdr + 28, LYR_BLOCK);
    wr32_at(hdr + 32, LYR_HDR_SIZE);
    wr32_at(hdr + 36, nblk);

    FILE *f = fopen(path, "wb");
    if (!f) return SRDC_ERR_IO;
    if (fwrite(hdr, 1, sizeof(hdr), f) != sizeof(hdr)) { fclose(f); return SRDC_ERR_IO; }

    uint8_t *pad = (uint8_t *)calloc(LYR_BLOCK, 1u);
    if (!pad) { fclose(f); return SRDC_ERR_NOMEM; }

    for (uint32_t k = 0; k < nblk; k++) {
        uint32_t off = k * LYR_BLOCK;
        uint32_t rem = (off < le) ? (le - off) : 0u;
        uint32_t cnt = (rem > LYR_BLOCK) ? LYR_BLOCK : rem;
        const uint8_t *layers[2] = { d0, d1 };
        for (int li = 0; li < 2; li++) {
            if (cnt > 0 && fwrite(layers[li] + off, 1, cnt, f) != cnt) {
                free(pad); fclose(f); return SRDC_ERR_IO;
            }
            if (cnt < LYR_BLOCK && fwrite(pad, 1, LYR_BLOCK - cnt, f) != (LYR_BLOCK - cnt)) {
                free(pad); fclose(f); return SRDC_ERR_IO;
            }
        }
    }
    free(pad);
    fclose(f);
    return SRDC_OK;
}

static int convert_strms(const Sdat *sys_sd, const DriverTables *dt, const char *music_dir) {
    for (uint32_t i = 0; i < sys_sd->nstrms; i++) {
        if (!sys_sd->strms[i].valid) continue;
        uint32_t fsz = 0;
        const uint8_t *f = sdat_get_file(sys_sd, sys_sd->strms[i].file, &fsz);
        if (!f) return SRDC_ERR_FORMAT;

        SrdcStrmOut st;
        int rc = srdc_sseq_decode_strm(f, fsz, &st);
        if (rc != SRDC_OK) return rc;

        int vol = sys_sd->strms[i].vol;
        if (vol > 127) vol = 127;
        double factor = pow(10.0, (double)dt->nns_db[vol] / 200.0) * pow(2.0, -(double)SRDC_MIX_GAIN_TL / 16.0);
        size_t total = (size_t)st.samples * (size_t)st.channels;
        for (size_t k = 0; k < total; k++) {
            long v = lrint((double)st.pcm[k] * factor);
            if (v < -32768) v = -32768;
            if (v > 32767) v = 32767;
            st.pcm[k] = (int16_t)v;
        }

        uint8_t *adpcm = NULL;
        uint32_t adpcm_len = 0;
        if (st.channels == 2) {
            rc = srdc_sseq_aica_encode_stereo(st.pcm, st.samples, -1, -1, 1, &adpcm, &adpcm_len);
        } else {
            rc = srdc_sseq_aica_encode_mono(st.pcm, st.samples, &adpcm, &adpcm_len);
        }
        free(st.pcm);
        if (rc != SRDC_OK) return rc;

        char fn[96], fpath[1024];
        snprintf(fn, sizeof(fn), "%s.wav", sys_sd->strms[i].name);
        ds_path_join(fpath, sizeof(fpath), music_dir, fn);
        rc = srdc_write_aica_wav(fpath, adpcm, adpcm_len, st.channels, (uint32_t)st.rate,
                                 (st.channels == 2) ? 0x20 : 0x14);
        free(adpcm);
        if (rc != SRDC_OK) return rc;
    }
    return SRDC_OK;
}

static int copy_file_bytes(const char *src, const char *dst) {
    uint8_t *b = NULL;
    uint32_t sz = 0;
    int rc = ds_read_file(src, &b, &sz);
    if (rc != SRDC_OK) return rc;
    rc = ds_write_file(dst, b, sz);
    free(b);
    return rc;
}

/* ============================================================================
 * Public entry point: srdc_convert_audio
 * ============================================================================ */
int srdc_convert_audio(const SrdcNdsRom *rom, const char *out_dir,
                       SrdcProgressFn cb, void *userdata) {
    if (!rom || !out_dir) return SRDC_ERR_ARG;

    char sound_dir[1024], music_dir[1024], st_dir[1024];
    ds_path_join(sound_dir, sizeof(sound_dir), out_dir, "sound");
    ds_path_join(music_dir, sizeof(music_dir), out_dir, "music");
    ds_path_join(st_dir,    sizeof(st_dir),    music_dir, "st");
    int rc = ds_mkdir_p(sound_dir);
    if (rc == SRDC_OK) rc = ds_mkdir_p(st_dir);
    if (rc != SRDC_OK) return rc;

    /* Load arm7 & arm9 and extract NitroSDK driver tables */
    uint8_t *a7 = NULL, *a9 = NULL;
    uint32_t a7len = 0, a9len = 0;
    rc = srdc_nds_read_arm7(rom, &a7, &a7len);
    if (rc != SRDC_OK) return rc;
    rc = srdc_nds_read_arm9(rom, &a9, &a9len);
    if (rc != SRDC_OK) { srdc_free(a7); return rc; }

    DriverTables dt;
    rc = extract_driver_tables(a7, a7len, a9, a9len, &dt);
    srdc_free(a7);
    if (rc != SRDC_OK) { srdc_free(a9); return rc; }
    srdc_sseq_set_tables(dt.sseq_tables);

    /* Read stage BGM table (data_02074850, 9 x 3 x 2 u16) */
    uint16_t bgmtab[9][3][2];
    const uint8_t *bt = ds_vmem_ptr(a9, a9len, 0x02000000u, BGM_TABLE_VA, 108u);
    if (!bt) { srdc_free(a9); return SRDC_ERR_FORMAT; }
    for (int z = 0; z < 9; z++)
        for (int a = 0; a < 3; a++) {
            bgmtab[z][a][0] = ds_rd16(bt + (uint32_t)(z * 6 + a * 2) * 2u);
            bgmtab[z][a][1] = ds_rd16(bt + (uint32_t)(z * 6 + a * 2 + 1) * 2u);
        }
    srdc_free(a9);

    /* Discover all snd/<name>/sound_data.sdat sorted by <name> */
    SdatEntry sdats[64];
    uint32_t nsdats = 0;
    uint32_t nfiles = srdc_nds_file_count(rom);
    for (uint32_t i = 0; i < nfiles; i++) {
        SrdcNdsFileEntry e;
        srdc_nds_get_file_entry(rom, i, &e);
        if (strncmp(e.path, "snd/", 4) != 0) continue;
        const char *slash = strchr(e.path + 4, '/');
        if (!slash || strcmp(slash + 1, "sound_data.sdat") != 0) continue;
        if (nsdats < 64u) {
            size_t nl = (size_t)(slash - (e.path + 4));
            if (nl >= sizeof(sdats[nsdats].sdat_name)) nl = sizeof(sdats[nsdats].sdat_name) - 1u;
            memcpy(sdats[nsdats].sdat_name, e.path + 4, nl);
            sdats[nsdats].sdat_name[nl] = '\0';
            snprintf(sdats[nsdats].nitro_path, sizeof(sdats[nsdats].nitro_path), "%s", e.path);
            nsdats++;
        }
    }
    qsort(sdats, nsdats, sizeof(SdatEntry), cmp_sdat_entry);

    /* Determine candidate layer pairs from bgmtab + STAGE_SDAT (same SDAT, min/max seq) */
    LayerPair cand_pairs[32];
    uint32_t ncand = 0;
    for (int z = 0; z < 9; z++) {
        for (int act = 0; act < 2; act++) {
            for (int ch = 0; ch < 2; ch++) {
                char sdn[16];
                stage_sdat_name(z, act, ch, sdn);
                if (!sdn[0]) continue;
                uint32_t a = bgmtab[z][act][0], b = bgmtab[z][act][1];
                uint32_t s0 = a < b ? a : b, s1 = a < b ? b : a;
                int dup = 0;
                for (uint32_t k = 0; k < ncand; k++) {
                    if (strcmp(cand_pairs[k].sdat, sdn) == 0 &&
                        cand_pairs[k].s0 == s0 && cand_pairs[k].s1 == s1) { dup = 1; break; }
                }
                if (!dup && ncand < 32u) {
                    snprintf(cand_pairs[ncand].sdat, sizeof(cand_pairs[ncand].sdat), "%s", sdn);
                    cand_pairs[ncand].s0 = s0;
                    cand_pairs[ncand].s1 = s1;
                    ncand++;
                }
            }
        }
    }

    SeenPcm *seen = NULL;
    uint32_t nseen = 0, scap = 0;
    StreamRow *rows = NULL;
    uint32_t nrows = 0, rcap = 0;
    DsBuf sys_txt = {0};
    size_t max_peak_mem = 0;
    double t_srb = 0.0, t_strm = 0.0, t_render = 0.0, t_aica = 0.0;

    /* Process each SDAT in sorted order */
    for (uint32_t si = 0; si < nsdats; si++) {
        const char *sdname = sdats[si].sdat_name;
        if (cb && cb("audio", si, nsdats, sdname, userdata) != 0) {
            rc = SRDC_ERR_CANCELLED;
            goto cleanup;
        }

        uint8_t *raw = NULL;
        uint32_t rlen = 0;
        rc = srdc_nds_read_file(rom, sdats[si].nitro_path, &raw, &rlen);
        if (rc != SRDC_OK) goto cleanup;

        Sdat sd;
        rc = sdat_parse(raw, rlen, &sd); /* takes ownership of raw */
        if (rc != SRDC_OK) goto cleanup;

        /* --- A. Build SRB sound bank(s) for this SDAT --- */
        if (strcmp(sdname, "extra_end") != 0) {
            clock_t ts0 = clock();
            WaveCache wc = {0};
            char srb_path[1024], fn[64];
            if (strcmp(sdname, "sys") == 0) {
                /* 1. sys.srb (front-end subset) */
                SrbSelect sel = { 1, 0 };
                ds_path_join(srb_path, sizeof(srb_path), sound_dir, "sys.srb");
                rc = build_srb_file(&sd, "sys", &sel, &dt, &wc, srb_path);
                /* 2. sys_aNN.srb: ClearDemo (5,6,7) + cutscenes/sound-test (2,3,4,8..15) */
                static const int kSysArcs[14] = { 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
                for (int k = 0; k < 14 && rc == SRDC_OK; k++) {
                    SrbSelect asel = { 2, 1u << kSysArcs[k] };
                    snprintf(fn, sizeof(fn), "sys_a%02d.srb", kSysArcs[k]);
                    ds_path_join(srb_path, sizeof(srb_path), sound_dir, fn);
                    rc = build_srb_file(&sd, "sys", &asel, &dt, &wc, srb_path);
                }
                /* 3. ss.srb (special stage: SSARs 9, 14, 16) */
                if (rc == SRDC_OK) {
                    SrbSelect ssel = { 2, (1u << 9) | (1u << 14) | (1u << 16) };
                    ds_path_join(srb_path, sizeof(srb_path), sound_dir, "ss.srb");
                    rc = build_srb_file(&sd, "sys", &ssel, &dt, &wc, srb_path);
                }
            } else {
                SrbSelect sel = { 0, 0 };
                snprintf(fn, sizeof(fn), "%.31s.srb", sdname);
                ds_path_join(srb_path, sizeof(srb_path), sound_dir, fn);
                rc = build_srb_file(&sd, sdname, &sel, &dt, &wc, srb_path);
            }
            wave_cache_free(&wc);
            t_srb += (double)(clock() - ts0) / (double)CLOCKS_PER_SEC;
            if (rc != SRDC_OK) { sdat_free(&sd); goto cleanup; }
        }

        /* --- B. Decode & encode STRMs (Final_Roll.wav, Extra_Roll.wav in sys) --- */
        if (sd.nstrms > 0) {
            clock_t ts0 = clock();
            rc = convert_strms(&sd, &dt, music_dir);
            t_strm += (double)(clock() - ts0) / (double)CLOCKS_PER_SEC;
            if (rc != SRDC_OK) { sdat_free(&sd); goto cleanup; }
        }

        /* --- C. Render SSEQ music tracks for this SDAT --- */
        /* Check if this SDAT has an active layer pair (both seqs valid & same SSEQ file) */
        int active_pair = -1;
        uint32_t lp_s0 = 0, lp_s1 = 0;
        for (uint32_t pi = 0; pi < ncand; pi++) {
            if (strcmp(cand_pairs[pi].sdat, sdname) != 0) continue;
            uint32_t a = cand_pairs[pi].s0, b = cand_pairs[pi].s1;
            if (a < sd.nseqs && b < sd.nseqs && sd.seqs[a].valid && sd.seqs[b].valid &&
                sd.seqs[a].file == sd.seqs[b].file) {
                active_pair = (int)pi;
                lp_s0 = a; lp_s1 = b;
                break;
            }
        }
        /* Keep rendered PCM of s0 until s1 is rendered so we can build the .lyr without re-rendering */
        SrdcRenderOut lp_ren0;
        memset(&lp_ren0, 0, sizeof(lp_ren0));
        int lp_has0 = 0, lp_dup0 = -1;
        uint32_t lp_row0 = 0;

        for (uint32_t sq = 0; sq < sd.nseqs; sq++) {
            const SdatSeq *q = &sd.seqs[sq];
            if (!q->valid) continue;

            int bank_fid = (q->bank < sd.nbanks && sd.banks[q->bank].valid) ? (int)sd.banks[q->bank].file : -1;
            int swar_fids[4];
            sdat_bank_swars(&sd, q->bank, swar_fids);
            int mask = (q->player < sd.nplayers && sd.players[q->player].valid) ? (int)sd.players[q->player].mask : 0;

            SrdcRenderOut ren;
            clock_t tr0 = clock();
            rc = srdc_sseq_render_mem(sd.data, sd.len, (int)q->file, 0,
                                      bank_fid, swar_fids, q->vol, q->ppr, mask,
                                      900.0, SRDC_MIX_GAIN_TL, &ren);
            t_render += (double)(clock() - tr0) / (double)CLOCKS_PER_SEC;
            if (rc != SRDC_OK) { free(lp_ren0.pcm); sdat_free(&sd); goto cleanup; }
            if (ren.peak_mem_bytes > max_peak_mem) max_peak_mem = ren.peak_mem_bytes;

            if (nrows == rcap) {
                uint32_t nc = rcap ? rcap * 2u : 256u;
                StreamRow *nr = (StreamRow *)realloc(rows, nc * sizeof(StreamRow));
                if (!nr) { free(ren.pcm); free(lp_ren0.pcm); sdat_free(&sd); rc = SRDC_ERR_NOMEM; goto cleanup; }
                rows = nr; rcap = nc;
            }
            uint32_t ridx = nrows++;
            StreamRow *row = &rows[ridx];
            memset(row, 0, sizeof(*row));
            snprintf(row->sdat, sizeof(row->sdat), "%.31s", sdname);
            row->seq       = sq;
            row->sseq_file = q->file;
            row->player    = q->player;
            row->ram       = (strcmp(sdname, "sys") != 0 && strcmp(sdname, "extra_end") != 0 &&
                              (sq == 22u || sq == 23u || sq == 24u)) ? 1 : 0;
            snprintf(row->name, sizeof(row->name), "%s", q->name);

            if (!ren.pcm || ren.samples == 0 || ren.peak == 0.0) {
                free(ren.pcm);
                row->silent = 1;
                snprintf(row->file, sizeof(row->file), "-");
                row->ram = 0;
                continue;
            }

            row->loop       = ren.loop;
            row->loop_start = ren.loop ? ren.loop_start : 0;
            row->loop_end   = ren.loop ? ren.loop_end   : 0;

            /* Deduplicate by PCM SHA-1 (identical to sdat2dc.py) */
            uint8_t sha[20];
            pcm_sha1(ren.pcm, ren.samples, 2, (uint32_t)ren.rate, sha);
            int dup_idx = -1;
            for (uint32_t k = 0; k < nseen; k++) {
                if (memcmp(seen[k].sha1, sha, 20) == 0) { dup_idx = (int)k; break; }
            }

            /* Handle active layer pair (z2s/z2b/z7s/z7b) */
            if (active_pair >= 0 && sq == lp_s0) {
                if (dup_idx < 0) {
                    if (nseen == scap) {
                        uint32_t nc = scap ? scap * 2u : 128u;
                        SeenPcm *ns = (SeenPcm *)realloc(seen, nc * sizeof(SeenPcm));
                        if (!ns) { free(ren.pcm); sdat_free(&sd); rc = SRDC_ERR_NOMEM; goto cleanup; }
                        seen = ns; scap = nc;
                    }
                    memcpy(seen[nseen].sha1, sha, 20);
                    snprintf(seen[nseen].canon_sdat, sizeof(seen[nseen].canon_sdat), "%.31s", sdname);
                    seen[nseen].canon_seq = sq;
                    nseen++;
                }
                lp_ren0 = ren;
                lp_has0 = 1;
                lp_dup0 = dup_idx;
                lp_row0 = ridx;
                continue;
            }
            if (active_pair >= 0 && sq == lp_s1 && lp_has0) {
                if (dup_idx < 0) {
                    if (nseen == scap) {
                        uint32_t nc = scap ? scap * 2u : 128u;
                        SeenPcm *ns = (SeenPcm *)realloc(seen, nc * sizeof(SeenPcm));
                        if (!ns) { free(ren.pcm); free(lp_ren0.pcm); sdat_free(&sd); rc = SRDC_ERR_NOMEM; goto cleanup; }
                        seen = ns; scap = nc;
                    }
                    memcpy(seen[nseen].sha1, sha, 20);
                    snprintf(seen[nseen].canon_sdat, sizeof(seen[nseen].canon_sdat), "%.31s", sdname);
                    seen[nseen].canon_seq = sq;
                    nseen++;
                }
                if (lp_ren0.loop && ren.loop &&
                    (lp_ren0.loop_end - lp_ren0.loop_start) == (ren.loop_end - ren.loop_start)) {
                    int32_t per = lp_ren0.loop_end - lp_ren0.loop_start;
                    int32_t ls  = (lp_ren0.loop_start > ren.loop_start) ? lp_ren0.loop_start : ren.loop_start;
                    int32_t le  = ls + per;
                    uint8_t *enc[2] = {NULL, NULL};
                    uint32_t elen[2] = {0, 0};
                    SrdcRenderOut *lrs[2] = { &lp_ren0, &ren };

                    clock_t ta0 = clock();
                    for (int li = 0; li < 2 && rc == SRDC_OK; li++) {
                        int16_t *buf = lrs[li]->pcm;
                        int16_t *ext = NULL;
                        uint32_t cur_le = (uint32_t)lrs[li]->loop_end;
                        if (cur_le < (uint32_t)le) {
                            ext = (int16_t *)malloc((size_t)le * 2u * sizeof(int16_t));
                            if (!ext) { rc = SRDC_ERR_NOMEM; break; }
                            memcpy(ext, buf, (size_t)cur_le * 2u * sizeof(int16_t));
                            uint32_t need = (uint32_t)le - cur_le;
                            memcpy(ext + (size_t)cur_le * 2u,
                                   buf + (size_t)lrs[li]->loop_start * 2u,
                                   (size_t)need * 2u * sizeof(int16_t));
                            buf = ext;
                        }
                        rc = srdc_sseq_aica_encode_stereo(buf, (uint32_t)le, ls, le, 0, &enc[li], &elen[li]);
                        free(ext);
                    }
                    t_aica += (double)(clock() - ta0) / (double)CLOCKS_PER_SEC;
                    free(lp_ren0.pcm); lp_ren0.pcm = NULL; lp_has0 = 0;
                    free(ren.pcm); ren.pcm = NULL;

                    if (rc == SRDC_OK && elen[0] == (uint32_t)le && elen[1] == (uint32_t)le) {
                        char lyr_rel[64], lyr_path[1024];
                        snprintf(lyr_rel, sizeof(lyr_rel), "st/%.24s_%02u_%02u.lyr", sdname, lp_s0 % 1000u, lp_s1 % 1000u);
                        ds_path_join(lyr_path, sizeof(lyr_path), music_dir, lyr_rel);
                        rc = write_lyr_file(lyr_path, (uint32_t)lp_ren0.rate, enc[0], enc[1], (uint32_t)le, (uint32_t)ls);
                        if (rc == SRDC_OK) {
                            snprintf(rows[lp_row0].file, sizeof(rows[lp_row0].file), "%s", lyr_rel);
                            rows[lp_row0].loop_start = ls; rows[lp_row0].loop_end = le; rows[lp_row0].layer = 0; rows[lp_row0].ram = 0;
                            snprintf(rows[ridx].file, sizeof(rows[ridx].file), "%s", lyr_rel);
                            rows[ridx].loop_start = ls; rows[ridx].loop_end = le; rows[ridx].layer = 1; rows[ridx].ram = 0;
                        }
                    }
                    free(enc[0]); free(enc[1]);
                    if (rc != SRDC_OK) { sdat_free(&sd); goto cleanup; }
                    continue;
                }
                /* Fallback if not matching loop length (doesn't happen on Sonic Rush) */
                free(lp_ren0.pcm); lp_ren0.pcm = NULL; lp_has0 = 0;
            }

            if (dup_idx >= 0) {
                free(ren.pcm);
                snprintf(row->file, sizeof(row->file), "st/%s_%02u.wav",
                         seen[dup_idx].canon_sdat, seen[dup_idx].canon_seq);
            } else {
                if (nseen == scap) {
                    uint32_t nc = scap ? scap * 2u : 128u;
                    SeenPcm *ns = (SeenPcm *)realloc(seen, nc * sizeof(SeenPcm));
                    if (!ns) { free(ren.pcm); free(lp_ren0.pcm); sdat_free(&sd); rc = SRDC_ERR_NOMEM; goto cleanup; }
                    seen = ns; scap = nc;
                }
                memcpy(seen[nseen].sha1, sha, 20);
                snprintf(seen[nseen].canon_sdat, sizeof(seen[nseen].canon_sdat), "%.31s", sdname);
                seen[nseen].canon_seq = sq;
                nseen++;

                uint8_t *adpcm = NULL;
                uint32_t adpcm_len = 0;
                clock_t ta0 = clock();
                rc = srdc_sseq_aica_encode_stereo(ren.pcm, ren.samples,
                                                  ren.loop ? ren.loop_start : -1,
                                                  ren.loop ? ren.loop_end   : -1,
                                                  0, &adpcm, &adpcm_len);
                t_aica += (double)(clock() - ta0) / (double)CLOCKS_PER_SEC;
                free(ren.pcm);
                if (rc != SRDC_OK) { free(lp_ren0.pcm); sdat_free(&sd); goto cleanup; }

                snprintf(row->file, sizeof(row->file), "st/%.31s_%02u.wav", sdname, sq % 1000u);
                char wpath[1024];
                ds_path_join(wpath, sizeof(wpath), music_dir, row->file);
                rc = srdc_write_aica_wav(wpath, adpcm, adpcm_len, 2, (uint32_t)ren.rate, 0x20);
                if (rc == SRDC_OK && strcmp(sdname, "extra_end") == 0 && sq == 0u) {
                    char epath[1024];
                    ds_path_join(epath, sizeof(epath), music_dir, "extra_end.wav");
                    rc = srdc_write_aica_wav(epath, adpcm, adpcm_len, 2, (uint32_t)ren.rate, 0x20);
                }
                free(adpcm);
                if (rc != SRDC_OK) { free(lp_ren0.pcm); sdat_free(&sd); goto cleanup; }
            }

            if (strcmp(sdname, "sys") == 0) {
                char src_p[1024], dst_p[1024], sfn[32];
                ds_path_join(src_p, sizeof(src_p), music_dir, row->file);
                snprintf(sfn, sizeof(sfn), "s%02u.wav", sq);
                ds_path_join(dst_p, sizeof(dst_p), music_dir, sfn);
                rc = copy_file_bytes(src_p, dst_p);
                if (rc != SRDC_OK) { sdat_free(&sd); goto cleanup; }
                char sline[64];
                int n = snprintf(sline, sizeof(sline), "%u %d %d\n", sq, row->loop_start, row->loop_end);
                ds_buf_append(&sys_txt, sline, (uint32_t)n);
            }
        }

        /* Safety: if a candidate layer pair only had s0 non-silent (e.g. z1s/z3s/etc.), encode s0 as normal wav */
        if (lp_has0) {
            if (lp_dup0 >= 0) {
                free(lp_ren0.pcm); lp_ren0.pcm = NULL; lp_has0 = 0;
                snprintf(rows[lp_row0].file, sizeof(rows[lp_row0].file), "st/%s_%02u.wav",
                         seen[lp_dup0].canon_sdat, seen[lp_dup0].canon_seq);
            } else {
                uint8_t *adpcm = NULL;
                uint32_t adpcm_len = 0;
                clock_t ta0 = clock();
                rc = srdc_sseq_aica_encode_stereo(lp_ren0.pcm, lp_ren0.samples,
                                                  lp_ren0.loop ? lp_ren0.loop_start : -1,
                                                  lp_ren0.loop ? lp_ren0.loop_end   : -1,
                                                  0, &adpcm, &adpcm_len);
                t_aica += (double)(clock() - ta0) / (double)CLOCKS_PER_SEC;
                free(lp_ren0.pcm); lp_ren0.pcm = NULL; lp_has0 = 0;
                if (rc == SRDC_OK) {
                    snprintf(rows[lp_row0].file, sizeof(rows[lp_row0].file), "st/%.31s_%02u.wav", sdname, lp_s0 % 1000u);
                    char wpath[1024];
                    ds_path_join(wpath, sizeof(wpath), music_dir, rows[lp_row0].file);
                    rc = srdc_write_aica_wav(wpath, adpcm, adpcm_len, 2, (uint32_t)lp_ren0.rate, 0x20);
                    free(adpcm);
                }
            }
            if (rc != SRDC_OK) { sdat_free(&sd); goto cleanup; }
        }

        sdat_free(&sd);
    }

    if (cb) cb("audio", nsdats, nsdats, "streams.txt", userdata);

    /* Write music/streams.txt & music/sys.txt (LF line endings) */
    {
        DsBuf stxt = {0};
        const char *hdr = "# sdat seq file loop_start loop_end layer player ram name  (musictab.py)\n";
        ds_buf_append(&stxt, hdr, (uint32_t)strlen(hdr));
        for (uint32_t i = 0; i < nrows; i++) {
            const StreamRow *r = &rows[i];
            char line[256];
            int n = snprintf(line, sizeof(line), "%s %u %s %d %d %d %u %d %s\n",
                             r->sdat, r->seq, r->file, r->loop_start, r->loop_end,
                             r->layer, (unsigned)r->player, r->ram, r->name);
            ds_buf_append(&stxt, line, (uint32_t)n);
        }
        for (int z = 0; z < 9; z++) {
            for (int a = 0; a < 3; a++) {
                char line[64];
                int n = snprintf(line, sizeof(line), "bgmtab %d %d %u %u\n",
                                 z, a, (unsigned)bgmtab[z][a][0], (unsigned)bgmtab[z][a][1]);
                ds_buf_append(&stxt, line, (uint32_t)n);
            }
        }
        char p1[1024], p2[1024];
        ds_path_join(p1, sizeof(p1), music_dir, "streams.txt");
        ds_path_join(p2, sizeof(p2), music_dir, "sys.txt");
        rc = ds_write_file(p1, stxt.data, stxt.len);
        if (rc == SRDC_OK) rc = ds_write_file(p2, sys_txt.data, sys_txt.len);
        ds_buf_free(&stxt);
    }

    printf("  audio: %u SDATs, %u stream rows, %u unique renders, peak mix buffer %.1f MB\n"
           "  audio breakdown: srb=%.2fs, strm=%.2fs, render=%.2fs, aicaenc=%.2fs\n",
           nsdats, nrows, nseen, (double)max_peak_mem / (1024.0 * 1024.0),
           t_srb, t_strm, t_render, t_aica);

cleanup:
    ds_buf_free(&sys_txt);
    free(rows);
    free(seen);
    return rc;
}
