#ifndef SGUNNER_M68K_GLUE_H
#define SGUNNER_M68K_GLUE_H

#include <stdint.h>

#include "sgunner/machine.h"

/* Musashi 68000 glue for Steel Gunner.
 *
 * Configuration (see m68kconf.h):
 *   - Big-endian 68000 direct memory callbacks
 *   - M68K_EMULATE_INT_ACK ON, int ack callback returns M68K_INT_ACK_AUTOVECTOR
 *   - m68k_init(), m68k_pulse_reset(), m68k_execute(cycles),
 *     m68k_set_irq(level) (level<<8; 0 clears), m68k_end_timeslice(),
 *     m68k_get_context()/m68k_set_context() to swap master/slave.
 *
 * Memory callbacks are 32-bit address / 16-bit data for the 16-bit bus.
 * Byte-wide devices (C116, C148, nvram, dpram) are accessed via word index
 * (addr>>1) with data = low byte of the 68k word, matching MAME's umask16(0x00ff)
 * semantics.
 */

#ifdef __cplusplus
extern "C" {
#endif

/* Set the memory read/write callbacks for a 68k CPU instance.
 * The `which` argument selects master (0) or slave (1) so the same
 * callbacks can route to the right address space. */
void sg_m68k_set_memory_cb(int which);

/* Read/write dispatchers used by Musashi (linked via m68kconf M68K_OPT_SPECIFY_HANDLER
 * or set at runtime with m68k_set_read/write_memory_callback). */
uint32_t sg_m68k_read8(uint32_t address);
uint32_t sg_m68k_read16(uint32_t address);
uint32_t sg_m68k_read32(uint32_t address);
void     sg_m68k_write8(uint32_t address, uint32_t value);
void     sg_m68k_write16(uint32_t address, uint32_t value);
void     sg_m68k_write32(uint32_t address, uint32_t value);

/* Interrupt acknowledge callback: return autovector for the acknowledged level */
int sg_m68k_int_ack(int int_level);

/* Pulse reset on a 68k instance (which: 0 master, 1 slave) */
void sg_m68k_pulse_reset(int which);

/* Execute `cycles` on the currently selected 68k context. */
int  sg_m68k_execute(int cycles);

/* Set IRQ level on the currently selected 68k context (1-7 assert, 0 clear).
 * The value passed to m68k_set_irq is level<<8 per Musashi convention when
 * using set_input_line; here we wrap it. */
void sg_m68k_set_irq(int level);

/* Swap which 68k context is active (0 = master, 1 = slave). */
void sg_m68k_select_cpu(int which);

/* Get/set the active 68k context pointer */
void *sg_m68k_get_context(void);
void  sg_m68k_set_context(void *ctx);

/* Get which 68k is currently selected (0 = master, 1 = slave) */
int sg_m68k_cpu_sel(void);

/* Get the context pointer for master / slave 68k */
void *sg_m68k_ctx_master(void);
void *sg_m68k_ctx_slave(void);

/* Machine init / context management */
void sg_m68k_glue_set_machine(SGMachine *m);
void sg_m68k_glue_alloc_contexts(void);
void sg_m68k_glue_free_contexts(void);

#ifdef __cplusplus
}
#endif

#endif /* SGUNNER_M68K_GLUE_H */
