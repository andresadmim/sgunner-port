#include "sgunner/c140.h"
#include "sgunner/machine.h"

#include <string.h>

/* pcmtbl: 8-bit compressed PCM decode table (verified from MAME/Wii VC) */
static void build_pcmtbl(uint32_t tbl[256]) {
    for (int i = 0; i < 256; i++) {
        int j = (int8_t)i;
        int8_t s1 = (int8_t)(j & 7);
        int8_t s2 = (int8_t)((abs(j >> 3)) & 31);

        uint32_t v = (0x80u << s1) & 0xff00u;
        v += (uint32_t)(s2 << (s1 ? (s1 + 3) : 4));

        if (j < 0) v = (~v + 1) & 0xffffu; /* negate 16-bit */
        tbl[i] = v;
    }
}

void c140_init(c140_t *c) {
    memset(c, 0, sizeof(*c));
    build_pcmtbl(c->pcmtbl);
    for (int i = 0; i < C140_MAX_VOICE; i++)
        c->voi[i].key = 0;
    c->baserate = (int32_t)SG_C140_HZ;
    c->sample_rate = c->baserate;
}

void c140_reset(c140_t *c) {
    memset(c->reg, 0, sizeof(c->reg));
    for (int i = 0; i < C140_MAX_VOICE; i++) {
        c->voi[i].key = 0;
        c->voi[i].ptoffset = 0;
        c->voi[i].pos = 0;
        c->voi[i].lastdt = 0;
        c->voi[i].prevdt = 0;
        c->voi[i].dltdt = 0;
        c->voi[i].rvol = 0;
        c->voi[i].lvol = 0;
        c->voi[i].frequency = 0;
        c->voi[i].bank = 0;
        c->voi[i].mode = 0;
        c->voi[i].sample_start = 0;
        c->voi[i].sample_end = 0;
        c->voi[i].sample_loop = 0;
    }
    c->int1_asserted = false;
    c->int1_timer_remaining = 0;
    c->int1_timer_enabled = false;
    c->mix_left = 0;
    c->mix_right = 0;
}

uint8_t c140_read(c140_t *c, uint32_t offset) {
    offset &= 0x1ff;
    uint8_t data = c->reg[offset];

    if ((offset & 0xf) == 0x5 && offset < 0x180) {
        /* keyon status read */
        const c140_voice_t *v = &c->voi[offset >> 4];
        data = (uint8_t)((v->key ? 0x40 : 0x00) | (c->reg[offset] & 0x3f));
    }
    else if (offset == 0x1f8) {
        data = (uint8_t)(c->reg[0x1f8] + 1);
    }

    return data;
}

void c140_write(c140_t *c, uint32_t offset, uint8_t data) {
    offset &= 0x1ff;
    c->reg[offset] = data;

    if (offset < 0x180) {
        const uint8_t ch = offset >> 4;
        c140_voice_t *v = &c->voi[ch];

        if ((offset & 0xf) == 0x5) {
            if (data & 0x80 || (data & 0x40 && v->key)) {
                const c140_voice_regs_t *vreg = (const c140_voice_regs_t *)&c->reg[offset & 0x1f0];
                v->key = 1;
                v->ptoffset = 0;
                v->pos = 0;
                v->lastdt = 0;
                v->prevdt = 0;
                v->dltdt = 0;
                v->bank = vreg->bank;
                v->mode = data;
                v->sample_loop = (vreg->loop_msb << 8) | vreg->loop_lsb;
                v->sample_start = (vreg->start_msb << 8) | vreg->start_lsb;
                v->sample_end = (vreg->end_msb << 8) | vreg->end_lsb;
            }
            else {
                v->key = 0;
            }
        }
    }
    else switch (offset) {
        case 0x1f8:
            /* timer reload value (written, read back +1) */
            break;

        case 0x1fa:
            c->int1_asserted = false;
            if (c->reg[0x1fe] & 0x01)
                c->int1_timer_remaining = (c->reg[0x1f8] + 1) * 2;
            break;

        case 0x1fe:
            if (data & 0x01) {
                if (!c->int1_timer_enabled)
                    c->int1_asserted = true;
                c->int1_timer_enabled = true;
            }
            else {
                c->int1_asserted = false;
                c->int1_timer_enabled = false;
                c->int1_timer_remaining = 0;
            }
            break;

        default:
            break;
    }

    if (c->int1_callback)
        c->int1_callback(c->int1_asserted);
}

bool c140_step(c140_t *c) {
    /* Advance by one C140 sample tick (21333 Hz).
     * Decrement INT1 timer if running. */
    bool changed = false;

    if (c->int1_timer_enabled && c->int1_timer_remaining > 0) {
        c->int1_timer_remaining -= 1;
        if (c->int1_timer_remaining <= 0) {
            c->int1_timer_remaining = 0;
            if (!c->int1_asserted) {
                c->int1_asserted = true;
                changed = true;
            }
        }
    }

    if (changed && c->int1_callback)
        c->int1_callback(c->int1_asserted);

    return changed;
}

bool c140_int1_state(const c140_t *c) {
    return c->int1_asserted;
}

/* find_sample: compute byte offset of sample data (8-bit C140 ROMs on Namco System 2).
 * System 2 voice ROMs are two 512KB chips (sn_voi1.3m at 0x000000, sn_voi2.3l at 0x080000):
 * bits 2..0 select the 64KB bank within a chip, and bit 5 (0x20) selects chip 2. */
static uint32_t find_sample(c140_t *c, int adrs, int bank) {
    uint32_t bank_idx = ((uint32_t)(bank & 0x20) >> 2) | (uint32_t)(bank & 0x07);
    uint32_t byte_addr = (bank_idx << 16) + (uint32_t)(adrs & 0xffff);
    if (c->rom_size > 0) {
        byte_addr %= c->rom_size;
    }
    return byte_addr;
}

static uint8_t read_sample_byte(c140_t *c, uint32_t byte_offset) {
    if (c->rom_size == 0) return 0;
    return c->rom[byte_offset % c->rom_size];
}

void c140_generate(c140_t *c, int32_t out[2]) {
    float pbase = (float)c->baserate * 2.0f / (float)c->sample_rate;
    int32_t lmix = 0, rmix = 0;

    for (int i = 0; i < C140_MAX_VOICE; i++) {
        c140_voice_t *v = &c->voi[i];
        if (!v->key) continue;

        const c140_voice_regs_t *vreg = (const c140_voice_regs_t *)&c->reg[i * 16];
        uint16_t frequency = (uint16_t)((vreg->frequency_msb << 8) | vreg->frequency_lsb);
        if (frequency == 0) continue;

        int delta = (int)((float)frequency * pbase);
        int lvol = (int)vreg->volume_left;
        int rvol = (int)vreg->volume_right;

        int st = v->sample_start;
        int ed = v->sample_end;
        int sz = ed - st;
        uint32_t sampleData = find_sample(c, st, v->bank);

        int offset = v->ptoffset;
        int pos = v->pos;
        int32_t lastdt = v->lastdt;
        int32_t prevdt = v->prevdt;
        int32_t dltdt = v->dltdt;

        bool mulaw = (vreg->mode & 0x08) != 0;
        bool looped = (vreg->mode & 0x10) != 0;

        for (int j = 0; j < 1; j++) {
            /* one sample per c140_step call */
            offset += delta;
            int cnt = (offset >> 16) & 0x7fff;
            offset &= 0xffff;
            pos += cnt;

            if (pos >= sz) {
                if (looped) {
                    pos = v->sample_loop - st;
                }
                else {
                    v->key = 0;
                    break;
                }
            }

            if (cnt) {
                uint8_t sample = read_sample_byte(c, sampleData + (uint32_t)pos);
                prevdt = lastdt;
                if (mulaw) {
                    lastdt = (int32_t)((int16_t)c->pcmtbl[sample]) >> 4;
                }
                else {
                    lastdt = ((int32_t)(int8_t)sample) << 4;
                }
                dltdt = lastdt - prevdt;
            }

            int32_t dt = ((dltdt * offset) >> 16) + prevdt;
            int32_t ls = (dt * lvol) >> 5;
            int32_t rs = (dt * rvol) >> 5;
            if (v->bank & 0x20) {
                /* ROM 2 (PCM music instruments): boost 2x (~100% level) */
                ls <<= 1;
                rs <<= 1;
            }
            lmix += ls;
            rmix += rs;
        }

        v->ptoffset = offset;
        v->pos = pos;
        v->lastdt = lastdt;
        v->prevdt = prevdt;
        v->dltdt = dltdt;
    }

    /* Output clamped to +/-32767 (gain 1/8 as in MAME) */
    out[0] = lmix >> 3;
    out[1] = rmix >> 3;
    if (out[0] > 32767) out[0] = 32767;
    if (out[0] < -32768) out[0] = -32768;
    if (out[1] > 32767) out[1] = 32767;
    if (out[1] < -32768) out[1] = -32768;

    c->mix_left = out[0];
    c->mix_right = out[1];
}
