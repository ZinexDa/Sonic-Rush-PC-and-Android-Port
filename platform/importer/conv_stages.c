/* Stage converter (exact pure-C port of tools/dreamcast/stages/stage2dc.py).
 * Generates all 26 stages: <out_dir>/stages/<sid>/{level.bin, blocktex.bin, bg.bin}. */
#include "ds_prim.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint8_t     stage, zone, act;
    const char *sid;
} StageSlot;

static const StageSlot k_slots[26] = {
    { 0, 0, 0, "z11"}, { 1, 0, 1, "z12"}, { 2, 0, 2, "z13"},
    { 3, 1, 0, "z21"}, { 4, 1, 1, "z22"}, { 5, 1, 2, "z23"},
    { 6, 2, 0, "z31"}, { 7, 2, 1, "z32"}, { 8, 2, 2, "z33"},
    { 9, 3, 0, "z41"}, {10, 3, 1, "z42"}, {11, 3, 2, "z43"},
    {12, 4, 0, "z51"}, {13, 4, 1, "z52"}, {14, 4, 2, "z53"},
    {15, 5, 0, "z61"}, {16, 5, 1, "z62"}, {17, 5, 2, "z63"},
    {18, 6, 0, "z71"}, {19, 6, 1, "z72"}, {20, 6, 2, "z73"},
    {21, 7, 0, "z81"}, {22, 7, 1, "z82"}, {23, 7, 2, "zf3"},
    {24, 8, 0, "z91"}, {25, 8, 1, "z92"},
};

static int convert_one_stage(const SrdcNdsRom *rom, const char *stages_out, const StageSlot *sl) {
    char map_path[64], eve_path[64], sdir[1024], fpath[1024];
    DsNarc mn = {0}, en = {0};
    uint8_t *m[9] = {0};     /* 0:at 1:bk 2:ca 3:ch 4:df 5:di 6:pl 7:a 8:b */
    uint32_t msz[9] = {0};
    uint8_t *dc = NULL, *ev = NULL, *rg = NULL;
    uint32_t dc_sz = 0, ev_sz = 0, rg_sz = 0;
    uint8_t *blockimg = NULL;
    DsBuf secs[16];
    DsBuf lv = {0}, bt = {0}, bgb = {0};
    uint32_t i, w, h, nb, cols, rows, nreg;
    uint32_t n_objs = 0, n_rings = 0, n_decor = 0;
    int has_bg, err = SRDC_OK;

    memset(secs, 0, sizeof(secs));
    snprintf(map_path, sizeof(map_path), "narc/%s_map.narc", sl->sid);
    snprintf(eve_path, sizeof(eve_path), "narc/%s_eve.narc", sl->sid);

    if ((err = ds_narc_open_rom(rom, map_path, 0, &mn)) != SRDC_OK) goto cleanup;
    if (mn.count != 9) { err = SRDC_ERR_FORMAT; goto cleanup; }
    for (i = 0; i < 9; i++) {
        err = ds_decompress(mn.buf + mn.entries[i].offset, mn.entries[i].size, &m[i], &msz[i]);
        if (err != SRDC_OK) goto cleanup;
    }

    if ((err = ds_narc_open_rom(rom, eve_path, 0, &en)) != SRDC_OK) goto cleanup;
    if (en.count < 3) { err = SRDC_ERR_FORMAT; goto cleanup; }
    if ((err = ds_decompress(en.buf + en.entries[0].offset, en.entries[0].size, &dc, &dc_sz)) != SRDC_OK) goto cleanup;
    if ((err = ds_decompress(en.buf + en.entries[1].offset, en.entries[1].size, &ev, &ev_sz)) != SRDC_OK) goto cleanup;
    if ((err = ds_decompress(en.buf + en.entries[2].offset, en.entries[2].size, &rg, &rg_sz)) != SRDC_OK) goto cleanup;

    w  = ds_rd16(m[7]);
    h  = ds_rd16(m[7] + 2);
    nb = msz[1] / 128u;
    cols = ds_rd16(ev);
    rows = ds_rd16(ev + 2);
    nreg = cols * rows;

    ds_path_join(sdir, sizeof(sdir), stages_out, sl->sid);
    if ((err = ds_mkdir_p(sdir)) != SRDC_OK) goto cleanup;

    /* Sec 0: 256 ARGB1555 palette entries */
    for (i = 0; i < 256; i++) {
        uint16_t c = (i * 2 + 2 <= msz[6]) ? ds_rd16(m[6] + i * 2) : 0;
        ds_buf_u16(&secs[0], ds_bgr555_to_argb1555(c, i != 0));
    }

    /* Sec 1: 256x256 twiddled char page (1024 8x8 chars) */
    {
        uint8_t *lin = (uint8_t *)calloc(256u * 256u, 1);
        uint8_t *tw  = (uint8_t *)malloc(256u * 256u);
        uint32_t c, py, px;
        if (!lin || !tw) { free(lin); free(tw); err = SRDC_ERR_NOMEM; goto cleanup; }
        for (c = 0; c < 1024u && (c + 1u) * 64u <= msz[3]; c++) {
            uint32_t bx = (c & 31u) * 8u;
            uint32_t by = (c >> 5) * 8u;
            const uint8_t *src = m[3] + c * 64u;
            for (py = 0; py < 8u; py++)
                for (px = 0; px < 8u; px++)
                    lin[(by + py) * 256u + (bx + px)] = src[py * 8u + px];
        }
        ds_twiddle_8(lin, 256, 256, tw);
        ds_buf_append(&secs[1], tw, 256u * 256u);
        free(lin);
        free(tw);
    }

    /* Sec 2: block words (bk) */
    ds_buf_append(&secs[2], m[1], msz[1]);
    /* Sec 3, 4: layer A & layer B maps */
    ds_buf_append(&secs[3], m[7] + 4, w * h * 2u);
    ds_buf_append(&secs[4], m[8] + 4, w * h * 2u);

    /* Sec 5, 6: collision height & width nibbles (signed, -8 -> +8) */
    for (i = 0; i < msz[4]; i++) {
        int8_t sb = (int8_t)m[4][i];
        int8_t hn = (int8_t)(sb >> 4);
        int8_t wn = (int8_t)(m[4][i] & 0x0Fu);
        if (wn & 8) wn = (int8_t)(wn - 16);
        if (hn == -8) hn = 8;
        if (wn == -8) wn = 8;
        ds_buf_u8(&secs[5], (uint8_t)hn);
        ds_buf_u8(&secs[6], (uint8_t)wn);
    }

    /* Sec 7, 8: collision angles (di) & attrs (at), 1024 bytes each */
    ds_buf_append(&secs[7], m[5], msz[5] < 1024u ? msz[5] : 1024u);
    ds_buf_append(&secs[8], m[0], msz[0] < 1024u ? msz[0] : 1024u);

    /* Sec 9: camera split map (ca[4:]) */
    if (msz[2] > 4)
        ds_buf_append(&secs[9], m[2] + 4, msz[2] - 4);

    /* Sec 10 & 11: objects & object region table */
    {
        uint32_t r, acc = 0;
        ds_buf_u32(&secs[11], 0);
        for (r = 0; r < nreg; r++) {
            uint32_t off = ds_rd32(ev + 4u + r * 4u);
            uint16_t cnt = ds_rd16(ev + off);
            uint16_t k;
            for (k = 0; k < cnt; k++) {
                const uint8_t *e = ev + off + 2u + k * 12u;
                uint8_t x = e[0], y = e[1];
                if (x == 0xFFu) continue;
                ds_buf_u16(&secs[10], (uint16_t)((r % cols) * 256u + x));
                ds_buf_u16(&secs[10], (uint16_t)((r / cols) * 256u + y));
                ds_buf_u16(&secs[10], ds_rd16(e + 2));  /* type */
                ds_buf_u16(&secs[10], ds_rd16(e + 4));  /* flags */
                ds_buf_u8(&secs[10], e[6]);             /* p0 (s8) */
                ds_buf_u8(&secs[10], e[7]);             /* p1 (s8) */
                ds_buf_u8(&secs[10], e[8]);             /* p2 (u8) */
                ds_buf_u8(&secs[10], e[9]);             /* p3 (u8) */
                acc++;
                n_objs++;
            }
            ds_buf_u32(&secs[11], acc);
        }
    }

    /* Sec 12 & 13: rings & ring region table */
    {
        uint32_t r, acc = 0;
        ds_buf_u32(&secs[13], 0);
        for (r = 0; r < nreg; r++) {
            uint32_t off = ds_rd32(rg + 4u + r * 4u);
            uint16_t cnt = ds_rd16(rg + off);
            uint16_t k;
            for (k = 0; k < cnt; k++) {
                const uint8_t *e = rg + off + 2u + k * 2u;
                if (e[0] == 0xFFu) continue;
                ds_buf_u16(&secs[12], (uint16_t)((r % cols) * 256u + e[0]));
                ds_buf_u16(&secs[12], (uint16_t)((r / cols) * 256u + e[1]));
                acc++;
                n_rings++;
            }
            ds_buf_u32(&secs[13], acc);
        }
    }

    /* Sec 14 & 15: decorations & decor region table */
    {
        uint32_t r, acc = 0;
        ds_buf_u32(&secs[15], 0);
        for (r = 0; r < nreg; r++) {
            uint32_t off = ds_rd32(dc + 4u + r * 4u);
            uint16_t cnt = ds_rd16(dc + off);
            uint16_t k;
            for (k = 0; k < cnt; k++) {
                const uint8_t *e = dc + off + 2u + k * 4u;
                if (e[0] == 0xFFu) continue;
                ds_buf_u16(&secs[14], (uint16_t)((r % cols) * 256u + e[0]));
                ds_buf_u16(&secs[14], (uint16_t)((r / cols) * 256u + e[1]));
                ds_buf_u16(&secs[14], ds_rd16(e + 2));
                ds_buf_u16(&secs[14], 0);
                acc++;
                n_decor++;
            }
            ds_buf_u32(&secs[15], acc);
        }
    }

    /* Assemble RLVL level.bin */
    has_bg = (en.count > 3);
    {
        uint32_t hsize = 36u + 16u * 8u; /* 164 bytes */
        uint32_t tbl[16][2];
        uint8_t flags = (uint8_t)((sl->act == 2 ? 1u : 0u) | (has_bg ? 2u : 0u));
        ds_buf_zeros(&lv, hsize);
        ds_buf_align(&lv, 32);
        for (i = 0; i < 16; i++) {
            ds_buf_align(&lv, 32);
            tbl[i][0] = lv.len;
            tbl[i][1] = secs[i].len;
            ds_buf_append(&lv, secs[i].data, secs[i].len);
        }
        ds_buf_align(&lv, 32);

        ds_wr32(lv.data + 0,  0x4C564C52u); /* "RLVL" */
        ds_wr16(lv.data + 4,  1u);
        ds_wr16(lv.data + 6,  (uint16_t)hsize);
        lv.data[8]  = sl->stage;
        lv.data[9]  = sl->zone;
        lv.data[10] = sl->act;
        lv.data[11] = flags;
        ds_wr16(lv.data + 12, (uint16_t)w);
        ds_wr16(lv.data + 14, (uint16_t)h);
        ds_wr16(lv.data + 16, (uint16_t)nb);
        ds_wr16(lv.data + 18, 1024u);
        ds_wr16(lv.data + 20, (uint16_t)cols);
        ds_wr16(lv.data + 22, (uint16_t)rows);
        ds_wr32(lv.data + 24, n_objs);
        ds_wr32(lv.data + 28, n_rings);
        ds_wr32(lv.data + 32, n_decor);
        for (i = 0; i < 16; i++) {
            ds_wr32(lv.data + 36u + i * 8u, tbl[i][0]);
            ds_wr32(lv.data + 40u + i * 8u, tbl[i][1]);
        }

        ds_path_join(fpath, sizeof(fpath), sdir, "level.bin");
        if ((err = ds_write_file(fpath, lv.data, lv.len)) != SRDC_OK) goto cleanup;
    }

    /* Build block images (nb x 64 x 64) & write RBTX blocktex.bin */
    blockimg = (uint8_t *)calloc((size_t)(nb ? nb : 1) * 64u * 64u, 1);
    if (!blockimg) { err = SRDC_ERR_NOMEM; goto cleanup; }
    {
        uint32_t b, ty, tx, py, px;
        for (b = 0; b < nb; b++) {
            uint8_t *bdst = blockimg + (size_t)b * 4096u;
            const uint8_t *bsrc = m[1] + b * 128u;
            for (ty = 0; ty < 8u; ty++) {
                for (tx = 0; tx < 8u; tx++) {
                    uint16_t word = ds_rd16(bsrc + (ty * 8u + tx) * 2u);
                    uint32_t cid   = word & 0x3FFu;
                    uint32_t hflip = (word >> 10) & 1u;
                    uint32_t vflip = (word >> 11) & 1u;
                    const uint8_t *csrc = ((cid + 1u) * 64u <= msz[3]) ? (m[3] + cid * 64u) : NULL;
                    if (!csrc) continue;
                    for (py = 0; py < 8u; py++) {
                        uint32_t sy = vflip ? (7u - py) : py;
                        uint8_t *drow = bdst + (ty * 8u + py) * 64u + tx * 8u;
                        for (px = 0; px < 8u; px++) {
                            uint32_t sx = hflip ? (7u - px) : px;
                            drow[px] = csrc[sy * 8u + sx];
                        }
                    }
                }
            }
        }
    }
    {
        uint32_t pages = (nb + 63u) / 64u;
        uint32_t p, s, y;
        uint8_t *pg = (uint8_t *)malloc(512u * 512u);
        uint8_t *tw = (uint8_t *)malloc(512u * 512u);
        if (!pg || !tw) { free(pg); free(tw); err = SRDC_ERR_NOMEM; goto cleanup; }

        ds_buf_u32(&bt, 0x58544252u); /* "RBTX" */
        ds_buf_u16(&bt, 1);
        ds_buf_u16(&bt, 1);
        ds_buf_u16(&bt, 512);
        ds_buf_u16(&bt, 8);
        ds_buf_u16(&bt, (uint16_t)pages);
        ds_buf_u16(&bt, (uint16_t)nb);
        ds_buf_u32(&bt, 32);
        ds_buf_zeros(&bt, 12);

        for (p = 0; p < pages; p++) {
            memset(pg, 0, 512u * 512u);
            for (s = 0; s < 64u; s++) {
                uint32_t b = p * 64u + s;
                uint32_t ox = (s & 7u) * 64u;
                uint32_t oy = (s >> 3) * 64u;
                if (b >= nb) break;
                for (y = 0; y < 64u; y++)
                    memcpy(pg + (oy + y) * 512u + ox, blockimg + (size_t)b * 4096u + y * 64u, 64u);
            }
            ds_twiddle_8(pg, 512, 512, tw);
            ds_buf_append(&bt, tw, 512u * 512u);
        }
        free(pg);
        free(tw);
        ds_path_join(fpath, sizeof(fpath), sdir, "blocktex.bin");
        if ((err = ds_write_file(fpath, bt.data, bt.len)) != SRDC_OK) goto cleanup;
    }

    /* Optional RBGD bg.bin */
    if (has_bg) {
        DsBbg bg = {0};
        uint32_t tw, th, npals = 1u + (en.count > 4u ? en.count - 4u : 0u);
        uint32_t pal_off = 64u, tex_off;
        DsBuf palbin = {0};
        uint8_t *tex = NULL, *twtex = NULL;
        uint32_t pi, y;

        err = ds_bbg_decode(en.buf + en.entries[3].offset, en.entries[3].size, &bg);
        if (err != SRDC_OK) goto cleanup;

        /* Primary + extra palettes */
        for (pi = 0; pi < npals; pi++) {
            uint8_t *ep = NULL;
            uint32_t ep_len = 0;
            const uint8_t *psrc;
            uint32_t plen, ci;
            if (pi == 0) {
                psrc = bg.pal;
                plen = bg.pal_len;
            } else {
                err = ds_bbg_palette(en.buf + en.entries[3u + pi].offset, en.entries[3u + pi].size, &ep, &ep_len);
                if (err != SRDC_OK) { ds_bbg_free(&bg); ds_buf_free(&palbin); goto cleanup; }
                psrc = ep;
                plen = ep_len;
            }
            for (ci = 0; ci < 256u; ci++) {
                uint16_t c = (ci * 2u + 2u <= plen) ? ds_rd16(psrc + ci * 2u) : 0;
                int opaque = (bg.bpp == 4u) ? ((ci == 0u) || ((ci & 15u) != 0u)) : (ci != 0u);
                ds_buf_u16(&palbin, ds_bgr555_to_argb1555(c, opaque));
            }
            free(ep);
        }

        tw = ds_next_pow2(bg.w);
        th = ds_next_pow2(bg.h);
        tex   = (uint8_t *)calloc((size_t)tw * th, 1);
        twtex = (uint8_t *)malloc((size_t)tw * th);
        if (!tex || !twtex) {
            free(tex); free(twtex); ds_buf_free(&palbin); ds_bbg_free(&bg);
            err = SRDC_ERR_NOMEM;
            goto cleanup;
        }
        for (y = 0; y < bg.h; y++)
            memcpy(tex + (size_t)y * tw, bg.img + (size_t)y * bg.w, bg.w);
        ds_twiddle_8(tex, tw, th, twtex);

        tex_off = (pal_off + palbin.len + 31u) & ~31u;
        ds_buf_u32(&bgb, 0x44474252u); /* "RBGD" */
        ds_buf_u16(&bgb, 1);
        ds_buf_u16(&bgb, (uint16_t)bg.type);
        ds_buf_u16(&bgb, (uint16_t)bg.w);
        ds_buf_u16(&bgb, (uint16_t)bg.h);
        ds_buf_u16(&bgb, (uint16_t)tw);
        ds_buf_u16(&bgb, (uint16_t)th);
        ds_buf_u16(&bgb, (uint16_t)npals);
        ds_buf_u16(&bgb, 0);
        ds_buf_u32(&bgb, pal_off);
        ds_buf_u32(&bgb, tex_off);
        ds_buf_zeros(&bgb, 8);
        ds_buf_zeros(&bgb, pal_off - bgb.len);
        ds_buf_append(&bgb, palbin.data, palbin.len);
        ds_buf_zeros(&bgb, tex_off - bgb.len);
        ds_buf_append(&bgb, twtex, tw * th);

        free(tex);
        free(twtex);
        ds_buf_free(&palbin);
        ds_bbg_free(&bg);

        ds_path_join(fpath, sizeof(fpath), sdir, "bg.bin");
        err = ds_write_file(fpath, bgb.data, bgb.len);
    }

cleanup:
    for (i = 0; i < 9; i++) free(m[i]);
    for (i = 0; i < 16; i++) ds_buf_free(&secs[i]);
    free(dc); free(ev); free(rg);
    free(blockimg);
    ds_buf_free(&lv);
    ds_buf_free(&bt);
    ds_buf_free(&bgb);
    ds_narc_free(&mn);
    ds_narc_free(&en);
    return err;
}

int srdc_convert_stages(const SrdcNdsRom *rom, const char *out_dir,
                        SrdcProgressFn cb, void *userdata) {
    char stages_dir[1024];
    uint32_t i;
    int err;

    if (!rom || !out_dir) return SRDC_ERR_ARG;
    snprintf(stages_dir, sizeof(stages_dir), "%s/stages", out_dir);
    if ((err = ds_mkdir_p(stages_dir)) != SRDC_OK) return err;

    for (i = 0; i < 26; i++) {
        err = convert_one_stage(rom, stages_dir, &k_slots[i]);
        if (err != SRDC_OK) return err;
        if (cb && cb("stages", i + 1u, 26u, k_slots[i].sid, userdata) != 0)
            return SRDC_ERR_CANCELLED;
    }
    return SRDC_OK;
}
