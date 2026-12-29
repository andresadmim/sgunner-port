#ifndef SGUNNER_VIDEO_H
#define SGUNNER_VIDEO_H

#include <stdbool.h>
#include <stdint.h>

#include "sgunner/machine.h"

/* Video hardware: C116 palette/clip, C123 tilemaps, C355 sprites */

/* Initialize video subsystems */
void sg_video_init(SGMachine *m);

/* Reset video state */
void sg_video_reset(SGMachine *m);

/* Run one scanline worth of video events (called from the 68k master clock loop) */
void sg_video_scanline(SGMachine *m, int scanline);

/* Render one full frame into m->framebuffer */
void sg_video_render_frame(SGMachine *m);

/* C116 palette write (8-bit, byte offset into 0x440000-0x44FFFF window) */
void sg_c116_write(SGMachine *m, uint32_t offset, uint8_t data);
uint8_t sg_c116_read(SGMachine *m, uint32_t offset);

/* C123 videoram/control word access (offset = word index) */
void sg_c123_videoram_w(SGMachine *m, uint32_t offset, uint16_t data);
uint16_t sg_c123_videoram_r(SGMachine *m, uint32_t offset);
void sg_c123_control_w(SGMachine *m, uint32_t offset, uint16_t data);
uint16_t sg_c123_control_r(SGMachine *m, uint32_t offset);

/* C355 spriteram word access */
void sg_c355_spriteram_w(SGMachine *m, uint32_t offset, uint16_t data);
uint16_t sg_c355_spriteram_r(SGMachine *m, uint32_t offset);

/* C355 position register access (0x900000-0x900007) */
void sg_c355_position_w(SGMachine *m, uint32_t offset, uint16_t data);
uint16_t sg_c355_position_r(SGMachine *m, uint32_t offset);

/* Vblank callback for C355 sprite list buffering */
void sg_c355_vblank(SGMachine *m, int state);

#endif /* SGUNNER_VIDEO_H */
