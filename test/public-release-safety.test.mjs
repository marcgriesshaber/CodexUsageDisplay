import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import path from "node:path";
import test from "node:test";
import { fileURLToPath } from "node:url";

const projectRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");

async function read(relativePath, encoding = "utf8") {
  return readFile(path.join(projectRoot, relativePath), encoding);
}

test("public metadata points to the organization repository", async () => {
  const files = await Promise.all(
    [
      "README.md",
      "README.zh-CN.md",
      "package.json",
      ".github/ISSUE_TEMPLATE/bug_report.yml",
      ".github/ISSUE_TEMPLATE/config.yml",
    ].map((file) => read(file)),
  );
  const text = files.join("\n");

  assert.match(text, /github\.com\/waveshareteam\/codex-meter/u);
  assert.doesNotMatch(text, /github\.com\/Y1hsiaochunnn\/codex-meter/iu);
});

test("public documentation omits the private host fingerprint and stale visibility text", async () => {
  const text = (await Promise.all([
    "README.md",
    "README.zh-CN.md",
    "docs/README.md",
    "docs/GETTING-STARTED.md",
    "docs/SCREENSHOTS.md",
  ].map((file) => read(file)))).join("\n");

  assert.doesNotMatch(
    text,
    /Intel Core [A-Za-z0-9 -]+|Windows 11 (?:Pro|专业版)\s+\d+\.\d+\.\d+|\d+ logical processors|\d+ 个逻辑处理器|\d+ GB RAM|\d+ GB 内存|BLE-only (?:service )?was sampled on 20\d{2}-\d{2}-\d{2}|BLE-only 服务在 20\d{2}-\d{2}-\d{2}/iu,
  );
  for (const phrase of [
    ["repository is currently", "private"].join(" "),
    ["仓库目前是", "私人仓库"].join(""),
  ]) {
    assert.equal(text.toLocaleLowerCase("en-US").includes(phrase), false);
  }
});

test("gallery labels simulator quotas and the hardware demonstration as synthetic", async () => {
  const gallery = await read("docs/SCREENSHOTS.md");
  assert.match(gallery, /simulator captures use synthetic quota and reset data/u);
  assert.match(gallery, /simulator's synthetic 73% \/ 6d 3h fixture/u);
});

test("machine-local identity files remain ignored", async () => {
  const ignore = await read(".gitignore");

  assert.match(ignore, /^host\.json$/mu);
  assert.match(ignore, /^auth\.json$/mu);
  assert.match(ignore, /^accounts\/$/mu);
  assert.match(ignore, /^\.env$/mu);
  assert.match(ignore, /^firmware\/sdkconfig$/mu);
  assert.match(ignore, /^firmware\/build\/$/mu);
});

test("published hardware photo has no identity, provenance, or textual metadata chunks", async () => {
  const image = await read("docs/assets/hardware-reference-natural.png", null);
  const latin1 = image.toString("latin1");

  for (const chunk of ["caBX", "eXIf", "tEXt", "zTXt", "iTXt", "tIME"]) {
    assert.equal(latin1.includes(chunk), false, `unexpected PNG metadata chunk: ${chunk}`);
  }
});
