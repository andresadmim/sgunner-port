#ifndef SGUNNER_SOUND_H
#define SGUNNER_SOUND_H

#include <stdbool.h>
#include <stdint.h>

#include "sgunner/machine.h"

/* Sound board: 6809 + YM2151 + C140 */

/* Initialize sound board */
void sg_sound_init(SGMachine *m);

/* Reset sound board */
void sg_sound_reset(SGMachine *m);

/* Step the 6809 sound CPU for a given number of cycles (called per scanline) */
void sg_sound_step_cycles(SGMachine *m, int cycles);

/* Run audio for one frame, filling buf with stereo s16 samples.
 * Returns number of frames written. */
int sg_sound_run_frame(SGMachine *m, int16_t *buf, int frames);

/* 6809 sound CPU memory access */
uint8_t sg_sound_read8(uint16_t addr);
void  sg_sound_write8(uint16_t addr, uint8_t val);

/* Sound CPU bank select (written to 0xC000/0xC001, data>>4 = page) */
void sg_sound_bankselect(uint8_t data);

/* Sound CPU IRQ0 (120 Hz) and C140 INT1 -> FIRQ */
void sg_sound_irq0(void);
void sg_sound_firq(void);

/* Sound CPU reset line (assert/clear via C148 ext1) */
void sg_sound_reset_line(bool assert);

#endif /* SGUNNER_SOUND_H */
