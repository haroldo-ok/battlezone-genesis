/**
 * bz_draw.h  – Battlezone Genesis Port drawing API
 */

#ifndef BZ_DRAW_H
#define BZ_DRAW_H

#include "bz_defs.h"

/* Palette / init */
void bz_init_palette(void);
void bz_clear_view(void);

/* Primitives */
void bz_draw_line(s16 x0, s16 y0, s16 x1, s16 y1, u8 col);

/* Scene */
void bz_draw_horizon(u8 player_azm);
void bz_draw_object(const Object *g, const Object *pl);
void bz_draw_explosion(const Object *g, const Object *pl);
void bz_draw_crosshair(bool aligned);
void bz_draw_cracks(void);
void bz_draw_scanner(const Object *objects, u8 num_objects, const Object *pl);

/* VDP upload */
void bz_flush_to_vdp(u16 vram_tile_base);

/* Extern: needed by world_to_pc inside bz_draw.c */
/* (static, no export needed) */

#endif /* BZ_DRAW_H */
