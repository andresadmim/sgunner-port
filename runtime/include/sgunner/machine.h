#ifndef SGUNNER_MACHINE_H
#define SGUNNER_MACHINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sgunner/rom_set.h"
#include "sgunner/cpu6809.h"
#include "sgunner/ym2151.h"
#include "sgunner/c140.h"
#include "sgunner/m6805.h"

/* Steel Gunner - Namco System 2 native port
 *
 * Hardware emulated:
 *   - 2 x MC68000 @ 12.288 MHz (master + slave), Musashi core
 *   - MC6809E sound CPU @ 2.048 MHz (6809 compatibility mode)
 *   - HD63705Z0 I/O MCU @ 2.048 MHz (FBNeo m6805 port)
 *   - Namco C148 interrupt controllers (master + slave)
 *   - Namco C116 palette / clip / raster IRQ
 *   - Namco C123 tilemaps (4 scrolling + 2 static)
 *   - Namco C355 zooming sprites
 *   - Namco C140 PCM audio + Yamaha YM2151 FM
 *
 * Clocks (from 49.152 MHz OSC):
 *   68000 = OSC/4 = 12.288 MHz   -> 768 cycles/scanline, 202752 cycles/frame
 *   6809  = OSC/24 = 2.048 MHz   -> 128 cycles/line
 *   MCU   = OSC/24 = 2.048 MHz   -> 128 cycles/line
 *   YM2151 = 3.579545 MHz        -> 1 sample per 64 clocks (~55930 Hz)
 *   C140   = OSC/8/288 = 21333 Hz
 *   Pixel  = OSC/8 = 6.144 MHz, 384x264 total (288x224 visible), 60.606 Hz
 */

#define SG_OSC_HZ          49152000ull
#define SG_CPU_HZ          (SG_OSC_HZ / 4)        /* 12.288 MHz 68000 */
#define SG_SOUND_HZ        (SG_OSC_HZ / 24)       /* 2.048 MHz 6809 / MCU */
#define SG_YM2151_HZ       3579545ull             /* YM2151 clock */
#define SG_C140_HZ         (SG_OSC_HZ / 8 / 288)  /* 21333 Hz C140 */

#define SG_VISIBLE_W       288
#define SG_VISIBLE_H       224
#define SG_SCREEN_W        384
#define SG_SCREEN_H        264
#define SG_PIXEL_HZ        (SG_OSC_HZ / 8)        /* 6.144 MHz */
#define SG_REFRESH_HZ      60.6060606060606

#define SG_CYCLES_PER_SCANLINE 768
#define SG_CYCLES_PER_FRAME    202752

/* 68000 memory map regions (byte addresses) */
#define SG_ROM_MASTER_BASE 0x000000
#define SG_ROM_MASTER_SIZE 0x040000
#define SG_RAM_MASTER_BASE 0x100000
#define SG_RAM_MASTER_SIZE 0x010000
#define SG_NVRAM_BASE      0x180000
#define SG_NVRAM_SIZE      0x002000
#define SG_C148_MASTER_BASE 0x1C0000
#define SG_C148_MASTER_SIZE 0x040000
#define SG_DATA_ROM_BASE   0x200000
#define SG_DATA_ROM_SIZE   0x200000
#define SG_VIDEORAM_BASE   0x400000
#define SG_VIDEORAM_SIZE   0x010000
#define SG_CONTROL_BASE    0x420000
#define SG_CONTROL_SIZE    0x000040
#define SG_C116_BASE       0x440000
#define SG_C116_SIZE       0x010000
#define SG_DPRAM_BASE      0x460000
#define SG_DPRAM_SIZE      0x001000
#define SG_C139_RAM_BASE   0x480000
#define SG_C139_RAM_SIZE   0x004000
#define SG_C139_REGS_BASE  0x4A0000
#define SG_C139_REGS_SIZE  0x000010
#define SG_SPRITERAM_BASE  0x800000
#define SG_SPRITERAM_SIZE  0x014200

/* C148 register offsets (relative to C148 base, as 68k word index) */
#define C148_BUS_CTRL      0x04000
#define C148_CPU_IRQ_LEVEL 0x06000
#define C148_EX_IRQ_LEVEL  0x08000
#define C148_POS_IRQ_LEVEL 0x0A000
#define C148_SCI_IRQ_LEVEL 0x0C000
#define C148_VBLANK_LEVEL  0x0E000
#define C148_CPU_IRQ_ASSERT 0x10000
#define C148_CPU_IRQ_ACK   0x16000
#define C148_EX_IRQ_ACK    0x18000
#define C148_POS_IRQ_ACK   0x1A000
#define C148_SCI_IRQ_ACK   0x1C000
#define C148_VBLANK_ACK    0x1E000
#define C148_EXT_R         0x20000
#define C148_EXT1_W        0x22000
#define C148_EXT2_W        0x24000
#define C148_WATCHDOG      0x26000

/* C148 irq levels */
#define C148_IRQ_NONE 0
#define C148_IRQ_CPU  1
#define C148_IRQ_EX   2
#define C148_IRQ_POS  3
#define C148_IRQ_SCI  4
#define C148_IRQ_VBLANK 5

typedef struct {
    uint8_t  data[SG_NVRAM_SIZE];
} SGNvram;

typedef struct {
    uint8_t  cpu;   /* master/slave irq level */
    uint8_t  ex;
    uint8_t  pos;
    uint8_t  sci;
    uint8_t  vblank;
} SGC148Levels;

typedef struct SGC148 {
    /* C148 state (per CPU: master or slave) */
    SGC148Levels level;
    uint8_t      pending; /* bit0:cpu, bit1:ex, bit2:pos, bit3:sci, bit4:vblank */
    uint8_t      bus_reg;

    /* Output callbacks (ext1 -> sound reset, ext2 -> system reset) */
    void (*ext1_w)(bool data);
    void (*ext2_w)(bool data);

    /* Host CPU irq line setter */
    void (*set_irq_line)(int level, int assert); /* assert=1 raise, 0 clear */

    /* Linked C148 (master <-> slave) */
    struct SGC148 *linked;
} SGC148;

typedef struct {
    /* C116 palette RAM: 3 banks x 0x2000 bytes */
    uint8_t ram_r[0x2000];
    uint8_t ram_g[0x2000];
    uint8_t ram_b[0x2000];

    /* 8 x 16-bit registers (big-endian byte access) */
    uint16_t regs[8];

    /* Shadow pen flag (src==0xffe -> dest|=0x800) */
    bool shadows_enabled;

    /* Computed palette: 0x2000 entries, ARGB8888 */
    uint32_t palette[0x2000];
} SGC116;

/* C123 tilemap control */
#define SG_C123_TMAPS 6

typedef struct {
    uint16_t videoram[0x8000];  /* 0x10000 bytes */
    uint16_t control[0x20];     /* 0x40 bytes, word indexed */
    /* runtime tilemap state */
    int      scrollx[SG_C123_TMAPS];
    int      scrolly[SG_C123_TMAPS];
    bool     flip;
    int      palette_offset[SG_C123_TMAPS]; /* per-layer palette base */
} SGC123;

/* C355 sprite tables (offsets are word offsets into spriteram[0]) */
#define SG_C355_SPRITERAM_WORDS 0x10000  /* 0x20000 bytes (includes 0x810000+ mirror/regs) */
#define SG_C355_SPRITELIST_OFF  0x1000   /* sprite list @ word 0x1000 (bytes 0x2000) */
#define SG_C355_CLIPS_OFF       0x1200   /* clip table @ word 0x1200 (bytes 0x2400) */
#define SG_C355_FORMATS_OFF     0x2000   /* format table @ word 0x2000 (bytes 0x4000) */
#define SG_C355_TILES_OFF       0x4000   /* sprite tile data @ word 0x4000 (bytes 0x8000) */
#define SG_C355_MAX_SPRITES     256

typedef struct {
    int32_t  clip[4];   /* x1, x2, y1, y2 */
    int32_t  x[16*16];  /* per-tile x (fixed 16.16) */
    int32_t  y[16*16];
    int32_t  zoomx[16*16];
    int32_t  zoomy[16*16];
    uint16_t tile[16*16];
    uint8_t  pri;
    uint8_t  color;
    bool     flipx, flipy;
    bool     disable;
    int      size;
    uint16_t offset;    /* sprite tile base offset */
} SGC355Sprite;

typedef struct {
    uint16_t spriteram[SG_C355_SPRITERAM_WORDS];
    SGC355Sprite sprites[SG_C355_MAX_SPRITES];
    int      sprite_count;
    /* scroll offsets */
    int16_t  position[2];
    int16_t  scrolloffs[2];
    bool     buffer_enabled;
} SGC355;

/* Sound board */
typedef struct {
    /* Pointer to the loaded ROM set */
    const SGRomSet *rom;
    /* 6809 sound CPU */
    SG6809  cpu;
    /* YM2151 */
    ym2151  opm;
    /* C140 */
    c140_t  c140_chip;
    /* Pointer to shared DPRAM (2KB, owned by SGMachine) */
    uint8_t *dpram;
    /* Sound RAM (0x8000-0x9FFF) */
    uint8_t ram[0x2000];
    /* Sound ROM banking */
    uint8_t sound_bank;
    /* YM2151 timers */
    int     timer_rem[2];
    uint32_t busy_until;
    /* IRQ0 at 120 Hz, C140 INT1 -> FIRQ */
    bool   irq0_pending;
    bool   firq_pending;
    bool   reset_line;
} SGSound;

/* Inputs (light gun + generic controls) */
typedef struct {
    /* Light gun positions (screen coords 0..287, 0..223), from mouse/analog */
    int gun1_x, gun1_y;
    int gun2_x, gun2_y;
    /* Buttons (active low bits in MCU ports) */
    bool p1_start, p2_start;
    bool p1_coin, p2_coin;
    bool p1_service, p2_service;
    bool p1_btn1, p1_btn2;   /* trigger, btn2 */
    bool p2_btn1, p2_btn2;
    /* DIP switches */
    uint8_t dsw;
} SGInput;

/* Main machine state */
typedef struct SGMachine {
    SGRomSet rom;

    /* 68000 contexts (master + slave) */
    void  *ctx_master;
    void  *ctx_slave;
    size_t ctx_size;
    bool  cpu_master;   /* true = master currently active */

    /* RAM / NVRAM / DPRAM */
    uint8_t ram_master[SG_RAM_MASTER_SIZE];
    uint8_t ram_slave[SG_RAM_MASTER_SIZE];
    SGNvram nvram;
    uint8_t dpram[SG_DPRAM_SIZE];   /* 2KB shared */
    uint8_t c139_ram[SG_C139_RAM_SIZE];

    /* C148 master + slave */
    SGC148 c148_master;
    SGC148 c148_slave;

    /* C116, C123, C355 */
    SGC116 c116;
    SGC123 c123;
    SGC355 c355;

    /* Sound board */
    SGSound sound;

    /* HD63705 MCU */
    void   *mcu;
    uint8_t mcu_ram[0x180];   /* 0x0040-0x01BF internal RAM */
    uint8_t mcu_regs[0x40];   /* 0x0000-0x003F internal I/O regs */
    uint8_t mcu_ad_ctrl;      /* 0x0010 A/D control/channel */
    uint8_t mcu_ad_data;      /* 0x0011 A/D latched data */
    uint8_t mcu_ad_complete;  /* A/D conversion state (2=ready,1=ctrl read,0=idle) */
    bool    sys_reset_line;   /* true = slave 68k + MCU held in reset (EXT2_W == 0) */

    /* Video output: ARGB8888 framebuffer (visible area) */
    uint32_t framebuffer[SG_VISIBLE_W * SG_VISIBLE_H];

    /* Inputs */
    SGInput input;

    /* Frame timing */
    uint64_t cycles_master;
    uint64_t cycles_slave;
    uint64_t cycles_mcu;
    uint64_t cycles_sound;

    bool running;
    uint32_t frame_count;
} SGMachine;

/* Machine API */
bool  sg_machine_init(SGMachine *m, const char *rom_path, char *err, size_t err_cap);
void  sg_machine_free(SGMachine *m);
void  sg_machine_reset(SGMachine *m);
void  sg_machine_run_frame(SGMachine *m);

/* Input setters (called by frontend) */
void sg_input_set_mouse(SGMachine *m, int gun, int x, int y);
void sg_input_set_button(SGMachine *m, int player, int btn, bool pressed);
void sg_input_set_start_coin(SGMachine *m, int player, bool start, bool coin);
void sg_input_set_dsw(SGMachine *m, uint8_t dsw);

/* Audio: fill stereo s16 buffer, returns number of frames written */
int sg_machine_get_audio(SGMachine *m, int16_t *buf, int frames);

#endif /* SGUNNER_MACHINE_H */
