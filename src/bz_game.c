/**
 * bz_game.c  – Battlezone Genesis Port
 * Game logic: object placement, AI movement, collision detection, scoring.
 *
 * Ported from cbzone (Todd W. Mummert, CMU 1990-1995).
 * Fixed-point arithmetic replaces all float operations.
 * VMS/X11/Unix-isms removed; Genesis pad input drives the player.
 */

#include "bz_defs.h"
#include "bz_game.h"

/* ------------------------------------------------------------------ */
/*  Forward declarations                                                 */
/* ------------------------------------------------------------------ */
static void move_tank(Object *g, const Object *pl);
static void move_super(Object *g, const Object *pl);
static void move_missile(Object *g, const Object *pl, bool first);
static void move_copter(Object *g, const Object *pl);
static void move_lander(Object *g, const Object *pl);

/* Edge-detect state for bz_handle_input / bz_reset_input */
u16 bz_last_pad = 0;

/* ------------------------------------------------------------------ */
/*  Object-array helpers                                                 */
/* ------------------------------------------------------------------ */

/* Find a free slot in [start, end) */
static Object *find_free(GameState *gs, u8 start, u8 end)
{
    u8 i;
    for (i = start; i < end; i++)
        if (!(gs->obj[i].attr & STILL_THERE))
            return &gs->obj[i];
    return NULL;
}

/* Count living objects of a given type-mask in [start,end) */
static u8 count_living(const GameState *gs, u8 start, u8 end, u16 type_mask)
{
    u8 n = 0, i;
    for (i = start; i < end; i++)
        if ((gs->obj[i].attr & IS_ALIVE) &&
            (gs->obj[i].type & type_mask))
            n++;
    return n;
}

/* ------------------------------------------------------------------ */
/*  Initialise object array                                              */
/* ------------------------------------------------------------------ */
void bz_init_objects(GameState *gs)
{
    u8 i;
    memset(gs->obj, 0, sizeof(gs->obj));

    /* Player */
    Object *pl = &gs->obj[0];
    pl->type       = IS_PLAYER;
    pl->attr       = START_LIVING;
    pl->criticalx  = FIX(45);
    pl->criticaly  = FIX(70);

    /* Assign salvos: player gets first 3, each enemy gets 1 */
    u8 sidx = SSTART;
    pl->salvo_idx = sidx;
    pl->nsalvos   = 3;
    for (i = 0; i < 3; i++) {
        gs->obj[sidx].type      = IS_SALVO;
        gs->obj[sidx].owner_idx = 0;
        sidx++;
    }
    for (i = ESTART; i < SSTART; i++) {
        gs->obj[i].salvo_idx = sidx;
        gs->obj[i].nsalvos   = 1;
        gs->obj[sidx].type      = IS_SALVO;
        gs->obj[sidx].owner_idx = i;
        sidx++;
    }

    /* Blocks: place a ring of pyramids/cubes */
    for (i = BSTART; i < MAX_OBJECTS; i++) {
        gs->obj[i].type      = (i & 1) ? IS_CUBE : IS_PYRAMID;
        gs->obj[i].criticalx = FIX(40);
        gs->obj[i].criticaly = FIX(40);
    }
}

/* ------------------------------------------------------------------ */
/*  Place objects (called every frame)                                   */
/* ------------------------------------------------------------------ */
void bz_place_objects(GameState *gs)
{
    Object *pl = &gs->obj[0];
    if (!(pl->attr & IS_ALIVE)) return;

    u8 ntanks   = count_living(gs, ESTART, LSTART, IS_TANK | IS_SUPER);
    u8 nmissiles = count_living(gs, ESTART, LSTART, IS_MISSILE | IS_COPTER);
    u8 nlanders  = count_living(gs, LSTART, SSTART, IS_LANDER);

    /* How many tanks/missiles should be active? */
    u8 want_tanks   = gs->missilerun ? 0 : MAX_TANKS;
    u8 want_missiles = gs->missilerun ? MAX_MISSILES : 0;

    /* Spawn an enemy if needed */
    if (!gs->missilerun && ntanks < want_tanks) {
        Object *g = find_free(gs, ESTART, LSTART);
        if (g) {
            /* Choose type: super-tank appears after score 50000 */
            bool super = (gs->score > 50000) && ((bz_rand() & 3) == 0);
            g->type      = super ? IS_SUPER : IS_TANK;
            g->attr      = START_LIVING;
            g->ecount    = 0;
            g->fcount    = 60 + (bz_rand() & 63);
            g->speed     = super ? FIX(2) : FIX(1);
            g->criticalx = FIX(45);
            g->criticaly = FIX(70);
            g->z         = 0;

            /* Place on horizon at random azimuth */
            u8 azm = (u8)bz_rand();
            fix32 r = FIX(1800 + (bz_rand() & 255));
            g->x  = pl->x + FMUL(bz_sin(azm), r);
            g->y  = pl->y + FMUL(bz_cos(azm), r);
            g->azm = (u8)(azm + 128); /* face player roughly */
        }
    }

    if (gs->missilerun && nmissiles < want_missiles) {
        Object *g = find_free(gs, ESTART, LSTART);
        if (g) {
            bool copter = (gs->score > 75000) && ((bz_rand() & 2) == 0);
            g->type   = copter ? IS_COPTER : IS_MISSILE;
            g->attr   = START_LIVING;
            g->ecount = 0;
            g->speed  = FIX(3);
            g->z      = copter ? FIX(150) : FIX(250);
            g->criticalx = FIX(30);
            g->criticaly = FIX(50);

            u8 azm = (u8)bz_rand();
            fix32 r = FIX(1750);
            g->x = pl->x + FMUL(bz_sin(azm), r);
            g->y = pl->y + FMUL(bz_cos(azm), r);
            g->azm = (u8)(azm + 128);
        }
    }

    /* Lander: rare spawn */
    static u16 lander_timer = 0;
    lander_timer++;
    if (lander_timer > 1000 && nlanders == 0) {
        Object *g = find_free(gs, LSTART, SSTART);
        if (g) {
            g->type      = IS_LANDER;
            g->attr      = START_LIVING;
            g->ecount    = 0;
            g->speed     = FIX(1);
            g->z         = FIX(100);
            g->criticalx = FIX(35);
            g->criticaly = FIX(35);

            u8 azm = (u8)bz_rand();
            fix32 r = FIX(2500);
            g->x = pl->x + FMUL(bz_sin(azm), r);
            g->y = pl->y + FMUL(bz_cos(azm), r);
            g->azm = (u8)(azm + 128);
            lander_timer = 0;
        }
    }

    /* Blocks: place some scenery */
    u8 i;
    for (i = BSTART; i < MAX_OBJECTS; i++) {
        Object *b = &gs->obj[i];
        /* If block is gone or very far, reposition it */
        if (b->range > FIX(2200) || !(b->attr & STILL_THERE)) {
            b->attr  = IS_ALIVE;
            b->ecount = 0;
            u8 azm = (u8)bz_rand();
            fix32 r = FIX(500 + (bz_rand() & 1023));
            b->x = pl->x + FMUL(bz_sin(azm), r);
            b->y = pl->y + FMUL(bz_cos(azm), r);
            b->z = 0;
            b->azm = (u8)bz_rand();
        }
    }
}

/* ------------------------------------------------------------------ */
/*  Player input                                                         */
/* ------------------------------------------------------------------ */
void bz_handle_input(GameState *gs)
{
    Object *pl = &gs->obj[0];
    u16 pad    = JOY_readJoypad(JOY_1);

    /* Pause toggle: always active, even while dead or paused           */
    if ((pad & BTN_PAUSE) && !(bz_last_pad & BTN_PAUSE))
        gs->paused = !gs->paused;

    /* Movement and fire only when alive and not paused                 */
    if ((pl->attr & IS_ALIVE) && !gs->paused) {

        /* Rotation */
        if      (pad & BTN_LEFT)  pl->rotate = -FIX(2);
        else if (pad & BTN_RIGHT) pl->rotate =  FIX(2);
        else                      pl->rotate =  0;

        /* Speed */
        if      (pad & BTN_FWD)  pl->speed =  FIX(2);
        else if (pad & BTN_BACK) pl->speed = -FIX(1);
        else                     pl->speed =  0;

        /* Fire: edge-triggered on A button                             */
        if ((pad & BTN_FIRE) && !(bz_last_pad & BTN_FIRE)) {
            u8 i;
            for (i = 0; i < pl->nsalvos; i++) {
                Object *s = &gs->obj[pl->salvo_idx + i];
                if (!(s->attr & STILL_THERE)) {
                    s->attr      = START_LIVING;
                    s->ecount    = 0;
                    s->x         = pl->x;
                    s->y         = pl->y;
                    s->z         = 0;
                    s->azm       = pl->azm;
                    s->speed     = FIX(40);
                    s->owner_idx = 0;
                    break;
                }
            }
        }
    }

    bz_last_pad = pad;
}

/* ------------------------------------------------------------------ */
/*  Update all object positions                                          */
/* ------------------------------------------------------------------ */
void bz_update_positions(GameState *gs)
{
    Object *pl = &gs->obj[0];
    u8 i;

    /* Player movement */
    if (pl->attr & IS_ALIVE && !(pl->attr & IS_BLOCKED)) {
        pl->azm += (s8)UNFIX(pl->rotate);
    }
    if (pl->attr & IS_ALIVE) {
        pl->x -= FMUL(bz_sin(pl->azm), pl->speed);
        pl->y += FMUL(bz_cos(pl->azm), pl->speed);
    } else {
        pl->speed = 0;
    }

    /* AI movement for active enemies */
    for (i = ESTART; i < SSTART; i++) {
        Object *g = &gs->obj[i];
        if (!(g->attr & IS_ALIVE)) continue;

        switch (g->type) {
            case IS_TANK:    move_tank(g, pl);    break;
            case IS_SUPER:   move_super(g, pl);   break;
            case IS_MISSILE: move_missile(g, pl, gs->firstmissile); break;
            case IS_COPTER:  move_copter(g, pl);  break;
            case IS_LANDER:  move_lander(g, pl);  break;
        }

        /* Update bearing & position */
        if (g->attr & IS_ALIVE && !(g->attr & IS_BLOCKED))
            g->azm += (s8)UNFIX(g->rotate);

        g->x -= FMUL(bz_sin(g->azm), g->speed);
        g->y += FMUL(bz_cos(g->azm), g->speed);
    }

    /* Salvos */
    for (i = SSTART; i < BSTART; i++) {
        Object *s = &gs->obj[i];
        if (!(s->attr & IS_ALIVE)) continue;
        s->x -= FMUL(bz_sin(s->azm), s->speed);
        s->y += FMUL(bz_cos(s->azm), s->speed);
    }

    /* Compute ranges from player to all objects */
    for (i = ESTART; i < MAX_OBJECTS; i++) {
        Object *g = &gs->obj[i];
        if (!(g->attr & STILL_THERE)) continue;
        fix32 dx = g->x - pl->x;
        fix32 dy = g->y - pl->y;
        g->range = bz_range(g->x, g->y, pl->x, pl->y);
    }
}

/* ------------------------------------------------------------------ */
/*  Collision detection                                                  */
/* ------------------------------------------------------------------ */
void bz_check_collisions(GameState *gs)
{
    Object *pl = &gs->obj[0];
    u8 i, j;

    /* Clear blocked flags */
    for (i = 0; i < SSTART; i++)
        gs->obj[i].attr &= ~IS_BLOCKED;

    /* --- Block collisions (player and enemies vs blocks) --- */
    fix32 bsz_sq = FIX(100) * 100LL / 65536LL; /* approximate BLOCK_RANGE^2 in fix32 */
    /* Simpler: just use BLOCK_RANGE for the linear distance check */
    for (i = BSTART; i < MAX_OBJECTS; i++) {
        Object *b = &gs->obj[i];
        if (b->range < FIX(100)) {
            /* Player blocked by block */
            pl->attr |= BLOCKED_BY_BLOCK;
            fix32 dx = pl->x - b->x;
            fix32 dy = pl->y - b->y;
            fix32 diff = FMUL(dy, bz_cos(pl->azm)) - FMUL(dx, bz_sin(pl->azm));
            if (pl->speed != 0) {
                fix32 correction = diff; /* simplified push-back */
                pl->x += FMUL(bz_sin(pl->azm), correction);
                pl->y -= FMUL(bz_cos(pl->azm), correction);
            }
        }
        /* Enemies blocked by blocks */
        for (j = ESTART; j < SSTART; j++) {
            Object *g = &gs->obj[j];
            if (!(g->attr & IS_ALIVE)) continue;
            fix32 dist = bz_range(g->x, g->y, b->x, b->y);
            if (dist < FIX(100))
                g->attr |= BLOCKED_BY_BLOCK;
        }
    }

    /* --- Enemy-player collisions --- */
    for (i = ESTART; i < LSTART; i++) {
        Object *g = &gs->obj[i];
        if (!(g->attr & IS_ALIVE)) continue;
        if (g->range < FIX(100)) {
            if (!(g->type & (IS_MISSILE | IS_COPTER))) {
                pl->attr |= BLOCKED_BY_ENEMY;
                g->attr  |= BLOCKED_BY_ENEMY;
            }
        }
    }

    /* --- Salvo vs objects --- */
    for (i = SSTART; i < BSTART; i++) {
        Object *s = &gs->obj[i];
        if (!(s->attr & IS_ALIVE)) continue;

        /* Salvo vs blocks */
        for (j = BSTART; j < MAX_OBJECTS; j++) {
            Object *b = &gs->obj[j];
            if (ABS32(b->x - s->x) < b->criticalx &&
                ABS32(b->y - s->y) < b->criticaly) {
                s->attr   = START_EXPLODING;
                s->ecount = 0;
            }
        }

        /* Salvo vs landers */
        for (j = LSTART; j < SSTART; j++) {
            Object *g = &gs->obj[j];
            if (!(g->attr & IS_ALIVE)) continue;
            fix32 dx = s->x - g->x;
            fix32 dy = s->y - g->y;
            if (bz_range(s->x, s->y, g->x, g->y) < g->criticalx) {
                s->attr   = START_EXPLODING;
                g->attr   = START_EXPLODING;
                s->ecount = g->ecount = 0;
                if (s->owner_idx == 0) {
                    gs->score += SCORE_LANDER;
                    bz_check_extra_life(gs);
                }
            }
        }

        /* Salvo vs enemies (tanks/supers/missiles/copters) */
        for (j = ESTART; j < LSTART; j++) {
            Object *g = &gs->obj[j];
            if (!(g->attr & IS_ALIVE)) continue;
            if (s->owner_idx == j) continue; /* can't hit yourself */

            fix32 ca = bz_cos(g->azm);
            fix32 sa = bz_sin(g->azm);
            fix32 dx = s->x - g->x;
            fix32 dy = s->y - g->y;
            fix32 testx = ABS32(FMUL(dx, ca) + FMUL(dy, sa));
            fix32 testy = ABS32(-FMUL(dx, sa) + FMUL(dy, ca));

            if (testx < g->criticalx && testy < g->criticaly &&
                (!(g->type & (IS_MISSILE | IS_COPTER)) || g->z < FIX(80))) {
                s->attr   = START_EXPLODING;
                g->attr   = START_EXPLODING;
                s->ecount = g->ecount = 0;
                if (s->owner_idx == 0) {
                    if      (g->type & IS_SUPER)              gs->score += SCORE_SUPER;
                    else if (g->type & (IS_MISSILE|IS_COPTER)) gs->score += SCORE_MISSILE;
                    else                                        gs->score += SCORE_TANK;
                    bz_check_extra_life(gs);
                }
            }
        }
    }

    /* --- Missile/copter rams player --- */
    if (gs->missilerun) {
        for (i = ESTART; i < LSTART; i++) {
            Object *g = &gs->obj[i];
            if (!(g->attr & IS_ALIVE)) continue;
            if (!(g->type & (IS_MISSILE | IS_COPTER))) continue;
            if (g->range < FIX(100) && g->z < FIX(80)) {
                g->attr = START_EXPLODING;
                pl->attr &= ~IS_ALIVE;
                gs->dead = TRUE;
                gs->deadcount = 0;
            }
        }
    }

    /* --- Enemy salvos hit player --- */
    for (i = SSTART; i < BSTART; i++) {
        Object *s = &gs->obj[i];
        if (!(s->attr & IS_ALIVE)) continue;
        if (s->owner_idx == 0) continue; /* player's own */
        if (s->range < FIX(100) &&
            ABS32(s->prox) < pl->criticalx &&
            ABS32(s->proy) < pl->criticaly) {
            s->attr  = 0;
            pl->attr &= ~IS_ALIVE;
            gs->dead  = TRUE;
            gs->deadcount = 0;
        }
    }
}

/* ------------------------------------------------------------------ */
/*  Extra life check                                                     */
/* ------------------------------------------------------------------ */
void bz_check_extra_life(GameState *gs)
{
    s16 icheck = (s16)(gs->score / SCORE_EXTRA_LIFE);
    if (icheck > gs->scorebase) {
        gs->lives++;
        if (gs->lives > 4) gs->lives = 4;
        gs->scorebase = icheck;
    }
}

/* ------------------------------------------------------------------ */
/*  Expire objects that are out of range or past their lifetime          */
/* ------------------------------------------------------------------ */
void bz_expire_objects(GameState *gs)
{
    u8 i;

    /* Enemies */
    for (i = ESTART; i < LSTART; i++) {
        Object *g = &gs->obj[i];
        g->ecount++;
        if (!(g->attr & IS_ALIVE)) continue;
        if (g->range > FIX(ENEMY_HORIZON))
            g->attr = (g->attr & STILL_THERE) ? ERASE : 0;
    }

    /* Landers */
    for (i = LSTART; i < SSTART; i++) {
        Object *g = &gs->obj[i];
        g->ecount++;
        if (!(g->attr & IS_ALIVE)) continue;
        if (g->range > FIX(LANDER_HORIZON))
            g->attr = (g->attr & STILL_THERE) ? ERASE : 0;
    }

    /* Salvos */
    for (i = SSTART; i < BSTART; i++) {
        Object *s = &gs->obj[i];
        s->ecount++;
        if (!(s->attr & IS_ALIVE)) continue;
        if (s->ecount > SALVO_LIFE)
            s->attr = 0;
    }

    /* Blocks */
    for (i = BSTART; i < MAX_OBJECTS; i++) {
        Object *b = &gs->obj[i];
        if (b->range > FIX(ENEMY_HORIZON))
            b->attr = (b->attr & STILL_THERE) ? ERASE : 0;
    }

    /* Advance explosion frames */
    for (i = ESTART; i < MAX_OBJECTS; i++) {
        Object *g = &gs->obj[i];
        if (g->attr & IS_EXPLODING) {
            g->exp_frame++;
            if (g->exp_frame > 20) {
                g->attr = 0;
                g->exp_frame = 0;
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/*  Compute player-centric projections for HUD / sight checks           */
/* ------------------------------------------------------------------ */
void bz_update_projections(GameState *gs)
{
    Object *pl = &gs->obj[0];
    fix32 ca = bz_cos(pl->azm);
    fix32 sa = bz_sin(pl->azm);
    u8 i;

    for (i = ESTART; i < MAX_OBJECTS; i++) {
        Object *g = &gs->obj[i];
        if (!(g->attr & STILL_THERE)) continue;
        fix32 dx = g->x - pl->x;
        fix32 dy = g->y - pl->y;
        g->proy = -FMUL(dx, sa) + FMUL(dy, ca);
        g->prox =  FMUL(dx, ca) + FMUL(dy, sa);
    }
}

/* ------------------------------------------------------------------ */
/*  Missile-run scheduler                                               */
/* ------------------------------------------------------------------ */
void bz_update_missile_run(GameState *gs)
{
    Object *pl = &gs->obj[0];
    if (!(pl->attr & IS_ALIVE)) return;

    gs->missilecount++;

    bool tank_stranded = FALSE;
    u8 i;
    for (i = ESTART; i < LSTART; i++) {
        Object *g = &gs->obj[i];
        if ((g->type & (IS_TANK | IS_SUPER)) && (g->attr & IS_ALIVE))
            if (g->ecount > TANK_STRAND)
                tank_stranded = TRUE;
    }

    bool should_run = tank_stranded || gs->missilecount > gs->nextmissile;

    if (should_run && !gs->missilerun) {
        gs->missilecount = 0;
        /* Clear all tanks */
        for (i = ESTART; i < BSTART; i++) {
            Object *g = &gs->obj[i];
            if (g->type & (IS_LANDER | IS_MISSILE | IS_COPTER)) continue;
            if (g->attr & IS_ALIVE)         g->attr = ERASE;
            else if (g->attr & IS_EXPLODING) g->attr = EXERASE;
        }
        gs->nummissile   = (s16)(((bz_rand() & 3) + 1));
        gs->missilerun   = TRUE;
        gs->firstmissile = FALSE;
    }

    if (gs->missilerun && gs->nummissile <= 0) {
        gs->missilerun   = FALSE;
        gs->nextmissile  = (s16)(750 + (bz_rand() & 749));
    }
}

/* ------------------------------------------------------------------ */
/*  Player death / respawn                                               */
/* ------------------------------------------------------------------ */
void bz_handle_death(GameState *gs)
{
    if (!gs->dead) return;

    gs->deadcount++;
    if (gs->deadcount % 5 == 0)
        ; /* bz_draw_cracks() called from main loop */

    if (gs->deadcount > 50) {
        gs->dead = FALSE;
        gs->lives--;

        if (gs->lives < 0) {
            gs->game_over = TRUE;
            return;
        }

        /* Respawn */
        Object *pl = &gs->obj[0];
        pl->x     = 0;
        pl->y     = 0;
        pl->speed = 0;
        pl->azm   = 0;
        pl->attr  = START_LIVING;

        /* Clear all enemies and salvos */
        u8 i;
        for (i = ESTART; i < MAX_OBJECTS; i++)
            gs->obj[i].attr = 0;

        gs->sight_flag   = FALSE;
        gs->blocked_flag = FALSE;
        gs->salvo_flag   = FALSE;
    }
}

/* ------------------------------------------------------------------ */
/*  Check sight / message flags                                          */
/* ------------------------------------------------------------------ */
void bz_update_flags(GameState *gs)
{
    Object *pl = &gs->obj[0];
    fix32 threshold    = FIX(0) + 45875; /* ~0.7 in 16.16 */
    fix32 land_thresh  = FIX(0) + 32768; /* ~0.5 in 16.16 */
    u8 i;

    bool new_sight  = FALSE;
    bool new_salvo  = FALSE;
    bool new_lander = FALSE;
    bool new_aligned = FALSE;

    for (i = ESTART; i < MAX_OBJECTS; i++) {
        Object *g = &gs->obj[i];
        if (!(g->attr & (IS_ALIVE | IS_EXPLODING))) continue;
        if (g->range >= FIX(2000)) continue;

        fix32 denom = ABS32(g->prox) + FIX(1);
        fix32 check = FDIV(g->proy, denom);

        if (check > threshold) {
            if ((g->type & IS_ENEMY) && (g->attr & IS_ALIVE))
                new_sight = TRUE;
            if (ABS32(g->prox) < FIX(50) && (g->attr & IS_ALIVE) &&
                !(g->type & (IS_ABLOCK | IS_SALVO)))
                new_aligned = TRUE;
        }

        if ((g->type & IS_LANDER) && (g->attr & IS_ALIVE) &&
            check > land_thresh) {
            new_lander = TRUE;
            if (ABS32(g->prox) < FIX(60))
                new_aligned = TRUE;
        }
    }

    for (i = SSTART; i < BSTART; i++) {
        Object *s = &gs->obj[i];
        if ((s->attr & IS_ALIVE) && s->owner_idx != 0)
            new_salvo = TRUE;
    }

    gs->sight_flag   = new_sight;
    gs->salvo_flag   = new_salvo;
    gs->lander_warn  = new_lander;
    gs->aligned      = new_aligned;
    gs->blocked_flag = (pl->attr & IS_BLOCKED) != 0;
}

/* ------------------------------------------------------------------ */
/*  Helper: fire a salvo from enemy object g at given speed              */
/* ------------------------------------------------------------------ */
static void enemy_fire(Object *g, fix32 speed)
{
    u8 sidx = g->salvo_idx;
    if (g_gs->obj[sidx].attr & STILL_THERE) return; /* salvo still alive */

    Object *sobj    = &g_gs->obj[sidx];
    sobj->attr      = START_LIVING;
    sobj->ecount    = 0;
    sobj->x         = g->x;
    sobj->y         = g->y;
    sobj->z         = FIX(10);
    sobj->azm       = g->azm;
    sobj->speed     = speed;
    sobj->owner_idx = (u8)(g - g_gs->obj);
    g->fcount       = 0;
}

/* ------------------------------------------------------------------ */
/*  Enemy AI: tank                                                       */
/* ------------------------------------------------------------------ */
static void move_tank(Object *g, const Object *pl)
{
    g->fcount++;

    fix32 dx = pl->x - g->x;
    fix32 dy = pl->y - g->y;
    fix32 ca = bz_cos(g->azm);
    fix32 sa = bz_sin(g->azm);

    /* Steer: cross product gives sign of angular error */
    fix32 cross = FMUL(dx, ca) - FMUL(dy, sa);
    if      (cross > FIX(5))  g->rotate =  FIX(2);
    else if (cross < -FIX(5)) g->rotate = -FIX(2);
    else                       g->rotate =  0;

    /* Throttle based on range */
    if      (g->range > FIX(200)) g->speed =  FIX(1);
    else if (g->range < FIX(100)) g->speed = -FIX(1);
    else                           g->speed =  0;

    /* Fire when aim is good (proy/|prox| > ~0.79) */
    fix32 proy = -FMUL(dx, sa) + FMUL(dy, ca);
    fix32 prox =  FMUL(dx, ca) + FMUL(dy, sa);
    fix32 aim  = FDIV(proy, ABS32(prox) + FIX(1));

    if (g->fcount > 80 && aim > 52000) /* 52000/65536 ≈ 0.79 */
        enemy_fire(g, FIX(35));
}

/* ------------------------------------------------------------------ */
/*  Enemy AI: super-tank (faster, fires more aggressively)               */
/* ------------------------------------------------------------------ */
static void move_super(Object *g, const Object *pl)
{
    g->fcount++;

    fix32 dx = pl->x - g->x;
    fix32 dy = pl->y - g->y;
    fix32 ca = bz_cos(g->azm);
    fix32 sa = bz_sin(g->azm);
    fix32 cross = FMUL(dx, ca) - FMUL(dy, sa);

    g->rotate = (cross > 0) ? FIX(3) : -FIX(3);
    g->speed  = (g->range > FIX(150)) ? FIX(2) : FIX(0);

    fix32 proy = -FMUL(dx, sa) + FMUL(dy, ca);
    fix32 prox =  FMUL(dx, ca) + FMUL(dy, sa);
    fix32 aim  = FDIV(proy, ABS32(prox) + FIX(1));

    if (g->fcount > 50 && aim > 58000) /* 58000/65536 ≈ 0.88 */
        enemy_fire(g, FIX(40));
}

/* ------------------------------------------------------------------ */
/*  Enemy AI: missile (straight charge, no lateral steer)               */
/* ------------------------------------------------------------------ */
static void move_missile(Object *g, const Object *pl, bool first)
{
    (void)first; /* reserved for future first-missile special behaviour */

    /* Missiles descend while homing toward the player */
    g->z -= FIX(3);
    if (g->z < 0) g->z = 0;

    fix32 dx = pl->x - g->x;
    fix32 dy = pl->y - g->y;
    fix32 ca = bz_cos(g->azm);
    fix32 sa = bz_sin(g->azm);
    fix32 cross = FMUL(dx, ca) - FMUL(dy, sa);

    g->rotate = (cross > 0) ? FIX(1) : -FIX(1);
    g->speed  = FIX(3);
}

/* ------------------------------------------------------------------ */
/*  Enemy AI: copter (circles, swoops)                                   */
/* ------------------------------------------------------------------ */
static void move_copter(Object *g, const Object *pl)
{
    g->z -= FIX(2);
    if (g->z < 0) g->z = 0;

    fix32 dx = pl->x - g->x;
    fix32 dy = pl->y - g->y;
    fix32 ca = bz_cos(g->azm);
    fix32 sa = bz_sin(g->azm);
    fix32 cross = FMUL(dx, ca) - FMUL(dy, sa);

    g->rotate = (cross > 0) ? FIX(2) : -FIX(2);
    g->speed  = FIX(2);
}

/* ------------------------------------------------------------------ */
/*  Enemy AI: lander (spirals toward player)                             */
/* ------------------------------------------------------------------ */
static void move_lander(Object *g, const Object *pl)
{
    g->rotate = FIX(1);
    g->speed  = FIX(1);
    /* Slowly descend */
    if (g->z > 0) {
        g->z -= FIX(1);
        if (g->z < 0) g->z = 0;
    }
}

/* ------------------------------------------------------------------ */
/*  Reset edge-detect state before a new game starts.                   */
/*  Primes bz_last_pad with the current pad reading so any buttons      */
/*  still held from the title screen (e.g. Start) are not treated as   */
/*  fresh presses on the first game frame.                              */
/* ------------------------------------------------------------------ */
void bz_reset_input(void)
{
    bz_last_pad = JOY_readJoypad(JOY_1);
}
