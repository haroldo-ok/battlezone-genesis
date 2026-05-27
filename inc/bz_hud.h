/**
 * bz_hud.h  – Battlezone Genesis Port HUD API
 */

#ifndef BZ_HUD_H
#define BZ_HUD_H

#include "bz_defs.h"

void bz_hud_init(void);
void bz_hud_update(const GameState *gs);
void bz_hud_game_over(s32 score);
void bz_hud_title(void);

#endif /* BZ_HUD_H */
