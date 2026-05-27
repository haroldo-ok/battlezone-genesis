/**
 * main.c  – Battlezone Sega Genesis Port
 *
 * Entry point and main game loop.
 *
 * Ported from cbzone (Todd W. Mummert, CMU 1990-1995).
 * Adapted for Sega Genesis using SGDK 1.70.
 *
 * Build with:
 *   make  (GDK=/opt/sgdk must be set)
 *
 * Copyright Notice (original):
 *   This program is freely distributable on a nonprofit basis as long
 *   as this notice is maintained on all copies.  Inclusion of any
 *   program code or derivative thereof for commercial purposes is
 *   expressly forbidden.  December 10, 1990.
 *
 * Genesis port notes:
 *   - All float arithmetic replaced with 16.16 fixed-point.
 *   - X11/VMS/Unix I/O replaced with SGDK VDP / joypad API.
 *   - Score persistence omitted (no SRAM support in base build;
 *     can be added by enabling SRAM in the SGDK linker script).
 *   - Game objects run in a single-player loop at ~60 fps (NTSC).
 *   - Framebuffer (320x200 byte array) is packed to 4bpp tiles and
 *     DMA-uploaded to VDP plane A each frame; only dirty cells updated.
 *
 * Memory map (approximate, all in 68000 work RAM 0xFF0000-0xFFFFFF):
 *   GameState  : ~8 KB
 *   framebuf   : 64 KB  (320*200)  [in bz_draw.c]
 *   tile_buf   :  32 B  scratch
 *   Stack / misc: remainder
 *
 * VRAM layout:
 *   Tile index 0        : blank tile
 *   Tiles 1 – 1000      : 3D view framebuffer cells (40*25)
 *   Tiles 1001 – 1400   : SGDK system font (for HUD text)
 *   Plane A map         : 40*28 = 1120 entries
 */

#include <genesis.h>
#include "bz_defs.h"
#include "bz_draw.h"
#include "bz_game.h"
#include "bz_hud.h"

/* ------------------------------------------------------------------ */
/*  Global state (referenced by AI routines in bz_game.c)               */
/* ------------------------------------------------------------------ */
GameState *g_gs;

/* ------------------------------------------------------------------ */
/*  VRAM tile base for the 3D framebuffer cells                          */
/* ------------------------------------------------------------------ */
#define FB_TILE_BASE    1       /* tiles 1 .. 1000 */
#define FONT_TILE_BASE  1001    /* SGDK font loaded here */

/* ------------------------------------------------------------------ */
/*  Game states                                                          */
/* ------------------------------------------------------------------ */
typedef enum {
    GS_TITLE,
    GS_PLAYING,
    GS_DEAD_PAUSE,
    GS_GAME_OVER,
} AppState;

/* ------------------------------------------------------------------ */
/*  VDP / plane initialisation                                           */
/* ------------------------------------------------------------------ */
static void init_vdp(void)
{
    /* H40 mode: 320x224 */
    VDP_setScreenWidth320();

    /* Plane sizes: 64 wide, 32 tall (smallest that covers 40*28) */
    VDP_setPlaneSize(64, 32, TRUE);

    /* Plane A = game world / 3D view
       Plane B = background (solid black, unused)
       Window  = unused */
    VDP_setBGAAddress(0xC000);
    VDP_setBGBAddress(0xE000);

    /* Clear planes */
    VDP_clearPlane(BG_A, TRUE);
    VDP_clearPlane(BG_B, TRUE);

    /* Set scroll to 0 */
    VDP_setHorizontalScroll(BG_A, 0);
    VDP_setVerticalScroll(BG_A, 0);

    /* Load a blank tile at index 0 (all black) */
    u32 blank[8] = {0};
    VDP_loadTileData(blank, 0, 1, CPU);

    /* Pre-fill plane A map: rows 0-24 point to framebuffer tiles,
       rows 25-27 are blank (HUD drawn with VDP_drawText overlay). */
    u16 row, col;
    for (row = 0; row < 25; row++) {
        for (col = 0; col < 40; col++) {
            u16 tile_idx = FB_TILE_BASE + row * 40 + col;
            VDP_setTileMapXY(BG_A, TILE_ATTR_FULL(PAL0, FALSE, FALSE, FALSE, tile_idx),
                             col, row);
        }
    }
    /* Rows 25-27: plain black tiles (HUD text drawn on top) */
    for (row = 25; row < 28; row++)
        for (col = 0; col < 40; col++)
            VDP_setTileMapXY(BG_A, TILE_ATTR_FULL(PAL0, FALSE, FALSE, FALSE, 0),
                             col, row);
}

/* ------------------------------------------------------------------ */
/*  Seed the RNG from VDP counter                                        */
/* ------------------------------------------------------------------ */
static void seed_rng(void)
{
    /* VDP HCounter gives ~8-bit randomness based on when the game boots */
    u16 seed = (u16)GET_HVCOUNTER;
    seed ^= (seed << 8);
    seed ^= 0x5A3C;
    bz_rand_seed(seed);
}

/* ------------------------------------------------------------------ */
/*  Main game loop iteration                                             */
/* ------------------------------------------------------------------ */
static void game_tick(GameState *gs)
{
    if (gs->paused) return;

    bz_handle_input(gs);
    bz_update_positions(gs);
    bz_update_projections(gs);
    bz_check_collisions(gs);
    bz_expire_objects(gs);
    bz_update_missile_run(gs);
    bz_place_objects(gs);
    bz_update_flags(gs);
    bz_handle_death(gs);
}

/* ------------------------------------------------------------------ */
/*  Render a frame                                                       */
/* ------------------------------------------------------------------ */
static void render_frame(GameState *gs)
{
    bz_clear_view();

    Object *pl = &gs->obj[0];
    bz_draw_horizon(pl->azm);

    /* Draw all visible objects back-to-front (sorted by range desc) */
    /* Simple insertion: just iterate all; overdraw handles depth.    */
    u8 i;
    for (i = BSTART; i < MAX_OBJECTS; i++) {
        Object *g = &gs->obj[i];
        if (g->attr & (IS_ALIVE | ERASE))
            bz_draw_object(g, pl);
    }
    for (i = ESTART; i < SSTART; i++) {
        Object *g = &gs->obj[i];
        if (g->attr & (IS_ALIVE | ERASE))
            bz_draw_object(g, pl);
        else if (g->attr & (IS_EXPLODING | EXERASE))
            bz_draw_explosion(g, pl);
    }
    for (i = SSTART; i < BSTART; i++) {
        Object *s = &gs->obj[i];
        if (s->attr & IS_ALIVE)
            bz_draw_object(s, pl);
        else if (s->attr & (IS_EXPLODING | EXERASE))
            bz_draw_explosion(s, pl);
    }

    /* Crosshair */
    bz_draw_crosshair(gs->aligned);

    /* Death cracks overlay */
    if (gs->dead && gs->deadcount % 5 == 0)
        bz_draw_cracks();

    /* Upload to VDP */
    bz_flush_to_vdp(FB_TILE_BASE);

    /* HUD */
    bz_hud_update(gs);
}

/* ------------------------------------------------------------------ */
/*  Title screen loop                                                    */
/* ------------------------------------------------------------------ */
static bool wait_for_start(void)
{
    bz_hud_title();
    while (TRUE) {
        SYS_doVBlankProcess();
        u16 pad = JOY_readJoypad(JOY_1);
        if (pad & BUTTON_START) return TRUE;
    }
}

/* ------------------------------------------------------------------ */
/*  Entry point                                                          */
/* ------------------------------------------------------------------ */
int main(bool hard_reset)
{
    /* SGDK init */
    JOY_init();

    init_vdp();
    bz_init_palette();
    bz_hud_init();
    seed_rng();

    /* Allocate game state (static in practice; put in BSS) */
    static GameState gs_storage;
    GameState *gs = &gs_storage;
    g_gs = gs;

    AppState app = GS_TITLE;

restart:
    memset(gs, 0, sizeof(GameState));
    gs->lives        = 3;
    gs->scorebase    = 0;
    gs->nextmissile  = 1200;
    gs->firstmissile = TRUE;

    bz_init_objects(gs);

    if (!wait_for_start()) goto restart;

    /* Place initial objects */
    bz_place_objects(gs);

    /* Main loop */
    while (!gs->game_over) {
        /* Wait for VBlank to sync to 60 fps */
        SYS_doVBlankProcess();

        game_tick(gs);
        render_frame(gs);
    }

    /* Game Over */
    bz_hud_game_over(gs->score);
    while (TRUE) {
        SYS_doVBlankProcess();
        u16 pad = JOY_readJoypad(JOY_1);
        if (pad & BUTTON_START) goto restart;
    }

    return 0;
}
