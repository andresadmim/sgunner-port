#ifndef SGUNNER_CPU6809_H
#define SGUNNER_CPU6809_H

#include <stdbool.h>
#include <stdint.h>

/* MC6809 / HD6309 CPU core, 6809 compatibility mode (md=0).
 * Copied from ddragon-port cpu6309.c (BSD-3, Sebastian Toyos) and renamed
 * DD6309/dd_ -> SG6809/sg_ for the Steel Gunner port.
 *
 * Supports IRQ (vector 0xFFF8, mask CC_I=0x10) and FIRQ (vector 0xFFF6,
 * mask CC_F=0x40). step() returns cycles consumed.
 */

#define SG_CC_C 0x01u /* Carry */
#define SG_CC_V 0x02u /* Overflow */
#define SG_CC_Z 0x04u /* Zero */
#define SG_CC_N 0x08u /* Negative */
#define SG_CC_I 0x10u /* IRQ mask */
#define SG_CC_H 0x20u /* Half-carry */
#define SG_CC_F 0x40u /* FIRQ mask */
#define SG_CC_E 0x80u /* Entire state saved */

typedef uint8_t (*sg_read8_fn)(void *ctx, uint16_t addr);
typedef void    (*sg_write8_fn)(void *ctx, uint16_t addr, uint8_t val);

typedef struct {
    uint8_t  a, b;       /* 8-bit accumulators (D = A:B) */
    uint8_t  e, f;       /* HD6309 extra accumulators (W = E:F) */
    uint16_t x, y, u, s; /* Index & stack pointers */
    uint16_t pc;         /* Program counter */
    uint16_t v;          /* HD6309 V register */
    uint8_t  dp;         /* Direct page */
    uint8_t  cc;         /* Condition codes */
    uint8_t  md;         /* HD6309 mode register */

    uint64_t cycles;
    uint64_t insn_count;
    bool     irq_pending;
    bool     firq_pending;
    bool     nmi_pending;
    bool     halted;
    uint16_t last_unimpl_op;
    uint16_t last_unimpl_pc;

    sg_read8_fn  read8;
    sg_write8_fn write8;
    void        *bus_ctx;
} SG6809;

static inline uint16_t sg_cpu_get_d(const SG6809 *c) {
    return (uint16_t)(((uint16_t)c->a << 8) | c->b);
}
static inline void sg_cpu_set_d(SG6809 *c, uint16_t v) {
    c->a = (uint8_t)(v >> 8);
    c->b = (uint8_t)(v & 0xFF);
}
static inline uint16_t sg_cpu_get_w(const SG6809 *c) {
    return (uint16_t)(((uint16_t)c->e << 8) | c->f);
}
static inline void sg_cpu_set_w(SG6809 *c, uint16_t v) {
    c->e = (uint8_t)(v >> 8);
    c->f = (uint8_t)(v & 0xFF);
}

void sg_cpu_init(SG6809 *cpu, sg_read8_fn read8, sg_write8_fn write8, void *bus_ctx);
void sg_cpu_reset(SG6809 *cpu);
int  sg_cpu_step(SG6809 *cpu);
void sg_cpu_irq(SG6809 *cpu);
void sg_cpu_firq(SG6809 *cpu);
void sg_cpu_nmi(SG6809 *cpu);

#endif /* SGUNNER_CPU6809_H */
