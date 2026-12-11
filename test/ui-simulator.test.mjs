import assert from "node:assert/strict";
import { access, readFile } from "node:fs/promises";
import path from "node:path";
import test from "node:test";
import { fileURLToPath } from "node:url";

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const read = (relativePath) => readFile(path.join(root, relativePath), "utf8");

test("SDL simulator compiles the firmware UI source of truth", async () => {
  const [cmake, source, header, config] = await Promise.all([
    read("ui-simulator/CMakeLists.txt"),
    read("firmware/main/meter_ui.c"),
    read("firmware/main/meter_ui.h"),
    read("ui-simulator/compat/sdkconfig.h"),
  ]);

  assert.match(cmake, /pkg_check_modules\(SDL2 REQUIRED IMPORTED_TARGET sdl2\)/);
  assert.match(cmake, /\.\.\/firmware\/main\/meter_ui\.c/);
  assert.match(cmake, /\.\.\/firmware\/main\/meter_battery_policy\.c/);
  assert.match(cmake, /METER_UI_SIMULATOR/);
  assert.match(source, /void meter_ui_create/);
  assert.match(source, /void meter_ui_render/);
  assert.match(header, /meter_ui_render/);
  assert.match(config, /CONFIG_METER_WARNING_REMAINING 35/);
});

test("simulator exposes every baseline scenario and both pages", async () => {
  const source = await read("ui-simulator/main.c");
  for (const scenario of [
    "healthy",
    "attention",
    "critical",
    "cached",
    "offline",
    "five-hour",
    "model-low",
    "battery-low",
    "no-secondary",
    "five-hour-zero",
    "weekly-zero",
    "syncing",
    "finding",
    "pairing",
  ]) {
    assert.match(source, new RegExp(`\\"${scenario}\\"`));
  }
  assert.match(source, /--scenario/);
  assert.match(source, /--page/);
  assert.match(source, /--screenshot/);
  assert.match(source, /SDL_ShowWindow\(simulator_window\)/);
  assert.match(source, /SDL_RaiseWindow\(simulator_window\)/);
  assert.match(source, /meter_ui_simulator_set_page\(0\)/);
  assert.match(source, /meter_ui_simulator_set_page\(1\)/);
  assert.match(
    source,
    /meter_ui_simulator_set_page\(initial_page\);\s*lv_refr_now\(display\);/,
  );
});

test("overview keeps one ring per provider and shows the dual rings only for both providers", async () => {
  const source = await read("firmware/main/meter_ui.c");

  assert.match(source, /meter_glow_ring_create\(&s_ui\.single\[i\], s_ui\.overview_page/);
  assert.match(source, /meter_glow_ring_create\(&s_ui\.dual_ring\[i\], s_ui\.dual/);
  assert.match(source, /&meter_font_digits_84/);
  assert.match(source, /"Reset %s"/);
  assert.match(source, /"Stale %s"/);
  assert.match(source, /set_label_text\(s_ui\.dual_meta\[i\], "No data"\)/);
  assert.match(source, /lv_obj_move_foreground\(s_ui\.header\)/);
  assert.match(source, /const bool dual = pair\[0\] && pair\[1\]/);
  assert.match(source, /lv_obj_set_flag\(s_ui\.dual, LV_OBJ_FLAG_HIDDEN, !dual\)/);
  assert.match(source, /set_label_text_fmt\(s_ui\.remaining, "%d%%"/);
  assert.match(source, /"%d-DAY LIMIT"/);
  assert.doesNotMatch(source, /secondary_ring|MOOD_STATE|Coffee break/);
});

test("firmware UI keeps the shared status header and quota hierarchy consistent", async () => {
  const source = await read("firmware/main/meter_ui.c");
  const layoutValue = (name) => {
    const match = source.match(new RegExp(`#define\\s+${name}\\s+(\\d+)`));
    assert.ok(match, `missing ${name}`);
    return Number(match[1]);
  };

  assert.match(source, /static void create_header\(lv_obj_t \*screen\)/);
  assert.equal(
    layoutValue("METER_HEADER_X") + layoutValue("METER_HEADER_WIDTH"),
    layoutValue("METER_SCREEN_WIDTH") - layoutValue("METER_HEADER_RIGHT_MARGIN"),
  );
  assert.ok(
    layoutValue("METER_HEADER_BORDER_WIDTH") +
      layoutValue("METER_HEADER_STATUS_X") +
      layoutValue("METER_HEADER_STATUS_WIDTH") <=
      layoutValue("METER_HEADER_WIDTH") -
        layoutValue("METER_HEADER_RIGHT_GUTTER"),
  );
  assert.match(source, /lv_obj_set_pos\(s_ui\.header, METER_HEADER_X, METER_HEADER_Y\)/);
  assert.match(source, /lv_obj_set_size\(s_ui\.header, METER_HEADER_WIDTH, METER_HEADER_HEIGHT\)/);
  const header = source.slice(source.indexOf("static void create_header("),
    source.indexOf("static void create_overview_page("));
  assert.doesNotMatch(header, /status_opa_cb|LV_ANIM_REPEAT_INFINITE/);
  assert.match(source, /set_label_text\(s_ui\.link_state, text\)/);
  assert.match(source, /lv_obj_set_style_text_color\(s_ui\.extra_remaining, quota_value_color\(level\), 0\)/);
  assert.match(source, /lv_obj_t \*extra_used/);
  assert.match(source, /set_label_text_fmt\(s_ui\.extra_used, "%d%% used", extra_used\)/);
  assert.match(source, /offered \? snapshot->extra_name : "MODEL LIMIT"/);
  assert.match(source, /offered \? "Awaiting refresh" : "No separate limit"/);
  assert.doesNotMatch(source, /s_ui\.overview_battery|s_ui\.details_battery|s_ui\.status_dot/);
});

test("details transport follows the same snapshot source as the overview", async () => {
  const source = await read("firmware/main/meter_ui.c");

  assert.match(source, /static const char \*transport_source_name/);
  assert.match(source, /s_ui\.transport = make_label/);
  assert.match(source, /set_label_text\(s_ui\.transport, source\)/);
  assert.match(source, /snapshot->source/);
  assert.doesNotMatch(source, /lv_obj_t \*transport = make_label\(link_card, "Wi-Fi"/);
});

test("cached and offline simulator actions preserve the current usage snapshot", async () => {
  const source = await read("ui-simulator/main.c");
  const cached = source.match(/case ACTION_CACHED:([\s\S]*?)break;/)?.[1] ?? "";
  const offline = source.match(/case ACTION_OFFLINE:([\s\S]*?)break;/)?.[1] ?? "";

  assert.doesNotMatch(cached, /healthy_state\s*\(/);
  assert.doesNotMatch(offline, /healthy_state\s*\(/);
  assert.match(cached, /METER_LINK_STALE/);
  assert.match(offline, /METER_LINK_OFFLINE/);
});

test("obsolete duplicate shared view and browser simulator are not active", async () => {
  const cmake = await read("ui-simulator/CMakeLists.txt");
  assert.doesNotMatch(cmake, /meter_ui_view/);

  for (const file of [
    "ui/meter_ui_view.c",
    "ui/meter_ui_view.h",
    "ui-simulator/index.html",
    "ui-simulator/styles.css",
    "ui-simulator/app.js",
  ]) {
    await assert.rejects(access(path.join(root, file)));
  }
});

test("simulator offers two-account and Claude-only scenarios", async () => {
  const source = await read("ui-simulator/main.c");

  for (const scenario of ["parallel", "parallel-edge", "claude"]) {
    assert.match(source, new RegExp(`strcmp\\(name, "${scenario}"\\) == 0`));
  }
  assert.match(source, /METER_CLAUDE_ID/);
});

test("glow ring textures one arc over three translucent glow arcs and animates", async () => {
  const widget = await read("firmware/main/meter_glow_ring.c");

  assert.match(widget, /lv_obj_set_style_arc_image_src\(ring->arc, ring->texture, LV_PART_INDICATOR\)/);
  assert.match(widget, /meter_ring_gradient_fill\(/);
  assert.match(widget, /lv_anim_set_path_cb\(&animation, lv_anim_path_ease_out\)/);
  // The texture is built for the target value before the animation starts, so a growing ring
  // reveals the final gradient instead of a flat colour that only turns into a gradient at the end.
  const setValue = widget.slice(widget.indexOf("void meter_glow_ring_set_value("));
  assert.ok(setValue.indexOf("refresh_texture(ring);") < setValue.indexOf("lv_anim_start(&animation);"));
  assert.doesNotMatch(widget, /lv_anim_set_completed_cb\(/);
  assert.match(widget, /\{26, 18\}, \{16, 28\}, \{8, 41\}/);
  assert.match(widget, /if \(!ring->texture\)/);
});

test("overview rings use the glow ring widget", async () => {
  const [source, cmake, simulator] = await Promise.all([
    read("firmware/main/meter_ui.c"),
    read("firmware/main/CMakeLists.txt"),
    read("ui-simulator/CMakeLists.txt"),
  ]);

  assert.equal(source.match(/meter_glow_ring_create\(/g)?.length, 2); // one loop per layout, both providers
  for (const file of [cmake, simulator]) {
    assert.match(file, /meter_glow_ring\.c/);
    assert.match(file, /meter_ring_gradient\.c/);
  }
});

test("screenshots wait for running animations, with a bounded wait", async () => {
  const source = await read("ui-simulator/main.c");

  assert.match(source, /lv_anim_count_running\(\) == 0/);
  assert.match(source, /SCREENSHOT_ANIMATION_LIMIT_MS/);
});

test("a full ring ends exactly at 12 o'clock: the tip cap's front edge, not its centre, sits there", async () => {
  const widget = await read("firmware/main/meter_glow_ring.c");

  assert.match(widget, /lv_arc_set_range\(arc, 0, ARC_SCALE\)/);
  assert.match(widget, /#define ARC_SCALE 1000/);
  // The cap centre sits half a ring width (as an angle) before 12 o'clock, and the full arc
  // stops under that centre so its square end hides beneath the cap.
  assert.match(widget, /const float cap_degrees = \(float\)width \/ 2\.0f \/ \(float\)radius \* 180\.0f \/ 3\.14159265f;/);
  assert.match(widget, /ring->full_units = \(int32_t\)\(\(360\.0f - cap_degrees\) \* ARC_SCALE \/ 360\.0f\);/);
  assert.match(widget, /const bool full = value == ring->full_units;/);
});

test("glow ring uses only LVGL public API available in the firmware's LVGL 9.6", async () => {
  const widget = await read("firmware/main/meter_glow_ring.c");

  // lv_image_cache_drop is private in LVGL 9.6; the image cache is disabled (LV_CACHE_DEF_SIZE 0).
  assert.doesNotMatch(widget, /lv_image_cache_drop/);
});

test("hidden rings defer their texture work until they are shown", async () => {
  const [widget, source] = await Promise.all([
    read("firmware/main/meter_glow_ring.c"),
    read("firmware/main/meter_ui.c"),
  ]);

  assert.match(widget, /if \(lv_obj_has_flag\(ring->arc, LV_OBJ_FLAG_HIDDEN\)\) \{\s*ring->texture_stale = true;/);
  assert.match(widget, /if \(!hidden && ring->texture_stale\) refresh_texture\(ring\);/);
  assert.match(widget, /ring->band_inner, ring->band_outer\)/);
  assert.match(source, /meter_glow_ring_set_hidden\(&s_ui\.single\[s_single_provider\], dual\);/);
});

test("a full ring overlaps itself: the bright tip cap lies over the start with a shadow", async () => {
  const widget = await read("firmware/main/meter_glow_ring.c");

  assert.match(widget, /ring->cap = lv_obj_create\(parent\)/);
  assert.match(widget, /lv_obj_set_style_shadow_width\(ring->cap, /);
  assert.match(widget, /lv_obj_set_style_bg_color\(ring->cap, lv_color_hex\(stops\[2\]\), 0\)/);
  // Below a full ring the arc keeps its own round caps and the separate cap stays hidden.
  assert.match(widget, /lv_obj_set_style_arc_rounded\(ring->arc, !full, LV_PART_INDICATOR\)/);
  assert.match(widget, /lv_obj_set_flag\(ring->cap, LV_OBJ_FLAG_HIDDEN, !full \|\| lv_obj_has_flag\(ring->arc, LV_OBJ_FLAG_HIDDEN\)\)/);
});

test("dual reset times are large enough to read across a desk", async () => {
  const source = await read("firmware/main/meter_ui.c");

  assert.match(source, /s_ui\.dual_meta\[i\] = make_label\(s_ui\.dual, "", &lv_font_montserrat_18,/);
});

test("the tip cap's shadow falls only ahead onto the dark start, never onto the bright arc behind it", async () => {
  const widget = await read("firmware/main/meter_glow_ring.c");
  const value = (name) => Number(widget.match(new RegExp(`#define ${name} (-?\\d+)`))?.[1]);

  // Shadow left edge = offset - |spread| ... blurred by width/2; it must stay under the cap.
  assert.ok(value("CAP_SHADOW_OFFSET") + Math.abs(value("CAP_SHADOW_SPREAD")) - value("CAP_SHADOW") / 2 >= 0);
  assert.ok(value("CAP_SHADOW_SPREAD") < 0);
  assert.match(widget, /lv_obj_set_style_shadow_spread\(ring->cap, CAP_SHADOW_SPREAD, 0\)/);
  assert.match(widget, /lv_obj_set_style_shadow_offset_x\(ring->cap, CAP_SHADOW_OFFSET, 0\)/);
});

test("the flat tip cap matches the dithered ring: tip colours sit exactly on the RGB565 grid", async () => {
  const [source, widget] = await Promise.all([
    read("firmware/main/meter_ui.c"),
    read("firmware/main/meter_glow_ring.c"),
  ]);
  const stops = source.match(/RING_STOPS\[2\]\[3\] = \{\{([^}]+)\}, \{([^}]+)\}\}/);
  assert.ok(stops, "RING_STOPS not found");
  for (const group of [stops[1], stops[2]]) {
    const tip = Number(group.split(",")[2].trim());
    const [r, g, b] = [(tip >> 16) & 0xff, (tip >> 8) & 0xff, tip & 0xff];
    assert.equal(r % 8, 0, `red of ${tip.toString(16)}`);
    assert.equal(g % 4, 0, `green of ${tip.toString(16)}`);
    assert.equal(b % 8, 0, `blue of ${tip.toString(16)}`);
  }
  // A full ring reaches the tip colour before the cap, so the cap blends into a flat stretch.
  assert.match(widget, /ring->value == 100 \? 2 \* ring->full_units \* 360 \/ ARC_SCALE - 360/);
});
