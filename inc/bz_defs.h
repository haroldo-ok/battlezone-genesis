/**
 * bz_defs.h  – Battlezone Genesis Port
 *
 * Adapted from cbzone (Todd W. Mummert, CMU 1990-1995).
 * Genesis port: 2026.
 *
 * Fixed-point 16.16 arithmetic.  SGDK's types.h (as of 1.70) defines:
 *   s8, s16, s32, u8, u16, u32  – but NOT s64/u64.
 * We use GCC's built-in "long long" (64-bit) for intermediate products.
 *
 * Angles: u8, full circle = 256 units (wraps naturally).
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

/* Use 'long long' for 64-bit intermediates – s64 is NOT defined by SGDK */
#define FMUL(a,b)     ((fix32)(((long long)(a) * (long long)(b)) >> 16))
#define FDIV(a,b)     ((fix32)(((long long)(a) << 16) / (long long)(b)))

/* ------------------------------------------------------------------ */
/*  Screen geometry                                                      */
/* ------------------------------------------------------------------ */
#define SCREEN_W      320
#define SCREEN_H      224
#define VIEW_W        320
#define VIEW_H        200       /* top 200 rows = 3D view            */
#define VIEW_CX       160       /* centre x                          */
#define VIEW_CY       100       /* horizon y                         */
#define HUD_Y         200       /* HUD tile rows start here          */

/* Projection constant: scales perspective-divided coords to pixels.
   Original used 450 for a 1000-px-wide viewport; we use 320 wide:
   PROJ_K = 450 * 320 / 1000 = 144                                   */
#define PROJ_K        144

/* ------------------------------------------------------------------ */
/*  Object types (match original cbzone)                                 */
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
#define IS_ALIVE         0x001
#define IS_NEW           0x002
#define ERASE            0x008
#define EXERASE          0x010
#define CAN_SHOOT        0x020
#define IS_PRESET        0x040
#define IS_EVADING       0x080
#define IS_EXPLODING     0x100
#define BLOCKED_BY_ENEMY 0x200
#define BLOCKED_BY_BLOCK 0x400
#define IS_BLOCKED       0x600
#define STILL_THERE      0x119
#define START_LIVING     0x003
#define START_EXPLODING  0x10A

/* ------------------------------------------------------------------ */
/*  Game limits                                                          */
/* ------------------------------------------------------------------ */
#define MAX_ENEMIES   6
#define MAX_SALVOS    9         /* player(3) + one per enemy slot(6) */
#define MAX_BLOCKS    8
#define MAX_OBJECTS   (1 + MAX_ENEMIES + MAX_SALVOS + MAX_BLOCKS)

#define ESTART        1                          /* index of first enemy  */
#define LSTART        (1+4)                      /* landers start here    */
#define SSTART        (1+MAX_ENEMIES)            /* salvos start here     */
#define BSTART        (1+MAX_ENEMIES+MAX_SALVOS) /* blocks start here     */

#define MAX_TANKS     3
#define MAX_MISSILES  2

#define ENEMY_HORIZON  2200
#define LANDER_HORIZON 2750
#define SALVO_LIFE     50
#define TANK_STRAND    1200

/* ------------------------------------------------------------------ */
/*  Scoring                                                              */
/* ------------------------------------------------------------------ */
#define SCORE_TANK       3000
#define SCORE_SUPER      5000
#define SCORE_MISSILE    5000
#define SCORE_LANDER     10000
#define SCORE_EXTRA_LIFE 100000

/* ------------------------------------------------------------------ */
/*  Input button aliases (values from SGDK joy.h)                        */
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
    u16   type;
    u16   attr;

    fix32 x, y, z;       /* world position (16.16)         */
    fix32 prox, proy;    /* player-centric projection      */

    u8    azm;           /* heading: 0-255 full circle     */
    fix32 speed;         /* forward speed (16.16)          */
    fix32 rotate;        /* rotational speed (16.16)       */
    fix32 range;         /* distance to player (16.16)     */

    fix32 criticalx;     /* half-width  hit box (16.16)    */
    fix32 criticaly;     /* half-depth  hit box (16.16)    */

    s16   ecount;        /* explosion / existence counter  */
    s16   fcount;        /* fire cooldown                  */
    s16   pcount;        /* movement plan counter          */
    s16   bcount;        /* blocked counter                */

    u8    exp_frame;     /* explosion animation frame      */
    u8    nsalvos;       /* number of salvos owned         */
    u8    salvo_idx;     /* index of first owned salvo     */
    u8    owner_idx;     /* salvo: index of firing object  */
} Object;

/* ------------------------------------------------------------------ */
/*  Game state                                                           */
/* ------------------------------------------------------------------ */
typedef struct {
    Object obj[MAX_OBJECTS];

    s32   score;
    s16   lives;
    s16   scorebase;      /* extra-life milestone counter  */
    u8    level;

    bool  missilerun;
    bool  dead;
    bool  paused;
    bool  game_over;

    s16   deadcount;
    s16   missilecount;
    s16   nextmissile;
    s16   nummissile;
    bool  firstmissile;

    /* HUD message flags */
    bool  sight_flag;
    bool  blocked_flag;
    bool  salvo_flag;
    bool  aligned;
    bool  lander_warn;
} GameState;

/* ------------------------------------------------------------------ */
/*  Trig tables (defined in bz_math.c)                                  */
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

/* ------------------------------------------------------------------ */
/*  Function declarations (bz_math.c)                                   */
/* ------------------------------------------------------------------ */
/* Integer sqrt of a fix32 value (for small inputs only, < FIX(1000)) */
fix32 bz_sqrt(fix32 val);

/* Safe distance between two objects in integer-domain to avoid overflow */
fix32 bz_range(fix32 ax, fix32 ay, fix32 bx, fix32 by);

/* Pseudo-random 16-bit LCG */
void  bz_rand_seed(u16 seed);
u16   bz_rand(void);

#endif /* BZ_DEFS_H */
