#ifndef SGUNNER_YM2151_H
#define SGUNNER_YM2151_H

/* Yamaha YM2151 (OPM) FM sound chip - Sebastian Toyos, BSD-3-Clause.
 * Copied from ddragon-port/tmnt-port and renamed tmn_ -> sg_.
 *
 * One sample is produced every 64 chip clocks. The host keeps total_clocks
 * and calls ym2151_generate() per sample. Timers and busy flag counted in
 * chip clocks; host gets timers through set_timer (clocks to wait, -1 stop).
 */

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define YM2151_CHANNELS  8
#define YM2151_OPERATORS 32

typedef struct
{
	uint32_t phase;
	uint16_t attenuation;           /* 10 bits, 0 the loudest */
	uint8_t stage;                  /* attack, decay, sustain, release */
	uint8_t key;                    /* the key it last took */
	uint8_t keys;                   /* the key from the register (bit 0) and from CSM (bit 2) */
	uint32_t block_frequency;
	int32_t detune;
	uint32_t multiple;              /* x.1 */
	uint32_t step;                  /* the phase step, or STEP_FOLLOWS_LFO */
	uint32_t total_level;
	uint32_t sustain_level;
	uint8_t rates[4];
} ym2151_operator;

typedef struct
{
	int16_t feedback[2];
	int16_t feedback_next;
	ym2151_operator *operators[4];  /* M1, C1, M2, C2 (ymfm's operators 1-4) */
} ym2151_channel;

typedef struct ym2151
{
	uint8_t registers[256];
	uint8_t address;
	uint8_t status;
	uint8_t irq_state;
	uint8_t timer_running[2];
	uint32_t total_clocks;
	uint32_t envelope_counter;
	uint32_t refresh_count;
	uint32_t modified_channels;
	uint32_t active_channels;
	uint32_t lfo_counter;
	uint32_t noise_lfsr;
	uint8_t noise_counter;
	uint8_t noise_state;
	uint8_t lfo_am;
	int16_t lfo_waveforms[4][256];  /* AM in the low byte, PM (signed) in the high one */
	ym2151_operator operators[YM2151_OPERATORS];
	ym2151_channel channels[YM2151_CHANNELS];
	void *host;
	void (*set_timer)(void *host, int timer, int32_t clocks);
	void (*set_busy_end)(void *host, uint32_t clocks);
	bool (*is_busy)(void *host);
	void (*update_irq)(void *host, bool asserted);
} ym2151;

void ym2151_init(ym2151 *chip);
void ym2151_reset(ym2151 *chip);

/* The ports: 0 the address, 1 the data (reads: 1 the status, 0 nothing) */
uint8_t ym2151_read(ym2151 *chip, int offset);
void ym2151_write(ym2151 *chip, int offset, uint8_t data);

/* A timer the host was given ran out */
void ym2151_timer_expired(ym2151 *chip, int timer);

/* The next sample: left and right, 16 bits each, as the chip's DAC gives them */
void ym2151_generate(ym2151 *chip, int32_t out[2]);

#ifdef __cplusplus
}
#endif

#endif /* SGUNNER_YM2151_H */
