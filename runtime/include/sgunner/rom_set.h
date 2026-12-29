#ifndef SGUNNER_ROM_SET_H
#define SGUNNER_ROM_SET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SG_MAX_ROM_NAME 256

typedef struct {
    char     name[SG_MAX_ROM_NAME];
    uint8_t *data;
    size_t   size;
    uint32_t crc;
} SGZipEntry;

typedef struct {
    uint8_t *data;
    size_t   size;
    size_t   file_count;
} SGRomRegion;

typedef struct {
    char source_path[512];

    /* Master 68000 program ROM (0x40000) */
    SGRomRegion master_cpu;
    /* Slave 68000 program ROM (0x40000) */
    SGRomRegion slave_cpu;
    /* Sound 6809 ROM (0x20000) */
    SGRomRegion sound_cpu;
    /* MCU internal ROM sys2mcpu.bin (0x2000) */
    SGRomRegion mcu_internal;
    /* MCU external ROM sys2c65c.bin (0x8000) */
    SGRomRegion mcu_external;
    /* C355 sprite gfx (0x400000, 8x 0x80000) */
    SGRomRegion sprites;
    /* Tile gfx region (0x200000) */
    SGRomRegion tiles;
    /* Mask ROM sn_sha0.8n (0x80000) */
    SGRomRegion mask;
    /* Data ROM (0x200000) */
    SGRomRegion data_rom;
    /* C140 voice ROMs (0x200000) */
    SGRomRegion c140_rom;
    /* NVRAM default (0x2000) */
    SGRomRegion nvram;
} SGRomSet;

bool sg_romset_load(SGRomSet *rom, const char *path, char *err, size_t err_cap);
void sg_romset_free(SGRomSet *rom);

/* DEFLATE inflate (implemented in inflate.c) */
bool sg_inflate_raw(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len);

#endif /* SGUNNER_ROM_SET_H */
