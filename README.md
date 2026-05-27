# Battlezone – Sega Genesis Port

A faithful port of **cbzone** (Todd W. Mummert, CMU 1990–1995) to the
**Sega Mega Drive / Genesis** using **SGDK 1.70**.

---

## Original game credits

| Role | Name |
|------|------|
| Original Fortran version | Justin S. Revenaugh, MIT (1986) |
| C port & improvements | Todd W. Mummert, CMU (1990) |
| VAX/VMS enhancements | M. Pumilia-Jones (1995) |
| Genesis port | 2026 |

---

## Build requirements

| Dependency | Version |
|------------|---------|
| SGDK | 1.70 |
| GCC m68k cross-compiler | ≥ 9.x (bundled with SGDK) |
| GNU Make | any recent |

Set the `GDK` environment variable to your SGDK installation root:

```sh
export GDK=/opt/sgdk   # or wherever you installed it
make
```

The output ROM will be written to `out/rom.bin`.

### Using the SGDK Docker image

```sh
docker run --rm -v $(pwd):/src ghcr.io/stephane-d/sgdk:1.70 make -C /src
```

---

## Project structure

```
battlezone_genesis/
├── Makefile              # SGDK build rules (include makelib.gen)
├── README.md
├── inc/
│   ├── bz_defs.h         # Types, constants, Object struct, GameState
│   ├── bz_draw.h         # 3D wireframe renderer API
│   ├── bz_game.h         # Game logic API
│   ├── bz_hud.h          # HUD / text overlay API
│   └── bz_math.h         # Math utilities API
└── src/
    ├── main.c            # Entry point & main game loop
    ├── bz_math.c         # 256-entry trig tables, fixed-point sqrt, RNG
    ├── bz_draw.c         # 3D projection, Bresenham line draw, VDP upload
    ├── bz_game.c         # Object placement, AI, collision, scoring
    └── bz_hud.c          # Score display, lives, warnings, screens
```

---

## Architecture overview

### Coordinate systems

The original game used floating-point world coordinates with units roughly
1 = 1 "tank width".  On the Genesis we use **16.16 fixed-point** (`s32`)
throughout.

```
fix32  FIX(100)  == 6553600   (decimal 100 in 16.16)
UNFIX(f)         == f >> 16   (truncate to integer)
FMUL(a,b)        == (s64(a)*b) >> 16   (64-bit intermediate)
```

### Angles

A full circle = **256 units** (fits in `u8`, wraps naturally).
Pre-computed 256-entry sine/cosine tables in 16.16 format.
Stored in ROM (const arrays) to save work RAM.

### Rendering pipeline

```
World coords  ──► player-centric transform  ──► perspective divide
                                                     │
                                             ┌───────▼────────┐
                                             │  framebuffer    │
                                             │  320×200 bytes  │
                                             │  (palette idx)  │
                                             └───────┬────────┘
                                                     │  pack 4bpp
                                              VDP tile upload
                                           (only dirty 8×8 cells)
```

The framebuffer lives in 68000 work RAM.  Pairs of pixels are packed into
4-bit nybbles and written to VRAM as 8×8 tiles.  Only cells whose content
changed since last frame are re-uploaded, reducing DMA bandwidth.

### Screen layout

```
┌──────────────────────────────────────┐  ▲
│                                      │  │
│         3D view  (320 × 200)         │  │  200px
│                                      │  │
└──────────────────────────────────────┘  ▼
│ SCORE: 00000000  [warnings]  LIVES:***│  24px  (HUD rows 25-27)
│ BATTLEZONE                           │
└──────────────────────────────────────┘
```

### Object array layout

```
Index 0           : Player
Indices 1–6       : Enemies (tanks / missiles / copters / landers)
Indices 7–14      : Salvos  (player 3 + one per enemy slot)
Indices 15–22     : Blocks  (pyramids / cubes)
```

### Game loop (60 Hz NTSC)

```
SYS_doVBlankProcess()   ← sync to VBlank
  bz_handle_input()
  bz_update_positions()
  bz_update_projections()
  bz_check_collisions()
  bz_expire_objects()
  bz_update_missile_run()
  bz_place_objects()
  bz_update_flags()
  bz_handle_death()
  render_frame()
    bz_clear_view()
    bz_draw_horizon()
    bz_draw_object()  × all objects
    bz_draw_crosshair()
    bz_flush_to_vdp()
    bz_hud_update()
```

---

## Controls

| Button | Action |
|--------|--------|
| D-Pad Up | Accelerate forward |
| D-Pad Down | Reverse |
| D-Pad Left | Turn left |
| D-Pad Right | Turn right |
| **A** | Fire |
| **B** | (held) Boost reverse |
| **C** | Toggle steering sensitivity |
| **Start** | Pause / unpause |

---

## Gameplay (unchanged from original)

* Destroy tanks (3 000 pts), super-tanks (5 000), missiles/copters (5 000),
  landers (10 000).
* Every 100 000 points earns an extra life (max 4).
* Missile runs replace tanks periodically; tank stranded too long also
  triggers a run.
* "GAME OVER" when all lives are lost.

---

## Porting notes & known differences

| Original (cbzone) | Genesis port |
|-------------------|--------------|
| X11 vector display, arbitrary resolution | 320×200 software framebuffer |
| IEEE 754 `float` arithmetic | 16.16 fixed-point |
| VMS/Unix file-based high scores | No persistent scores (no SRAM yet) |
| X11 joystick / keyboard | 3-button Genesis pad |
| `select()` delay loop | `SYS_doVBlankProcess()` VBlank sync |
| Radar as X11 circle widget | Tile-based mini-map (planned) |
| Sound via `.au` sample files | No audio (SFX ROM not included) |
| Multiple difficulty options | Single difficulty (level grows with score) |

### Adding SRAM high scores

Edit `Makefile` and add `-DHAVE_SRAM` and link against `sgdk_sram`.
Implement `bz_scores_save()`/`bz_scores_load()` using `SRAM_enable()` /
`SRAM_writeWord()` / `SRAM_readWord()` from SGDK.

### Adding sound

Drop `.wav` or `.vgm` files into `res/`, declare them in a `.res` resource
file, and call `XGM_startPlay()` / `SFX_startPlay()` at the appropriate
game events (`bz_check_collisions`, `bz_handle_death`, etc.).

---

## License

Original game copyright © 1990 Todd W. Mummert, freely distributable on
a non-profit basis as long as this notice is maintained.  Inclusion in any
commercial product is expressly forbidden.

Genesis port released under the same terms.
