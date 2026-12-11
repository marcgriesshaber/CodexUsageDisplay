# Gradient rings with glow — design

Approved mockups: `ring-mockups.html` (variants "C2 · два аккаунта", "Только Codex", "Только Claude").

## Intent

The owner wants the quota screen to feel like activity rings: thick concentric rings on black,
colour that brightens along each ring, and a soft glow. It should be beautiful, not just legible,
while showing exactly the same data as today.

## Goals

- Overview page only (`s_ui.overview_page` / `s_ui.dual` in `firmware/main/meter_ui.c`).
- **Two accounts (C2):** Codex on the outer ring (r≈204, width 40), Claude on the inner ring
  (r≈154, width 40), both full-screen and centred. Inside: two columns split by a thin vertical
  line; each column shows the provider name (small caps, letter-spaced), remaining % (48 px) and
  `Reset <duration>` in a dimmer tone of the same colour.
- **One account:** a single ring (r≈196, width 52). Centre: provider name, remaining % (~84 px),
  window name (`5-HOUR LIMIT`, `7-DAY LIMIT`), `Reset <duration>`.
- Ring = remaining share, starts at 12 o'clock, runs clockwise, round caps, dim full-circle track
  in the ring colour (~16 % opacity).
- Gradient along the filled sweep from dark to bright, the tip being brightest.
  Codex `#0b2f73 → #0a84ff → #7fdcff`, Claude `#6e260d → #ec6a36 → #ffc38f`.
- Glow along the filled arc: three wider translucent arcs underneath
  (+26 px @ 7 %, +16 px @ 11 %, +8 px @ 16 %).
- Value changes animate the arcs smoothly.

## Non-goals

- No change to the details page, settings, onboarding, payload, host or transport.
- No new data (no history, no costs).

## Anti-goals

- Anything the device can't render the same way as the mockup (no blur, no fake effects).
- Visible stutter or touch lag on the ESP32-S3 while rings redraw.
- Unknown / stale data looking like real quota: invalid accounts keep `--%` and an empty ring.

## Constraints

- LVGL 9.6 (`managed_components/lvgl__lvgl`), `CONFIG_LV_DRAW_SW_COMPLEX=y`, PSRAM available,
  `CONFIG_LV_USE_CLIB_MALLOC=y`. The SDL simulator compiles the same `meter_ui.c`.
- Existing fonts: Montserrat 12–28 and 48. AGENTS.md: keep the UI shared with the simulator and
  show real simulator screenshots before changes.
- `test/ui-simulator.test.mjs` asserts the ring objects by source shape; update with the change.

## Approaches

1. **Runtime texture on `lv_arc` (chosen).** Generate a conic-gradient ARGB/RGB565 buffer in PSRAM
   covering each ring's bounding square, set it as `arc_image_src` of the indicator, regenerate it
   when the displayed value changes (gradient is relative to the sweep). No flash cost; a few
   hundred ms of CPU at most every 5 min.
2. Pre-rendered gradient images in flash. Simple, but ~0.5 MB per ring and the gradient could not
   follow the sweep.
3. Many short solid arcs (segments). No textures, but dozens of objects per ring and visible
   banding at width 40–52.

## Decided

- Variant C2 for two accounts, single full-screen ring for one account, colours and glow above.
- Text stays English, as in the rest of the firmware.

## Builder's calls (marked as such)

- **Font:** generate one bitmap font with `lv_font_conv` from Montserrat SemiBold (OFL, already used
  by LVGL) for `0-9`, `%`, `-` at ~84 px; commit the C file; reuse Montserrat 48 for C2.
- Glow arcs are separate `lv_arc` objects behind the gradient arc, same value, non-clickable.
- Animation via `lv_anim` on the arc value (~600 ms, ease-out); regenerate the texture at the end
  of the animation, not every frame.
- Exact radii and text offsets may be nudged a few pixels to fit the 480×480 screen.

## Done when

- Simulator screenshots of the three states match the mockups; firmware builds; flashed on the
  owner's display, both states look right and touch/swipes stay responsive.
- `node --test`, Python suites and docs check pass.
