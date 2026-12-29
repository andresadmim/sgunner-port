#ifndef SGUNNER_C140_H
#define SGUNNER_C140_H

#include <stdbool.h>
#include <stdint.h>

/* Namco C140 PCM audio chip - 24 voices, 8-bit compressed / 12-bit signed PCM.
 * Clocked at 21333 Hz (OSC/8/288). Host calls c140_step() per 64-clock tick
 * (~one sample at chip rate) and c140_generate() to mix a stereo frame.
 *
 * Simplified standalone port of MAME c140.cpp (R. Belmont, BSD-3).
 */

#define C140_MAX_VOICE 24
#define C140_REG_SIZE  0x200   /* 24 voices x 16 bytes + timer regs */

typedef struct {
    uint8_t volume_right;
    uint8_t volume_left;
    uint8_t frequency_msb;
    uint8_t frequency_lsb;
    uint8_t bank;
    uint8_t mode;
    uint8_t start_msb;
    uint8_t start_lsb;
    uint8_t end_msb;
    uint8_t end_lsb;
    uint8_t loop_msb;
    uint8_t loop_lsb;
    uint8_t reserved[4];
} c140_voice_regs_t;

typedef struct {
    int  key;
    int  ptoffset;
    int  pos;
    int  lastdt;
    int  prevdt;
    int  dltdt;
    int  rvol;
    int  lvol;
    int  frequency;
    int  bank;
    int  mode;
    int  sample_start;
    int  sample_end;
    int  sample_loop;
} c140_voice_t;

typedef struct {
    uint8_t  reg[C140_REG_SIZE];
    c140_voice_t voi[C140_MAX_VOICE];
    uint32_t pcmtbl[256];

    int32_t baserate;       /* chip clock = 21333 */
    int32_t sample_rate;    /* output rate */

    /* Timer INT1 */
    bool  int1_asserted;
    int   int1_timer_remaining;  /* in c140 ticks (x2 multiplier) */
    bool  int1_timer_enabled;

    /* Host callback: INT1 line to 6809 FIRQ */
    void (*int1_callback)(bool asserted);

    /* C140 ROM region (host-provided, big-endian 16-bit words) */
    const uint8_t *rom;
    size_t rom_size;

    /* Stereo output buffer (accumulated per frame) */
    int32_t mix_left;
    int32_t mix_right;
} c140_t;

void c140_init(c140_t *c);
void c140_reset(c140_t *c);

/* Read/write a register (offset 0..0x1ff) */
uint8_t c140_read(c140_t *c, uint32_t offset);
void  c140_write(c140_t *c, uint32_t offset, uint8_t data);

/* Advance chip by 64 clocks (one sample at chip rate). Returns true if INT1
 * changed state (host should check c140_int1_state()). */
bool c140_step(c140_t *c);

/* Get current INT1 line state */
bool c140_int1_state(const c140_t *c);

/* Generate one stereo sample (s16 left/right) into out[2] */
void c140_generate(c140_t *c, int32_t out[2]);

#endif /* SGUNNER_C140_H */
