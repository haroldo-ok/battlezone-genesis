/**
 * main.c  – Battlezone Sega Genesis Port
 *
 * Entry point and main game loop.
 * Adapted from cbzone (Todd W. Mummert, CMU 1990-1995).
 * Uses SGDK 1.70.
 *
 * VRAM layout:
 *   Tile 0         : blank (all black)
 *   Tiles 1..1000  : 3D framebuffer cells (40 cols * 25 rows)
 *   SGDK font      : loaded by VDP_drawText into its default location
 *
 * Plane A (BG_A): 64x32 tile map.
 *   Rows 0-24  : 3D view (mapped to framebuffer tiles 1..1000)
 *   Rows 25-27 : HUD (blank tiles; text drawn with VDP_drawText)
 */

#include <genesis.h>
#include "bz_defs.h"
#include "bz_draw.h"
#include "bz_game.h"
#include "bz_hud.h"

/* ------------------------------------------------------------------ */
/*  Global game state – visible to AI routines in bz_game.c             */
/* ------------------------------------------------------------------ */
GameState *g_gs;

/* ------------------------------------------------------------------ */
/*  VRAM tile index for first framebuffer cell                           */
/* ------------------------------------------------------------------ */
#define FB_TILE_BASE  1u

/* ------------------------------------------------------------------ */
/*  VDP initialisation                                                   */
/* ------------------------------------------------------------------ */
static void init_vdp(void)
{
    u16 row, col;

    VDP_setScreenWidth320();
    VDP_setPlaneSize(64, 32, TRUE);

    VDP_setBGAAddress(0xC000);
    VDP_setBGBAddress(0xE000);

    VDP_clearPlane(BG_A, TRUE);
    VDP_clearPlane(BG_B, TRUE);

    VDP_setHorizontalScroll(BG_A, 0);
    VDP_setVerticalScroll(BG_A, 0);
    VDP_setHorizontalScroll(BG_B, 0);
    VDP_setVerticalScroll(BG_B, 0);

    /* Upload blank tile at index 0 */
    {
        u32 blank[8];
        u16 i;
        for (i = 0; i < 8; i++) blank[i] = 0;
        VDP_loadTileData(blank, 0, 1, CPU);
    }

    /* Map rows 0-24 to framebuffer tiles */
    for (row = 0; row < 25; row++)
        for (col = 0; col < 40; col++)
            VDP_setTileMapXY(BG_A,
                TILE_ATTR_FULL(PAL0, FALSE, FALSE, FALSE,
                               (u16)(FB_TILE_BASE + row * 40 + col)),
                col, row);

    /* Rows 25-27: blank tiles (HUD text drawn on top) */
    for (row = 25; row < 28; row++)
        for (col = 0; col < 40; col++)
            VDP_setTileMapXY(BG_A,
                TILE_ATTR_FULL(PAL0, FALSE, FALSE, FALSE, 0),
                col, row);
}

/* ------------------------------------------------------------------ */
/*  Seed the RNG from VDP HV counter                                    */
/* ------------------------------------------------------------------ */
static void seed_rng(void)
{
    u16 seed = GET_HVCOUNTER;
    seed ^= (u16)(seed << 5);
    seed ^= 0x5A3C;
    if (seed == 0) seed = 0xACE1;
    bz_rand_seed(seed);
}

/* ------------------------------------------------------------------ */
/*  One game-logic tick                                                  */
/* ------------------------------------------------------------------ */
static void game_tick(GameState *gs)
{
    /* bz_handle_input always runs so pause/unpause works every frame  */
    bz_handle_input(gs);
    if (gs->paused) return;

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
/*  Render one frame                                                     */
/* ------------------------------------------------------------------ */
static void render_frame(GameState *gs)
{
    const Object *pl = &gs->obj[0];
    u8 i;

    bz_clear_view();
    bz_draw_horizon(pl->azm);

    for (i = BSTART; i < MAX_OBJECTS; i++) {
        const Object *g = &gs->obj[i];
        if (g->attr & (IS_ALIVE | ERASE))
            bz_draw_object(g, pl);
    }
    for (i = ESTART; i < SSTART; i++) {
        const Object *g = &gs->obj[i];
        if      (g->attr & (IS_ALIVE | ERASE))        bz_draw_object(g, pl);
        else if (g->attr & (IS_EXPLODING | EXERASE))  bz_draw_explosion(g, pl);
    }
    for (i = SSTART; i < BSTART; i++) {
        const Object *s = &gs->obj[i];
        if      (s->attr & IS_ALIVE)                   bz_draw_object(s, pl);
        else if (s->attr & (IS_EXPLODING | EXERASE))   bz_draw_explosion(s, pl);
    }

    bz_draw_crosshair(gs->aligned);

    if (gs->dead && (gs->deadcount % 5 == 0))
        bz_draw_cracks();

    bz_flush_to_vdp(FB_TILE_BASE);
    bz_hud_update(gs);
}

/* ------------------------------------------------------------------ */
/*  Title screen: show it, wait for Start pressed AND released          */
/* ------------------------------------------------------------------ */
static void wait_for_start(void)
{
    bz_hud_title();

    /* Wait for Start to be pressed */
    JOY_waitPress(JOY_1, BUTTON_START);

    /* Wait for Start to be fully released.
       Critical: without this, bz_handle_input() sees Start still held
       on the very first frame, last_pad==0 so the edge-detect fires,
       and paused is set to TRUE immediately.                          */
    while (JOY_readJoypad(JOY_1) & BUTTON_START)
        SYS_doVBlankProcess();

    /* Two extra silent frames to flush any joypad latency             */
    SYS_doVBlankProcess();
    SYS_doVBlankProcess();

    /* Clear the title plane before the 3D view takes over             */
    VDP_clearPlane(BG_A, TRUE);

    /* Re-map the framebuffer tiles (clearPlane wiped the tile map)    */
    {
        u16 row, col;
        for (row = 0; row < 25; row++)
            for (col = 0; col < 40; col++)
                VDP_setTileMapXY(BG_A,
                    TILE_ATTR_FULL(PAL0, FALSE, FALSE, FALSE,
                                   (u16)(FB_TILE_BASE + row * 40 + col)),
                    col, row);
    }
}

/* ------------------------------------------------------------------ */
/*  Reset / initialise a fresh game                                      */
/* ------------------------------------------------------------------ */
static void new_game(GameState *gs)
{
    u16 i;
    for (i = 0; i < sizeof(GameState); i++) ((u8*)gs)[i] = 0;

    gs->lives        = 3;
    gs->nextmissile  = 1200;
    gs->firstmissile = TRUE;

    bz_init_objects(gs);

    /* Explicitly reset the static last_pad inside bz_handle_input by
       calling it once with a zeroed state; the function will record 0
       as the previous pad state, preventing false edge-detects.       */
    bz_reset_input();
}

/* ------------------------------------------------------------------ */
/*  Entry point                                                          */
/* ------------------------------------------------------------------ */
int main(bool hard_reset)
{
    (void)hard_reset;

    JOY_init();
    init_vdp();
    bz_init_palette();
    bz_hud_init();
    seed_rng();

    static GameState gs_storage;
    g_gs = &gs_storage;

restart:
    new_game(g_gs);
    wait_for_start();
    bz_place_objects(g_gs);

    while (!g_gs->game_over) {
        SYS_doVBlankProcess();
        game_tick(g_gs);
        render_frame(g_gs);
    }

    bz_hud_game_over(g_gs->score);
    JOY_waitPress(JOY_1, BUTTON_START);
    while (JOY_readJoypad(JOY_1) & BUTTON_START)
        SYS_doVBlankProcess();
    goto restart;

    return 0;
}
