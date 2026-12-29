#include "sgunner/video.h"
#include "sgunner/machine.h"
#include "sgunner/m6805.h"
#include "sgunner/m68k_glue.h"
#include "sgunner/sound.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* =====================================================================
 *  C116: Palette / clip / raster IRQ
 * ===================================================================== */

void sg_c116_write(SGMachine *m, uint32_t offset, uint8_t data) {
    SGC116 *c = &m->c116;
    switch (offset & 0x1800) {
        case 0x0000: /* Red */
        case 0x0800: /* Green */
        case 0x1000: /* Blue */ {
            int color = ((offset & 0x6000) >> 2) | (offset & 0x7ff);
            uint8_t *ram;
            if ((offset & 0x1800) == 0x0000) ram = c->ram_r;
            else if ((offset & 0x1800) == 0x0800) ram = c->ram_g;
            else ram = c->ram_b;
            ram[color] = data;
            /* Recompute palette pen */
            uint32_t r = c->ram_r[color];
            uint32_t g = c->ram_g[color];
            uint32_t b = c->ram_b[color];
            /* 8-bit RGB values */
            c->palette[color] = 0xFF000000u | (r << 16) | (g << 8) | b;
            break;
        }
        default: /* registers 0x1800-0x180f */
        {
            int reg = (int)((offset & 0xf) >> 1);
            if (offset & 1)
                c->regs[reg] = (c->regs[reg] & 0xff00) | data;
            else
                c->regs[reg] = (c->regs[reg] & 0x00ff) | ((uint16_t)data << 8);
            break;
        }
    }
}

uint8_t sg_c116_read(SGMachine *m, uint32_t offset) {
    SGC116 *c = &m->c116;
    switch (offset & 0x1800) {
        case 0x0000:
        case 0x0800:
        case 0x1000: {
            int color = ((offset & 0x6000) >> 2) | (offset & 0x7ff);
            const uint8_t *ram;
            if ((offset & 0x1800) == 0x0000) ram = c->ram_r;
            else if ((offset & 0x1800) == 0x0800) ram = c->ram_g;
            else ram = c->ram_b;
            return ram[color];
        }
        default: {
            int reg = (int)((offset & 0xf) >> 1);
            if (offset & 1)
                return (uint8_t)(c->regs[reg] & 0xff);
            else
                return (uint8_t)(c->regs[reg] >> 8);
        }
    }
}

static void sg_c116_apply_clip(SGMachine *m, int *min_x, int *max_x, int *min_y, int *max_y) {
    SGC116 *c = &m->c116;
    *min_x = (int)c->regs[0] - 0x4a;
    *max_x = (int)c->regs[1] - 0x4a - 1;
    *min_y = (int)c->regs[2] - 0x21;
    *max_y = (int)c->regs[3] - 0x21 - 1;
    if (*min_x < 0) *min_x = 0;
    if (*max_x > SG_VISIBLE_W - 1) *max_x = SG_VISIBLE_W - 1;
    if (*min_y < 0) *min_y = 0;
    if (*max_y > SG_VISIBLE_H - 1) *max_y = SG_VISIBLE_H - 1;
}

/* =====================================================================
 *  C123: Tilemaps
 * ===================================================================== */

/* bitswap16: reorder bits of a 16-bit value */
static uint16_t bitswap16(uint16_t v,
                          int b15, int b14, int b13, int b12,
                          int b11, int b10, int b9, int b8,
                          int b7, int b6, int b5, int b4,
                          int b3, int b2, int b1, int b0) {
    uint16_t r = 0;
    if ((v >> b15) & 1) r |= 0x8000;
    if ((v >> b14) & 1) r |= 0x4000;
    if ((v >> b13) & 1) r |= 0x2000;
    if ((v >> b12) & 1) r |= 0x1000;
    if ((v >> b11) & 1) r |= 0x0800;
    if ((v >> b10) & 1) r |= 0x0400;
    if ((v >> b9)  & 1) r |= 0x0200;
    if ((v >> b8)  & 1) r |= 0x0100;
    if ((v >> b7)  & 1) r |= 0x0080;
    if ((v >> b6)  & 1) r |= 0x0040;
    if ((v >> b5)  & 1) r |= 0x0020;
    if ((v >> b4)  & 1) r |= 0x0010;
    if ((v >> b3)  & 1) r |= 0x0008;
    if ((v >> b2)  & 1) r |= 0x0004;
    if ((v >> b1)  & 1) r |= 0x0002;
    if ((v >> b0)  & 1) r |= 0x0001;
    return r;
}

/* Framebuffers used during frame composition */
static uint16_t sg_fb_pen[SG_VISIBLE_W * SG_VISIBLE_H];
static uint8_t  sg_fb_pri[SG_VISIBLE_W * SG_VISIBLE_H];
static uint16_t sg_spr_buf[SG_VISIBLE_W * SG_VISIBLE_H];

/* Mask ROM: 1 bit per pixel, MSB first, indexed by the RAW tilemap code */
static bool sg_c123_tile_opaque(SGMachine *m, uint16_t code, int sx, int sy) {
    const uint8_t *mask_rom = m->rom.mask.data;
    size_t mask_size = m->rom.mask.size;
    uint32_t mask_offset = (uint32_t)code * 8u + (uint32_t)sy;
    if (mask_offset >= mask_size) return false;
    return (mask_rom[mask_offset] & (0x80 >> sx)) != 0;
}

/* Read a pixel from an 8x8x8 packed tile (tile index masked to Gfx element count) */
static uint8_t sg_c123_tile_pixel(SGMachine *m, uint16_t tile, int sx, int sy) {
    const uint8_t *gfx = m->rom.tiles.data;
    size_t gfx_size = m->rom.tiles.size;
    uint32_t tile_offset = ((uint32_t)tile & 0x7fffu) * 64u + (uint32_t)sy * 8u + (uint32_t)sx;
    if (tile_offset >= gfx_size) return 0;
    return gfx[tile_offset];
}

/* Draw one C123 tilemap at a given priority */
static void sg_c123_draw_tmap(SGMachine *m, int tmap_idx, int pri) {
    SGC123 *t = &m->c123;
    if (tmap_idx < 0 || tmap_idx >= SG_C123_TMAPS) return;

    /* Layer enable: bit 3 of control[0x10 + i] is disable; bits 0-2 are priority */
    if ((t->control[0x10 + tmap_idx] & 0x7) != pri) return;
    if ((t->control[0x10 + tmap_idx] & 0x08) != 0) return;

    uint32_t base_off = 0;
    if (tmap_idx < 4) base_off = (uint32_t)tmap_idx * 0x1000u;
    else if (tmap_idx == 4) base_off = 0x4008u;
    else base_off = 0x4408u;

    int w = (tmap_idx < 4) ? 64 : 36;
    int h = (tmap_idx < 4) ? 64 : 28;
    int map_w = (tmap_idx < 4) ? 512 : 288;
    int map_h = (tmap_idx < 4) ? 512 : 224;

    /* Global scroll offsets set by MAME namco_c123tmap.cpp for System 2 */
    int offx = 0, offy = 0;
    if (tmap_idx < 4) {
        static const int adj[4] = { 4, 2, 1, 0 };
        offx = -(44 + adj[tmap_idx]);
        offy = -24;
    }

    int scrollx = (tmap_idx < 4) ? t->scrollx[tmap_idx] : 0;
    int scrolly = (tmap_idx < 4) ? t->scrolly[tmap_idx] : 0;
    if (t->flip) {
        scrollx = -scrollx;
        scrolly = -scrolly;
    }

    int pal_offset = t->palette_offset[tmap_idx];

    int cmin_x, cmax_x, cmin_y, cmax_y;
    sg_c116_apply_clip(m, &cmin_x, &cmax_x, &cmin_y, &cmax_y);

    for (int y = 0; y < SG_VISIBLE_H; y++) {
        if (y < cmin_y || y > cmax_y) continue;
        int v = y - offy + scrolly;
        v %= map_h;
        if (v < 0) v += map_h;
        int ty = v >> 3;
        int sy = v & 7;
        for (int x = 0; x < SG_VISIBLE_W; x++) {
            if (x < cmin_x || x > cmax_x) continue;
            int u = x - offx + scrollx;
            u %= map_w;
            if (u < 0) u += map_w;
            int tx = u >> 3;
            if (tx >= w) continue;
            int sx = u & 7;
            uint32_t voff = base_off + (uint32_t)(ty * w + tx);
            if (voff >= 0x8000) continue;
            uint16_t code = t->videoram[voff];
            bool opq = sg_c123_tile_opaque(m, code, sx, sy);
            uint16_t tile = bitswap16(code,
                13, 12, 11, 15,
                14, 10, 9, 8,
                7, 6, 5, 4,
                3, 2, 1, 0);
            uint8_t p = sg_c123_tile_pixel(m, tile, sx, sy);
            if (m->frame_count == 1799 && ((x == 64 && y == 64) || (x == 61 && y == 60) || (x == 65 && y == 60))) {
                fprintf(stderr, "DBG F%u tmap%d pri%d pos(%d,%d) uv(%d,%d) tx=%d ty=%d code=%04X tile=%04X sx=%d sy=%d opq=%d p=%02X paloff=%04X ctrl=%04X\n",
                    m->frame_count, tmap_idx, pri, x, y, u, v, tx, ty, code, tile, sx, sy, opq, p, pal_offset, t->control[0x10+tmap_idx]);
            }
            if (!opq) continue;
            uint32_t pen = (uint32_t)(pal_offset + p);
            if (pen >= 0x2000) pen &= 0x1fff;
            int idx = y * SG_VISIBLE_W + x;
            sg_fb_pen[idx] = (uint16_t)pen;
            sg_fb_pri[idx] = (uint8_t)pri;
        }
    }
}

/* =====================================================================
 *  C355: Sprites (simplified first pass)
 * ===================================================================== */

/* Sign-extend 11 bits */
static int16_t sext11(int v) {
    if (v & 0x400) return (int16_t)(v | ~0x7ff);
    return (int16_t)(v & 0x7ff);
}

/* Sign-extend 9 bits */
static int16_t sext9(int v) {
    if (v & 0x100) return (int16_t)(v | ~0x1ff);
    return (int16_t)(v & 0x1ff);
}

void sg_c355_spriteram_w(SGMachine *m, uint32_t offset, uint16_t data) {
    SGC355 *s = &m->c355;
    if (offset >= SG_C355_SPRITERAM_WORDS) return;
    s->spriteram[offset] = data;

    /* Mirror updates for page tables */
    if (offset >= 0x10000 / 2 && offset < 0x12000 / 2)
        s->spriteram[offset - 0x10000 / 2] = data;
    else if (offset >= 0x14000 / 2 && offset < 0x14400 / 2)
        s->spriteram[offset - 0x12000 / 2] = data;
}

uint16_t sg_c355_spriteram_r(SGMachine *m, uint32_t offset) {
    return m->c355.spriteram[offset];
}

void sg_c355_position_w(SGMachine *m, uint32_t offset, uint16_t data) {
    m->c355.position[offset & 1] = data;
}

uint16_t sg_c355_position_r(SGMachine *m, uint32_t offset) {
    return m->c355.position[offset & 1];
}

static uint16_t sg_c355_read_spritetable(SGMachine *m, int entry, int attr) {
    int buffer = m->c355.buffer_enabled ? 0 : 0; /* buffer=0 -> buffer index 0 */
    const uint16_t *ram = &m->c355.spriteram[0];
    return ram[(entry << 3) + attr];
}

static uint16_t sg_c355_read_spritelist(SGMachine *m, int entry) {
    const uint16_t *ram = &m->c355.spriteram[0x2000 / 2];
    return ram[entry];
}

static uint16_t sg_c355_read_cliptable(SGMachine *m, int entry, int attr) {
    const uint16_t *ram = &m->c355.spriteram[0x2400 / 2];
    return ram[(entry << 2) + attr];
}

static uint16_t sg_c355_read_spriteformat(SGMachine *m, int entry, int attr) {
    const uint16_t *ram = &m->c355.spriteram[0x4000 / 2];
    return ram[(entry << 2) + attr];
}

static uint16_t sg_c355_read_spritetile(SGMachine *m, int entry) {
    int idx = 0x4000 + (entry & 0xffff);
    if (idx >= SG_C355_SPRITERAM_WORDS) return 0;
    return m->c355.spriteram[idx];
}

static void sg_c355_build_sprite_list(SGMachine *m) {
    SGC355 *s = &m->c355;
    s->sprite_count = 0;

    for (int i = 0; i < 256; i++) {
        uint16_t which = sg_c355_read_spritelist(m, i);
        SGC355Sprite *sp = &s->sprites[s->sprite_count];
        memset(sp, 0, sizeof(*sp));
        sp->disable = false;
        s->sprite_count++;

        int entry = which & 0xff;
        uint16_t palette = sg_c355_read_spritetable(m, entry, 6);
        sp->pri = (uint8_t)((palette >> 4) & 0xf);
        sp->color = (uint8_t)(palette & 0xf);

        uint16_t fmt_offset = sg_c355_read_spritetable(m, entry, 0) & 0x7ff;
        sp->offset = sg_c355_read_spritetable(m, entry, 1);
        int hpos = (int)sg_c355_read_spritetable(m, entry, 2);
        int vpos = (int)sg_c355_read_spritetable(m, entry, 3);
        uint16_t hsize = sg_c355_read_spritetable(m, entry, 4);
        uint16_t vsize = sg_c355_read_spritetable(m, entry, 5);

        int xscroll = sext9((int)(uint16_t)s->position[1]);
        int yscroll = sext9((int)(uint16_t)s->position[0]);
        xscroll += s->scrolloffs[0];
        yscroll += s->scrolloffs[1];

        hpos -= xscroll;
        vpos -= yscroll;

        int clipentry = (palette >> 8) & 0xf;
        sp->clip[0] = (int)sg_c355_read_cliptable(m, clipentry, 0) - xscroll;
        sp->clip[1] = (int)sg_c355_read_cliptable(m, clipentry, 1) - xscroll;
        sp->clip[2] = (int)sg_c355_read_cliptable(m, clipentry, 2) - yscroll;
        sp->clip[3] = (int)sg_c355_read_cliptable(m, clipentry, 3) - yscroll;

        hpos = sext11(hpos & 0x7ff);
        vpos = sext11(vpos & 0x7ff);

        int tile_index = sg_c355_read_spriteformat(m, fmt_offset, 0);
        uint16_t format = sg_c355_read_spriteformat(m, fmt_offset, 1);
        int dx = sg_c355_read_spriteformat(m, fmt_offset, 2) & 0x1ff;
        int dy = sg_c355_read_spriteformat(m, fmt_offset, 3) & 0x1ff;
        int num_cols = (format >> 4) & 0xf;
        int num_rows = format & 0xf;
        if (num_cols == 0) num_cols = 16;
        if (num_rows == 0) num_rows = 16;

        bool flipx = (hsize & 0x8000) != 0;
        hsize &= 0x3ff;
        if (hsize == 0) { sp->disable = true; goto next_sprite; }
        uint32_t zoomx = (uint32_t)((uint32_t)hsize << 16) / (uint32_t)(num_cols * 16);
        int dx_zoomed = (((dx & 0xff) * (int)zoomx + 0x8000) >> 16);
        if (dx & 0x100) dx_zoomed = -dx_zoomed;
        if (!flipx) hpos -= dx_zoomed; else hpos += dx_zoomed;

        bool flipy = (vsize & 0x8000) != 0;
        vsize &= 0x3ff;
        if (vsize == 0) { sp->disable = true; goto next_sprite; }
        uint32_t zoomy = (uint32_t)((uint32_t)vsize << 16) / (uint32_t)(num_rows * 16);
        int dy_zoomed = (((dy & 0xff) * (int)zoomy + 0x8000) >> 16);
        if (dy & 0x100) dy_zoomed = -dy_zoomed;
        if (!flipy) vpos -= dy_zoomed; else vpos += dy_zoomed;

        sp->flipx = flipx;
        sp->flipy = flipy;
        sp->size = num_rows * num_cols;

        uint32_t source_height_remaining = (uint32_t)num_rows * 16u;
        uint32_t screen_height_remaining = vsize;
        int y = vpos;
        int ind = 0;
        for (int row = 0; row < num_rows; row++) {
            int tile_screen_height = (int)(16u * screen_height_remaining / source_height_remaining);
            zoomy = (screen_height_remaining << 16) / source_height_remaining;
            if (flipy) y -= tile_screen_height;

            uint32_t source_width_remaining = (uint32_t)num_cols * 16u;
            uint32_t screen_width_remaining = hsize;
            int x = hpos;
            for (int col = 0; col < num_cols; col++) {
                int tile_screen_width = (int)(16u * screen_width_remaining / source_width_remaining);
                zoomx = (screen_width_remaining << 16) / source_width_remaining;
                if (flipx) x -= tile_screen_width;

                uint16_t tile = sg_c355_read_spritetile(m, tile_index & 0xffff);
                tile_index++;
                sp->tile[ind] = tile;
                if ((tile & 0x8000) == 0) {
                    sp->x[ind] = x;
                    sp->y[ind] = y;
                    sp->zoomx[ind] = (int32_t)zoomx;
                    sp->zoomy[ind] = (int32_t)zoomy;
                }
                if (!flipx) x += tile_screen_width;
                screen_width_remaining -= (uint32_t)tile_screen_width;
                source_width_remaining -= 16u;
                ind++;
            }
            if (!flipy) y += tile_screen_height;
            screen_height_remaining -= (uint32_t)tile_screen_height;
            source_height_remaining -= 16u;
        }

    next_sprite:
        if (which & 0x100) break;
    }
}

/* Draw a single zoomed tile into the sprite render buffer */
static void sg_c355_zdraw(SGMachine *m, int clip_l, int clip_r, int clip_t, int clip_b,
                          uint32_t code, uint32_t color, bool flipx, bool flipy,
                          int hpos, int vpos, int zoomx, int zoomy, int pri) {
    if (!zoomx || !zoomy) return;

    const uint8_t *gfx = m->rom.sprites.data;
    size_t gfx_size = m->rom.sprites.size;

    int screen_w = (zoomx * 16 + 0x8000) >> 16;
    int screen_h = (zoomy * 16 + 0x8000) >> 16;
    if (screen_w <= 0 || screen_h <= 0) return;

    uint32_t pal = (uint32_t)color * 256u; /* colbase=0, granularity=256 */
    uint32_t tile_offset = ((uint32_t)(code % 0x4000)) * 256u;
    if (tile_offset + 256 > gfx_size) return;
    const uint8_t *source_base = gfx + tile_offset;

    int dx = (16 << 16) / screen_w;
    int dy = (16 << 16) / screen_h;

    int ex = hpos + screen_w;
    int ey = vpos + screen_h;

    int x_index_base = flipx ? (screen_w - 1) * dx : 0;
    if (flipx) dx = -dx;

    int y_index = flipy ? (screen_h - 1) * dy : 0;
    if (flipy) dy = -dy;

    /* Clip */
    if (hpos < clip_l) {
        int pixels = clip_l - hpos;
        hpos += pixels;
        x_index_base += pixels * dx;
    }
    if (vpos < clip_t) {
        int pixels = clip_t - vpos;
        vpos += pixels;
        y_index += pixels * dy;
    }
    if (ex > clip_r + 1) ex = clip_r + 1;
    if (ey > clip_b + 1) ey = clip_b + 1;

    if (ex <= hpos || ey <= vpos) return;

    uint16_t pri_bits = (uint16_t)((pri & 0xf) << 12);
    for (int y = vpos; y < ey; y++) {
        int sy = (y_index >> 16) & 15;
        const uint8_t *src = source_base + (uint32_t)sy * 16u;
        int x_index = x_index_base;
        for (int x = hpos; x < ex; x++) {
            uint8_t c = src[(x_index >> 16) & 15];
            if (c != 0xff) {
                uint16_t pen = (uint16_t)((pal + c) & 0xfff);
                sg_spr_buf[y * SG_VISIBLE_W + x] = (uint16_t)(pri_bits | pen);
                if (m->frame_count == 1799 && ((x == 64 && y == 64) || (x == 61 && y == 60) || (x == 65 && y == 60)))
                    fprintf(stderr, "DBGZ F%u x=%d y=%d code=%X color=%X c=%02X pen=%03X pri=%d hpos=%d vpos=%d zoomx=%d zoomy=%d\n",
                        m->frame_count, x, y, code, color, c, pen, pri, hpos, vpos, zoomx, zoomy);
            }
            x_index += dx;
        }
        y_index += dy;
    }
}

static void sg_c355_render_sprites(SGMachine *m) {
    SGC355 *s = &m->c355;

    for (int i = 0; i < SG_VISIBLE_W * SG_VISIBLE_H; i++)
        sg_spr_buf[i] = 0xffff;

    int cmin_x, cmax_x, cmin_y, cmax_y;
    sg_c116_apply_clip(m, &cmin_x, &cmax_x, &cmin_y, &cmax_y);

    for (int sidx = 0; sidx < s->sprite_count; sidx++) {
        SGC355Sprite *sp = &s->sprites[sidx];
        if (sp->disable) continue;

        int clip_l = sp->clip[0];
        int clip_r = sp->clip[1];
        int clip_t = sp->clip[2];
        int clip_b = sp->clip[3];

        if (clip_l < cmin_x) clip_l = cmin_x;
        if (clip_r > cmax_x) clip_r = cmax_x;
        if (clip_t < cmin_y) clip_t = cmin_y;
        if (clip_b > cmax_y) clip_b = cmax_y;
        if (clip_l > clip_r || clip_t > clip_b) continue;

        for (int ind = 0; ind < sp->size; ind++) {
            if (sp->tile[ind] & 0x8000) continue;
            uint32_t tile = sp->tile[ind] & 0x7fff;
            int hpos = sp->x[ind];
            int vpos = sp->y[ind];
            int zoomx = sp->zoomx[ind];
            int zoomy = sp->zoomy[ind];

            sg_c355_zdraw(m, clip_l, clip_r, clip_t, clip_b,
                          tile + (uint32_t)sp->offset,
                          sp->color, sp->flipx, sp->flipy,
                          hpos, vpos, zoomx, zoomy, sp->pri);
        }
    }
}

/* Vblank: buffer sprite list */
void sg_c355_vblank(SGMachine *m, int state) {
    SGC355 *s = &m->c355;
    if (state) {
        if (s->buffer_enabled)
            sg_c355_build_sprite_list(m);
    }
}

/* =====================================================================
 *  C123 videoram / control access
 * ===================================================================== */

void sg_c123_videoram_w(SGMachine *m, uint32_t offset, uint16_t data) {
    SGC123 *t = &m->c123;
    if (offset >= 0x8000) return;
    t->videoram[offset] = data;
}

uint16_t sg_c123_videoram_r(SGMachine *m, uint32_t offset) {
    if (offset >= 0x8000) return 0;
    return m->c123.videoram[offset];
}

void sg_c123_control_w(SGMachine *m, uint32_t offset, uint16_t data) {
    SGC123 *t = &m->c123;
    if (offset >= 0x20) return;
    uint16_t old = t->control[offset];
    t->control[offset] = data;
    if (old == data) return;

    if (offset < 0x10) {
        if (offset == 1) {
            t->flip = ((data & 0x8000) != 0);
        }
        int tmap = (int)(offset >> 2);
        int val = (int)(data & 0x1ff);
        if (offset & 2)
            t->scrolly[tmap] = val;
        else
            t->scrollx[tmap] = val;
    }
    else if (offset >= 0x18 && offset <= 0x1d) {
        /* per-layer palette offset */
        int tmap = (int)(offset - 0x18);
        t->palette_offset[tmap] = 0x1000 + ((data & 7) << 8);
    }
}

uint16_t sg_c123_control_r(SGMachine *m, uint32_t offset) {
    if (offset >= 0x20) return 0;
    return m->c123.control[offset];
}

/* =====================================================================
 *  C139: stub
 * ===================================================================== */

uint8_t sg_c139_reg_r(SGMachine *m, uint32_t offset) {
    (void)m;
    if (offset == 0 || offset == 1) return 4; /* status */
    return 0;
}

void sg_c139_reg_w(SGMachine *m, uint32_t offset, uint8_t data) {
    (void)m;
    (void)offset;
    (void)data;
    /* nop */
}

/* =====================================================================
 *  C148: interrupt controller (per CPU)
 * ===================================================================== */

static void sg_c148_update_irq(SGMachine *m, SGC148 *c) {
    (void)m;
    /* The highest pending & enabled level is asserted on the host CPU */
    int level = 0;
    if ((c->pending & 0x01) && c->level.cpu > level)    level = c->level.cpu;
    if ((c->pending & 0x02) && c->level.ex > level)     level = c->level.ex;
    if ((c->pending & 0x04) && c->level.pos > level)    level = c->level.pos;
    if ((c->pending & 0x08) && c->level.sci > level)    level = c->level.sci;
    if ((c->pending & 0x10) && c->level.vblank > level) level = c->level.vblank;

    if (c->set_irq_line) {
        c->set_irq_line(level, level != 0);
    }
}

uint8_t sg_c148_byte_r(SGMachine *m, uint32_t offset) {
    SGC148 *c = sg_m68k_cpu_sel() == 0 ? &m->c148_master : &m->c148_slave;

    if (offset == C148_CPU_IRQ_LEVEL / 2)      return (uint8_t)(c->level.cpu & 7);
    if (offset == C148_EX_IRQ_LEVEL / 2)       return (uint8_t)(c->level.ex & 7);
    if (offset == C148_POS_IRQ_LEVEL / 2)      return (uint8_t)(c->level.pos & 7);
    if (offset == C148_SCI_IRQ_LEVEL / 2)      return (uint8_t)(c->level.sci & 7);
    if (offset == C148_VBLANK_LEVEL / 2)       return (uint8_t)(c->level.vblank & 7);
    if (offset == C148_EXT_R / 2)              return 7; /* all inputs high */
    if (offset >= C148_CPU_IRQ_ACK / 2 && offset <= C148_VBLANK_ACK / 2) {
        /* Ack: clear the pending line */
        if (offset == C148_CPU_IRQ_ACK / 2)      { c->pending &= ~0x01u; sg_c148_update_irq(m, c); }
        else if (offset == C148_EX_IRQ_ACK / 2)  { c->pending &= ~0x02u; sg_c148_update_irq(m, c); }
        else if (offset == C148_POS_IRQ_ACK / 2) { c->pending &= ~0x04u; sg_c148_update_irq(m, c); }
        else if (offset == C148_SCI_IRQ_ACK / 2) { c->pending &= ~0x08u; sg_c148_update_irq(m, c); }
        else if (offset == C148_VBLANK_ACK / 2)  { c->pending &= ~0x10u; sg_c148_update_irq(m, c); }
        return 0;
    }
    return 0;
}

void sg_c148_byte_w(SGMachine *m, uint32_t offset, uint8_t data) {
    SGC148 *c = sg_m68k_cpu_sel() == 0 ? &m->c148_master : &m->c148_slave;

    if (offset == C148_CPU_IRQ_LEVEL / 2) {
        c->level.cpu = (uint8_t)(data & 7);
        sg_c148_update_irq(m, c);
    }
    else if (offset == C148_EX_IRQ_LEVEL / 2) {
        c->level.ex = (uint8_t)(data & 7);
        sg_c148_update_irq(m, c);
    }
    else if (offset == C148_POS_IRQ_LEVEL / 2) {
        c->level.pos = (uint8_t)(data & 7);
        sg_c148_update_irq(m, c);
    }
    else if (offset == C148_SCI_IRQ_LEVEL / 2) {
        c->level.sci = (uint8_t)(data & 7);
        sg_c148_update_irq(m, c);
    }
    else if (offset == C148_VBLANK_LEVEL / 2) {
        c->level.vblank = (uint8_t)(data & 7);
        sg_c148_update_irq(m, c);
    }
    else if (offset >= C148_CPU_IRQ_ACK / 2 && offset <= C148_VBLANK_ACK / 2) {
        if (offset == C148_CPU_IRQ_ACK / 2)      c->pending &= ~0x01u;
        else if (offset == C148_EX_IRQ_ACK / 2)  c->pending &= ~0x02u;
        else if (offset == C148_POS_IRQ_ACK / 2) c->pending &= ~0x04u;
        else if (offset == C148_SCI_IRQ_ACK / 2) c->pending &= ~0x08u;
        else if (offset == C148_VBLANK_ACK / 2)  c->pending &= ~0x10u;
        sg_c148_update_irq(m, c);
    }
    else if (offset == C148_CPU_IRQ_ASSERT / 2) {
        /* CPU irq assert: trigger linked C148 */
        if (c->linked) {
            c->linked->pending |= 0x01u;
            sg_c148_update_irq(m, c->linked);
        }
    }
    else if (offset == C148_EXT1_W / 2) {
        if (c->ext1_w) c->ext1_w((data & 7) != 0);
    }
    else if (offset == C148_EXT2_W / 2) {
        if (c->ext2_w) c->ext2_w((data & 7) != 0);
    }
    /* bus_ctrl, watchdog: nop */
}

/* =====================================================================
 *  Video init / reset / scanline / render
 * ===================================================================== */

void sg_video_init(SGMachine *m) {
    memset(&m->c116, 0, sizeof(m->c116));
    memset(&m->c123, 0, sizeof(m->c123));
    memset(&m->c355, 0, sizeof(m->c355));
    for (int i = 0; i < SG_C123_TMAPS; i++)
        m->c123.palette_offset[i] = 0x1000;
    m->c355.scrolloffs[0] = 0x26;
    m->c355.scrolloffs[1] = 0x19;
}

void sg_video_reset(SGMachine *m) {
    memset(&m->c116.regs, 0, sizeof(m->c116.regs));
    memset(&m->c123.control, 0, sizeof(m->c123.control));
    memset(&m->c123.scrollx, 0, sizeof(m->c123.scrollx));
    memset(&m->c123.scrolly, 0, sizeof(m->c123.scrolly));
    m->c123.flip = false;
    for (int i = 0; i < SG_C123_TMAPS; i++)
        m->c123.palette_offset[i] = 0x1000;
    memset(&m->c355.spriteram, 0, sizeof(m->c355.spriteram));
    m->c355.sprite_count = 0;
    m->c355.position[0] = 0;
    m->c355.position[1] = 0;
}

void sg_video_scanline(SGMachine *m, int scanline) {
    /* Line 200: MCU IRQ1 pulse */
    if (scanline == 200) {
        hd63705_set_irq_line(HD63705_INT_IRQ1, ASSERT_LINE);
    } else if (scanline == 201) {
        hd63705_set_irq_line(HD63705_INT_IRQ1, CLEAR_LINE);
    }
    /* Line 240: vblank IRQ */
    if (scanline == 240) {
        m->c148_master.pending |= 0x10u;
        m->c148_slave.pending  |= 0x10u;
        sg_c148_update_irq(m, &m->c148_master);
        sg_c148_update_irq(m, &m->c148_slave);
        sg_c355_vblank(m, 1);
    }
    /* Pos IRQ: line == (c116_reg5 - 32) & 0xff */
    {
        int pos_line = ((int)m->c116.regs[5] - 32) & 0xff;
        if (pos_line == scanline) {
            m->c148_master.pending |= 0x04u;
            m->c148_slave.pending  |= 0x04u;
            sg_c148_update_irq(m, &m->c148_master);
            sg_c148_update_irq(m, &m->c148_slave);
        }
    }
}

void sg_video_render_frame(SGMachine *m) {
    int npix = SG_VISIBLE_W * SG_VISIBLE_H;
    for (int i = 0; i < npix; i++) {
        sg_fb_pen[i] = 0;
        sg_fb_pri[i] = 0;
    }

    sg_c355_build_sprite_list(m);

    /* Draw all six tilemaps by priority (ascending: higher priority overwrites) */
    for (int pri = 0; pri < 8; pri++) {
        for (int i = 0; i < SG_C123_TMAPS; i++) {
            sg_c123_draw_tmap(m, i, pri);
        }
    }

    /* Render sprites into the off-screen sprite buffer, then mix with priority */
    sg_c355_render_sprites(m);

    uint32_t *fb = m->framebuffer;
    for (int i = 0; i < npix; i++) {
        uint16_t p = sg_fb_pen[i];
        uint8_t dpri = sg_fb_pri[i];
        uint16_t s = sg_spr_buf[i];
        if (s != 0xffff) {
            uint8_t srcpri = (uint8_t)((s >> 12) & 0xf);
            uint16_t c = (uint16_t)(s & 0xfff);
            if (dpri <= srcpri && (c & 0xff) != 0xff) {
                if (c == 0xffe)
                    p |= 0x800;
                else
                    p = c;
                dpri = srcpri;
            }
        }
        fb[i] = m->c116.palette[p & 0x1fff];
    }
    if (m->frame_count == 1799) {
        int coords[3][2] = {{64,64},{61,60},{65,60}};
        for (int k = 0; k < 3; k++) {
            int a = coords[k][1] * SG_VISIBLE_W + coords[k][0];
            fprintf(stderr, "DBGF F%u (%d,%d) fb=%08X pen=%04X pri=%u spr=%04X\n",
                m->frame_count, coords[k][0], coords[k][1], fb[a], sg_fb_pen[a], sg_fb_pri[a], sg_spr_buf[a]);
        }
    }
}

