#include "sgunner/rom_set.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t rd16_le(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32_le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t crc32_calc(const uint8_t *data, size_t len) {
    static uint32_t table[256];
    static bool table_ready = false;
    if (!table_ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            table[i] = c;
        }
        table_ready = true;
    }
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

static void lower_str(char *dst, const char *src, size_t cap) {
    size_t i = 0;
    for (; src[i] && i + 1 < cap; i++) {
        dst[i] = (char)tolower((unsigned char)src[i]);
    }
    dst[i] = '\0';
}

static const char *base_name(const char *path) {
    const char *s1 = strrchr(path, '/');
    const char *s2 = strrchr(path, '\\');
    const char *s = s1 > s2 ? s1 : s2;
    return s ? s + 1 : path;
}

/* Normalized ROM name: lowercase basename with an optional ".bin" suffix removed */
static void norm_rom_name(char *dst, size_t cap, const char *path) {
    lower_str(dst, base_name(path), cap);
    size_t n = strlen(dst);
    if (n > 4 && strcmp(dst + n - 4, ".bin") == 0) {
        dst[n - 4] = '\0';
    }
}

/* ---- ZIP loading (reusable from rygar-port) ---- */

typedef struct {
    char     name[SG_MAX_ROM_NAME];
    uint8_t *data;
    size_t   size;
    uint32_t crc;
} ZipEntry;

static bool load_zip_entries(const char *zip_path, ZipEntry **out_entries, size_t *out_count,
                             char *err, size_t err_cap) {
    FILE *f = fopen(zip_path, "rb");
    if (!f) {
        snprintf(err, err_cap, "No se pudo abrir %s", zip_path);
        return false;
    }
    fseek(f, 0, SEEK_END);
    long fsize_l = ftell(f);
    if (fsize_l < 22) {
        fclose(f);
        snprintf(err, err_cap, "Archivo ZIP demasiado chico o invalido: %s", zip_path);
        return false;
    }
    size_t fsize = (size_t)fsize_l;
    fseek(f, 0, SEEK_SET);

    uint8_t *buf = (uint8_t *)malloc(fsize);
    if (!buf || fread(buf, 1, fsize, f) != fsize) {
        free(buf);
        fclose(f);
        snprintf(err, err_cap, "Error leyendo %s", zip_path);
        return false;
    }
    fclose(f);

    /* Find End of Central Directory (0x06054b50) */
    size_t eocd = SIZE_MAX;
    size_t min_pos = fsize > 65557 ? fsize - 65557 : 0;
    for (size_t pos = fsize - 22; ; pos--) {
        if (rd32_le(buf + pos) == 0x06054b50u) {
            eocd = pos;
            break;
        }
        if (pos == min_pos) break;
    }
    if (eocd == SIZE_MAX) {
        free(buf);
        snprintf(err, err_cap, "No se encontro cabecera ZIP (EOCD) en %s", zip_path);
        return false;
    }

    uint16_t num_entries = rd16_le(buf + eocd + 10);
    uint32_t cd_offset = rd32_le(buf + eocd + 16);
    if (cd_offset >= fsize) {
        free(buf);
        snprintf(err, err_cap, "Directorio central ZIP invalido en %s", zip_path);
        return false;
    }

    ZipEntry *entries = (ZipEntry *)calloc(num_entries ? num_entries : 1, sizeof(ZipEntry));
    if (!entries) {
        free(buf);
        snprintf(err, err_cap, "Sin memoria al leer ZIP");
        return false;
    }

    size_t cd_pos = cd_offset;
    size_t count = 0;
    for (uint16_t i = 0; i < num_entries; i++) {
        if (cd_pos + 46 > fsize || rd32_le(buf + cd_pos) != 0x02014b50u) break;
        uint16_t method = rd16_le(buf + cd_pos + 10);
        uint32_t crc = rd32_le(buf + cd_pos + 16);
        uint32_t comp_size = rd32_le(buf + cd_pos + 20);
        uint32_t uncomp_size = rd32_le(buf + cd_pos + 24);
        uint16_t name_len = rd16_le(buf + cd_pos + 28);
        uint16_t extra_len = rd16_le(buf + cd_pos + 30);
        uint16_t comment_len = rd16_le(buf + cd_pos + 32);
        uint32_t local_off = rd32_le(buf + cd_pos + 42);

        if (cd_pos + 46 + name_len > fsize) break;
        size_t copy_len = name_len < sizeof(entries[count].name) - 1 ? name_len : sizeof(entries[count].name) - 1;
        memcpy(entries[count].name, buf + cd_pos + 46, copy_len);
        entries[count].name[copy_len] = '\0';

        cd_pos += 46 + name_len + extra_len + comment_len;

        if (uncomp_size == 0 || local_off + 30 > fsize || rd32_le(buf + local_off) != 0x04034b50u) {
            continue;
        }
        uint16_t l_name_len = rd16_le(buf + local_off + 26);
        uint16_t l_extra_len = rd16_le(buf + local_off + 28);
        size_t data_off = (size_t)local_off + 30 + l_name_len + l_extra_len;
        if (data_off + comp_size > fsize) continue;

        uint8_t *out_data = (uint8_t *)malloc(uncomp_size);
        if (!out_data) continue;

        bool ok = false;
        if (method == 0 && comp_size == uncomp_size) {
            memcpy(out_data, buf + data_off, uncomp_size);
            ok = true;
        } else if (method == 8) {
            ok = sg_inflate_raw(buf + data_off, comp_size, out_data, uncomp_size);
        }

        if (ok) {
            entries[count].data = out_data;
            entries[count].size = uncomp_size;
            entries[count].crc = crc;
            count++;
        } else {
            free(out_data);
        }
    }

    free(buf);
    *out_entries = entries;
    *out_count = count;
    return true;
}

/* ---- ROM loading for Steel Gunner ---- */

typedef struct {
    const char *name;   /* normalized name (lowercase, no .bin) */
    size_t      size;   /* expected size (0 = any) */
} ExpectedRom;

/* Master 68000 program ROMs (interleaved even/odd) */
static const ExpectedRom ROM_MASTER[] = {
    { "sn2mpr0b.11d", 0x20000 },  /* even bytes */
    { "sn2mpr1b.13d", 0x20000 },  /* odd bytes */
};

/* Slave 68000 program ROMs (interleaved even/odd) */
static const ExpectedRom ROM_SLAVE[] = {
    { "sn1spr0.11k", 0x10000 },  /* even bytes */
    { "sn1spr1.13k", 0x10000 },  /* odd bytes */
};

/* Sound 6809 ROM */
static const ExpectedRom ROM_SOUND[] = {
    { "sn1_snd0.8j", 0x20000 },
};

/* MCU ROMs */
static const ExpectedRom ROM_MCU_INT[] = {
    { "sys2mcpu.bin", 0x2000 },
};
static const ExpectedRom ROM_MCU_EXT[] = {
    { "sys2c65c.bin", 0x8000 },
};

/* C355 sprite gfx (8 byte lanes of 0x80000 each, 32-bit interleaved) */
static const ExpectedRom ROM_SPRITES[] = {
    { "sn_obj0.8c", 0x80000 },
    { "sn_obj1.12c", 0x80000 },
    { "sn_obj2.10c", 0x80000 },
    { "sn_obj3.14c", 0x80000 },
    { "sn_obj4.9c", 0x80000 },
    { "sn_obj5.13c", 0x80000 },
    { "sn_obj6.11c", 0x80000 },
    { "sn_obj7.15c", 0x80000 },
};

/* Tile gfx region (2 files) */
static const ExpectedRom ROM_TILES[] = {
    { "sn_chr0.11n", 0x80000 },
    { "sn_chr1.11p", 0x80000 },
};

/* Mask ROM */
static const ExpectedRom ROM_MASK[] = {
    { "sn_sha0.8n", 0x80000 },
};

/* Data ROM (interleaved even/odd, repeated) */
static const ExpectedRom ROM_DATA[] = {
    { "sn1_dat0.13s", 0x20000 },
    { "sn1_dat1.13p", 0x20000 },
};

/* C140 voice ROMs */
static const ExpectedRom ROM_C140[] = {
    { "sn_voi1.3m", 0x80000 },
    { "sn_voi2.3l", 0x80000 },
};

/* NVRAM default */
static const ExpectedRom ROM_NVRAM[] = {
    { "sgunner.nv", 0x2000 },
};

static ZipEntry *find_entry(ZipEntry *entries, size_t count, const char *name) {
    char norm_name[SG_MAX_ROM_NAME];
    norm_rom_name(norm_name, sizeof(norm_name), name);
    for (size_t i = 0; i < count; i++) {
        char norm[SG_MAX_ROM_NAME];
        norm_rom_name(norm, sizeof(norm), entries[i].name);
        if (strcmp(norm, norm_name) == 0) {
            return &entries[i];
        }
    }
    return NULL;
}

static bool copy_rom_data(SGRomRegion *reg, const uint8_t *src, size_t src_size) {
    if (src_size > reg->size) return false;
    memcpy(reg->data, src, src_size);
    return true;
}

bool sg_romset_load(SGRomSet *rom, const char *path, char *err, size_t err_cap) {
    memset(rom, 0, sizeof(*rom));
    snprintf(rom->source_path, sizeof(rom->source_path), "%s", path);

    ZipEntry *entries = NULL;
    size_t count = 0;
    if (!load_zip_entries(path, &entries, &count, err, err_cap)) {
        return false;
    }
    if (count == 0) {
        free(entries);
        snprintf(err, err_cap, "El ZIP %s no contiene archivos descomprimibles", path);
        return false;
    }

    /* Allocate zero-filled regions at full MAME sizes */
    typedef struct { size_t size; SGRomRegion *reg; } RegionInfo;
    static RegionInfo region_defs[] = {
        { 0x40000, NULL }, { 0x40000, NULL }, { 0x20000, NULL },
        { 0x2000,  NULL }, { 0x8000,  NULL },
        { 0x400000, NULL }, { 0x200000, NULL }, { 0x80000, NULL },
        { 0x200000, NULL }, { 0x200000, NULL }, { 0x2000,   NULL },
    };
    SGRomRegion *reg_ptrs[] = {
        &rom->master_cpu, &rom->slave_cpu, &rom->sound_cpu,
        &rom->mcu_internal, &rom->mcu_external,
        &rom->sprites, &rom->tiles, &rom->mask,
        &rom->data_rom, &rom->c140_rom, &rom->nvram,
    };
    for (size_t r = 0; r < sizeof(region_defs) / sizeof(region_defs[0]); r++) {
        region_defs[r].reg = reg_ptrs[r];
        region_defs[r].reg->data = (uint8_t *)calloc(1, region_defs[r].size);
        if (!region_defs[r].reg->data) {
            for (size_t k = 0; k < r; k++) free(region_defs[k].reg->data);
            sg_romset_free(rom);
            for (size_t i = 0; i < count; i++) free(entries[i].data);
            free(entries);
            snprintf(err, err_cap, "Sin memoria al reservar regiones de ROM");
            return false;
        }
        region_defs[r].reg->size = region_defs[r].size;
    }

    /* Helper to load one expected ROM into a region at an offset */
    bool ok = true;

    /* --- Master CPU: interleave even/odd --- */
    {
        ZipEntry *e0 = find_entry(entries, count, ROM_MASTER[0].name);
        ZipEntry *e1 = find_entry(entries, count, ROM_MASTER[1].name);
        if (!e0 || !e1) {
            ok = false;
            snprintf(err, err_cap, "Faltan ROMs del CPU maestro en %s", path);
        } else {
            uint8_t *dst = rom->master_cpu.data;
            size_t n = e0->size < e1->size ? e0->size : e1->size;
            for (size_t i = 0; i < n; i++) {
                dst[i * 2 + 0] = e0->data[i];
                dst[i * 2 + 1] = e1->data[i];
            }
        }
    }

    /* --- Slave CPU: interleave even/odd --- */
    {
        ZipEntry *e0 = find_entry(entries, count, ROM_SLAVE[0].name);
        ZipEntry *e1 = find_entry(entries, count, ROM_SLAVE[1].name);
        if (!e0 || !e1) {
            ok = false;
            snprintf(err, err_cap, "Faltan ROMs del CPU esclavo en %s", path);
        } else {
            uint8_t *dst = rom->slave_cpu.data;
            size_t n = e0->size < e1->size ? e0->size : e1->size;
            for (size_t i = 0; i < n; i++) {
                dst[i * 2 + 0] = e0->data[i];
                dst[i * 2 + 1] = e1->data[i];
            }
        }
    }

    /* --- Sound CPU --- */
    {
        ZipEntry *e = find_entry(entries, count, ROM_SOUND[0].name);
        if (!e || !copy_rom_data(&rom->sound_cpu, e->data, e->size)) {
            ok = false;
            snprintf(err, err_cap, "Falta la ROM de sonido en %s", path);
        }
    }

    /* --- MCU internal: try main zip first, then namcoc65.zip --- */
    {
        ZipEntry *e = find_entry(entries, count, ROM_MCU_INT[0].name);
        if (!e) {
            /* Try namcoc65.zip alongside the main zip */
            char namco_path[512];
            snprintf(namco_path, sizeof(namco_path), "%s", path);
            char *last_sep = strrchr(namco_path, '/');
            char *last_sep2 = strrchr(namco_path, '\\');
            char *last = last_sep > last_sep2 ? last_sep : last_sep2;
            if (last) {
                strcpy(last + 1, "namcoc65.zip");
            } else {
                strcpy(namco_path, "namcoc65.zip");
            }
            ZipEntry *namco_entries = NULL;
            size_t namco_count = 0;
            char namco_err[256] = {0};
            if (load_zip_entries(namco_path, &namco_entries, &namco_count, namco_err, sizeof(namco_err))) {
                e = find_entry(namco_entries, namco_count, ROM_MCU_INT[0].name);
                if (e) {
                    /* Copy data immediately before freeing namco_entries */
                    if (!copy_rom_data(&rom->mcu_internal, e->data, e->size)) {
                        ok = false;
                    }
                    for (size_t i = 0; i < namco_count; i++) free(namco_entries[i].data);
                    free(namco_entries);
                    e = NULL; /* prevent double-handling below */
                } else {
                    for (size_t i = 0; i < namco_count; i++) free(namco_entries[i].data);
                    free(namco_entries);
                }
            }
        }
        if (e && !copy_rom_data(&rom->mcu_internal, e->data, e->size)) {
            ok = false;
        }
        if (!e) {
            /* Check if we already loaded it from namco */
            if (rom->mcu_internal.data && rom->mcu_internal.size > 0) {
                /* already loaded */
            } else {
                ok = false;
                snprintf(err, err_cap, "Falta la ROM interna del MCU (sys2mcpu.bin) en %s o namcoc65.zip", path);
            }
        }
    }

    /* --- MCU external --- */
    {
        ZipEntry *e = find_entry(entries, count, ROM_MCU_EXT[0].name);
        if (!e || !copy_rom_data(&rom->mcu_external, e->data, e->size)) {
            ok = false;
            snprintf(err, err_cap, "Falta la ROM externa del MCU en %s", path);
        }
    }

    /* --- C355 sprites: 8 byte lanes, 32-bit interleaved, two 0x200000 halves --- */
    {
        ZipEntry *objs[8];
        bool all = true;
        for (int i = 0; i < 8; i++) {
            objs[i] = find_entry(entries, count, ROM_SPRITES[i].name);
            if (!objs[i]) all = false;
        }
        if (!all) {
            ok = false;
            snprintf(err, err_cap, "Faltan ROMs de sprites C355 en %s", path);
        } else {
            uint8_t *dst = rom->sprites.data;
            /* First half: obj0-3 at byte lanes 0-3, base 0x000000 */
            for (size_t i = 0; i < objs[0]->size; i++) {
                dst[4 * i + 0] = objs[0]->data[i];
                dst[4 * i + 1] = objs[1]->data[i];
                dst[4 * i + 2] = objs[2]->data[i];
                dst[4 * i + 3] = objs[3]->data[i];
            }
            /* Second half: obj4-7 at byte lanes 0-3, base 0x200000 */
            for (size_t i = 0; i < objs[4]->size; i++) {
                dst[0x200000 + 4 * i + 0] = objs[4]->data[i];
                dst[0x200000 + 4 * i + 1] = objs[5]->data[i];
                dst[0x200000 + 4 * i + 2] = objs[6]->data[i];
                dst[0x200000 + 4 * i + 3] = objs[7]->data[i];
            }
        }
    }

    /* --- Tiles: chr0 at offset 0, chr1 at offset 0x80000 --- */
    {
        ZipEntry *e0 = find_entry(entries, count, ROM_TILES[0].name);
        ZipEntry *e1 = find_entry(entries, count, ROM_TILES[1].name);
        if (!e0 || !e1) {
            ok = false;
            snprintf(err, err_cap, "Faltan ROMs de tiles en %s", path);
        } else {
            memcpy(rom->tiles.data + 0x00000, e0->data, e0->size);
            memcpy(rom->tiles.data + 0x80000, e1->data, e1->size);
        }
    }

    /* --- Mask ROM --- */
    {
        ZipEntry *e = find_entry(entries, count, ROM_MASK[0].name);
        if (!e || !copy_rom_data(&rom->mask, e->data, e->size)) {
            ok = false;
            snprintf(err, err_cap, "Falta la ROM de mascara en %s", path);
        }
    }

    /* --- Data ROM: interleave dat0/dat1 as even/odd, repeating across 0x200000 --- */
    {
        ZipEntry *e0 = find_entry(entries, count, ROM_DATA[0].name);
        ZipEntry *e1 = find_entry(entries, count, ROM_DATA[1].name);
        if (!e0 || !e1) {
            ok = false;
            snprintf(err, err_cap, "Faltan ROMs de datos en %s", path);
        } else {
            uint8_t *dst = rom->data_rom.data;
            size_t n0 = e0->size, n1 = e1->size;
            size_t n = n0 < n1 ? n0 : n1;
            /* Interleave and repeat: dat0 even bytes, dat1 odd bytes */
            for (size_t i = 0; i < 0x200000 / 2; i++) {
                dst[i * 2 + 0] = e0->data[i % n0];
                dst[i * 2 + 1] = e1->data[i % n1];
            }
        }
    }

    /* --- C140 voice ROMs: voi1 at region[0..0x7ffff], voi2 at region[0x80000..0xffff] --- */
    {
        ZipEntry *e0 = find_entry(entries, count, ROM_C140[0].name);
        ZipEntry *e1 = find_entry(entries, count, ROM_C140[1].name);
        if (!e0 || !e1) {
            ok = false;
            snprintf(err, err_cap, "Faltan ROMs de voz C140 en %s", path);
        } else {
            memcpy(rom->c140_rom.data + 0x000000, e0->data, e0->size);
            memcpy(rom->c140_rom.data + 0x080000, e1->data, e1->size);
        }
    }

    /* --- NVRAM --- */
    {
        ZipEntry *e = find_entry(entries, count, ROM_NVRAM[0].name);
        if (e && e->size <= rom->nvram.size) {
            memcpy(rom->nvram.data, e->data, e->size);
        } else {
            /* Default: all 0xFF (per MAME DEFAULT_ALL_1) */
            memset(rom->nvram.data, 0xFF, rom->nvram.size);
        }
    }

    for (size_t i = 0; i < count; i++) free(entries[i].data);
    free(entries);

    if (!ok) {
        sg_romset_free(rom);
        return false;
    }
    return true;
}

void sg_romset_free(SGRomSet *rom) {
    free(rom->master_cpu.data);
    free(rom->slave_cpu.data);
    free(rom->sound_cpu.data);
    free(rom->mcu_internal.data);
    free(rom->mcu_external.data);
    free(rom->sprites.data);
    free(rom->tiles.data);
    free(rom->mask.data);
    free(rom->data_rom.data);
    free(rom->c140_rom.data);
    free(rom->nvram.data);
    memset(rom, 0, sizeof(*rom));
}
