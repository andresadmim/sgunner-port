#include "sgunner/machine.h"
#include "sgunner/video.h"
#include "sgunner/sound.h"
#include "sgunner/m68k_glue.h"
#include "m68k.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void write_ppm(const char *path, const uint32_t *fb, int w, int h) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) {
        uint32_t p = fb[i];
        uint8_t rgb[3] = {
            (uint8_t)((p >> 16) & 0xFF),
            (uint8_t)((p >> 8) & 0xFF),
            (uint8_t)(p & 0xFF)
        };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

int main(int argc, char **argv) {
    const char *rom_path = (argc >= 2) ? argv[1] : "sgunner.zip";
    const char *ppm_path = NULL;
    int headless_frames = 0;
    bool auto_start = false;
    int shot_every = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--play") == 0 && i + 1 < argc) {
            headless_frames = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "--ppm") == 0 && i + 1 < argc) {
            ppm_path = argv[i + 1];
        } else if (strcmp(argv[i], "--shot-every") == 0 && i + 1 < argc) {
            shot_every = atoi(argv[i + 1]);
        } else if (strcmp(argv[i], "--start") == 0) {
            auto_start = true;
        }
    }

    char err[512] = {0};
    SGMachine *m = (SGMachine *)calloc(1, sizeof(SGMachine));
    if (!m) {
        fprintf(stderr, "Sin memoria\n");
        return 1;
    }

    if (!sg_machine_init(m, rom_path, err, sizeof(err))) {
        fprintf(stderr, "Error cargando ROM: %s\n", err);
        sg_machine_free(m);
        free(m);
        return 1;
    }

    printf("ROM cargada: %s\n", rom_path);
    printf("  Master CPU: %zu bytes\n", m->rom.master_cpu.size);
    printf("  Slave CPU:  %zu bytes\n", m->rom.slave_cpu.size);
    printf("  Sound CPU:  %zu bytes\n", m->rom.sound_cpu.size);
    printf("  Sprites:    %zu bytes\n", m->rom.sprites.size);
    printf("  Tiles:      %zu bytes\n", m->rom.tiles.size);
    printf("  Mask:       %zu bytes\n", m->rom.mask.size);
    printf("  Data ROM:   %zu bytes\n", m->rom.data_rom.size);
    printf("  C140 ROM:   %zu bytes\n", m->rom.c140_rom.size);
    printf("  NVRAM:      %zu bytes\n", m->rom.nvram.size);

    /* Run headless frames if requested */
    if (headless_frames > 0) {
        int16_t abuf[800 * 2];
        int audio_nz = 0;
        printf("Ejecutando %d frames sin interfaz...\n", headless_frames);
        for (int i = 0; i < headless_frames; i++) {
            if (auto_start) {
                m->input.p1_coin = (i >= 400 && i < 406);
                m->input.p1_start = (i >= 430 && i < 436);
                m->input.gun1_x = 144;
                m->input.gun1_y = 112;
                /* Pulse trigger periodically to advance menus/select screen */
                m->input.p1_btn1 = (i >= 460 && ((i - 460) % 30) < 3);
            }
            sg_machine_run_frame(m);
            int af = sg_machine_get_audio(m, abuf, 792);
            for (int k = 0; k < af * 2; k++) {
                if (abuf[k] != 0) { audio_nz++; break; }
            }
            if ((i + 1) % 100 == 0) {
                int nb = 0;
                uint32_t bg = m->framebuffer[0];
                for (int p = 0; p < SG_VISIBLE_W * SG_VISIBLE_H; p++) if (m->framebuffer[p] != bg) nb++;
                sg_m68k_select_cpu(0);
                printf("  [F%4d] non_bg=%5d sprites=%2d pc=0x%06X\n",
                       i + 1, nb, m->c355.sprite_count, m68k_get_reg(NULL, M68K_REG_PC));
            }
            if (shot_every > 0 && (i + 1) % shot_every == 0 && ppm_path) {
                char spath[1024];
                snprintf(spath, sizeof(spath), "%s.%05d.ppm", ppm_path, i + 1);
                write_ppm(spath, m->framebuffer, SG_VISIBLE_W, SG_VISIBLE_H);
            }
        }
        printf("  Audio frames con senal: %d / %d\n", audio_nz, headless_frames);
        sg_m68k_select_cpu(0);
        uint32_t pc_master = m68k_get_reg(NULL, M68K_REG_PC);
        uint32_t sp_master = m68k_get_reg(NULL, M68K_REG_A7);
        uint32_t sr_master = m68k_get_reg(NULL, M68K_REG_SR);
        uint32_t ret_pc = m68k_read_memory_32(sp_master + 2);
        sg_m68k_select_cpu(1);
        uint32_t pc_slave = m68k_get_reg(NULL, M68K_REG_PC);
        sg_m68k_select_cpu(0);

        int non_bg = 0;
        uint32_t bg = m->framebuffer[0];
        for (int i = 0; i < SG_VISIBLE_W * SG_VISIBLE_H; i++) {
            if (m->framebuffer[i] != bg) non_bg++;
        }
        printf("Diagnostico post-run:\n");
        printf("  Master PC: 0x%06X  SP: 0x%06X  SR: 0x%04X  [SP+2]: 0x%06X\n",
               pc_master, sp_master, sr_master, ret_pc);
        printf("  Slave PC:  0x%06X  Sound PC: 0x%04X (rst=%d bank=%d)  MCU PC: 0x%04X\n",
               pc_slave, m->sound.cpu.pc, (int)m->sound.reset_line, (int)m->sound.sound_bank, m6805_get_pc());
        {
            int c140_keys = 0;
            for (int v = 0; v < 24; v++) if (m->sound.c140_chip.voi[v].key) c140_keys++;
            int opm_nz = 0;
            for (int r = 0; r < 256; r++) if (m->sound.opm.registers[r] != 0) opm_nz++;
            printf("  Sound: c140_keys=%d opm_active=0x%02X opm_nz=%d\n",
                   c140_keys, m->sound.opm.active_channels, opm_nz);
            printf("  OPM ch[0..7] pan/alg/fb:");
            for (int c = 0; c < 8; c++) printf(" %02X", m->sound.opm.registers[0x20 + c]);
            printf("\n  OPM ch[0..7] kc:");
            for (int c = 0; c < 8; c++) printf(" %02X", m->sound.opm.registers[0x28 + c]);
            printf("\n  OPM ch[0..7] op atten:");
            for (int c = 0; c < 8; c++)
                printf(" [%03X,%03X,%03X,%03X]",
                       m->sound.opm.channels[c].operators[0]->attenuation,
                       m->sound.opm.channels[c].operators[1]->attenuation,
                       m->sound.opm.channels[c].operators[2]->attenuation,
                       m->sound.opm.channels[c].operators[3]->attenuation);
            printf("\n  OPM ch[0..7] TL (M1,M2,C1,C2):");
            for (int c = 0; c < 8; c++)
                printf(" [%02X,%02X,%02X,%02X]",
                       m->sound.opm.registers[0x60 + c],
                       m->sound.opm.registers[0x70 + c],
                       m->sound.opm.registers[0x68 + c],
                       m->sound.opm.registers[0x78 + c]);
            printf("\n  C140 active voices:\n");
            for (int v = 0; v < 24; v++) {
                if (m->sound.c140_chip.voi[v].key) {
                    const c140_voice_regs_t *vr = (const c140_voice_regs_t *)&m->sound.c140_chip.reg[v * 16];
                    printf("    v%02d: bank=%02X mode=%02X freq=%04X st=%04X ed=%04X vol=%02X/%02X pos=%d\n",
                           v, m->sound.c140_chip.voi[v].bank, vr->mode,
                           (vr->frequency_msb << 8) | vr->frequency_lsb,
                           m->sound.c140_chip.voi[v].sample_start,
                           m->sound.c140_chip.voi[v].sample_end,
                           vr->volume_left, vr->volume_right,
                           m->sound.c140_chip.voi[v].pos);
                }
            }
            printf("\n");
            printf("  Sound cpu: cc=0x%02X dp=0x%02X x=%04X y=%04X u=%04X s=%04X insn=%llu unimpl=0x%02X@%04X\n",
                   m->sound.cpu.cc, m->sound.cpu.dp, m->sound.cpu.x, m->sound.cpu.y,
                   m->sound.cpu.u, m->sound.cpu.s,
                   (unsigned long long)m->sound.cpu.insn_count,
                   m->sound.cpu.last_unimpl_op, m->sound.cpu.last_unimpl_pc);
            printf("  C123 ctrl[0x10..0x1F]:");
            for (int k = 16; k < 32; k++) printf(" %04X", m->c123.control[k]);
            printf("\n  C355 pos: %04X %04X scrolloffs: %d %d\n",
                   m->c355.position[0], m->c355.position[1],
                   m->c355.scrolloffs[0], m->c355.scrolloffs[1]);
            for (int sp = 0; sp < m->c355.sprite_count && sp < 16; sp++) {
                const SGC355Sprite *s = &m->c355.sprites[sp];
                int t0 = s->size ? (int)s->tile[0] : -1;
                int sw = s->size ? s->zoomx[0] : 0;
                int sh = s->size ? s->zoomy[0] : 0;
                int nz_t = 0;
                for (int k = 0; k < s->size; k++) if ((s->tile[k] & 0x8000) == 0) nz_t++;
                uint16_t which = m->c355.spriteram[0x2000/2 + sp];
                int ent = which & 0xff;
                uint16_t fmt_off = m->c355.spriteram[(ent << 3) + 0] & 0x7ff;
                uint16_t fmt_w = m->c355.spriteram[0x4000/2 + (fmt_off << 2) + 1];
                uint16_t f_dx = m->c355.spriteram[0x4000/2 + (fmt_off << 2) + 2] & 0x1ff;
                uint16_t f_dy = m->c355.spriteram[0x4000/2 + (fmt_off << 2) + 3] & 0x1ff;
                uint16_t hsz = m->c355.spriteram[(ent << 3) + 4];
                uint16_t vsz = m->c355.spriteram[(ent << 3) + 5];
                uint16_t pal = m->c355.spriteram[(ent << 3) + 6];
                printf("    sp%02d: w=%04X col=%d pri=%d sz=%d(vis=%d) t0=%04X sw=%d sh=%d flip=%d%d dx=%03X dy=%03X hsz=%04X vsz=%04X p0=(%d,%d)\n",
                       sp, which, s->color, s->pri, s->size, nz_t, t0 & 0xffff, sw, sh,
                       (int)s->flipx, (int)s->flipy, f_dx, f_dy, hsz, vsz,
                       s->size ? (s->x[0] >> 16) : 0, s->size ? (s->y[0] >> 16) : 0);
            }
            printf("  Pal[0x0F00..0x0F0F]:");
            for (int k = 0; k < 16; k++) printf(" %06X", m->c116.palette[0x0F00 + k] & 0xFFFFFFu);
            printf("\n");
        }
        printf("  C148 master levels: vbl=%d pos=%d cpu=%d | slave: vbl=%d pos=%d cpu=%d\n",
               m->c148_master.level.vblank, m->c148_master.level.pos, m->c148_master.level.cpu,
               m->c148_slave.level.vblank, m->c148_slave.level.pos, m->c148_slave.level.cpu);
        printf("  C116 regs: %04X %04X %04X %04X %04X %04X\n",
               m->c116.regs[0], m->c116.regs[1], m->c116.regs[2],
               m->c116.regs[3], m->c116.regs[4], m->c116.regs[5]);
        printf("  Sprites: %d | Non-bg pixels: %d / %d\n",
               m->c355.sprite_count, non_bg, SG_VISIBLE_W * SG_VISIBLE_H);
        printf("  C123 ctrl[0..15]:");
        for (int k = 0; k < 16; k++) printf(" %04X", m->c123.control[k]);
        printf("\n  DPRAM[0..31]:");
        for (int k = 0; k < 32; k++) printf(" %02X", m->dpram[k]);
        printf("\n  DPRAM[32..63]:");
        for (int k = 32; k < 64; k++) printf(" %02X", m->dpram[k]);
        printf("\n  DPRAM[0x100..0x13F]:");
        for (int k = 0x100; k < 0x140; k++) printf(" %02X", m->dpram[k]);
        printf("\n  Sound RAM[0x1000..0x103F]:");
        for (int k = 0x1000; k < 0x1040; k++) printf(" %02X", m->sound.ram[k]);
        printf("\n  Sound RAM[0x135C..0x14FF] non-zero:");
        for (int k = 0x135C; k < 0x1500; k++) {
            if (m->sound.ram[k]) printf(" %04X=%02X", 0x8000 + k, m->sound.ram[k]);
        }
        printf("\n  DPRAM[0x7F0..0x7FF]:");
        for (int k = 0x7F0; k < 0x800; k++) printf(" %02X", m->dpram[k]);
        printf("\n  DPRAM non-zero bytes:");
        for (int k = 0; k < 0x800; k++) {
            if (m->dpram[k]) printf(" %03X=%02X", k, m->dpram[k]);
        }
        int pal_nz = 0;
        for (int k = 0; k < 0x2000; k++) if ((m->c116.palette[k] & 0xFFFFFFu) != 0) pal_nz++;
        int vram_nz = 0;
        for (int k = 0; k < 0x8000; k++) if (m->c123.videoram[k] != 0) vram_nz++;
        printf("\n  C116 non-black pens: %d\n", pal_nz);
        printf("\n  C123 non-zero vram words: %d\n", vram_nz);
        for (int tm = 0; tm < 6; tm++) {
            uint32_t base = (tm < 4) ? (uint32_t)tm * 0x1000u : (tm == 4 ? 0x4008u : 0x4408u);
            uint32_t len = (tm < 4) ? 0x1000u : 0x3F0u;
            int cnt = 0;
            uint16_t sample = 0;
            for (uint32_t k = 0; k < len; k++) {
                if (m->c123.videoram[base + k] != 0) { cnt++; if (!sample) sample = m->c123.videoram[base + k]; }
            }
            printf("    tmap %d (base %04X): %d non-zero (first=%04X)\n", tm, base, cnt, sample);
        }
        printf("  Text layer (0x4008..0x43C0) ASCII:\n");
        for (int row = 0; row < 28; row++) {
            char line[40];
            bool any = false;
            for (int col = 0; col < 36; col++) {
                uint16_t ch = m->c123.videoram[0x4008 + row * 36 + col] & 0xFF;
                if (ch >= 32 && ch < 127) { line[col] = (char)ch; any = true; }
                else line[col] = ' ';
            }
            line[36] = '\0';
            if (any) printf("    %02d: %s\n", row, line);
        }
        if (ppm_path) {
            write_ppm(ppm_path, m->framebuffer, SG_VISIBLE_W, SG_VISIBLE_H);
            printf("  Screenshot guardado en: %s\n", ppm_path);
        }
        printf("Listo.\n");
    }

    sg_machine_free(m);
    free(m);
    return 0;
}
