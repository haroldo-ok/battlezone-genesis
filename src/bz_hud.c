/**
 * bz_hud.c  – Battlezone Genesis Port: HUD overlay
 *
 * Uses VDP_drawText() which writes to the default text plane (BG_A by
 * default in SGDK).  The text font is loaded automatically by SGDK at
 * startup into VRAM above our framebuffer tiles.
 *
 * HUD rows (tile row 25-27, y=200-223 on screen):
 *   Row 25: SCORE: xxxxxxxx   [warnings]   LIVES: ***
 *   Row 26: status messages / pause
 *   Row 27: "BATTLEZONE"
 */

#include <genesis.h>
#include "bz_defs.h"
#include "bz_hud.h"

/* ------------------------------------------------------------------ */
/*  Static utility: integer to decimal string, right-justified          */
/*  (no libc printf available in SGDK ROM builds)                       */
/* ------------------------------------------------------------------ */
static void int_to_str(s32 val, char *buf, u8 width)
{
    u8 i;
    for (i = 0; i < width; i++) buf[i] = ' ';
    buf[width] = '\0';

    if (val < 0) { buf[0] = '-'; val = -val; }

    s8 pos = (s8)(width - 1);
    do {
        buf[pos--] = (char)('0' + (val % 10));
        val /= 10;
    } while (val > 0 && pos >= 0);
}

/* ------------------------------------------------------------------ */
/*  Initialise HUD (static labels)                                      */
/* ------------------------------------------------------------------ */
void bz_hud_init(void)
{
    /* VDP_drawText uses whatever text plane SGDK defaulted to (BG_A)  */
    VDP_drawText("SCORE:",   0, 25);
    VDP_drawText("LIVES:",  27, 25);
    VDP_drawText("BATTLEZONE", 15, 27);
}

/* ------------------------------------------------------------------ */
/*  Update dynamic HUD elements every frame                             */
/* ------------------------------------------------------------------ */
void bz_hud_update(const GameState *gs)
{
    char buf[12];
    s16 l, i;

    /* Score (8-digit right-justified) */
    int_to_str(gs->score, buf, 8);
    VDP_drawText(buf, 7, 25);

    /* Lives: up to 4 asterisks */
    l = gs->lives;
    if (l > 4) l = 4;
    if (l < 0) l = 0;
    buf[0] = buf[1] = buf[2] = buf[3] = ' ';
    buf[4] = '\0';
    for (i = 0; i < l; i++) buf[i] = '*';
    VDP_drawText(buf, 33, 25);

    /* Clear message row */
    VDP_clearText(0, 26, 40);

    if (gs->paused) {
        VDP_drawText("** PAUSED - PRESS START **", 7, 26);
    } else if (gs->sight_flag) {
        VDP_drawText("!! ENEMY IN SIGHTS !!", 9, 26);
    } else if (gs->blocked_flag) {
        VDP_drawText("** MOVEMENT BLOCKED **", 9, 26);
    } else if (gs->salvo_flag) {
        VDP_drawText("-- SALVO INCOMING --", 10, 26);
    }

    /* Missile / lander warning badges on the sides */
    if (gs->missilerun)
        VDP_drawText("MSL", 0, 26);
    if (gs->lander_warn)
        VDP_drawText("LND", 37, 26);
}

/* ------------------------------------------------------------------ */
/*  Game Over screen                                                     */
/* ------------------------------------------------------------------ */
void bz_hud_game_over(s32 score)
{
    char buf[12];

    VDP_clearPlane(BG_A, TRUE);

    VDP_drawText("G A M E   O V E R",    11, 10);
    VDP_drawText("1986 JSR  /  CMU",     12, 12);
    VDP_drawText("GENESIS PORT 2026",    11, 13);
    VDP_drawText("FINAL SCORE:",         13, 15);

    int_to_str(score, buf, 8);
    VDP_drawText(buf, 25, 15);

    VDP_drawText("PRESS START TO PLAY AGAIN", 7, 18);
}

/* ------------------------------------------------------------------ */
/*  Title screen                                                         */
/* ------------------------------------------------------------------ */
void bz_hud_title(void)
{
    VDP_clearPlane(BG_A, TRUE);

    VDP_drawText("B A T T L E Z O N E",      10,  6);
    VDP_drawText("SEGA GENESIS EDITION",      10,  8);
    VDP_drawText("Original: Todd Mummert CMU 1990", 4, 11);
    VDP_drawText("Genesis port: 2026",         11, 12);

    VDP_drawText("CONTROLS:",                  15, 15);
    VDP_drawText("D-PAD : Move & Turn",        10, 16);
    VDP_drawText("A     : Fire",               10, 17);
    VDP_drawText("B     : Reverse",            10, 18);
    VDP_drawText("START : Pause",              10, 19);

    VDP_drawText("PRESS START TO BEGIN",       10, 22);
}
