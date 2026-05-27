/**
 * bz_defs.h  – Battlezone Genesis Port
 *
 * Adapted from cbzone (Todd W. Mummert, CMU 1990-1995).
 * Genesis port: 2026.
 *
 * All world coordinates use 16.16 fixed-point integers.
 * Screen space uses plain s16.
 *
 * The Genesis screen via SGDK is 320x224 (H40 mode).
 * We map the original 1000x520 viewport to 320x200, leaving
 * the bottom 24 rows for the HUD (drawn with tiles).
 *
 * Fixed-point helpers (16.16):
 *   FIX(x)   integer x  -> fixed
 *   UNFIX(f) fixed f    -> integer
 *   FMUL     fixed * fixed -> fixed   (be careful: 32-bit overflow!)
 *   FDIV     fixed / fixed -> fixed
 *
 * Trig tables: 256-entry sine/cosine (one full circle = 256 units).
 * Angles: u8  (wraps naturally).
 */

#ifndef BZ_DEFS_H
#define BZ_DEFS_H

#include <genesis.h>

/* ------------------------------------------------------------------ */
/*  Fixed-point 16.16                                                   */
/* ------------------------------------------------------------------ */
typedef s32 fix32;

#define FIX(x)        ((fix32)(x) << 16)
#define UNFIX(f)      ((s32)(f) >> 16)
#define FIX_HALF      0x00008000L
#define FMUL(a,b)     (((s64)(a) * (b)) >> 16)
#define FDIV(a,b)     (((s64)(a) << 16) / (b))

/* ------------------------------------------------------------------ */
/*  Screen geometry                                                      */
/* ------------------------------------------------------------------ */
#define SCREEN_W      320
#define SCREEN_H      224
#define VIEW_W        320
#define VIEW_H        200       /* top 200 rows = 3D view */
#define VIEW_CX       160       /* centre x */
#define VIEW_CY       100       /* horizon y */
#define HUD_Y         200       /* HUD starts here */

/* Original game projected to 1000-wide; we scale 1000->320 */
/* proj_x_genesis = (orig_prx / orig_pry) * PROJ_K + VIEW_CX  */
/* proj_y_genesis = VIEW_CY - (orig_prz / orig_pry) * PROJ_K  */
#define PROJ_K        144       /* ~= 450 * 320/1000 */

/* ------------------------------------------------------------------ */
/*  Object types (match original)                                        */
/* ------------------------------------------------------------------ */
#define IS_PYRAMID    0x01
#define IS_CUBE       0x02
#define IS_ABLOCK     0x03
#define IS_TANK       0x04
#define IS_SUPER      0x08
#define IS_MISSILE    0x10
#define IS_COPTER     0x20
#define IS_LANDER     0x40
#define IS_SALVO      0x80
#define IS_PLAYER     0x100
#define IS_ENEMY      0x3C
#define IS_ANYTHING   0x1FF
#define IS_NOTBLOCK   0x1FC

/* ------------------------------------------------------------------ */
/*  Object attributes                                                    */
/* ------------------------------------------------------------------ */
#define IS_ALIVE      0x001
#define IS_NEW        0x002
#define ERASE         0x008
#define EXERASE       0x010
#define CAN_SHOOT     0x020
#define IS_PRESET     0x040
#define IS_EVADING    0x080
#define IS_EXPLODING  0x100
#define BLOCKED_BY_ENEMY 0x200
#define BLOCKED_BY_BLOCK 0x400
#define IS_BLOCKED    0x600
#define STILL_THERE   0x119
#define START_LIVING  0x003
#define START_EXPLODING 0x10A

/* ------------------------------------------------------------------ */
/*  Game limits                                                          */
/* ------------------------------------------------------------------ */
#define MAX_ENEMIES   6
#define MAX_SALVOS    8         /* player(3) + one per enemy */
#define MAX_BLOCKS    8
#define MAX_OBJECTS   (1 + MAX_ENEMIES + MAX_SALVOS + MAX_BLOCKS)

#define ESTART        1             /* enemies start at index 1 */
#define LSTART        (1+4)         /* landers after tanks/missiles */
#define SSTART        (1+MAX_ENEMIES) /* salvos */
#define BSTART        (1+MAX_ENEMIES+MAX_SALVOS) /* blocks */

#define MAX_TANKS     3
#define MAX_MISSILES  2

#define BLOCK_RANGE   FIX(100)
#define BLOCK_RANGE_SQ (FIX(100)*100LL)  /* avoid overflow: use carefully */

#define ENEMY_HORIZON 2200
#define LANDER_HORIZON 2750
#define SALVO_LIFE    50
#define TANK_STRAND   1200

/* ------------------------------------------------------------------ */
/*  Scoring                                                              */
/* ------------------------------------------------------------------ */
#define SCORE_TANK    3000
#define SCORE_SUPER   5000
#define SCORE_MISSILE 5000
#define SCORE_LANDER  10000
#define SCORE_EXTRA_LIFE 100000

/* ------------------------------------------------------------------ */
/*  Input: Genesis 3-button pad                                          */
/*  A = fire, B = reverse, C = sensitivity toggle                       */
/*  D-pad left/right = turn, up/down = forward/back                     */
/* ------------------------------------------------------------------ */
#define BTN_FIRE      BUTTON_A
#define BTN_REVERSE   BUTTON_B
#define BTN_SENS      BUTTON_C
#define BTN_LEFT      BUTTON_LEFT
#define BTN_RIGHT     BUTTON_RIGHT
#define BTN_FWD       BUTTON_UP
#define BTN_BACK      BUTTON_DOWN
#define BTN_PAUSE     BUTTON_START

/* ------------------------------------------------------------------ */
/*  Object structure                                                     */
/* ------------------------------------------------------------------ */
typedef struct {
    u16  type;
    u16  attr;

    fix32 x, y, z;      /* world position */
    fix32 prox, proy;   /* player-centric projection */

    u8   azm;           /* heading: 0-255 (full circle) */
    fix32 speed;        /* units/tick */
    fix32 rotate;       /* angle-units/tick (signed, stored as fix32) */
    fix32 range;        /* distance to player */

    fix32 criticalx;    /* half-width hit box */
    fix32 criticaly;    /* half-depth hit box */

    s16  ecount;        /* explosion / existence counter */
    s16  fcount;        /* fire cooldown */
    s16  pcount;        /* plan counter */
    s16  bcount;        /* blocked counter */

    u8   exp_frame;     /* explosion animation frame */
    u8   nsalvos;

    u8   salvo_idx;     /* index into object array of first salvo */
    u8   owner_idx;     /* for salvos: who fired them */
} Object;

/* ------------------------------------------------------------------ */
/*  Game state                                                           */
/* ------------------------------------------------------------------ */
typedef struct {
    Object  obj[MAX_OBJECTS];
    s32     score;
    s16     lives;
    s16     scorebase;      /* extra life threshold counter */
    u8      level;
    bool    missilerun;
    bool    dead;
    bool    paused;
    bool    game_over;
    s16     deadcount;
    s16     missilecount;
    s16     nextmissile;
    s16     nummissile;
    bool    firstmissile;
    /* messages */
    bool    sight_flag;
    bool    blocked_flag;
    bool    salvo_flag;
    bool    aligned;
    bool    lander_warn;
} GameState;

/* ------------------------------------------------------------------ */
/*  Trig (angle 0-255, full circle)                                     */
/* ------------------------------------------------------------------ */
extern const fix32 bz_sin_tbl[256];
extern const fix32 bz_cos_tbl[256];

static inline fix32 bz_sin(u8 a) { return bz_sin_tbl[a]; }
static inline fix32 bz_cos(u8 a) { return bz_cos_tbl[a]; }

/* ------------------------------------------------------------------ */
/*  Utility macros                                                       */
/* ------------------------------------------------------------------ */
#define ABS32(x)   ((x) < 0 ? -(x) : (x))
#define SIGN32(x)  ((x) >= 0 ? 1 : -1)
#define DIST_SQ(a,b) ( FMUL(((a)->x-(b)->x),((a)->x-(b)->x)) + \
                        FMUL(((a)->y-(b)->y),((a)->y-(b)->y)) )

/* Integer sqrt (Babylonian), returns fix32 result for fix32 input */
fix32 bz_sqrt(fix32 val);

/* Pseudo-random (LCG, seeded from VDP counter) */
u16  bz_rand(void);
#define FRAND()  ((fix32)bz_rand() << 1)   /* 0..FIX(1) approx */

#endif /* BZ_DEFS_H */

/* Safe range between two objects (integer-domain, no overflow) */
fix32 bz_range(fix32 ax, fix32 ay, fix32 bx, fix32 by);
