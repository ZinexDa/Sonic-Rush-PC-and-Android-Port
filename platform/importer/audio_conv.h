/* Internal header for pure-C11 audio importer & sseqrender.c wrapper. */
#ifndef SRDC_AUDIO_CONV_H
#define SRDC_AUDIO_CONV_H

#include "ds_prim.h"

#define SRDC_MIX_GAIN_TL 24

typedef struct {
    int16_t *pcm;       /* stereo interleaved int16_t (samples * 2), owned by caller */
    uint32_t samples;   /* sample frames */
    int      rate;      /* 32728 */
    int      loop;      /* 1 if looping, 0 otherwise */
    int32_t  loop_start;
    int32_t  loop_end;
    double   peak;
    size_t   peak_mem_bytes;
} SrdcRenderOut;

typedef struct {
    int16_t *pcm;       /* mono int16_t, owned by caller */
    uint32_t samples;
    uint32_t loop_start;
    int      loop;
    uint16_t timer;
    uint16_t rate;
    int      fmt;
} SrdcWaveOut;

typedef struct {
    int16_t *pcm;       /* interleaved int16_t (samples * channels), owned by caller */
    uint32_t samples;
    int      channels;
    int      rate;
    int      loop;
    uint32_t loop_start;
    int      type;
} SrdcStrmOut;

/* Load the 1304-byte NitroSDK driver tables (dbsq[256] + vol[724] + att[19] + sine[33] + ord[16] + nns_db[256]) */
void srdc_sseq_set_tables(const uint8_t tables_1304[1304]);

/* Render one SSEQ/SSAR sequence directly from an in-memory SDAT buffer using dreamcast/tools/dreamcast/audio/sseqrender.c. */
int srdc_sseq_render_mem(const uint8_t *sdat_buf, uint32_t sdat_len,
                         int seq_file_id, uint32_t start_off,
                         int bank_file_id, const int swar_file_ids[4],
                         int vol, int ppr, int chan_mask,
                         double max_sec, int gain_tl,
                         SrdcRenderOut *out);

/* Decode one SWAV (PCM8/PCM16/IMA-ADPCM) using sseqrender.c:decode_swav. */
int srdc_sseq_decode_swav(const uint8_t *swav, uint32_t avail, SrdcWaveOut *out);

/* Decode one STRM (PCM8/PCM16/IMA-ADPCM) using sseqrender.c:ima_decode_block. */
int srdc_sseq_decode_strm(const uint8_t *strm, uint32_t strm_len, SrdcStrmOut *out);

/* Thread-safe AICA 4-bit ADPCM encoders (backed by sseqrender.c:adpcm_encode[_channel]). */
int srdc_sseq_aica_encode_stereo(int16_t *pcm, uint32_t nsamp,
                                 int32_t loop_start, int32_t loop_end,
                                 int pad_even_sample,
                                 uint8_t **out_data, uint32_t *out_bytes);

int srdc_sseq_aica_encode_mono(const int16_t *pcm, uint32_t nsamp,
                               uint8_t **out_data, uint32_t *out_bytes);

/* Write a KOS AICA ADPCM WAV (fmt 0x14 mono or 0x20 stereo interleaved). */
int srdc_write_aica_wav(const char *path, const uint8_t *data, uint32_t bytes,
                        int chans, uint32_t rate, int fmt);

#endif /* SRDC_AUDIO_CONV_H */
