#ifndef SGUNNER_M6805_H
#define SGUNNER_M6805_H

#include <stdbool.h>
#include <stdint.h>

/* HD63705Z0 / MC6805 emulator, ported from FBNeo m6805 (single-file table-driven)
 * to standalone C for the Namco System 2 I/O MCU.
 *
 * Public API (MAME/FBNeo compatible naming):
 *   m6805_init       - set irq callback
 *   m6805_reset      - full reset
 *   hd63705_reset    - HD63705-specific reset (sp mask 0x17f, boot vector 0x1ffe)
 *   m6805_run(cycles) - execute until icount expires, returns cycles consumed
 *   m6805_run_end     - force end of run loop
 *   hd63705_set_irq_line(line, state) - assert/clear an irq line
 *   m6805_read / m6805_write - memory bus access (host overrides RM/WM)
 *   m6805_fetch        - opcode fetch (host can override)
 *
 * MCU memory map (Namco System 2):
 *   0x0000-0x003F register/RAM  (0x0001 MCUB, 0x0002 MCUC, 0x0003 port D,
 *                                0x0007 MCUH, 0x0010 analog ctrl, 0x0011 analog data)
 *   0x0040-0x01BF internal RAM
 *   0x01C0-0x1FFF internal ROM sys2mcpu.bin
 *   0x2000         DSW (default 0xFF)
 *   0x3000-0x3003  DI (0xFF)
 *   0x5000-0x57FF  DPRAM
 *   0x6000-0x6FFF  nop read (watchdog)
 *   0x8000-0xFFFF  external ROM sys2c65c.bin
 */

#ifdef __cplusplus
extern "C" {
#endif

/* IRQ lines for HD63705 */
#define M6805_IRQ_LINE		0
#define HD63705_INT_IRQ1   0
#define HD63705_INT_IRQ2   1
#define HD63705_INT_TIMER1 2
#define HD63705_INT_TIMER2 3
#define HD63705_INT_TIMER3 4
#define HD63705_INT_PCI    5
#define HD63705_INT_SCI    6
#define HD63705_INT_ADCONV 7
#define HD63705_INT_NMI    8

#define HD63705_INT_MASK			0x1ff

#define CLEAR_LINE 0
#define ASSERT_LINE 1
#define HOLD_LINE  2

typedef void (*m6805_irq_cb)(int irqline, int state);
typedef uint8_t (*m6805_read_cb)(uint16_t addr);
typedef void    (*m6805_write_cb)(uint16_t addr, uint8_t val);
typedef uint8_t (*m6805_fetch_cb)(uint16_t addr);

void m6805_init(m6805_irq_cb irq_callback);
void m6805_reset(void);
void hd63705_reset(void);
void hd63705_set_irq_line(int irqline, int state);
int  m6805_run(int cycles);
void m6805_run_end(void);
uint16_t m6805_get_pc(void);

/* Memory bus - host sets these before running */
extern m6805_read_cb  m6805_read_mem;
extern m6805_write_cb m6805_write_mem;
extern m6805_fetch_cb m6805_fetch_op;

#ifdef __cplusplus
}
#endif

#endif /* SGUNNER_M6805_H */
