#include "sgunner/m68k_glue.h"
#include "sgunner/machine.h"
#include "sgunner/video.h"

#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include "m68k.h"

/* Forward declarations for device handlers implemented in machine.c / video.c */
uint8_t  sg_c148_byte_r(SGMachine *m, uint32_t offset);
void     sg_c148_byte_w(SGMachine *m, uint32_t offset, uint8_t data);
uint8_t  sg_c139_reg_r(SGMachine *m, uint32_t offset);
void     sg_c139_reg_w(SGMachine *m, uint32_t offset, uint8_t data);

/* ------------------------------------------------------------------ */
/* Global state                                                       */
/* ------------------------------------------------------------------ */

static SGMachine *sg_machine = NULL;

/* Which 68k is currently executing: 0 = master, 1 = slave */
static int sg_cpu_sel = 0;

/* Context buffers for master / slave */
static uint8_t *sg_ctx_master = NULL;
static uint8_t *sg_ctx_slave  = NULL;

/* ------------------------------------------------------------------ */
/* Helpers: read/write a byte from the 68k address space              */
/* ------------------------------------------------------------------ */

static uint8_t rd_byte(uint32_t addr) {
    SGMachine *m = sg_machine;
    if (!m) return 0xFF;

    /* Master / slave ROM */
    if (addr < SG_ROM_MASTER_SIZE) {
        const SGRomRegion *rom = sg_cpu_sel == 0 ? &m->rom.master_cpu : &m->rom.slave_cpu;
        return rom->data[addr];
    }

    /* Master / slave private work RAM (64KB each) */
    if (addr >= SG_RAM_MASTER_BASE && addr < SG_RAM_MASTER_BASE + SG_RAM_MASTER_SIZE) {
        uint32_t off = addr - SG_RAM_MASTER_BASE;
        return sg_cpu_sel == 0 ? m->ram_master[off] : m->ram_slave[off];
    }

    /* NVRAM (8KB at 0x180000-0x183FFF, umask16 0x00ff) */
    if (addr >= SG_NVRAM_BASE && addr < SG_NVRAM_BASE + SG_NVRAM_SIZE * 2) {
        return m->nvram.data[(addr - SG_NVRAM_BASE) >> 1];
    }

    /* C148 (word offset) */
    if (addr >= SG_C148_MASTER_BASE && addr < SG_C148_MASTER_BASE + SG_C148_MASTER_SIZE) {
        uint32_t off = (addr - SG_C148_MASTER_BASE) >> 1;
        return sg_c148_byte_r(m, off);
    }

    /* Data ROM */
    if (addr >= SG_DATA_ROM_BASE && addr < SG_DATA_ROM_BASE + SG_DATA_ROM_SIZE) {
        return m->rom.data_rom.data[addr - SG_DATA_ROM_BASE];
    }

    /* Videoram (C123) - word access split into bytes */
    if (addr >= SG_VIDEORAM_BASE && addr < SG_VIDEORAM_BASE + SG_VIDEORAM_SIZE) {
        uint32_t off = (addr - SG_VIDEORAM_BASE) >> 1;
        uint16_t w = sg_c123_videoram_r(m, off);
        return (addr & 1) ? (uint8_t)(w & 0xFF) : (uint8_t)(w >> 8);
    }

    /* Control (C123) */
    if (addr >= SG_CONTROL_BASE && addr < SG_CONTROL_BASE + SG_CONTROL_SIZE) {
        uint32_t off = (addr - SG_CONTROL_BASE) >> 1;
        uint16_t w = sg_c123_control_r(m, off);
        return (addr & 1) ? (uint8_t)(w & 0xFF) : (uint8_t)(w >> 8);
    }

    /* C116 (word offset) */
    if (addr >= SG_C116_BASE && addr < SG_C116_BASE + SG_C116_SIZE) {
        return sg_c116_read(m, (addr - SG_C116_BASE) >> 1);
    }

    /* DPRAM (2KB at 0x460000-0x460FFF, umask16 0x00ff) */
    if (addr >= SG_DPRAM_BASE && addr < SG_DPRAM_BASE + SG_DPRAM_SIZE) {
        return m->dpram[(addr - SG_DPRAM_BASE) >> 1];
    }

    /* C139 RAM */
    if (addr >= SG_C139_RAM_BASE && addr < SG_C139_RAM_BASE + SG_C139_RAM_SIZE) {
        return m->c139_ram[addr - SG_C139_RAM_BASE];
    }

    /* C139 regs */
    if (addr >= SG_C139_REGS_BASE && addr < SG_C139_REGS_BASE + SG_C139_REGS_SIZE) {
        return sg_c139_reg_r(m, addr - SG_C139_REGS_BASE);
    }

    /* C355 spriteram */
    if (addr >= SG_SPRITERAM_BASE && addr < SG_SPRITERAM_BASE + SG_SPRITERAM_SIZE) {
        uint32_t off = (addr - SG_SPRITERAM_BASE) >> 1;
        uint16_t w = sg_c355_spriteram_r(m, off);
        return (addr & 1) ? (uint8_t)(w & 0xFF) : (uint8_t)(w >> 8);
    }

    /* 0x900000-0x90000F is unmapped on Steel Gunner (position registers not wired) */
    if (addr >= 0x900000 && addr <= 0x90000F) {
        return 0xFF;
    }

    /* Key / random (0xA00000-0xA0000F) */
    if (addr >= 0xA00000 && addr <= 0xA0000F) {
        uint32_t off = (addr - 0xA00000) >> 1;
        if (off == 4) return (addr & 1) ? 0x5A : 0x01; /* Steel Gunner ID = 0x015A */
        return (uint8_t)(rand() & 0xFF);
    }

    return 0xFF;
}

static void wr_byte(uint32_t addr, uint8_t data) {
    SGMachine *m = sg_machine;
    if (!m) return;

    /* Master / slave private work RAM (64KB each) */
    if (addr >= SG_RAM_MASTER_BASE && addr < SG_RAM_MASTER_BASE + SG_RAM_MASTER_SIZE) {
        uint32_t off = addr - SG_RAM_MASTER_BASE;
        if (sg_cpu_sel == 0) m->ram_master[off] = data;
        else                 m->ram_slave[off] = data;
        return;
    }

    /* NVRAM (8KB at 0x180000-0x183FFF, umask16 0x00ff) */
    if (addr >= SG_NVRAM_BASE && addr < SG_NVRAM_BASE + SG_NVRAM_SIZE * 2) {
        if (addr & 1) m->nvram.data[(addr - SG_NVRAM_BASE) >> 1] = data;
        return;
    }

    /* C148 (word offset) */
    if (addr >= SG_C148_MASTER_BASE && addr < SG_C148_MASTER_BASE + SG_C148_MASTER_SIZE) {
        if (addr & 1) {
            uint32_t off = (addr - SG_C148_MASTER_BASE) >> 1;
            sg_c148_byte_w(m, off, data);
        }
        return;
    }

    /* Videoram (C123) - RMW word */
    if (addr >= SG_VIDEORAM_BASE && addr < SG_VIDEORAM_BASE + SG_VIDEORAM_SIZE) {
        uint32_t off = (addr - SG_VIDEORAM_BASE) >> 1;
        uint16_t w = sg_c123_videoram_r(m, off);
        if (addr & 1) w = (w & 0xFF00) | data;
        else          w = (w & 0x00FF) | ((uint16_t)data << 8);
        sg_c123_videoram_w(m, off, w);
        return;
    }

    /* Control (C123) - RMW word */
    if (addr >= SG_CONTROL_BASE && addr < SG_CONTROL_BASE + SG_CONTROL_SIZE) {
        uint32_t off = (addr - SG_CONTROL_BASE) >> 1;
        uint16_t w = sg_c123_control_r(m, off);
        if (addr & 1) w = (w & 0xFF00) | data;
        else          w = (w & 0x00FF) | ((uint16_t)data << 8);
        sg_c123_control_w(m, off, w);
        return;
    }

    /* C116 (word offset) */
    if (addr >= SG_C116_BASE && addr < SG_C116_BASE + SG_C116_SIZE) {
        if (addr & 1) {
            sg_c116_write(m, (addr - SG_C116_BASE) >> 1, data);
        }
        return;
    }

    /* DPRAM (2KB at 0x460000-0x460FFF, umask16 0x00ff) */
    if (addr >= SG_DPRAM_BASE && addr < SG_DPRAM_BASE + SG_DPRAM_SIZE) {
        if (addr & 1) {
            if ((m->frame_count >= 430 && m->frame_count <= 440) ||
                (m->frame_count >= 1080 && m->frame_count <= 1120))
                fprintf(stderr, "F%u 68k%d W DPRAM %03X = %02X\n", m->frame_count, sg_cpu_sel, (addr - SG_DPRAM_BASE) >> 1, data);
            m->dpram[(addr - SG_DPRAM_BASE) >> 1] = data;
        }
        return;
    }

    /* C139 RAM */
    if (addr >= SG_C139_RAM_BASE && addr < SG_C139_RAM_BASE + SG_C139_RAM_SIZE) {
        m->c139_ram[addr - SG_C139_RAM_BASE] = data;
        return;
    }

    /* C139 regs */
    if (addr >= SG_C139_REGS_BASE && addr < SG_C139_REGS_BASE + SG_C139_REGS_SIZE) {
        sg_c139_reg_w(m, addr - SG_C139_REGS_BASE, data);
        return;
    }

    /* C355 spriteram - RMW word */
    if (addr >= SG_SPRITERAM_BASE && addr < SG_SPRITERAM_BASE + SG_SPRITERAM_SIZE) {
        uint32_t off = (addr - SG_SPRITERAM_BASE) >> 1;
        uint16_t w = sg_c355_spriteram_r(m, off);
        if (addr & 1) w = (w & 0xFF00) | data;
        else          w = (w & 0x00FF) | ((uint16_t)data << 8);
        sg_c355_spriteram_w(m, off, w);
        return;
    }

    /* 0x900000-0x90000F is unmapped on Steel Gunner */
    if (addr >= 0x900000 && addr <= 0x90000F) {
        return;
    }

    /* Key writes: no-op for sgunner */
}

/* ------------------------------------------------------------------ */
/* Musashi memory callbacks                                           */
/* ------------------------------------------------------------------ */

/* These are the global functions Musashi calls directly (m68k.c links
 * to m68k_read_memory_8/16/32 and m68k_write_memory_8/16/32). */

uint32_t m68k_read_memory_8(uint32_t address) {
    return rd_byte(address);
}

uint32_t m68k_read_memory_16(uint32_t address) {
    return (uint32_t)((rd_byte(address) << 8) | rd_byte((uint32_t)(address + 1)));
}

uint32_t m68k_read_memory_32(uint32_t address) {
    return (uint32_t)((rd_byte(address) << 24) |
                      (rd_byte((uint32_t)(address + 1)) << 16) |
                      (rd_byte((uint32_t)(address + 2)) << 8) |
                      rd_byte((uint32_t)(address + 3)));
}

void m68k_write_memory_8(uint32_t address, uint32_t value) {
    wr_byte(address, (uint8_t)value);
}

void m68k_write_memory_16(uint32_t address, uint32_t value) {
    wr_byte(address, (uint8_t)(value >> 8));
    wr_byte((uint32_t)(address + 1), (uint8_t)value);
}

void m68k_write_memory_32(uint32_t address, uint32_t value) {
    wr_byte(address, (uint8_t)(value >> 24));
    wr_byte((uint32_t)(address + 1), (uint8_t)(value >> 16));
    wr_byte((uint32_t)(address + 2), (uint8_t)(value >> 8));
    wr_byte((uint32_t)(address + 3), (uint8_t)value);
}

void m68k_write_memory_32_pd(uint32_t address, uint32_t value) {
    m68k_write_memory_16((uint32_t)(address + 2), value >> 16);
    m68k_write_memory_16(address, (uint16_t)value);
}

/* Immediate / PC-relative / disassembler reads use the same bus */
uint32_t m68k_read_immediate_16(uint32_t address) { return m68k_read_memory_16(address); }
uint32_t m68k_read_immediate_32(uint32_t address) { return m68k_read_memory_32(address); }
uint32_t m68k_read_pcrelative_8(uint32_t address)  { return m68k_read_memory_8(address); }
uint32_t m68k_read_pcrelative_16(uint32_t address) { return m68k_read_memory_16(address); }
uint32_t m68k_read_pcrelative_32(uint32_t address) { return m68k_read_memory_32(address); }
uint32_t m68k_read_disassembler_8(uint32_t address)  { return m68k_read_memory_8(address); }
uint32_t m68k_read_disassembler_16(uint32_t address) { return m68k_read_memory_16(address); }
uint32_t m68k_read_disassembler_32(uint32_t address) { return m68k_read_memory_32(address); }

/* ------------------------------------------------------------------ */
/* Interrupt acknowledge                                              */
/* ------------------------------------------------------------------ */

int sg_m68k_int_ack(int int_level) {
    /* Autovector: vector = 0x18 + level */
    (void)int_level;
    return M68K_INT_ACK_AUTOVECTOR;
}

/* ------------------------------------------------------------------ */
/* CPU selection / context switching                                  */
/* ------------------------------------------------------------------ */

int sg_m68k_cpu_sel(void) {
    return sg_cpu_sel;
}

void *sg_m68k_ctx_master(void) {
    return sg_ctx_master;
}

void *sg_m68k_ctx_slave(void) {
    return sg_ctx_slave;
}

void sg_m68k_select_cpu(int which) {
    if (which == sg_cpu_sel) return;
    if (sg_ctx_master && sg_ctx_slave) {
        m68k_get_context(sg_cpu_sel == 0 ? sg_ctx_master : sg_ctx_slave);
        sg_cpu_sel = which;
        m68k_set_context(sg_cpu_sel == 0 ? sg_ctx_master : sg_ctx_slave);
    } else {
        sg_cpu_sel = which;
    }
}

void sg_m68k_pulse_reset(int which) {
    sg_m68k_select_cpu(which);
    m68k_pulse_reset();
}

int sg_m68k_execute(int cycles) {
    return m68k_execute(cycles);
}

void sg_m68k_set_irq(int level) {
    m68k_set_irq((unsigned int)level);
}

void *sg_m68k_get_context(void) {
    if (sg_cpu_sel == 0) return sg_ctx_master;
    return sg_ctx_slave;
}

void sg_m68k_set_context(void *ctx) {
    m68k_set_context(ctx);
    if (ctx == sg_ctx_master) sg_cpu_sel = 0;
    else                     sg_cpu_sel = 1;
}

/* ------------------------------------------------------------------ */
/* Initialization                                                     */
/* ------------------------------------------------------------------ */

void sg_m68k_glue_set_machine(SGMachine *m) {
    sg_machine = m;
}

void sg_m68k_glue_alloc_contexts(void) {
    unsigned int sz = m68k_context_size();
    sg_ctx_master = (uint8_t *)malloc(sz);
    sg_ctx_slave  = (uint8_t *)malloc(sz);
    if (sg_ctx_master) memset(sg_ctx_master, 0, sz);
    if (sg_ctx_slave)  memset(sg_ctx_slave, 0, sz);
}

void sg_m68k_glue_free_contexts(void) {
    free(sg_ctx_master);
    free(sg_ctx_slave);
    sg_ctx_master = NULL;
    sg_ctx_slave  = NULL;
}
