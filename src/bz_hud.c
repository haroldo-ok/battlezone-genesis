/**
 * bz_hud.c  – Battlezone Genesis Port HUD
 *
 * The HUD occupies the bottom 24 scanlines (rows 25-27 in tile space).
 * We use SGDK's VDP text functions to draw score, lives, warnings, etc.
 *
 * Tile plane layout (H40 = 40 tiles wide, 28 tall):
 *   Rows 0-24  = 3D view (framebuffer tiles uploaded by bz_draw.c)
 *   Rows 25-27 = HUD (text drawn with VDP_drawText)
 *
 * Palette 1 is used for HUD text colours.
 */

#include "bz_defs.h"
#include "bz_hud.h"

/* ------------------------------------------------------------------ */
/*  Palette 1: HUD colours                                              */
/* ------------------------------------------------------------------ */
void bz_hud_init(void)
{
    /* Palette 1 */
    PAL_setColor(16, RGB24_TO_VDPCOLOR(0x000000)); /* black bg */
    PAL_setColor(17, RGB24_TO_VDPCOLOR(0x00FF00)); /* green text */
    PAL_setColor(18, RGB24_TO_VDPCOLOR(0xFFFF00)); /* yellow – score */
    PAL_setColor(19, RGB24_TO_VDPCOLOR(0xFF0000)); /* red – warnings */
    PAL_setColor(20, RGB24_TO_VDPCOLOR(0x00FFFF)); /* cyan – lives */

    /* Draw static HUD borders */
    VDP_drawText("SCORE:", 0, 25);
    VDP_drawText("LIVES:", 20, 25);
    VDP_drawText("BATTLEZONE", 13, 27);
}

/* ------------------------------------------------------------------ */
/*  Format integer to right-justified decimal string (no libc printf)   */
/* ------------------------------------------------------------------ */
static void int_to_str(s32 val, char *buf, u8 width)
{
    /* buf must be at least width+1 bytes */
    u8 i;
    for (i = 0; i < width; i++) buf[i] = ' ';
    buf[width] = '\0';

    if (val < 0) { buf[0] = '-'; val = -val; }

    s8 pos = width - 1;
    do {
        buf[pos--] = '0' + (val % 10);
        val /= 10;
    } while (val > 0 && pos >= 0);
}

/* ------------------------------------------------------------------ */
/*  Update HUD each frame                                               */
/* ------------------------------------------------------------------ */
void bz_hud_update(const GameState *gs)
{
    char buf[12];

    /* Score */
    int_to_str(gs->score, buf, 8);
    VDP_drawText(buf, 6, 25);

    /* Lives (draw up to 4 tank icons using '*' characters) */
    buf[0] = buf[1] = buf[2] = buf[3] = ' ';
    buf[4] = '\0';
    s16 l = gs->lives;
    if (l > 4) l = 4;
    if (l < 0) l = 0;
    s16 i;
    for (i = 0; i < l; i++) buf[i] = '*';
    VDP_drawText(buf, 26, 25);

    /* Warning messages row 26 */
    /* Clear line first */
    VDP_drawText("                                        ", 0, 26);

    if (gs->sight_flag)
        VDP_drawText("!! ENEMY IN SIGHTS !!", 10, 26);
    else if (gs->blocked_flag)
        VDP_drawText("** MOVEMENT BLOCKED **", 9, 26);
    else if (gs->salvo_flag)
        VDP_drawText("-- SALVO INCOMING --", 10, 26);

    /* Missile / lander indicators */
    if (gs->missilerun)
        VDP_drawText("MISSILE", 0, 26);
    if (gs->lander_warn)
        VDP_drawText("LANDER", 34, 26);

    /* Pause indicator */
    if (gs->paused)
        VDP_drawText("** PAUSED **", 14, 26);
}

/* ------------------------------------------------------------------ */
/*  Game Over screen                                                     */
/* ------------------------------------------------------------------ */
void bz_hud_game_over(s32 score)
{
    VDP_clearPlane(BG_A, TRUE);
    VDP_clearPlane(BG_B, TRUE);

    VDP_drawText("GAME  OVER", 15, 10);
    VDP_drawText("1986 JSR / CMU PORT", 10, 12);
    VDP_drawText("GENESIS PORT 2026", 11, 13);

    char buf[12];
    VDP_drawText("FINAL SCORE:", 12, 15);
    int_to_str(score, buf, 8);
    VDP_drawText(buf, 21, 15);

    VDP_drawText("PRESS START TO PLAY AGAIN", 7, 18);
}

/* ------------------------------------------------------------------ */
/*  Title screen                                                         */
/* ------------------------------------------------------------------ */
void bz_hud_title(void)
{
    VDP_clearPlane(BG_A, TRUE);
    VDP_clearPlane(BG_B, TRUE);

    VDP_drawText("B A T T L E Z O N E", 10, 6);
    VDP_drawText("SEGA GENESIS EDITION", 10, 8);
    VDP_drawText("Original: Todd W. Mummert CMU 1990", 3, 11);
    VDP_drawText("Genesis port: 2026", 11, 12);
    VDP_drawText("CONTROLS:", 15, 15);
    VDP_drawText("D-PAD  : Move / Turn", 10, 16);
    VDP_drawText("A      : Fire", 10, 17);
    VDP_drawText("B      : Reverse thrust", 10, 18);
    VDP_drawText("START  : Pause", 10, 19);
    VDP_drawText("PRESS START TO BEGIN", 10, 22);
}
