# Gradient Rings Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the overview rings with thick gradient rings that glow: layout C2 for two accounts, one full-screen ring for one account.

**Architecture:** A pure C function fills an RGB565 conic-gradient texture (host-tested). A small LVGL widget (`meter_glow_ring`) stacks three translucent glow arcs under one textured `lv_arc`, owns the texture in PSRAM and animates value changes. `meter_ui.c` swaps its two ring layouts to the widget and new labels; the simulator gets two-account fixtures for screenshots.

**Tech Stack:** C11, LVGL 9.6 (firmware) / 9.5 (simulator), ESP-IDF 5.5, SDL2 simulator in Docker, `lv_font_conv`.

**Spec:** `docs/superpowers/specs/2026-12-11-gradient-rings-design.md` (mockups: `../ring-mockups.html` next to the repo).

## Global Constraints

- Overview page only; details page, settings, onboarding, payload, host and transport unchanged.
- Codex stops `#0b2f73 → #0a84ff → #7fdcff`; Claude stops `#6e260d → #ec6a36 → #ffc38f`; dim text Codex `#5aa9e6`, Claude `#d98a62`.
- Rings start at 12 o'clock, clockwise, value = remaining %, round caps, track = middle stop at 16 % opacity (`41`).
- Glow: three arcs under the ring, width +26 @ 7 % (`18`), +16 @ 11 % (`28`), +8 @ 16 % (`41`), middle stop colour.
- Two accounts: outer Codex r=204 w=40, inner Claude r=154 w=40, centre (240,240). One account: r=196 w=52.
- UI text English. Invalid/unknown data shows `--%` and an empty ring, never a guessed value.
- No blur or effects the device cannot draw. Keep UI code shared with the simulator (`METER_UI_SIMULATOR`).
- Every C file builds with `-Wall -Wextra -Werror` (host tests) and in the firmware.

## Review Focus

1. Setup/pairing/offline instructions (`s_ui.sync`, e.g. `Join <ssid>  /  SETUP`) stay readable inside the single ring — Task 5 screenshots `setup`, `pairing`, `offline`.
2. Edge values: 0 % (track only, no dot), 1 % (visible cap dot), 100 % (closed circle, dark start meets bright tip) — Task 1 adds `parallel-edge`, Task 5 screenshots it.
3. Header pill (battery/CACHED) drawn on top of the outer ring and still legible — Task 5 screenshots `parallel` + `battery-low` / `cached`.
4. One account invalid in the dual layout shows `--%` and `Awaiting data` within its 120 px column — covered by `parallel-edge` (Claude invalid).
5. PSRAM allocation failure: ring falls back to a solid middle-stop indicator instead of crashing — Task 3 step makes `texture == NULL` a handled path.

---

### Task 1: Simulator fixtures and Docker harness

**Files:**
- Modify: `ui-simulator/main.c` (actions enum ~line 35, `action_from_name`, fixture setup ~line 180)
- Modify: `ui-simulator/README.md` (scenario list)
- Test: `test/ui-simulator.test.mjs`
- Local only (not committed): `/private/tmp/claude-501/s/496107210649/scratchpad/sim/run.sh`

**Interfaces:**
- Produces: scenarios `parallel` (Codex 68 % 5-hour reset 2 h 14 m, Claude 41 % 7-day reset 3 d 6 h, both LIVE), `parallel-edge` (Codex 100 %, Claude invalid), `claude` (only Claude, 75 % 7-day, reset 5 d 15 h). Claude account id is `METER_CLAUDE_ID`.
- Produces: `run.sh <scenario> <page> <out.bmp>` → builds once in `debian:bookworm` (apt: cmake ninja-build build-essential libsdl2-dev pkg-config git) with `SDL_VIDEODRIVER=dummy`, writes the BMP.

- [ ] **Step 1: Write the failing test** in `test/ui-simulator.test.mjs`: `test("simulator offers two-account and Claude-only scenarios", …)` asserting `ui-simulator/main.c` matches `/"parallel"/`, `/"parallel-edge"/`, `/"claude"/` and `/METER_CLAUDE_ID/`.
- [ ] **Step 2:** `node --test test/ui-simulator.test.mjs` → FAIL on the new test.
- [ ] **Step 3:** Add `ACTION_PARALLEL`, `ACTION_PARALLEL_EDGE`, `ACTION_CLAUDE_ONLY`, their names, and fixtures that fill `state.usage.accounts[]` / `account_count` (follow the existing two-account fixture at ~line 182). List them in the README table.
- [ ] **Step 4:** `node --test test/ui-simulator.test.mjs` → PASS.
- [ ] **Step 5:** Write `run.sh`; run `run.sh parallel overview before-parallel.bmp`, `run.sh claude overview before-claude.bmp` → two 480×480 BMPs of the current UI (baseline evidence).
- [ ] **Step 6: Commit** `ui-simulator/main.c ui-simulator/README.md test/ui-simulator.test.mjs` — "Add two-account and Claude-only simulator scenarios".

### Task 2: Conic gradient texture (pure C)

**Files:**
- Create: `firmware/main/meter_ring_gradient.h`, `firmware/main/meter_ring_gradient.c`
- Create: `firmware/host_tests/ring_gradient_test.c`
- Modify: `firmware/host_tests/CMakeLists.txt` (new target, same flags as `battery_policy_test`)

**Interfaces:**
- Produces:
  `void meter_ring_gradient_fill(uint16_t *rgb565, uint32_t side_px, uint32_t stride_px, const uint32_t stops[3], int32_t sweep_deg);`
  Fills a `side_px × side_px` square centred on the ring. Angle θ is measured from 12 o'clock clockwise in [0, 360). `t = θ / sweep` for θ ≤ sweep; for θ beyond the sweep, `t = 1` on the half nearer the tip and `t = 0` on the half nearer the start (so both round caps take the end colours). Colour = stops[0]→stops[1] for t∈[0,0.5], stops[1]→stops[2] for t∈[0.5,1]. `sweep_deg ≤ 0` fills stops[0]; `≥ 360` behaves as 360.
  `uint16_t meter_ring_rgb565(uint32_t rgb888);`

- [ ] **Step 1: Write the failing tests** in `ring_gradient_test.c` with `side=101`, stops Codex, using a helper that samples the pixel at angle θ on radius 45:
  - `sweep=180`: θ=1 ≈ rgb565(stops[0]) (±1 per channel), θ=90 ≈ stops[1], θ=179 ≈ stops[2], θ=200 (just past tip) == stops[2], θ=350 (just before start) == stops[0].
  - `sweep=360`: θ=359 ≈ stops[2].
  - `sweep=0`: every sampled pixel == stops[0].
  - `meter_ring_rgb565(0x0a84ff) == 0x0C3F` (exact).
  - stride: `stride_px = side_px + 7` leaves the padding pixels untouched (pre-filled 0xABCD).
- [ ] **Step 2:** build host tests in Docker (`espressif/idf` image not needed; `debian:bookworm` + cmake) → `ctest -R ring_gradient` FAIL (missing source).
- [ ] **Step 3:** Implement both functions in `meter_ring_gradient.c` (`atan2f`, no LVGL includes).
- [ ] **Step 4:** `ctest --test-dir firmware/host_tests/build --output-on-failure` → all PASS.
- [ ] **Step 5: Commit** — "Add conic gradient texture for quota rings".

### Task 3: `meter_glow_ring` widget

**Files:**
- Create: `firmware/main/meter_glow_ring.h`, `firmware/main/meter_glow_ring.c`
- Modify: `firmware/main/CMakeLists.txt` SRCS (+ both new .c files), `ui-simulator/CMakeLists.txt` sources (+ both)
- Test: `test/ui-simulator.test.mjs`

**Interfaces:**
- Consumes: `meter_ring_gradient_fill`, `meter_ring_rgb565` (Task 2).
- Produces:
  ```c
  typedef struct {
      lv_obj_t *glow[3];
      lv_obj_t *arc;
      lv_draw_buf_t *texture;   /* NULL → solid fallback */
      uint32_t stops[3];
      int32_t value;            /* last committed value 0..100 */
  } meter_glow_ring_t;
  void meter_glow_ring_create(meter_glow_ring_t *ring, lv_obj_t *parent, int32_t cx, int32_t cy,
                              int32_t radius, int32_t width, const uint32_t stops[3]);
  void meter_glow_ring_set_value(meter_glow_ring_t *ring, int32_t value, bool animate);
  ```
  `radius` is the centre-line radius; the `lv_arc` object is `2*radius + width` square. Glow arcs are concentric, `width + extra`, same rotation/range, non-clickable, created before `arc` (behind it). Indicator uses `lv_obj_set_style_arc_image_src(arc, texture, LV_PART_INDICATOR)` and `arc_rounded`.

- [ ] **Step 1:** Read `managed_components/lvgl__lvgl/src/draw/sw/lv_draw_sw_arc.c` (firmware build tree from the earlier Docker build, or the simulator's fetched LVGL) and note where an `img_src` texture is anchored; size the texture accordingly (expected: object square, `side_px = 2*radius + width`).
- [ ] **Step 2: Write the failing test** `test("overview rings use the glow ring widget", …)` asserting `meter_ui.c` contains `meter_glow_ring_create(` twice for dual and once for single, and `meter_glow_ring.c` contains `lv_obj_set_style_arc_image_src` and `lv_anim_` (animation).
- [ ] **Step 3:** Implement. `set_value(animate=true)` animates 600 ms `lv_anim_path_ease_out` on all four arcs and regenerates the texture (sweep = `value*360/100`) once at `completed_cb`; `animate=false` sets value + texture immediately. Skip work when `value == ring->value`. Allocate the texture once with `lv_draw_buf_create(side, side, LV_COLOR_FORMAT_RGB565, 0)`; on NULL set `arc_color` to stops[1] and keep going.
- [ ] **Step 4:** Test still fails only on the `meter_ui.c` assertions (wired in Task 5); build the simulator in Docker → compiles.
- [ ] **Step 5: Commit** — "Add glow ring widget with gradient texture".

### Task 4: 84 px digit font

**Files:**
- Create: `firmware/main/fonts/meter_font_digits_84.c` (generated), `firmware/main/fonts/README.md` (exact command + OFL note)
- Modify: `firmware/main/CMakeLists.txt`, `ui-simulator/CMakeLists.txt`

**Interfaces:**
- Produces: `LV_FONT_DECLARE(meter_font_digits_84)` — glyphs `0-9`, `%`, `-`, from LVGL's `scripts/built_in_font/Montserrat-Medium.ttf` (same face as the built-in fonts), bpp 4.

- [ ] **Step 1:** `npx --yes lv_font_conv@1.5.3 --font Montserrat-Medium.ttf --size 84 --bpp 4 --range 0x25,0x2D,0x30-0x39 --format lvgl --lv-include lvgl.h -o firmware/main/fonts/meter_font_digits_84.c` → file contains `meter_font_digits_84`.
- [ ] **Step 2:** Firmware and simulator build with the font linked (Docker) → no errors; record `.bin` size delta (expected < 30 KB).
- [ ] **Step 3: Commit** — "Add 84 px digit font for the single-ring layout".

### Task 5: Wire the layouts into `meter_ui.c`

**Files:**
- Modify: `firmware/main/meter_ui.c` — `s_ui` struct (~line 118), `create_overview_page` (~760-850), `apply_primary_level` (~541), `clear_quota_presentation` (~568), `meter_ui_render` dual block (~1549-1567) and single-ring block (~1675-1695)
- Modify: `test/ui-simulator.test.mjs` (old `s_ui.ring = lv_arc_create` / `dual_ring` assertions replaced)

**Interfaces:**
- Consumes: `meter_glow_ring_t`, `meter_glow_ring_create`, `meter_glow_ring_set_value` (Task 3); `meter_font_digits_84` (Task 4); scenarios (Task 1).
- Produces: `s_ui.single` (`meter_glow_ring_t`, two instances: Codex and Claude stops, only the selected provider's is visible), `s_ui.dual_ring[2]` (`meter_glow_ring_t`), labels `s_ui.single_name`, `s_ui.dual_name[2]`, `s_ui.dual_value[2]`, `s_ui.dual_meta[2]`, a 2×104 px divider.

- [ ] **Step 1: Update tests** in `test/ui-simulator.test.mjs`: replace the source-shape assertions for `s_ui.ring`/`s_ui.dual_ring[i] = lv_arc_create` with the Task 3 widget assertions; assert dual meta format strings `"Reset %s"` and `"Stale %s"` and the invalid text `"Awaiting data"`.
- [ ] **Step 2:** `node --test test/ui-simulator.test.mjs` → FAIL.
- [ ] **Step 3: Dual (C2).** `s_ui.dual` becomes full screen (0,0,480,480). Columns centred at x=180 and x=300: name (14 px, letter-spaced, bright stop) at y≈200 baseline, value 48 px at y≈252, meta 14 px dim at y≈282; divider x=240 y 186–290. Meta text: `Reset <dur>` when LIVE, `Stale <dur>` otherwise, `Awaiting data` when invalid (value `--%`, ring 0).
- [ ] **Step 4: Single.** Hide `provider_title` and `plan` whenever a ring layout is shown. Centre column inside r=196: name (18 px) y≈172, `remaining` in `meter_font_digits_84` (remove the 384 transform scale) y≈262, `window` 16 px dim y≈300, `reset` 18 px dim y≈328 as `Reset <dur>`, `sync` 16 px secondary, width 300, wrapped, y≈352 for status/setup lines. Colours from the selected provider (Claude when `claude`), `--%` and tertiary text when unknown. `apply_primary_level` no longer recolours a ring.
- [ ] **Step 5:** Keep `s_ui.header` above the rings (`lv_obj_move_foreground` after the pages are created).
- [ ] **Step 6:** `node --test test/*.test.mjs` → PASS.
- [ ] **Step 7:** Screenshots via `run.sh` for `parallel`, `parallel-edge`, `claude`, `healthy`, `setup`, `pairing`, `offline`, `five-hour-zero`, `cached`, `battery-low` (overview). Compare `parallel`/`claude` side by side with the mockups; fix offsets within a few px. Review Focus 1–4 must hold.
- [ ] **Step 8: Commit** — "Draw quota rings with gradient and glow".

### Task 6: Device verification

**Files:** none committed besides doc touch-ups.

- [ ] **Step 1:** Full checks: `node --test test/*.test.mjs`, `python3 -I test/<suite>.py` (as in the branch's earlier run), `node scripts/check-docs.mjs`, host tests `ctest`.
- [ ] **Step 2:** Firmware build in the pinned ESP-IDF image with the stable profiles, version 1.2.8 (same command as before) → exit 0; package `--layout ota`; validate with `install-display.py --archive … --sha256 …` (no device).
- [ ] **Step 3:** Owner flashes with `--flash`; confirm the display re-authenticates to the host (`/api/transports`) and the owner confirms the rings on both layouts look like the mockups, swipes and taps respond.
- [ ] **Step 4:** Add simulator screenshots and the device result to `PR-DRAFT.md`; commit any README/doc updates.
