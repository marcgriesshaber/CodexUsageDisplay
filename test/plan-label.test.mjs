import assert from "node:assert/strict";
import test from "node:test";

import {
  devicePlanLabel,
  normalizePlanLabelOverride,
} from "../src/plan-label.mjs";

test("maps only canonical account plan types without guessing multipliers", () => {
  assert.equal(devicePlanLabel("pro"), "PRO");
  assert.equal(devicePlanLabel("PLUS"), "PLUS");
  assert.equal(devicePlanLabel("team"), null);
  assert.equal(devicePlanLabel(null), null);
});
test("uses an explicit, normalized subscription label", () => {
  assert.equal(devicePlanLabel("pro", "  Pro 20x  "), "PRO 20X");
  assert.equal(normalizePlanLabelOverride("plus_5x"), "PLUS_5X");
});

test("rejects unsafe or misleading label shapes", () => {
  for (const value of [
    "",
    " ",
    "PRO/20X",
    "PRO\n20X",
    "-PRO",
    "PRO-",
    "X".repeat(21),
  ]) {
    if (value === "") {
      assert.equal(normalizePlanLabelOverride(value), null);
    } else {
      assert.throws(() => normalizePlanLabelOverride(value), /Plan label/);
    }
  }
});
