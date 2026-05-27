/**
 * bz_draw.c  – Battlezone Genesis Port: 3D wireframe renderer
 *
 * RAM BUDGET (Genesis has 64 KB work RAM total):
 *   framebuf  320x200 / 2  = 32,000 bytes  (4bpp packed, 2px per byte)
 *   dirty[]   u32[32]      =    128 bytes  (bitfield, 1 bit per 8x8 cell)
 *   tile_buf  u32[8]       =     32 bytes  (one 4bpp 8x8 tile scratch)
 *   GameState              ~  1,500 bytes
 *   SGDK + stack           ~  8,000 bytes
 *   Total                  ~ 42,000 bytes  (22 KB headroom)
 *
 * The framebuffer is stored 4bpp packed: each byte holds two pixels,
 * high nybble = left pixel, low nybble = right pixel (same format the
 * VDP expects for 4bpp tiles).  This means we can DMA entire rows of
 * cells directly without any repacking step — just upload each 32-byte
 * tile block straight from framebuf.
 *
 * Palette 0 (indices 0-15):
 *   0 black, 1 dark-green (horizon/grid), 2 bright-green (HUD/xhair),
 *   3 white (enemies), 4 yellow (super-tank), 5 cyan (lander),
 *   6 red (explosion), 7 orange (missile/copter), 8 grey (blocks)
 *
 * 3D projection (16.16 fixed-point perspective divide):
 *   ca=cos(pl->azm), sa=sin(pl->azm)   [256-unit circle]
 *   dx = obj.x - pl.x;  dy = obj.y - pl.y
 *   prx =  dx*ca + dy*sa
 *   pry = -dx*sa + dy*ca        (clamped >= FIX(10))
 *   prz = vertex_z + obj.z
 *   sx  = VIEW_CX + (prx/pry) * PROJ_K
 *   sy  = VIEW_CY - (prz/pry) * PROJ_K
 */

#include "bz_defs.h"
#include "bz_draw.h"

/* ------------------------------------------------------------------ */
/*  4bpp packed framebuffer: 2 pixels per byte, high nybble = left px  */
/*  Layout: row y, column x  ->  framebuf[y*160 + x/2]                 */
/*    left pixel  (even x):  high nybble  (bits 7-4)                   */
/*    right pixel (odd  x):  low  nybble  (bits 3-0)                   */
/* ------------------------------------------------------------------ */
#define FB_STRIDE  (VIEW_W / 2)          /* 160 bytes per row          */
static u8 framebuf[VIEW_H * FB_STRIDE];  /* 200 * 160 = 32,000 bytes   */

/* Dirty-cell bitfield: one bit per 8x8 cell, 40*25 = 1000 cells       */
/* 1000 bits -> 32 u32s (1024 bits, 24 spare)                          */
#define DIRTY_WORDS 32
static u32 dirty[DIRTY_WORDS];

static inline void dirty_set(u16 cx, u16 cy)
{
    u16 bit = (u16)(cy * 40 + cx);
    dirty[bit >> 5] |= (u32)(1UL << (bit & 31));
}
static inline bool dirty_test(u16 cx, u16 cy)
{
    u16 bit = (u16)(cy * 40 + cx);
    return (bool)((dirty[bit >> 5] >> (bit & 31)) & 1);
}
static inline void dirty_clear(u16 cx, u16 cy)
{
    u16 bit = (u16)(cy * 40 + cx);
    dirty[bit >> 5] &= ~(u32)(1UL << (bit & 31));
}

/* ------------------------------------------------------------------ */
/*  Palette                                                             */
/* ------------------------------------------------------------------ */
void bz_init_palette(void)
{
    PAL_setColor(0,  RGB24_TO_VDPCOLOR(0x000000)); /* black            */
    PAL_setColor(1,  RGB24_TO_VDPCOLOR(0x006600)); /* dark green       */
    PAL_setColor(2,  RGB24_TO_VDPCOLOR(0x00EE00)); /* bright green     */
    PAL_setColor(3,  RGB24_TO_VDPCOLOR(0xEEEEEE)); /* white            */
    PAL_setColor(4,  RGB24_TO_VDPCOLOR(0xEEEE00)); /* yellow           */
    PAL_setColor(5,  RGB24_TO_VDPCOLOR(0x00EEEE)); /* cyan             */
    PAL_setColor(6,  RGB24_TO_VDPCOLOR(0xEE0000)); /* red              */
    PAL_setColor(7,  RGB24_TO_VDPCOLOR(0xEE8800)); /* orange           */
    PAL_setColor(8,  RGB24_TO_VDPCOLOR(0x888888)); /* grey (blocks)    */
    /* 9-15: leave black (already 0 after init)                        */
}

/* ------------------------------------------------------------------ */
/*  Clear the 3D framebuffer (set all pixels to colour 0 = black)      */
/*  and mark every cell dirty so it gets uploaded this frame.          */
/* ------------------------------------------------------------------ */
void bz_clear_view(void)
{
    u16 i;
    for (i = 0; i < VIEW_H * FB_STRIDE; i++) framebuf[i] = 0;
    for (i = 0; i < DIRTY_WORDS; i++) dirty[i] = 0xFFFFFFFFUL;
}

/* ------------------------------------------------------------------ */
/*  Pixel plot: write one pixel at (x,y) with colour col (0-15).       */
/*  Bounds-checked; marks the containing 8x8 cell dirty.               */
/* ------------------------------------------------------------------ */
static inline void plot(s16 x, s16 y, u8 col)
{
    u16 ux = (u16)x, uy = (u16)y;
    if (ux >= VIEW_W || uy >= VIEW_H) return;

    u16 byte_off = (u16)(uy * FB_STRIDE + (ux >> 1));
    if (ux & 1)
        framebuf[byte_off] = (u8)((framebuf[byte_off] & 0xF0) | (col & 0x0F));
    else
        framebuf[byte_off] = (u8)((framebuf[byte_off] & 0x0F) | (col << 4));

    dirty_set(ux >> 3, uy >> 3);
}

/* ------------------------------------------------------------------ */
/*  Bresenham line                                                       */
/* ------------------------------------------------------------------ */
void bz_draw_line(s16 x0, s16 y0, s16 x1, s16 y1, u8 col)
{
    s16 dx  = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    s16 dy  = (y1 > y0) ? (y1 - y0) : (y0 - y1);
    s16 sx  = (x0 < x1) ?  1 : -1;
    s16 sy  = (y0 < y1) ?  1 : -1;
    s16 err = dx - dy;
    s16 e2;

    for (;;) {
        plot(x0, y0, col);
        if (x0 == x1 && y0 == y1) break;
        e2 = err << 1;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 <  dx) { err += dx; y0 += sy; }
    }
}

/* ------------------------------------------------------------------ */
/*  Horizon + perspective ground grid                                   */
/* ------------------------------------------------------------------ */
void bz_draw_horizon(u8 player_azm)
{
    s16 i;
    (void)player_azm;

    bz_draw_line(0, VIEW_CY, VIEW_W - 1, VIEW_CY, 1);

    /* Fan lines from bottom edge to vanishing point */
    for (i = 0; i <= 4; i++) {
        s16 bx = (s16)((i * (VIEW_W - 1)) / 4);
        bz_draw_line(bx, VIEW_H - 1, VIEW_CX, VIEW_CY, 1);
    }
    /* Horizontal foreshortened cross-lines */
    for (i = 1; i <= 4; i++) {
        s16 y = (s16)(VIEW_CY + (VIEW_H - VIEW_CY) * i / 5);
        bz_draw_line(0, y, VIEW_W - 1, y, 1);
    }
}

/* ------------------------------------------------------------------ */
/*  Perspective projection                                               */
/* ------------------------------------------------------------------ */
static void project(fix32 prx, fix32 pry, fix32 prz, s16 *sx, s16 *sy)
{
    fix32 k   = FIX(PROJ_K);
    if (pry < FIX(10)) pry = FIX(10);
    *sx = (s16)(VIEW_CX + UNFIX(FMUL(FDIV(prx, pry), k)));
    *sy = (s16)(VIEW_CY - UNFIX(FMUL(FDIV(prz, pry), k)));
}

/* Transform one object-local vertex into player-centric space          */
static void vertex_to_pc(
    fix32 wx, fix32 wy, fix32 wz,
    fix32 pl_x, fix32 pl_y, fix32 pl_ca, fix32 pl_sa,
    fix32 obj_x, fix32 obj_y, fix32 obj_ca, fix32 obj_sa, fix32 obj_z,
    fix32 *prx, fix32 *pry, fix32 *prz)
{
    /* Rotate local vertex by object heading */
    fix32 rx = FMUL(wx, obj_ca) - FMUL(wy, obj_sa);
    fix32 ry = FMUL(wx, obj_sa) + FMUL(wy, obj_ca);
    /* World offset from player */
    fix32 fx = rx + obj_x - pl_x;
    fix32 fy = ry + obj_y - pl_y;
    /* Rotate into player-centric frame */
    *prx =  FMUL(fx, pl_ca) + FMUL(fy, pl_sa);
    *pry = -FMUL(fx, pl_sa) + FMUL(fy, pl_ca);
    *prz = wz + obj_z;
}

/* ------------------------------------------------------------------ */
/*  Object vertex / edge tables                                          */
/* ------------------------------------------------------------------ */

/* Cube */
static const s16 cube_v[][3] = {
    {-40, 40,-40},{-40, 40, 40},{ 40, 40, 40},{ 40, 40,-40},
    {-40,-40,-40},{ 40,-40,-40},{ 40,-40, 40},{-40,-40, 40}
};
static const u8 cube_e[][2] = {
    {0,1},{1,2},{2,3},{3,0}, {4,5},{5,6},{6,7},{7,4},
    {0,4},{1,7},{2,6},{3,5}
};
/* Pyramid */
static const s16 pyr_v[][3] = {
    {-40, 40,-40},{ 40, 40,-40},{ 40,-40,-40},{-40,-40,-40},{0,0,40}
};
static const u8 pyr_e[][2] = {
    {0,1},{1,2},{2,3},{3,0}, {0,4},{1,4},{2,4},{3,4}
};
/* Tank */
static const s16 tank_v[][3] = {
    {-30, 45,-10},{-30, 45, 10},{ 30, 45, 10},{ 30, 45,-10},
    {-30,-45,-10},{ 30,-45,-10},{ 30,-45, 10},{-30,-45, 10},
    {-12, 20, 10},{-12, 20, 30},{ 12, 20, 30},{ 12, 20, 10},
    {-12,-20, 10},{ 12,-20, 10},{ 12,-20, 30},{-12,-20, 30},
    {  0,  0, 30},{  0, 60, 30}
};
static const u8 tank_e[][2] = {
    {0,1},{1,2},{2,3},{3,0}, {4,5},{5,6},{6,7},{7,4},
    {0,4},{1,7},{2,6},{3,5},
    {8,9},{9,10},{10,11},{11,8}, {12,13},{13,14},{14,15},{15,12},
    {8,12},{9,15},{10,14},{11,13}, {16,17}
};
/* Super-tank */
static const s16 sup_v[][3] = {
    {-40, 50,-12},{-40, 50, 12},{ 40, 50, 12},{ 40, 50,-12},
    {-40,-50,-12},{ 40,-50,-12},{ 40,-50, 12},{-40,-50, 12},
    {-15, 20, 12},{-15, 20, 35},{ 15, 20, 35},{ 15, 20, 12},
    {-15,-20, 12},{ 15,-20, 12},{ 15,-20, 35},{-15,-20, 35},
    {-10,  0, 35},{-10, 55, 35},{ 10,  0, 35},{ 10, 55, 35}
};
static const u8 sup_e[][2] = {
    {0,1},{1,2},{2,3},{3,0}, {4,5},{5,6},{6,7},{7,4},
    {0,4},{1,7},{2,6},{3,5},
    {8,9},{9,10},{10,11},{11,8}, {12,13},{13,14},{14,15},{15,12},
    {8,12},{9,15},{10,14},{11,13}, {16,17},{18,19}
};
/* Missile */
static const s16 mis_v[][3] = {
    {0,0,60},{-15,0,0},{15,0,0},{0,15,0},{0,-15,0},{0,0,-20}
};
static const u8 mis_e[][2] = {
    {0,1},{0,2},{0,3},{0,4}, {1,3},{1,4},{2,3},{2,4},
    {1,5},{2,5},{3,5},{4,5}
};
/* Copter */
static const s16 cop_v[][3] = {
    {-20,0,0},{20,0,0},{0,20,0},{0,-20,0},{0,0,0},{0,0,30},{-40,0,20},{40,0,20}
};
static const u8 cop_e[][2] = { {0,1},{2,3},{4,5},{6,7},{5,6},{5,7} };
/* Lander */
static const s16 lan_v[][3] = {
    {-30, 30,50},{ 30, 30,50},{ 30,-30,50},{-30,-30,50},{0,0,0},
    {-40, 40, 0},{ 40, 40, 0},{ 40,-40, 0},{-40,-40, 0}
};
static const u8 lan_e[][2] = {
    {0,1},{1,2},{2,3},{3,0}, {0,4},{1,4},{2,4},{3,4},
    {5,6},{6,7},{7,8},{8,5}, {0,5},{1,6},{2,7},{3,8}
};
/* Salvo */
static const s16 sal_v[][3] = { {-8,0,0},{8,0,0},{0,-8,0},{0,8,0} };
static const u8  sal_e[][2]  = { {0,1},{2,3} };

/* ------------------------------------------------------------------ */
/*  Shape descriptor table indexed by type constant's log2             */
/*  IS_PYRAMID=0x01 IS_CUBE=0x02 IS_TANK=0x04 IS_SUPER=0x08 ...       */
/*  Use type_to_shape() to convert type -> index.                       */
/* ------------------------------------------------------------------ */
typedef struct {
    const s16 (*v)[3];
    const u8  (*e)[2];
    u8 nv, ne, col;
} ShapeDesc;

/* forward reference for colour lookup */
static u8 type_col(u16 t)
{
    switch (t) {
        case IS_TANK:    return 3;
        case IS_SUPER:   return 4;
        case IS_MISSILE:
        case IS_COPTER:  return 7;
        case IS_LANDER:  return 5;
        case IS_SALVO:   return 3;
        default:         return 8;
    }
}

/* ------------------------------------------------------------------ */
/*  Draw one object                                                      */
/* ------------------------------------------------------------------ */
void bz_draw_object(const Object *g, const Object *pl)
{
    const s16 (*verts)[3];
    const u8  (*edges)[2];
    u8 nv, ne;

    switch (g->type) {
        case IS_PYRAMID:
        case IS_ABLOCK:  verts=pyr_v;  edges=pyr_e;  nv=5;  ne=8;  break;
        case IS_CUBE:    verts=cube_v; edges=cube_e; nv=8;  ne=12; break;
        case IS_TANK:    verts=tank_v; edges=tank_e; nv=18; ne=21; break;
        case IS_SUPER:   verts=sup_v;  edges=sup_e;  nv=20; ne=26; break;
        case IS_MISSILE: verts=mis_v;  edges=mis_e;  nv=6;  ne=12; break;
        case IS_COPTER:  verts=cop_v;  edges=cop_e;  nv=8;  ne=6;  break;
        case IS_LANDER:  verts=lan_v;  edges=lan_e;  nv=9;  ne=16; break;
        case IS_SALVO:   verts=sal_v;  edges=sal_e;  nv=4;  ne=2;  break;
        default: return;
    }

    u8 col = (g->attr & IS_EXPLODING) ? 6 : type_col(g->type);

    fix32 oca = bz_cos(g->azm),  osa = bz_sin(g->azm);
    fix32 pca = bz_cos(pl->azm), psa = bz_sin(pl->azm);

    s16  sx[32], sy[32];
    bool vis[32];
    u8 i;

    for (i = 0; i < nv && i < 32; i++) {
        fix32 prx, pry, prz;
        vertex_to_pc(
            FIX(verts[i][0]), FIX(verts[i][1]), FIX(verts[i][2]),
            pl->x, pl->y, pca, psa,
            g->x,  g->y,  oca, osa, g->z,
            &prx, &pry, &prz);
        vis[i] = (pry > FIX(5));
        if (vis[i]) project(prx, pry, prz, &sx[i], &sy[i]);
    }
    for (i = 0; i < ne; i++) {
        u8 a = edges[i][0], b = edges[i][1];
        if (vis[a] && vis[b])
            bz_draw_line(sx[a], sy[a], sx[b], sy[b], col);
    }
}

/* ------------------------------------------------------------------ */
/*  Explosion: random shrapnel lines                                     */
/* ------------------------------------------------------------------ */
void bz_draw_explosion(const Object *g, const Object *pl)
{
    fix32 pca = bz_cos(pl->azm), psa = bz_sin(pl->azm);
    fix32 dx  = g->x - pl->x,   dy  = g->y - pl->y;
    fix32 cpry = -FMUL(dx, psa) + FMUL(dy, pca);
    fix32 cprx =  FMUL(dx, pca) + FMUL(dy, psa);
    s16 cx, cy;
    u8 f = g->exp_frame, i;
    project(cprx, cpry, g->z, &cx, &cy);
    for (i = 0; i < 6; i++) {
        u16 r1 = bz_rand(), r2 = bz_rand();
        s16 ax = (s16)((r1 & 0x1F) - 16) * f / 4;
        s16 ay = (s16)((r2 & 0x1F) - 16) * f / 4;
        s16 bx = (s16)(((r1>>5) & 0x1F) - 16) * f / 3;
        s16 by = (s16)(((r2>>5) & 0x1F) - 16) * f / 3;
        bz_draw_line((s16)(cx+ax),(s16)(cy+ay),(s16)(cx+bx),(s16)(cy+by), 6);
    }
}

/* ------------------------------------------------------------------ */
/*  Crosshair                                                           */
/* ------------------------------------------------------------------ */
void bz_draw_crosshair(bool aligned)
{
    u8  col = aligned ? 6 : 2;
    s16 cx  = VIEW_CX, cy = VIEW_CY;
    bz_draw_line((s16)(cx-12), cy,       (s16)(cx-5),  cy,       col);
    bz_draw_line((s16)(cx+5),  cy,       (s16)(cx+12), cy,       col);
    bz_draw_line(cx, (s16)(cy-12),       cx, (s16)(cy-5),        col);
    bz_draw_line(cx, (s16)(cy+5),        cx, (s16)(cy+12),       col);
    if (aligned) {
        bz_draw_line((s16)(cx-4),(s16)(cy-4),(s16)(cx+4),(s16)(cy-4),col);
        bz_draw_line((s16)(cx-4),(s16)(cy+4),(s16)(cx+4),(s16)(cy+4),col);
        bz_draw_line((s16)(cx-4),(s16)(cy-4),(s16)(cx-4),(s16)(cy+4),col);
        bz_draw_line((s16)(cx+4),(s16)(cy-4),(s16)(cx+4),(s16)(cy+4),col);
    }
}

/* ------------------------------------------------------------------ */
/*  Death cracks overlay                                                 */
/* ------------------------------------------------------------------ */
void bz_draw_cracks(void)
{
    u8 i;
    for (i = 0; i < 12; i++) {
        bz_draw_line(
            (s16)(bz_rand() % VIEW_W), (s16)(bz_rand() % VIEW_H),
            (s16)(bz_rand() % VIEW_W), (s16)(bz_rand() % VIEW_H), 6);
    }
}

/* ------------------------------------------------------------------ */
/*  VDP tile upload                                                      */
/*                                                                      */
/*  The 4bpp framebuffer is already in the exact byte layout that the   */
/*  VDP expects for a 4bpp tile (high nybble = left pixel).  So each    */
/*  8x8 cell is a contiguous 32-byte block... except that rows in the   */
/*  framebuffer are VIEW_W/2 = 160 bytes wide, not 4 bytes wide as a   */
/*  VDP tile.  We still need to gather the 8 rows of each cell.         */
/*                                                                      */
/*  We gather into a 32-byte (8 u32) scratch buffer and call            */
/*  VDP_loadTileData once per dirty cell.                               */
/* ------------------------------------------------------------------ */
static u32 tile_buf[8];   /* 32 bytes — one 4bpp 8x8 tile scratch      */

void bz_flush_to_vdp(u16 vram_tile_base)
{
    u16 cx, cy;
    for (cy = 0; cy < 25; cy++) {
        for (cx = 0; cx < 40; cx++) {
            if (!dirty_test(cx, cy)) continue;

            /* Gather 8 rows x 4 bytes from the packed framebuffer     */
            u8 *dst = (u8*)tile_buf;
            u16 row;
            for (row = 0; row < 8; row++) {
                /* Source: row (cy*8+row) of framebuf, starting at col cx*8
                   Each pixel pair is already packed correctly.
                   4 bytes = 8 pixels = one tile row.                  */
                const u8 *src = &framebuf[(cy * 8 + row) * FB_STRIDE + cx * 4];
                dst[0] = src[0]; dst[1] = src[1];
                dst[2] = src[2]; dst[3] = src[3];
                dst += 4;
            }

            VDP_loadTileData(tile_buf,
                             (u16)(vram_tile_base + cy * 40 + cx),
                             1, CPU);
            dirty_clear(cx, cy);
        }
    }
}
