#include "sgunner/machine.h"
#include "sgunner/video.h"
#include "sgunner/sound.h"
#include "sgunner/m6805.h"
#include "sgunner/m68k_glue.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "m68k.h"

/* Forward: c148/c139 handlers implemented in video.c */
uint8_t  sg_c148_byte_r(SGMachine *m, uint32_t offset);
void     sg_c148_byte_w(SGMachine *m, uint32_t offset, uint8_t data);
uint8_t  sg_c139_reg_r(SGMachine *m, uint32_t offset);
void     sg_c139_reg_w(SGMachine *m, uint32_t offset, uint8_t data);

/* ------------------------------------------------------------------ */
/* MCU memory callbacks                                               */
/* ------------------------------------------------------------------ */

static SGMachine *sg_mcu_machine = NULL;

static uint8_t mcu_adc_channel(const SGMachine *m, int ch) {
    /* Steel Gunner analog channels (MAME): AN4=gun1 X, AN5=gun2 X, AN6=gun1 Y, AN7=gun2 Y */
    int pos = -1, max = 255;
    switch (ch & 7) {
        case 4: pos = m->input.gun1_x; max = SG_VISIBLE_W - 1; break;
        case 5: pos = m->input.gun2_x; max = SG_VISIBLE_W - 1; break;
        case 6: pos = m->input.gun1_y; max = SG_VISIBLE_H - 1; break;
        case 7: pos = m->input.gun2_y; max = SG_VISIBLE_H - 1; break;
        default: return 0x80;
    }
    int v = pos * 255 / max;
    if (v < 0) v = 0;
    if (v > 255) v = 255;
    return (uint8_t)v;
}

static int sg_mcu_trace = -1;
static long sg_mcu_trace_cnt = 0;
static void mcu_trace(const char *msg, uint16_t addr, uint8_t val) {
    if (sg_mcu_trace < 0) { const char *e = getenv("SG_TRACE_MCU"); sg_mcu_trace = (e && e[0]=='1') ? 1 : 0; }
    if (!sg_mcu_trace || sg_mcu_trace_cnt > 300) return;
    sg_mcu_trace_cnt++;
    fprintf(stderr, "MCU %s %04X = %02X (pc=%04X)\n", msg, addr, val, m6805_get_pc());
}

static uint8_t mcu_read_mem_inner(SGMachine *m, uint16_t addr);

static uint8_t mcu_read_mem(uint16_t addr) {
    SGMachine *m = sg_mcu_machine;
    if (!m) return 0xFF;

    uint8_t rv = mcu_read_mem_inner(m, addr);
    if ((addr == 0x0001 || addr == 0x0002 || addr == 0x0007) && rv != 0xFF)
        mcu_trace("R", addr, rv);
    if (addr >= 0x5000 && addr <= 0x57ff && m->frame_count >= 430 && m->frame_count <= 440) {
        fprintf(stderr, "F%u MCU R %04X = %02X pc=%04X\n", m->frame_count, addr, rv, m6805_get_pc());
    } else if ((addr == 0x0002 || addr == 0x0001 || addr == 0x0007) &&
               ((m->frame_count >= 430 && m->frame_count <= 440))) {
        fprintf(stderr, "F%u MCU R %04X = %02X pc=%04X\n", m->frame_count, addr, rv, m6805_get_pc());
    }
    return rv;
}

static uint8_t mcu_read_mem_inner(SGMachine *m, uint16_t addr) {
    /* 0x0000-0x003F register/RAM */
    if (addr <= 0x003f) {
        switch (addr) {
            case 0x0000: /* MCUA: unused/EEPROM/misc (active low, default 0xFF) */
                return 0xFF;
            case 0x0001: { /* MCUB: P1/P2 start (bits 7,6) + directions (active low) */
                uint8_t v = 0xFF;
                if (m->input.p1_start) v &= ~0x80;
                if (m->input.p2_start) v &= ~0x40;
                return v;
            }
            case 0x0002: { /* MCUC: coins + service (bits 4..7, active low) */
                uint8_t v = 0xFF;
                if (m->input.p1_coin)    v &= ~0x20;
                if (m->input.p2_coin)    v &= ~0x10;
                if (m->input.p2_service) v &= ~0x40;
                if (m->input.p1_service) v &= ~0x80;
                return v;
            }
            case 0x0003: { /* port D: analog threshold bits */
                uint8_t v = 0;
                for (int i = 0; i < 8; i++) {
                    if (mcu_adc_channel(m, i) > 0x7f) v |= (uint8_t)(1u << i);
                }
                return v;
            }
            case 0x0007: { /* MCUH: P1/P2 buttons 1,2 (active low) */
                uint8_t v = 0xFF;
                if (m->input.p1_btn1) v &= ~0x20;
                if (m->input.p2_btn1) v &= ~0x10;
                if (m->input.p1_btn2) v &= ~0x08;
                if (m->input.p2_btn2) v &= ~0x04;
                return v;
            }
            case 0x0010: /* analog ctrl: bit 7 = conversion ready (cleared after ctrl+data read) */
                if (m->mcu_ad_complete == 2) m->mcu_ad_complete = 1;
                return (uint8_t)((m->mcu_ad_complete ? 0x80 : 0) | (m->mcu_ad_ctrl & 0x3f));
            case 0x0011: { /* analog data (latched at conversion start) */
                if (m->mcu_ad_complete == 1) m->mcu_ad_complete = 0;
                return m->mcu_ad_data;
            }
            default:
                return m->mcu_regs[addr];
        }
    }
    /* 0x0040-0x01BF internal RAM */
    if (addr >= 0x0040 && addr <= 0x01bf) return m->mcu_ram[addr - 0x0040];
    /* 0x01C0-0x1FFF internal ROM */
    if (addr >= 0x01c0 && addr <= 0x1fff)
        return m->rom.mcu_internal.data[addr];
    /* 0x2000 DSW */
    if (addr == 0x2000) return m->input.dsw;
    /* 0x3000-0x3003 DI */
    if (addr >= 0x3000 && addr <= 0x3003) return 0xFF;
    /* 0x5000-0x57FF DPRAM */
    if (addr >= 0x5000 && addr <= 0x57ff) return m->dpram[addr - 0x5000];
    /* 0x6000-0x6FFF nop (watchdog) */
    if (addr >= 0x6000 && addr <= 0x6fff) return 0xFF;
    /* 0x8000-0xFFFF external ROM */
    if (addr >= 0x8000 && addr <= 0xffff)
        return m->rom.mcu_external.data[addr - 0x8000];
    return 0xFF;
}

static void mcu_write_mem(uint16_t addr, uint8_t val) {
    SGMachine *m = sg_mcu_machine;
    if (!m) return;
    if (addr <= 0x003f) {
        if (addr == 0x0010) {
            m->mcu_ad_ctrl = (uint8_t)val;
            if (val & 0x40) {
                m->mcu_ad_complete = 2;
                m->mcu_ad_data = mcu_adc_channel(m, (val >> 2) & 7);
                if (val & 0x20) {
                    hd63705_set_irq_line(HD63705_INT_ADCONV, ASSERT_LINE);
                    hd63705_set_irq_line(HD63705_INT_ADCONV, CLEAR_LINE);
                }
            }
            return;
        }
        m->mcu_regs[addr] = val;
        return;
    }
    if (addr >= 0x0040 && addr <= 0x01bf) {
        m->mcu_ram[addr - 0x0040] = val;
        return;
    }
    if (addr >= 0x5000 && addr <= 0x57ff) {
        if (m->frame_count >= 430 && m->frame_count <= 440)
            fprintf(stderr, "F%u MCU W %04X = %02X pc=%04X\n", m->frame_count, addr, val, m6805_get_pc());
        m->dpram[addr - 0x5000] = val; return;
    }
    /* Others: nop */
}

static uint8_t mcu_fetch_op(uint16_t addr) {
    return mcu_read_mem(addr);
}

/* ------------------------------------------------------------------ */
/* Machine init / free / reset                                        */
/* ------------------------------------------------------------------ */

static void c148_master_set_irq(int level, int assert) {
    int prev = sg_m68k_cpu_sel();
    sg_m68k_select_cpu(0);
    sg_m68k_set_irq(assert ? level : 0);
    sg_m68k_select_cpu(prev);
}

static void c148_slave_set_irq(int level, int assert) {
    int prev = sg_m68k_cpu_sel();
    sg_m68k_select_cpu(1);
    sg_m68k_set_irq(assert ? level : 0);
    sg_m68k_select_cpu(prev);
}

static void c148_system_reset(bool run) {
    SGMachine *m = sg_mcu_machine;
    if (!m) return;
    bool reset = !run;
    bool prev = m->sys_reset_line;
    m->sys_reset_line = reset;
    if (reset && !prev) {
        int prev_cpu = sg_m68k_cpu_sel();
        sg_m68k_pulse_reset(1);
        sg_m68k_select_cpu(prev_cpu);
        hd63705_reset();
    }
}

bool sg_machine_init(SGMachine *m, const char *rom_path, char *err, size_t err_cap) {
    if (!m || !rom_path) return false;

    memset(m, 0, sizeof(*m));
    m->input.dsw = 0xFF;
    m->input.gun1_x = SG_VISIBLE_W / 2;
    m->input.gun1_y = SG_VISIBLE_H / 2;
    m->input.gun2_x = SG_VISIBLE_W / 2;
    m->input.gun2_y = SG_VISIBLE_H / 2;

    /* Load ROM set */
    if (!sg_romset_load(&m->rom, rom_path, err, err_cap)) {
        return false;
    }

    /* Copy default NVRAM */
    memcpy(m->nvram.data, m->rom.nvram.data, SG_NVRAM_SIZE);

    /* Allocate Musashi contexts */
    sg_m68k_glue_alloc_contexts();

    /* Set up 68k glue */
    sg_m68k_glue_set_machine(m);
    m->ctx_size = m68k_context_size();
    m->ctx_master = sg_m68k_ctx_master();
    m->ctx_slave  = sg_m68k_ctx_slave();

    /* Initialize both 68000 CPUs and save their contexts */
    sg_m68k_select_cpu(0);
    m68k_init();
    m68k_set_cpu_type(M68K_CPU_TYPE_68000);
    m68k_set_int_ack_callback(sg_m68k_int_ack);
    m68k_pulse_reset();
    m68k_get_context(m->ctx_master);

    sg_m68k_select_cpu(1);
    m68k_init();
    m68k_set_cpu_type(M68K_CPU_TYPE_68000);
    m68k_set_int_ack_callback(sg_m68k_int_ack);
    m68k_pulse_reset();
    m68k_get_context(m->ctx_slave);

    sg_m68k_select_cpu(0);

    /* Video init */
    sg_video_init(m);

    /* Sound init */
    sg_sound_init(m);

    /* MCU init */
    sg_mcu_machine = m;
    m6805_read_mem  = mcu_read_mem;
    m6805_write_mem = mcu_write_mem;
    m6805_fetch_op  = mcu_fetch_op;
    m6805_init(NULL);
    hd63705_reset();

    /* C148 ext callbacks */
    m->c148_master.ext1_w = sg_sound_reset_line;   /* ext1 -> sound CPU reset */
    m->c148_master.ext2_w = c148_system_reset;     /* ext2 -> system reset (slave+MCU) */
    m->c148_master.set_irq_line = c148_master_set_irq;
    m->c148_master.linked = &m->c148_slave;

    m->c148_slave.ext1_w = NULL;
    m->c148_slave.ext2_w = NULL;
    m->c148_slave.set_irq_line = c148_slave_set_irq;
    m->c148_slave.linked = &m->c148_master;

    m->sys_reset_line = true;
    m->running = true;
    return true;
}

void sg_machine_free(SGMachine *m) {
    if (!m) return;
    sg_m68k_glue_free_contexts();
    sg_romset_free(&m->rom);
    memset(m, 0, sizeof(*m));
}

void sg_machine_reset(SGMachine *m) {
    if (!m) return;

    /* Reset both 68k CPUs */
    sg_m68k_select_cpu(0);
    m68k_pulse_reset();
    sg_m68k_select_cpu(1);
    m68k_pulse_reset();
    sg_m68k_select_cpu(0);

    /* Reset sound */
    sg_sound_reset(m);

    /* Reset MCU */
    hd63705_reset();

    /* Reset video */
    sg_video_reset(m);

    /* Clear C148 levels */
    memset(&m->c148_master, 0, sizeof(m->c148_master));
    memset(&m->c148_slave, 0, sizeof(m->c148_slave));
    m->c148_master.linked = &m->c148_slave;
    m->c148_slave.linked = &m->c148_master;
    m->c148_master.ext1_w = sg_sound_reset_line;
    m->c148_master.ext2_w = c148_system_reset;
    m->c148_master.set_irq_line = c148_master_set_irq;
    m->c148_slave.ext1_w = NULL;
    m->c148_slave.ext2_w = NULL;
    m->c148_slave.set_irq_line = c148_slave_set_irq;

    memset(m->mcu_ram, 0, sizeof(m->mcu_ram));
    memset(m->mcu_regs, 0, sizeof(m->mcu_regs));
    m->mcu_ad_ctrl = 0;
    m->mcu_ad_complete = 0;
    m->mcu_ad_data = 0xAA;
    m->sys_reset_line = true;
}

/* ------------------------------------------------------------------ */
/* Frame execution                                                    */
/* ------------------------------------------------------------------ */

void sg_machine_run_frame(SGMachine *m) {
    if (!m || !m->running) return;

    /* Run 264 scanlines per frame, interleaving master 68000, slave 68000, and MCU */
    for (int line = 0; line < SG_SCREEN_H; line++) {
        sg_m68k_select_cpu(0);
        m68k_execute(SG_CYCLES_PER_SCANLINE);

        if (!m->sys_reset_line) {
            sg_m68k_select_cpu(1);
            m68k_execute(SG_CYCLES_PER_SCANLINE);

            m6805_run(128);
        }

        sg_sound_step_cycles(m, 128);

        sg_video_scanline(m, line);

        if (line == 0 || line == 132) {
            sg_sound_irq0();
        }
    }

    sg_m68k_select_cpu(0);

    /* Render video */
    sg_video_render_frame(m);
    m->frame_count++;
}

/* ------------------------------------------------------------------ */
/* Audio                                                              */
/* ------------------------------------------------------------------ */

int sg_machine_get_audio(SGMachine *m, int16_t *buf, int frames) {
    if (!m || !buf) return 0;
    return sg_sound_run_frame(m, buf, frames);
}

/* ------------------------------------------------------------------ */
/* Input                                                              */
/* ------------------------------------------------------------------ */

void sg_input_set_mouse(SGMachine *m, int gun, int x, int y) {
    if (!m) return;
    if (gun == 0) {
        m->input.gun1_x = x;
        m->input.gun1_y = y;
    } else {
        m->input.gun2_x = x;
        m->input.gun2_y = y;
    }
}

void sg_input_set_button(SGMachine *m, int player, int btn, bool pressed) {
    if (!m) return;
    bool *dst = (player == 0) ? &m->input.p1_btn1 : &m->input.p2_btn1;
    if (btn == 0) dst = (player == 0) ? &m->input.p1_btn1 : &m->input.p2_btn1;
    else          dst = (player == 0) ? &m->input.p1_btn2 : &m->input.p2_btn2;
    *dst = pressed;
}

void sg_input_set_start_coin(SGMachine *m, int player, bool start, bool coin) {
    if (!m) return;
    if (player == 0) {
        m->input.p1_start = start;
        m->input.p1_coin = coin;
    } else {
        m->input.p2_start = start;
        m->input.p2_coin = coin;
    }
}

void sg_input_set_dsw(SGMachine *m, uint8_t dsw) {
    if (!m) return;
    m->input.dsw = dsw;
}
