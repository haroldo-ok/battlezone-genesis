/**
 * bz_draw.c  – Battlezone Genesis Port: 3D wireframe renderer
 *
 * Maintains a 320x200 software framebuffer (byte-per-pixel, palette index).
 * Draws into it with Bresenham lines, then packs pairs of pixels into
 * 4bpp nybbles and uploads only dirty 8x8 cells to VDP VRAM.
 *
 * 3D projection (perspective divide, all 16.16 fixed-point):
 *   Given player at (px,py), heading azm (0-255):
 *     ca = cos(azm), sa = sin(azm)
 *   World -> player-centric:
 *     dx = obj.x - px;  dy = obj.y - py
 *     prx =  dx*ca + dy*sa
 *     pry = -dx*sa + dy*ca
 *   Screen (pry clamped to min 10 to avoid divide-by-zero):
 *     sx = VIEW_CX + (prx * PROJ_K) / pry
 *     sy = VIEW_CY - (prz * PROJ_K) / pry
 */

#include "bz_defs.h"
#include "bz_draw.h"

/* ------------------------------------------------------------------ */
/*  Framebuffer: 320x200, one byte per pixel (palette index 0-15)       */
/* ------------------------------------------------------------------ */
static u8 framebuf[VIEW_W * VIEW_H];

/* Dirty-cell flags: 40 cols * 25 rows = 1000 cells                   */
#define CELLS_X  40
#define CELLS_Y  25
static u8 dirty[CELLS_X * CELLS_Y];

/* ------------------------------------------------------------------ */
/*  Palette (PAL0, indices 0-15)                                        */
/* ------------------------------------------------------------------ */
void bz_init_palette(void)
{
    PAL_setColor(0,  RGB24_TO_VDPCOLOR(0x000000)); /* black – background  */
    PAL_setColor(1,  RGB24_TO_VDPCOLOR(0x006600)); /* dark green – horizon */
    PAL_setColor(2,  RGB24_TO_VDPCOLOR(0x00EE00)); /* bright green – HUD  */
    PAL_setColor(3,  RGB24_TO_VDPCOLOR(0xEEEEEE)); /* white – enemies     */
    PAL_setColor(4,  RGB24_TO_VDPCOLOR(0xEEEE00)); /* yellow – super-tank */
    PAL_setColor(5,  RGB24_TO_VDPCOLOR(0x00EEEE)); /* cyan – lander       */
    PAL_setColor(6,  RGB24_TO_VDPCOLOR(0xEE0000)); /* red – explosion     */
    PAL_setColor(7,  RGB24_TO_VDPCOLOR(0xEE8800)); /* orange – missile    */
    PAL_setColor(8,  RGB24_TO_VDPCOLOR(0x888888)); /* gray – blocks       */
    /* 9-15: black */
}

/* ------------------------------------------------------------------ */
/*  Clear the 3D framebuffer and mark all cells dirty                   */
/* ------------------------------------------------------------------ */
void bz_clear_view(void)
{
    u16 i;
    for (i = 0; i < VIEW_W * VIEW_H; i++) framebuf[i] = 0;
    for (i = 0; i < CELLS_X * CELLS_Y; i++) dirty[i] = 1;
}

/* ------------------------------------------------------------------ */
/*  Pixel plot (bounds-checked)                                          */
/* ------------------------------------------------------------------ */
static inline void plot(s16 x, s16 y, u8 col)
{
    if ((u16)x < (u16)VIEW_W && (u16)y < (u16)VIEW_H) {
        framebuf[(u16)y * VIEW_W + (u16)x] = col;
        dirty[((u16)y >> 3) * CELLS_X + ((u16)x >> 3)] = 1;
    }
}

/* ------------------------------------------------------------------ */
/*  Bresenham line                                                       */
/* ------------------------------------------------------------------ */
void bz_draw_line(s16 x0, s16 y0, s16 x1, s16 y1, u8 col)
{
    s16 dx  = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    s16 dy  = (y1 > y0) ? (y1 - y0) : (y0 - y1);
    s16 sx  = (x0 < x1) ? 1 : -1;
    s16 sy  = (y0 < y1) ? 1 : -1;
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
/*  Horizon + ground grid                                                */
/* ------------------------------------------------------------------ */
void bz_draw_horizon(u8 player_azm)
{
    s16 i;
    /* Suppress unused parameter warning */
    (void)player_azm;

    /* Horizon line */
    bz_draw_line(0, VIEW_CY, VIEW_W - 1, VIEW_CY, 1);

    /* Ground grid: perspective fan lines from bottom edge to horizon  */
    for (i = 0; i <= 4; i++) {
        s16 bx = (s16)((i * VIEW_W) / 4);
        bz_draw_line(bx, VIEW_H - 1, VIEW_CX, VIEW_CY, 1);
    }
    /* Horizontal foreshortened cross-lines */
    for (i = 1; i <= 4; i++) {
        s16 y = (s16)(VIEW_CY + (VIEW_H - VIEW_CY) * i / 5);
        bz_draw_line(0, y, VIEW_W - 1, y, 1);
    }
}

/* ------------------------------------------------------------------ */
/*  3D projection                                                        */
/* ------------------------------------------------------------------ */
static void project(fix32 prx, fix32 pry, fix32 prz, s16 *sx, s16 *sy)
{
    fix32 k   = FIX(PROJ_K);
    fix32 min = FIX(10);
    if (pry < min) pry = min;

    /* sx = VIEW_CX + (prx / pry) * PROJ_K
       In 16.16: divide first then multiply to keep range safe         */
    fix32 ratio_x = FDIV(prx, pry);
    fix32 ratio_z = FDIV(prz, pry);
    *sx = (s16)(VIEW_CX + UNFIX(FMUL(ratio_x, k)));
    *sy = (s16)(VIEW_CY - UNFIX(FMUL(ratio_z, k)));
}

/* Transform one object-local vertex into player-centric coords        */
static void vertex_to_pc(
    fix32 wx, fix32 wy, fix32 wz,   /* object-local vertex (fix32)   */
    fix32 pl_x, fix32 pl_y,          /* player world pos               */
    fix32 pl_ca, fix32 pl_sa,        /* player heading trig            */
    fix32 obj_x, fix32 obj_y,        /* object world pos               */
    fix32 obj_ca, fix32 obj_sa,      /* object heading trig            */
    fix32 obj_z,                     /* object altitude offset         */
    fix32 *prx, fix32 *pry, fix32 *prz)
{
    /* Rotate local vertex by object heading */
    fix32 rx = FMUL(wx, obj_ca) - FMUL(wy, obj_sa);
    fix32 ry = FMUL(wx, obj_sa) + FMUL(wy, obj_ca);

    /* Add object world position, subtract player position */
    fix32 fx = rx + obj_x - pl_x;
    fix32 fy = ry + obj_y - pl_y;

    /* Rotate into player-centric frame */
    *prx =  FMUL(fx, pl_ca) + FMUL(fy, pl_sa);
    *pry = -FMUL(fx, pl_sa) + FMUL(fy, pl_ca);
    *prz = wz + obj_z;
}

/* ------------------------------------------------------------------ */
/*  Vertex tables (original cbzone units, stored as s16 to save ROM)    */
/* ------------------------------------------------------------------ */

/* Cube */
static const s16 cube_verts[][3] = {
    {-40, 40,-40},{-40, 40, 40},{ 40, 40, 40},{ 40, 40,-40},
    {-40,-40,-40},{ 40,-40,-40},{ 40,-40, 40},{-40,-40, 40}
};
static const u8 cube_edges[][2] = {
    {0,1},{1,2},{2,3},{3,0},
    {4,5},{5,6},{6,7},{7,4},
    {0,4},{1,7},{2,6},{3,5}
};
#define CUBE_NV 8
#define CUBE_NE 12

/* Pyramid */
static const s16 pyramid_verts[][3] = {
    {-40, 40,-40},{ 40, 40,-40},{ 40,-40,-40},{-40,-40,-40},
    {  0,  0, 40}
};
static const u8 pyramid_edges[][2] = {
    {0,1},{1,2},{2,3},{3,0},
    {0,4},{1,4},{2,4},{3,4}
};
#define PYRAMID_NV 5
#define PYRAMID_NE 8

/* Tank */
static const s16 tank_verts[][3] = {
    /* Hull */
    {-30, 45,-10},{-30, 45, 10},{ 30, 45, 10},{ 30, 45,-10},
    {-30,-45,-10},{ 30,-45,-10},{ 30,-45, 10},{-30,-45, 10},
    /* Turret */
    {-12, 20, 10},{-12, 20, 30},{ 12, 20, 30},{ 12, 20, 10},
    {-12,-20, 10},{ 12,-20, 10},{ 12,-20, 30},{-12,-20, 30},
    /* Barrel */
    {  0,  0, 30},{  0, 60, 30}
};
static const u8 tank_edges[][2] = {
    {0,1},{1,2},{2,3},{3,0},
    {4,5},{5,6},{6,7},{7,4},
    {0,4},{1,7},{2,6},{3,5},
    {8,9},{9,10},{10,11},{11,8},
    {12,13},{13,14},{14,15},{15,12},
    {8,12},{9,15},{10,14},{11,13},
    {16,17}
};
#define TANK_NV 18
#define TANK_NE 21

/* Super-tank */
static const s16 super_verts[][3] = {
    {-40, 50,-12},{-40, 50, 12},{ 40, 50, 12},{ 40, 50,-12},
    {-40,-50,-12},{ 40,-50,-12},{ 40,-50, 12},{-40,-50, 12},
    {-15, 20, 12},{-15, 20, 35},{ 15, 20, 35},{ 15, 20, 12},
    {-15,-20, 12},{ 15,-20, 12},{ 15,-20, 35},{-15,-20, 35},
    {-10,  0, 35},{-10, 55, 35},
    { 10,  0, 35},{ 10, 55, 35}
};
static const u8 super_edges[][2] = {
    {0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},
    {0,4},{1,7},{2,6},{3,5},
    {8,9},{9,10},{10,11},{11,8},{12,13},{13,14},{14,15},{15,12},
    {8,12},{9,15},{10,14},{11,13},
    {16,17},{18,19}
};
#define SUPER_NV 20
#define SUPER_NE 26

/* Missile */
static const s16 missile_verts[][3] = {
    {  0,  0, 60},{-15, 0, 0},{ 15,  0,  0},
    {  0, 15,  0},{  0,-15, 0},{  0,  0,-20}
};
static const u8 missile_edges[][2] = {
    {0,1},{0,2},{0,3},{0,4},
    {1,3},{1,4},{2,3},{2,4},
    {1,5},{2,5},{3,5},{4,5}
};
#define MISSILE_NV 6
#define MISSILE_NE 12

/* Copter */
static const s16 copter_verts[][3] = {
    {-20,  0, 0},{ 20,  0, 0},{  0, 20, 0},{  0,-20, 0},
    {  0,  0, 0},{  0,  0,30},
    {-40,  0,20},{ 40,  0,20}
};
static const u8 copter_edges[][2] = {
    {0,1},{2,3},{4,5},{6,7},{5,6},{5,7}
};
#define COPTER_NV 8
#define COPTER_NE 6

/* Lander */
static const s16 lander_verts[][3] = {
    {-30, 30, 50},{ 30, 30, 50},{ 30,-30, 50},{-30,-30, 50},
    {  0,  0,  0},
    {-40, 40,  0},{ 40, 40,  0},{ 40,-40,  0},{-40,-40,  0}
};
static const u8 lander_edges[][2] = {
    {0,1},{1,2},{2,3},{3,0},
    {0,4},{1,4},{2,4},{3,4},
    {5,6},{6,7},{7,8},{8,5},
    {0,5},{1,6},{2,7},{3,8}
};
#define LANDER_NV 9
#define LANDER_NE 16

/* Salvo (small cross) */
static const s16 salvo_verts[][3] = {
    {-8, 0, 0},{ 8, 0, 0},
    { 0,-8, 0},{ 0, 8, 0}
};
static const u8 salvo_edges[][2] = { {0,1},{2,3} };
#define SALVO_NV 4
#define SALVO_NE 2

/* ------------------------------------------------------------------ */
/*  Per-type colour lookup                                               */
/* ------------------------------------------------------------------ */
static u8 type_color(u16 type)
{
    switch (type) {
        case IS_TANK:    return 3;
        case IS_SUPER:   return 4;
        case IS_MISSILE:
        case IS_COPTER:  return 7;
        case IS_LANDER:  return 5;
        case IS_SALVO:   return 3;
        default:         return 8; /* blocks */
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
        case IS_ABLOCK:  verts=pyramid_verts; edges=pyramid_edges;
                         nv=PYRAMID_NV; ne=PYRAMID_NE; break;
        case IS_CUBE:    verts=cube_verts;    edges=cube_edges;
                         nv=CUBE_NV;    ne=CUBE_NE;    break;
        case IS_TANK:    verts=tank_verts;    edges=tank_edges;
                         nv=TANK_NV;    ne=TANK_NE;    break;
        case IS_SUPER:   verts=super_verts;   edges=super_edges;
                         nv=SUPER_NV;   ne=SUPER_NE;   break;
        case IS_MISSILE: verts=missile_verts; edges=missile_edges;
                         nv=MISSILE_NV; ne=MISSILE_NE; break;
        case IS_COPTER:  verts=copter_verts;  edges=copter_edges;
                         nv=COPTER_NV;  ne=COPTER_NE;  break;
        case IS_LANDER:  verts=lander_verts;  edges=lander_edges;
                         nv=LANDER_NV;  ne=LANDER_NE;  break;
        case IS_SALVO:   verts=salvo_verts;   edges=salvo_edges;
                         nv=SALVO_NV;   ne=SALVO_NE;   break;
        default: return;
    }

    u8 col = (g->attr & IS_EXPLODING) ? 6 : type_color(g->type);

    fix32 obj_ca = bz_cos(g->azm);
    fix32 obj_sa = bz_sin(g->azm);
    fix32 pl_ca  = bz_cos(pl->azm);
    fix32 pl_sa  = bz_sin(pl->azm);

    /* Project all vertices (max 32) */
    s16 sx[32], sy[32];
    bool vis[32];
    u8 i;

    for (i = 0; i < nv && i < 32; i++) {
        fix32 prx, pry, prz;
        vertex_to_pc(
            FIX(verts[i][0]), FIX(verts[i][1]), FIX(verts[i][2]),
            pl->x, pl->y, pl_ca, pl_sa,
            g->x,  g->y,  obj_ca, obj_sa, g->z,
            &prx, &pry, &prz);

        /* Behind the player? */
        vis[i] = (pry > FIX(5));
        if (vis[i])
            project(prx, pry, prz, &sx[i], &sy[i]);
    }

    for (i = 0; i < ne; i++) {
        u8 a = edges[i][0], b = edges[i][1];
        if (vis[a] && vis[b])
            bz_draw_line(sx[a], sy[a], sx[b], sy[b], col);
    }
}

/* ------------------------------------------------------------------ */
/*  Explosion: scatter shrapnel lines outward from object centre         */
/* ------------------------------------------------------------------ */
void bz_draw_explosion(const Object *g, const Object *pl)
{
    u8 frame = g->exp_frame;

    fix32 pl_ca = bz_cos(pl->azm);
    fix32 pl_sa = bz_sin(pl->azm);

    fix32 dx   = g->x - pl->x;
    fix32 dy   = g->y - pl->y;
    fix32 cpry = -FMUL(dx, pl_sa) + FMUL(dy, pl_ca);
    fix32 cprx =  FMUL(dx, pl_ca) + FMUL(dy, pl_sa);

    s16 cx, cy;
    project(cprx, cpry, g->z, &cx, &cy);

    u8 i;
    for (i = 0; i < 6; i++) {
        u16 r1 = bz_rand();
        u16 r2 = bz_rand();
        s16 lx0 = (s16)(cx + (s16)((r1 & 0x1F) - 16) * frame / 4);
        s16 ly0 = (s16)(cy + (s16)((r2 & 0x1F) - 16) * frame / 4);
        s16 lx1 = (s16)(cx + (s16)(((r1 >> 5) & 0x1F) - 16) * frame / 3);
        s16 ly1 = (s16)(cy + (s16)(((r2 >> 5) & 0x1F) - 16) * frame / 3);
        bz_draw_line(lx0, ly0, lx1, ly1, 6);
    }
}

/* ------------------------------------------------------------------ */
/*  Crosshair                                                           */
/* ------------------------------------------------------------------ */
void bz_draw_crosshair(bool aligned)
{
    u8 col = aligned ? 6 : 2;
    s16 cx = VIEW_CX, cy = VIEW_CY;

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
        s16 x0 = (s16)(bz_rand() % VIEW_W);
        s16 y0 = (s16)(bz_rand() % VIEW_H);
        s16 x1 = (s16)(bz_rand() % VIEW_W);
        s16 y1 = (s16)(bz_rand() % VIEW_H);
        bz_draw_line(x0, y0, x1, y1, 6);
    }
}

/* ------------------------------------------------------------------ */
/*  VDP upload: pack framebuffer cells into 4bpp tiles and upload       */
/*                                                                      */
/*  Each 8x8 cell = 64 pixels = 32 bytes (2 pixels/byte, 4bpp).        */
/*  tile_buf is aligned to 4 bytes (u32 array) as VDP_loadTileData     */
/*  takes a const u32*.                                                 */
/* ------------------------------------------------------------------ */
static u32 tile_buf[8]; /* 32 bytes = one 4bpp 8x8 tile */

void bz_flush_to_vdp(u16 vram_tile_base)
{
    u16 cx, cy;
    for (cy = 0; cy < CELLS_Y; cy++) {
        for (cx = 0; cx < CELLS_X; cx++) {
            if (!dirty[cy * CELLS_X + cx]) continue;

            /* Pack 8x8 pixels into 32 bytes (4bpp, high nybble = left pixel) */
            u8 *bp = (u8*)tile_buf;
            u16 row;
            for (row = 0; row < 8; row++) {
                const u8 *src = &framebuf[(cy * 8 + row) * VIEW_W + cx * 8];
                u8 col;
                for (col = 0; col < 8; col += 2) {
                    *bp++ = (u8)((src[col] << 4) | (src[col+1] & 0x0F));
                }
            }

            u16 tile_idx = (u16)(vram_tile_base + cy * CELLS_X + cx);
            VDP_loadTileData(tile_buf, tile_idx, 1, CPU);
            dirty[cy * CELLS_X + cx] = 0;
        }
    }
}
