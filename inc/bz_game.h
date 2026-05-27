/**
 * bz_game.h  – Battlezone Genesis Port game logic API
 */

#ifndef BZ_GAME_H
#define BZ_GAME_H

#include "bz_defs.h"

/* Global game state pointer (needed by AI routines to access salvo array) */
extern GameState *g_gs;

void bz_init_objects(GameState *gs);
void bz_place_objects(GameState *gs);
void bz_handle_input(GameState *gs);
void bz_update_positions(GameState *gs);
void bz_check_collisions(GameState *gs);
void bz_check_extra_life(GameState *gs);
void bz_expire_objects(GameState *gs);
void bz_update_projections(GameState *gs);
void bz_update_missile_run(GameState *gs);
void bz_handle_death(GameState *gs);
void bz_update_flags(GameState *gs);

#endif /* BZ_GAME_H */
