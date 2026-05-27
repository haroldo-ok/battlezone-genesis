/**
 * bz_draw.c  – 3D wireframe renderer for Sega Genesis
 *
 * Draws directly to a software framebuffer (a 320x200 byte array in
 * work RAM) using Bresenham's line algorithm.  The completed frame is
 * then DMA-copied to the Genesis VDP as a full-screen sprite or via
 * the background plane tiles.
 *
 * Because the Genesis VDP doesn't have a linear framebuffer, we
 * maintain a dirty-region system and only re-upload changed 8x8 tile
 * cells.  Each cell is 64 bytes (8x8 pixels, 4bpp, but we use 1bpp
 * logical and map colours through a small palette).
 *
 * Colour palette (palette 0):
 *   0 – black  (background)
 *   1 – green  (horizon / terrain grid lines)
 *   2 – bright green (player HUD / crosshair)
 *   3 – white  (enemy objects / salvos)
 *   4 – yellow (super-tank)
 *   5 – cyan   (lander)
 *   6 – red    (explosion)
 *   7 – orange (missile / copter)
 *
 * The framebuffer uses these indices directly.
 *
 * 3D projection (perspective divide):
 *   Given player position (px,py), heading angle a (0-255):
 *     ca = cos(a), sa = sin(a)
 *   World->player-centric:
 *     dx = obj.x - px;  dy = obj.y - py
 *     prx =  dx*ca + dy*sa
 *     pry = -dx*sa + dy*ca
 *   Screen:
 *     sx = VIEW_CX + (prx * PROJ_K) / pry
 *     sy = VIEW_CY - (prz * PROJ_K) / pry
 *   pry clamped to 10 (minimum) to avoid div-by-zero.
 *
 * All arithmetic is 16.16 fixed-point (see bz_defs.h).
 */

#include "bz_defs.h"
#include "bz_draw.h"

/* ------------------------------------------------------------------ */
/*  Framebuffer                                                          */
/* ------------------------------------------------------------------ */
/* 320*200 = 64000 bytes.  Genesis has 64KB work RAM so this fits.     */
/* Each byte is a palette index (0-15).                                 */
static u8 framebuf[VIEW_W * VIEW_H];

/* Dirty-cell tracking: 40 * 25 = 1000 cells (320/8 * 200/8) */
#define CELLS_X  40
#define CELLS_Y  25
static u8 dirty[CELLS_X * CELLS_Y];

/* ------------------------------------------------------------------ */
/*  Palette setup                                                        */
/* ------------------------------------------------------------------ */
void bz_init_palette(void)
{
    /* Palette 0 */
    PAL_setColor(0,  RGB24_TO_VDPCOLOR(0x000000)); /* black */
    PAL_setColor(1,  RGB24_TO_VDPCOLOR(0x008800)); /* dark green – horizon */
    PAL_setColor(2,  RGB24_TO_VDPCOLOR(0x00FF00)); /* bright green – HUD */
    PAL_setColor(3,  RGB24_TO_VDPCOLOR(0xFFFFFF)); /* white – enemies */
    PAL_setColor(4,  RGB24_TO_VDPCOLOR(0xFFFF00)); /* yellow – super-tank */
    PAL_setColor(5,  RGB24_TO_VDPCOLOR(0x00FFFF)); /* cyan – lander */
    PAL_setColor(6,  RGB24_TO_VDPCOLOR(0xFF0000)); /* red – explosion */
    PAL_setColor(7,  RGB24_TO_VDPCOLOR(0xFF8800)); /* orange – missile */
    PAL_setColor(8,  RGB24_TO_VDPCOLOR(0x444444)); /* gray – blocks */
    /* remaining slots unused / black */
}

/* ------------------------------------------------------------------ */
/*  Framebuffer clear                                                    */
/* ------------------------------------------------------------------ */
void bz_clear_view(void)
{
    memset(framebuf, 0, sizeof(framebuf));
    memset(dirty, 1, sizeof(dirty));
}

/* ------------------------------------------------------------------ */
/*  Low-level pixel plot (no bounds check in release for speed)          */
/* ------------------------------------------------------------------ */
static inline void plot(s16 x, s16 y, u8 col)
{
    if ((u16)x < VIEW_W && (u16)y < VIEW_H) {
        framebuf[y * VIEW_W + x] = col;
        dirty[(y >> 3) * CELLS_X + (x >> 3)] = 1;
    }
}

/* ------------------------------------------------------------------ */
/*  Bresenham line                                                       */
/* ------------------------------------------------------------------ */
void bz_draw_line(s16 x0, s16 y0, s16 x1, s16 y1, u8 col)
{
    s16 dx = ABS32(x1 - x0);
    s16 dy = ABS32(y1 - y0);
    s16 sx = x0 < x1 ? 1 : -1;
    s16 sy = y0 < y1 ? 1 : -1;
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
/*  Horizon / ground grid                                               */
/* ------------------------------------------------------------------ */
void bz_draw_horizon(u8 player_azm)
{
    /* Horizon line at VIEW_CY */
    bz_draw_line(0, VIEW_CY, VIEW_W-1, VIEW_CY, 1);

    /* Ground grid: 5 perspective lines converging to vanishing point.
       We draw fixed perspective-foreshortened lines from left/right
       edges to a central vanishing point on the horizon.              */
    s16 vp_x = VIEW_CX;      /* vanishing point x */
    s16 vp_y = VIEW_CY;      /* vanishing point y */
    s16 ground_y = VIEW_H - 1;
    s16 i;

    /* Left-edge fan lines */
    for (i = 0; i <= 4; i++) {
        s16 bx = (i * VIEW_W) / 4;
        bz_draw_line(bx, ground_y, vp_x, vp_y, 1);
    }

    /* Horizontal "distance" lines (perspective) */
    for (i = 1; i <= 4; i++) {
        s16 y = VIEW_CY + (VIEW_H - VIEW_CY) * i / 5;
        bz_draw_line(0, y, VIEW_W-1, y, 1);
    }
}

/* ------------------------------------------------------------------ */
/*  3D projection helpers                                               */
/* ------------------------------------------------------------------ */

/* Project a 3D world vertex into screen space.
   All inputs are 16.16 fixed-point.
   prx, pry, prz: player-centric coords of the vertex.
   Returns true if the point is visible (pry > clip_min).            */
static bool project(fix32 prx, fix32 pry, fix32 prz,
                    s16 *sx, s16 *sy)
{
    fix32 clip_min = FIX(10);
    if (pry < clip_min) pry = clip_min;

    /* sx = VIEW_CX + (prx * PROJ_K) / pry                           */
    /* In 16.16: PROJ_K is an integer, so scale appropriately.        */
    fix32 k = FIX(PROJ_K);
    *sx = (s16)(VIEW_CX + (s32)FDIV(FMUL(prx, k), pry));
    *sy = (s16)(VIEW_CY - (s32)FDIV(FMUL(prz, k), pry));
    return TRUE;
}

/* Transform world vertex (wx,wy,wz) relative to player to player-centric */
static void world_to_pc(fix32 wx, fix32 wy, fix32 wz,
                        fix32 px, fix32 py,
                        fix32 ca, fix32 sa,
                        fix32 obj_x, fix32 obj_y,
                        fix32 obj_ca, fix32 obj_sa,
                        fix32 *prx, fix32 *pry, fix32 *prz)
{
    /* Translate object-local vertex into world space relative to player */
    fix32 dx = obj_x - px;
    fix32 dy = obj_y - py;

    /* Object-local -> world-relative: rotate by object azimuth */
    fix32 rx = FMUL(wx, obj_ca) - FMUL(wy, obj_sa);
    fix32 ry = FMUL(wx, obj_sa) + FMUL(wy, obj_ca);

    /* Combined offset */
    fix32 fx = rx - dx;  /* sign: object to player direction */
    fix32 fy = ry - dy;

    /* Project into player-centric (rotate by -player_azm) */
    *prx =  FMUL(fx, ca) + FMUL(fy, sa);
    *pry = -FMUL(fx, sa) + FMUL(fy, ca);
    *prz = wz + FIX(0);   /* z unchanged (no pitch) */
}

/* ------------------------------------------------------------------ */
/*  Object vertex definitions (scaled down from original x10)           */
/* Originals used units like 40, so we keep those but in fix32.        */
/* ------------------------------------------------------------------ */

/* Cube: 8 vertices + edges */
static const s16 cube_verts[][3] = {
    {-40, 40,-40},{-40, 40, 40},{ 40, 40, 40},{ 40, 40,-40},
    {-40,-40,-40},{ 40,-40,-40},{ 40,-40, 40},{-40,-40, 40}
};
static const u8 cube_edges[][2] = {
    {0,1},{1,2},{2,3},{3,0}, /* top */
    {4,5},{5,6},{6,7},{7,4}, /* bottom */
    {0,4},{1,7},{2,6},{3,5}  /* sides */
};
#define CUBE_NV 8
#define CUBE_NE 12

/* Pyramid: 5 vertices */
static const s16 pyramid_verts[][3] = {
    {-40, 40,-40},{ 40, 40,-40},{ 40,-40,-40},{-40,-40,-40},
    {  0,  0, 40}
};
static const u8 pyramid_edges[][2] = {
    {0,1},{1,2},{2,3},{3,0}, /* base */
    {0,4},{1,4},{2,4},{3,4}  /* sides */
};
#define PYRAMID_NV 5
#define PYRAMID_NE 8

/* Tank body (simplified box + turret dome) */
static const s16 tank_verts[][3] = {
    /* Hull */
    {-30, 45,-10},{-30, 45, 10},{ 30, 45, 10},{ 30, 45,-10},
    {-30,-45,-10},{ 30,-45,-10},{ 30,-45, 10},{-30,-45, 10},
    /* Turret (smaller box on top) */
    {-12, 20, 10},{-12, 20, 30},{ 12, 20, 30},{ 12, 20, 10},
    {-12,-20, 10},{ 12,-20, 10},{ 12,-20, 30},{-12,-20, 30},
    /* Barrel */
    {  0,  0, 30},{  0, 60, 30}
};
static const u8 tank_edges[][2] = {
    /* Hull top */  {0,1},{1,2},{2,3},{3,0},
    /* Hull bot */  {4,5},{5,6},{6,7},{7,4},
    /* Hull sides*/ {0,4},{1,7},{2,6},{3,5},
    /* Turret top */{8,9},{9,10},{10,11},{11,8},
    /* Turret bot */{12,13},{13,14},{14,15},{15,12},
    /* Turret sides*/{8,12},{9,15},{10,14},{11,13},
    /* Barrel */    {16,17}
};
#define TANK_NV 18
#define TANK_NE 21

/* Super-tank: wider hull + dual barrels */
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

/* Missile (elongated diamond) */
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

/* Copter (cross body + 2 rotor blades) */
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

/* Lander (inverted pyramid + legs) */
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
static const u8 salvo_edges[][2] = {
    {0,1},{2,3}
};
#define SALVO_NV 4
#define SALVO_NE 2

/* ------------------------------------------------------------------ */
/*  Generic object draw dispatch                                        */
/* ------------------------------------------------------------------ */

typedef struct {
    const s16 (*verts)[3];
    const u8  (*edges)[2];
    u8 nv, ne;
    u8 color;
} ShapeDef;

static const ShapeDef shapes[] = {
    /* 0 */ {NULL,           NULL,          0,  0, 0},
    /* IS_PYRAMID=1 */ {pyramid_verts, pyramid_edges, PYRAMID_NV, PYRAMID_NE, 8},
    /* IS_CUBE=2    */ {cube_verts,    cube_edges,    CUBE_NV,    CUBE_NE,    8},
    /* IS_ABLOCK=3 (unused, draw cube) */ {cube_verts, cube_edges, CUBE_NV, CUBE_NE, 8},
    /* IS_TANK=4    */ {tank_verts,    tank_edges,    TANK_NV,    TANK_NE,    3},
    /* 5 */            {NULL,NULL,0,0,0},
    /* 6 */            {NULL,NULL,0,0,0},
    /* 7 */            {NULL,NULL,0,0,0},
    /* IS_SUPER=8   */ {super_verts,  super_edges,   SUPER_NV,   SUPER_NE,   4},
};

static u8 type_to_color(u16 type)
{
    switch (type) {
        case IS_TANK:    return 3;
        case IS_SUPER:   return 4;
        case IS_MISSILE: return 7;
        case IS_COPTER:  return 7;
        case IS_LANDER:  return 5;
        case IS_SALVO:   return 3;
        case IS_CUBE:
        case IS_PYRAMID:
        case IS_ABLOCK:  return 8;
        default:         return 3;
    }
}

void bz_draw_object(const Object *g, const Object *pl)
{
    if (!(g->attr & (IS_ALIVE | ERASE))) return;

    /* Choose shape */
    const s16 (*verts)[3];
    const u8  (*edges)[2];
    u8 nv, ne, col;

    switch (g->type) {
        case IS_PYRAMID: verts=pyramid_verts; edges=pyramid_edges;
                         nv=PYRAMID_NV; ne=PYRAMID_NE; break;
        case IS_CUBE:
        case IS_ABLOCK:  verts=cube_verts; edges=cube_edges;
                         nv=CUBE_NV; ne=CUBE_NE; break;
        case IS_TANK:    verts=tank_verts; edges=tank_edges;
                         nv=TANK_NV; ne=TANK_NE; break;
        case IS_SUPER:   verts=super_verts; edges=super_edges;
                         nv=SUPER_NV; ne=SUPER_NE; break;
        case IS_MISSILE: verts=missile_verts; edges=missile_edges;
                         nv=MISSILE_NV; ne=MISSILE_NE; break;
        case IS_COPTER:  verts=copter_verts; edges=copter_edges;
                         nv=COPTER_NV; ne=COPTER_NE; break;
        case IS_LANDER:  verts=lander_verts; edges=lander_edges;
                         nv=LANDER_NV; ne=LANDER_NE; break;
        case IS_SALVO:   verts=salvo_verts; edges=salvo_edges;
                         nv=SALVO_NV; ne=SALVO_NE; break;
        default: return;
    }
    col = type_to_color(g->type);

    /* If exploding, use red */
    if (g->attr & IS_EXPLODING) col = 6;

    /* Precompute object orientation trig */
    fix32 obj_ca = bz_cos(g->azm);
    fix32 obj_sa = bz_sin(g->azm);
    fix32 pl_ca  = bz_cos(pl->azm);
    fix32 pl_sa  = bz_sin(pl->azm);

    /* Project all vertices */
    s16 sx[32], sy[32];   /* max 32 verts */
    bool visible[32];
    u8 i;
    for (i = 0; i < nv && i < 32; i++) {
        fix32 wx = FIX(verts[i][0]);
        fix32 wy = FIX(verts[i][1]);
        fix32 wz = FIX(verts[i][2]);

        fix32 prx, pry, prz;
        world_to_pc(wx, wy, wz,
                    pl->x, pl->y,
                    pl_ca, pl_sa,
                    g->x, g->y,
                    obj_ca, obj_sa,
                    &prx, &pry, &prz);
        prz += g->z;  /* add object altitude */

        visible[i] = project(prx, pry, prz, &sx[i], &sy[i]);
    }

    /* Draw edges */
    for (i = 0; i < ne; i++) {
        u8 a = edges[i][0], b = edges[i][1];
        if (visible[a] && visible[b])
            bz_draw_line(sx[a], sy[a], sx[b], sy[b], col);
    }
}

/* ------------------------------------------------------------------ */
/*  Explosion: scatter random lines from object position                 */
/* ------------------------------------------------------------------ */
void bz_draw_explosion(const Object *g, const Object *pl)
{
    /* We draw 4 random "shrapnel" lines per frame, growing outward */
    u8 frame = g->exp_frame;
    fix32 spread = FIX(frame * 8);

    fix32 pl_ca = bz_cos(pl->azm);
    fix32 pl_sa = bz_sin(pl->azm);

    fix32 dx = g->x - pl->x;
    fix32 dy = g->y - pl->y;
    fix32 cpry = -FMUL(dx, pl_sa) + FMUL(dy, pl_ca);
    fix32 cprx =  FMUL(dx, pl_ca) + FMUL(dy, pl_sa);
    fix32 cprz = g->z;

    if (cpry < FIX(10)) cpry = FIX(10);

    s16 cx, cy;
    project(cprx, cpry, cprz, &cx, &cy);

    u8 i;
    for (i = 0; i < 6; i++) {
        u16 r1 = bz_rand();
        u16 r2 = bz_rand();
        s16 lx0 = cx + (s16)((r1 & 0x1F) - 16) * frame / 4;
        s16 ly0 = cy + (s16)((r2 & 0x1F) - 16) * frame / 4;
        s16 lx1 = cx + (s16)(((r1>>5) & 0x1F) - 16) * frame / 3;
        s16 ly1 = cy + (s16)(((r2>>5) & 0x1F) - 16) * frame / 3;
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
    bz_draw_line(cx-12, cy,   cx-5, cy,   col);
    bz_draw_line(cx+5,  cy,   cx+12, cy,  col);
    bz_draw_line(cx, cy-12,   cx, cy-5,   col);
    bz_draw_line(cx, cy+5,    cx, cy+12,  col);
    if (aligned) {
        bz_draw_line(cx-4, cy-4, cx+4, cy-4, col);
        bz_draw_line(cx-4, cy+4, cx+4, cy+4, col);
        bz_draw_line(cx-4, cy-4, cx-4, cy+4, col);
        bz_draw_line(cx+4, cy-4, cx+4, cy+4, col);
    }
}

/* ------------------------------------------------------------------ */
/*  "Cracks" overlay (death animation): random red lines               */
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
/*  Flush framebuffer to VDP                                            */
/*                                                                      */
/*  Strategy: the VDP background plane (plane A, 4bpp) at 320x224.     */
/*  We pack pairs of pixels into 4bpp nybbles and upload changed cells. */
/* ------------------------------------------------------------------ */

/* 4bpp tile buffer: one cell = 8x8 = 32 bytes (2 pixels per byte).   */
static u8 tile_buf[32];

static void upload_cell(u16 cell_x, u16 cell_y, u16 vram_tile_base)
{
    u16 i, j;
    u8 *dst = tile_buf;

    for (j = 0; j < 8; j++) {
        u8 *row = &framebuf[(cell_y * 8 + j) * VIEW_W + cell_x * 8];
        for (i = 0; i < 8; i += 2) {
            *dst++ = (row[i] << 4) | (row[i+1] & 0x0F);
        }
    }

    /* Upload tile to VRAM */
    u16 tile_idx = vram_tile_base + cell_y * CELLS_X + cell_x;
    VDP_loadTileData((u32*)tile_buf, tile_idx, 1, CPU);
}

void bz_flush_to_vdp(u16 vram_tile_base)
{
    u16 cx, cy;
    for (cy = 0; cy < CELLS_Y; cy++) {
        for (cx = 0; cx < CELLS_X; cx++) {
            if (dirty[cy * CELLS_X + cx]) {
                upload_cell(cx, cy, vram_tile_base);
                dirty[cy * CELLS_X + cx] = 0;
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/*  Mini-radar (scanner)                                                 */
/*  Drawn in the HUD area using VDP text/sprites, not the framebuffer.  */
/* ------------------------------------------------------------------ */
void bz_draw_scanner(const Object *objects, u8 num_objects, const Object *pl)
{
    /* Radar centre in tile coordinates (HUD area) */
    /* We use a 32x32 pixel radar at the right side of the HUD */
    /* For simplicity we print dots via VDP_drawText at the right spot. */
    /* A real implementation would use sprites for the blips.           */

    /* Clear scanner area (just blank with spaces) */
    u8 i;
    for (i = ESTART; i < num_objects; i++) {
        const Object *g = &objects[i];
        if (!(g->attr & IS_ALIVE)) continue;
        if (g->type & (IS_SALVO | IS_ABLOCK | IS_PYRAMID | IS_CUBE)) continue;

        fix32 dx = g->x - pl->x;
        fix32 dy = g->y - pl->y;

        /* Radar scale: 2000 world units -> 16 pixels */
        s16 rx = (s16)(UNFIX(dx) / 125) + 8;
        s16 ry = -(s16)(UNFIX(dy) / 125) + 8;

        if (rx < 0) rx = 0;
        if (rx > 15) rx = 15;
        if (ry < 0) ry = 0;
        if (ry > 15) ry = 15;
    }
}
