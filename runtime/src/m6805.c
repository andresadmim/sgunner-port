/*** m6805: Portable 6805/HD63705 emulator (standalone C port from FBNeo)
 *
 * Used for the Namco System 2 HD63705Z0 I/O MCU.
 *
 * Memory callbacks (set by the host before running):
 *   m6805_read_mem(addr)   -> read byte
 *   m6805_write_mem(addr, v) -> write byte
 *   m6805_fetch_op(addr)   -> fetch opcode byte (may equal read_mem)
 *
 * IRQ callback: m6805_irq_cb(line, state) called when an IRQ line is
 * asserted/cleared. The host uses it to update the line state.
 */

#include "sgunner/m6805.h"

#include <stddef.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* Basic types                                                        */
/* ------------------------------------------------------------------ */

typedef uint8_t  UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
typedef int16_t  INT16;
typedef int32_t  INT32;

typedef union {
    UINT32 d;
    struct { UINT8 l; UINT8 h; } b;
    struct { UINT16 l; } w;
} PAIR;

/* ------------------------------------------------------------------ */
/* Configuration                                                      */
/* ------------------------------------------------------------------ */

#define IRQ_LEVEL_DETECT 0
#define M6805_INLINE static

enum {
    SUBTYPE_M6805,
    SUBTYPE_M68705,
    SUBTYPE_HD63705
};

/* ------------------------------------------------------------------ */
/* Registers                                                          */
/* ------------------------------------------------------------------ */

typedef struct {
    INT32  subtype;
    UINT32 sp_mask;
    UINT32 sp_low;
    PAIR   pc;
    PAIR   s;
    UINT8  a;
    UINT8  x;
    UINT8  cc;

    UINT16 pending_interrupts;
    INT32  irq_state[9];
    INT32  nmi_state;
    INT32  nTotalCycles;
    INT32  end_run;
} m6805_Regs;

static m6805_Regs m6805;

#define SUBTYPE	m6805.subtype
#define SP_MASK m6805.sp_mask
#define SP_LOW	m6805.sp_low
#define pPC 	m6805.pc
#define PC		m6805.pc.w.l
#define S		m6805.s.w.l
#define A		m6805.a
#define X		m6805.x
#define CC		m6805.cc

static PAIR ea;
#define EAD ea.d
#define EA  ea.w.l

static int m6805_ICount = 50000;

/* Host callbacks */
m6805_read_cb  m6805_read_mem  = NULL;
m6805_write_cb m6805_write_mem = NULL;
m6805_fetch_cb m6805_fetch_op  = NULL;
static m6805_irq_cb   m6805_irq_callback = NULL;

#define RM(Addr)			(m6805_read_mem  ? m6805_read_mem(Addr)  : 0xFFu)
#define WM(Addr,Value)		do { if (m6805_write_mem) m6805_write_mem((Addr), (Value)); } while (0)
#define M_RDOP(Addr)        (m6805_fetch_op ? m6805_fetch_op(Addr) : RM(Addr))
#define M_RDOP_ARG(Addr)	RM(Addr)

/* macros to tweak the PC and SP */
#define SP_INC	if( ++S > SP_MASK) S = SP_LOW
#define SP_DEC	if( --S < SP_LOW) S = SP_MASK
#define SP_ADJUST(s) ( ( (s) & SP_MASK ) | SP_LOW )

/* macros to access memory */
#define IMMBYTE(b) {b = M_RDOP_ARG(PC++);}
#define IMMWORD(w) {w.d = 0; w.b.h = M_RDOP_ARG(PC); w.b.l = M_RDOP_ARG(PC+1); PC+=2;}
#define SKIPBYTE() {M_RDOP_ARG(PC++);}

#define PUSHBYTE(b) { WM(S, *(b)); SP_DEC; }
#define PUSHWORD(w) { WM(S, (w)->b.l); SP_DEC; WM(S, (w)->b.h); SP_DEC; }
#define PULLBYTE(b) { SP_INC; *(b) = RM(S); }
#define PULLWORD(w) { SP_INC; (w)->b.h = RM(S); SP_INC; (w)->b.l = RM(S); }

/* CC masks */
#define CFLAG 0x01
#define ZFLAG 0x02
#define NFLAG 0x04
#define IFLAG 0x08
#define HFLAG 0x10

#define CLR_NZ	  CC&=~(NFLAG|ZFLAG)
#define CLR_HNZC  CC&=~(HFLAG|NFLAG|ZFLAG|CFLAG)
#define CLR_Z	  CC&=~(ZFLAG)
#define CLR_NZC   CC&=~(NFLAG|ZFLAG|CFLAG)
#define CLR_ZC	  CC&=~(ZFLAG|CFLAG)

#define SET_Z(a)       if(!a) CC|=ZFLAG
#define SET_Z8(a)	   SET_Z((UINT8)a)
#define SET_N8(a)	   CC|=((a&0x80)>>5)
#define SET_H(a,b,r)   CC|=((a^b^r)&0x10)
#define SET_C8(a)	   CC|=((a&0x100)>>8)

static const UINT8 flags8i[256] = {
	0x02,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
	0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
	0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
	0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
	0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
	0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
	0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
	0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
	0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,
	0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,
	0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,
	0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,
	0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,
	0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,
	0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,
	0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04
};
static const UINT8 flags8d[256] = {
	0x02,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
	0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
	0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
	0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
	0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
	0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
	0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
	0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
	0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,
	0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,
	0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,
	0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,
	0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,
	0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,
	0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04,0x04
};
#define SET_FLAGS8I(a)		{CC|=flags8i[(a)&0xff];}
#define SET_FLAGS8D(a)		{CC|=flags8d[(a)&0xff];}

#define SET_NZ8(a)			{SET_N8(a);SET_Z(a);}
#define SET_FLAGS8(a,b,r)	{SET_N8(r);SET_Z8(r);SET_C8(r);}

#define SIGNED(b) ((INT16)((b)&0x80 ? (INT16)((b)|0xFF00) : (INT16)(b)))

#define DIRECT EAD=0;IMMBYTE(ea.b.l)
#define IMM8 EA=PC++
#define EXTENDED IMMWORD(ea)
#define INDEXED EA=X
#define INDEXED1 {EAD=0; IMMBYTE(ea.b.l); EA+=X;}
#define INDEXED2 {IMMWORD(ea); EA+=X;}

#define SEC CC|=CFLAG
#define CLC CC&=~CFLAG
#define SEZ CC|=ZFLAG
#define CLZ CC&=~ZFLAG
#define SEN CC|=NFLAG
#define CLN CC&=~NFLAG
#define SEH CC|=HFLAG
#define CLH CC&=~HFLAG
#define SEI CC|=IFLAG
#define CLI CC&=~IFLAG

#define DIRBYTE(b) {DIRECT;b=RM(EAD);}
#define EXTBYTE(b) {EXTENDED;b=RM(EAD);}
#define IDXBYTE(b) {INDEXED;b=RM(EAD);}
#define IDX1BYTE(b) {INDEXED1;b=RM(EAD);}
#define IDX2BYTE(b) {INDEXED2;b=RM(EAD);}

#define BRANCH(f) { UINT8 t; IMMBYTE(t); if(f) { PC += SIGNED(t); } }

static const unsigned char cycles1[] = {
	/* 0  1  2  3  4  5  6  7  8  9  A  B  C  D  E  F */
	/*0*/ 10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,
	/*1*/  7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7,
	/*2*/  4, 0, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
	/*3*/  6, 0, 0, 6, 6, 0, 6, 6, 6, 6, 6, 6, 0, 6, 6, 0,
	/*4*/  4, 0, 0, 4, 4, 0, 4, 4, 4, 4, 4, 0, 4, 4, 0, 4,
	/*5*/  4, 0, 0, 4, 4, 0, 4, 4, 4, 4, 4, 0, 4, 4, 0, 4,
	/*6*/  7, 0, 0, 7, 7, 0, 7, 7, 7, 7, 7, 0, 7, 7, 0, 7,
	/*7*/  6, 0, 0, 6, 6, 0, 6, 6, 6, 6, 6, 0, 6, 6, 0, 6,
	/*8*/  9, 6, 0,11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	/*9*/  0, 0, 0, 0, 0, 0, 0, 2, 2, 2, 2, 2, 2, 2, 0, 2,
	/*A*/  2, 2, 2, 2, 2, 2, 2, 0, 2, 2, 2, 2, 0, 8, 2, 0,
	/*B*/  4, 4, 4, 4, 4, 4, 4, 5, 4, 4, 4, 4, 3, 7, 4, 5,
	/*C*/  5, 5, 5, 5, 5, 5, 5, 6, 5, 5, 5, 5, 4, 8, 5, 6,
	/*D*/  6, 6, 6, 6, 6, 6, 6, 7, 6, 6, 6, 6, 5, 9, 6, 7,
	/*E*/  5, 5, 5, 5, 5, 5, 5, 6, 5, 5, 5, 5, 4, 8, 5, 6,
	/*F*/  4, 4, 4, 4, 4, 4, 4, 5, 4, 4, 4, 4, 3, 7, 4, 5
};

#define CLEAR_PAIR(p)   p->d = 0

M6805_INLINE void rd_s_handler_b(UINT8 *b) {
	SP_INC;
	*b = RM(S);
}

M6805_INLINE void rd_s_handler_w(PAIR *p) {
	CLEAR_PAIR(p);
	SP_INC;
	p->b.h = RM(S);
	SP_INC;
	p->b.l = RM(S);
}

M6805_INLINE void wr_s_handler_b(UINT8 *b) {
	WM(S, *b);
	SP_DEC;
}

M6805_INLINE void wr_s_handler_w(PAIR *p) {
	WM(S, p->b.l);
	SP_DEC;
	WM(S, p->b.h);
	SP_DEC;
}

M6805_INLINE void RM16(UINT32 Addr, PAIR *p) {
	CLEAR_PAIR(p);
	p->b.h = RM(Addr);
	++Addr;
	p->b.l = RM(Addr);
}

/* ------------------------------------------------------------------ */
/* Interrupt generation                                               */
/* ------------------------------------------------------------------ */

static void Interrupt(void) {
	if ((m6805.pending_interrupts & (1 << HD63705_INT_NMI)) != 0) {
		PUSHWORD(&m6805.pc);
		PUSHBYTE(&m6805.x);
		PUSHBYTE(&m6805.a);
		PUSHBYTE(&m6805.cc);
		SEI;
		if (m6805_irq_callback)
			m6805_irq_callback(0, ASSERT_LINE);
		RM16(0x1ffc, &pPC);
		m6805.pending_interrupts &= ~(1 << HD63705_INT_NMI);
		m6805_ICount -= 11;
		m6805.nTotalCycles += 11;
	}
	else if ((m6805.pending_interrupts & ((1 << M6805_IRQ_LINE) | HD63705_INT_MASK)) != 0) {
		if ((CC & IFLAG) == 0) {
			PUSHWORD(&m6805.pc);
			PUSHBYTE(&m6805.x);
			PUSHBYTE(&m6805.a);
			PUSHBYTE(&m6805.cc);
			SEI;
			if (m6805_irq_callback)
				m6805_irq_callback(0, ASSERT_LINE);

			if (SUBTYPE == SUBTYPE_HD63705) {
				if ((m6805.pending_interrupts & (1 << HD63705_INT_IRQ1)) != 0) {
					m6805.pending_interrupts &= ~(1 << HD63705_INT_IRQ1);
					RM16(0x1ff8, &pPC);
				}
				else if ((m6805.pending_interrupts & (1 << HD63705_INT_IRQ2)) != 0) {
					m6805.pending_interrupts &= ~(1 << HD63705_INT_IRQ2);
					RM16(0x1fec, &pPC);
				}
				else if ((m6805.pending_interrupts & (1 << HD63705_INT_ADCONV)) != 0) {
					m6805.pending_interrupts &= ~(1 << HD63705_INT_ADCONV);
					RM16(0x1fea, &pPC);
				}
				else if ((m6805.pending_interrupts & (1 << HD63705_INT_TIMER1)) != 0) {
					m6805.pending_interrupts &= ~(1 << HD63705_INT_TIMER1);
					RM16(0x1ff6, &pPC);
				}
				else if ((m6805.pending_interrupts & (1 << HD63705_INT_TIMER2)) != 0) {
					m6805.pending_interrupts &= ~(1 << HD63705_INT_TIMER2);
					RM16(0x1ff4, &pPC);
				}
				else if ((m6805.pending_interrupts & (1 << HD63705_INT_TIMER3)) != 0) {
					m6805.pending_interrupts &= ~(1 << HD63705_INT_TIMER3);
					RM16(0x1ff2, &pPC);
				}
				else if ((m6805.pending_interrupts & (1 << HD63705_INT_PCI)) != 0) {
					m6805.pending_interrupts &= ~(1 << HD63705_INT_PCI);
					RM16(0x1ff0, &pPC);
				}
				else if ((m6805.pending_interrupts & (1 << HD63705_INT_SCI)) != 0) {
					m6805.pending_interrupts &= ~(1 << HD63705_INT_SCI);
					RM16(0x1fee, &pPC);
				}
			}
			else {
				RM16(0xfffe - 5, &pPC);
			}
		}
		m6805.pending_interrupts &= ~(1 << M6805_IRQ_LINE);
		m6805_ICount -= 11;
		m6805.nTotalCycles += 11;
	}
}

/* ------------------------------------------------------------------ */
/* Reset                                                              */
/* ------------------------------------------------------------------ */

static void m6805_reset_internal(void) {
	memset(&m6805, 0, sizeof(m6805));
	m6805.subtype = SUBTYPE_M6805;
	SP_MASK = 0x07f;
	SP_LOW = 0x060;
	S = SP_MASK;
	SEI;
	RM16(0xfffe, &pPC);
}

void m6805_init(m6805_irq_cb irq_callback) {
    m6805_irq_callback = irq_callback;
    m6805_reset_internal();
}

void m6805_reset(void) {
	m6805_reset_internal();
}

void hd63705_reset(void) {
	m6805_reset_internal();
	m6805.subtype = SUBTYPE_HD63705;
	SP_MASK = 0x17f;
	SP_LOW = 0x100;
	RM16(0x1ffe, &m6805.pc);
	S = 0x17f;
}

/* ------------------------------------------------------------------ */
/* IRQ line control                                                   */
/* ------------------------------------------------------------------ */

void m6805_set_irq_line(int line, int state) {
	(void)line;
	if (m6805.irq_state[0] == state) return;
	m6805.irq_state[0] = state;
	if (state != CLEAR_LINE)
		m6805.pending_interrupts |= 1 << M6805_IRQ_LINE;
}

void hd63705_set_irq_line(int irqline, int state) {
	if (irqline == HD63705_INT_NMI) {
		if (m6805.nmi_state == state) return;
		m6805.nmi_state = state;
		if (state != CLEAR_LINE)
			m6805.pending_interrupts |= 1 << HD63705_INT_NMI;
	}
	else if (irqline <= HD63705_INT_ADCONV) {
		if (m6805.irq_state[irqline] == state) return;
		m6805.irq_state[irqline] = state;
		if (state != CLEAR_LINE)
			m6805.pending_interrupts |= 1 << irqline;
	}
}

/* ------------------------------------------------------------------ */
/* Ops table                                                          */
/* ------------------------------------------------------------------ */

#include "m6805_ops.inc"

/* ------------------------------------------------------------------ */
/* Run loop                                                           */
/* ------------------------------------------------------------------ */

int m6805_run(int cycles) {
	UINT8 ireg;
	m6805_ICount = cycles;
	S = SP_ADJUST(S);

	m6805.end_run = 0;

	do {
		if (m6805.pending_interrupts != 0) {
			Interrupt();
		}

		ireg = M_RDOP(PC++);

		switch (ireg) {
#include "m6805_ops_dispatch.inc"
		}

		m6805_ICount -= cycles1[ireg];
		m6805.nTotalCycles += cycles1[ireg];
	} while (m6805_ICount > 0 && !m6805.end_run);

	return cycles - m6805_ICount;
}

void m6805_run_end(void) {
	m6805.end_run = 1;
}

uint16_t m6805_get_pc(void) {
	return PC;
}
