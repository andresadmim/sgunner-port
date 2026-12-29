#include "sgunner/sound.h"
#include "sgunner/machine.h"
#include "sgunner/ym2151.h"
#include "sgunner/c140.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>

#define SG_SOUND_RATE 48000

/* Sound board state (singleton) */
static SGSound *sg_snd = NULL;
static int sg_trace = -1;
static long sg_trace_count = 0;

static void snd_trace(const char *fmt, ...) {
    if (sg_trace < 0) {
        const char *e = getenv("SG_TRACE_SOUND");
        sg_trace = (e && e[0] == '1') ? 1 : 0;
    }
    if (!sg_trace || sg_trace_count > 5000) return;
    sg_trace_count++;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}

/* 6809 sound CPU read/write */
static uint8_t sound_read8(void *ctx, uint16_t addr) {
    SGSound *s = (SGSound *)ctx;
    if (addr < 0x4000) {
        /* Banked ROM: 16KB pages from sound_cpu (0x20000 = 8 pages) */
        size_t off = (size_t)s->sound_bank * 0x4000 + (size_t)addr;
        if (s->rom && off < s->rom->sound_cpu.size)
            return s->rom->sound_cpu.data[off];
        return 0xFF;
    }
    if (addr >= 0x4000 && addr <= 0x4001) {
        /* YM2151: bit0 = address/data */
        uint8_t v = ym2151_read(&s->opm, addr & 1);
        snd_trace("SND R OPM %04X -> %02X (pc=%04X)\n", addr, v, s->cpu.pc);
        return v;
    }
    if (addr >= 0x5000 && addr <= 0x6fff) {
        /* C140: offset & 0x1ff */
        uint32_t off = (uint32_t)(addr & 0x1ff);
        return c140_read(&s->c140_chip, off);
    }
    if (addr >= 0x7000 && addr <= 0x7fff) {
        /* DPRAM: byte addr & 0x7ff */
        return s->dpram ? s->dpram[addr & 0x7ff] : 0xFF;
    }
    if (addr >= 0x8000 && addr <= 0x9fff) {
        /* RAM */
        return s->ram[addr - 0x8000];
    }
    if (addr >= 0xc000 && addr <= 0xffff) {
        /* Fixed ROM page 0 (offset 0..0x3fff) */
        size_t off = (size_t)(addr - 0xc000);
        if (s->rom && off < s->rom->sound_cpu.size)
            return s->rom->sound_cpu.data[off];
        return 0xFF;
    }
    return 0xFF;
}

static void sound_write8(void *ctx, uint16_t addr, uint8_t val) {
    SGSound *s = (SGSound *)ctx;
    if (addr >= 0x4000 && addr <= 0x4001) {
        snd_trace("SND W OPM %04X = %02X (pc=%04X)\n", addr, val, s->cpu.pc);
        ym2151_write(&s->opm, addr & 1, val);
        return;
    }
    if (addr >= 0x5000 && addr <= 0x6fff) {
        uint32_t off = (uint32_t)(addr & 0x1ff);
        snd_trace("SND W C140 %03X = %02X (pc=%04X)\n", off, val, s->cpu.pc);
        c140_write(&s->c140_chip, off, val);
        return;
    }
    if (addr >= 0x7000 && addr <= 0x7fff) {
        if (val != 0 || (addr & 0x7ff) == 0x3a || (addr & 0x7ff) == 0x3b)
            snd_trace("SND W DPRAM %03X = %02X (pc=%04X)\n", addr & 0x7ff, val, s->cpu.pc);
        if (s->dpram) s->dpram[addr & 0x7ff] = val;
        return;
    }
    if (addr >= 0x8000 && addr <= 0x9fff) {
        s->ram[addr - 0x8000] = val;
        return;
    }
    if (addr >= 0xc000 && addr <= 0xffff) {
        if (addr == 0xc000 || addr == 0xc001) {
            snd_trace("SND W BANK %04X = %02X (pc=%04X)\n", addr, val, s->cpu.pc);
            sg_sound_bankselect(val);
        }
        return;
    }
    if (addr == 0xd001) {
        /* watchdog nop */
        return;
    }
}

/* YM2151 host callbacks */
static void opm_set_timer(void *host, int timer, int32_t clocks) {
    SGSound *s = (SGSound *)host;
    s->timer_rem[timer & 1] = clocks;
}

static void opm_set_busy_end(void *host, uint32_t clocks) {
    SGSound *s = (SGSound *)host;
    s->busy_until = s->opm.total_clocks + clocks;
}

static bool opm_is_busy(void *host) {
    /* s->opm.total_clocks only advances in sg_sound_run_frame() after all
     * 264 scanlines, so returning true here stalls the 6809 sound CPU for
     * the entire rest of the frame after a single YM2151 register write. */
    (void)host;
    return false;
}

static void opm_update_irq(void *host, bool asserted) {
    /* YM2151 IRQ not connected to 6809 in sgunner */
    (void)host;
    (void)asserted;
}

static void c140_int1_cb(bool asserted) {
    static bool prev = false;
    if (asserted && !prev) {
        sg_sound_firq();
    }
    prev = asserted;
}

void sg_sound_init(SGMachine *m) {
    SGSound *s = &m->sound;
    memset(s, 0, sizeof(*s));
    sg_snd = s;
    s->rom = &m->rom;
    s->dpram = m->dpram;

    /* YM2151 (embedded in struct) */
    s->opm.host = s;
    s->opm.set_timer = opm_set_timer;
    s->opm.set_busy_end = opm_set_busy_end;
    s->opm.is_busy = opm_is_busy;
    s->opm.update_irq = opm_update_irq;
    ym2151_init(&s->opm);

    /* C140 (embedded in struct) */
    c140_init(&s->c140_chip);
    s->c140_chip.sample_rate = SG_SOUND_RATE;
    s->c140_chip.int1_callback = c140_int1_cb;
    s->c140_chip.rom = m->rom.c140_rom.data;
    s->c140_chip.rom_size = m->rom.c140_rom.size;

    /* 6809 sound CPU */
    sg_cpu_init(&s->cpu, sound_read8, sound_write8, s);

    s->sound_bank = 0;
    s->timer_rem[0] = -1;
    s->timer_rem[1] = -1;
    s->busy_until = 0;

    sg_sound_reset(m);
}

void sg_sound_reset(SGMachine *m) {
    SGSound *s = &m->sound;
    memset(s->ram, 0, sizeof(s->ram));
    s->timer_rem[0] = -1;
    s->timer_rem[1] = -1;
    s->busy_until = 0;
    ym2151_reset(&s->opm);
    c140_reset(&s->c140_chip);
    s->sound_bank = 0;
    sg_cpu_reset(&s->cpu);
    s->irq0_pending = false;
    s->firq_pending = false;
    s->reset_line = true;
}

void sg_sound_bankselect(uint8_t data) {
    if (!sg_snd) return;
    sg_snd->sound_bank = (uint8_t)((data >> 4) & 7);
}

void sg_sound_irq0(void) {
    if (!sg_snd || sg_snd->reset_line) return;
    snd_trace("SND IRQ0 pc=%04X\n", sg_snd->cpu.pc);
    sg_snd->irq0_pending = true;
    sg_cpu_irq(&sg_snd->cpu);
}

void sg_sound_firq(void) {
    if (!sg_snd || sg_snd->reset_line) return;
    snd_trace("SND FIRQ pc=%04X\n", sg_snd->cpu.pc);
    sg_snd->firq_pending = true;
    sg_cpu_firq(&sg_snd->cpu);
}

void sg_sound_step_cycles(SGMachine *m, int cycles) {
    if (!m || m->sound.reset_line) return;
    int cyc = 0;
    while (cyc < cycles) {
        cyc += sg_cpu_step(&m->sound.cpu);
    }
    /* C140 runs at 21333 Hz (352 ticks / 264 scanlines = exactly 4/3 ticks/line) */
    static int c140_accum = 0;
    c140_accum += 4;
    while (c140_accum >= 3) {
        c140_accum -= 3;
        c140_step(&m->sound.c140_chip);
    }
}

/* Sound CPU reset line: ext1_w passes active-high enable (false = reset, true = run) */
void sg_sound_reset_line(bool run) {
    if (!sg_snd) return;
    bool reset = !run;
    bool prev = sg_snd->reset_line;
    snd_trace("SND RESET_LINE run=%d prev_reset=%d\n", (int)run, (int)prev);
    sg_snd->reset_line = reset;
    if (reset && !prev)
        sg_cpu_reset(&sg_snd->cpu);
}

static inline int16_t clamp16(int32_t v) {
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return (int16_t)v;
}

int sg_sound_run_frame(SGMachine *m, int16_t *buf, int frames) {
    SGSound *s = &m->sound;
    if (!buf || frames <= 0) return 0;

    /* YM2151 native sample rate on Namco System 2: 3,579,545 Hz / 64 = 55,930.39 Hz.
     * Step the chip at its native rate and downsample to SG_SOUND_RATE (48,000 Hz)
     * so FM pitch and timers match the arcade hardware. */
    static double opm_accum = 0.0;
    static int32_t fm_last[2] = { 0, 0 };
    const double opm_rate = 3579545.0 / 64.0;

    for (int i = 0; i < frames; i++) {
        opm_accum += opm_rate;
        while (opm_accum >= (double)SG_SOUND_RATE) {
            opm_accum -= (double)SG_SOUND_RATE;
            s->opm.total_clocks += 64;
            for (int t = 0; t < 2; t++) {
                if (s->timer_rem[t] >= 0) {
                    s->timer_rem[t] -= 64;
                    if (s->timer_rem[t] <= 0) {
                        s->timer_rem[t] = -1;
                        ym2151_timer_expired(&s->opm, t);
                    }
                }
            }
            ym2151_generate(&s->opm, fm_last);
        }

        int32_t c140_out[2] = { 0, 0 };
        c140_generate(&s->c140_chip, c140_out);

        int32_t l = (int32_t)(fm_last[0] * 4.00 + c140_out[0] * 3.00);
        int32_t r = (int32_t)(fm_last[1] * 4.00 + c140_out[1] * 3.00);

        buf[i * 2 + 0] = clamp16(l);
        buf[i * 2 + 1] = clamp16(r);
    }

    return frames;
}
