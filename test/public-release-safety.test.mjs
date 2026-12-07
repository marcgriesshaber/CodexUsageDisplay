import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import path from "node:path";
import test from "node:test";
import { fileURLToPath } from "node:url";

const projectRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");

async function read(relativePath, encoding = "utf8") {
  return readFile(path.join(projectRoot, relativePath), encoding);
}

test("public metadata and private reporting links point to this repository", async () => {
  const repo = "https://github.com/marcgriesshaber/CodexUsageDisplay";
  const reporting = `${repo}/security/advisories/new`;
  const metadata = JSON.parse(await read("package.json"));
  assert.equal(metadata.license, "MIT");
  assert.equal(metadata.repository.url, `git+${repo}.git`);
  assert.equal(metadata.bugs.url, `${repo}/issues`);
  assert.equal(metadata.homepage, `${repo}#readme`);
  for (const file of ["SECURITY.md", ".github/ISSUE_TEMPLATE/bug_report.yml", ".github/ISSUE_TEMPLATE/config.yml"]) {
    const text = await read(file);
    assert.ok(text.includes(reporting), file);
    assert.doesNotMatch(text, /github\.com\/waveshareteam\/codex-meter\/security\/advisories/iu, file);
  }
});

test("public documentation omits the private host fingerprint and stale visibility text", async () => {
  const text = (await Promise.all([
    "README.md",
    "docs/README.md",
    "docs/GETTING-STARTED.md",
    "docs/SCREENSHOTS.md",
    "docs/COMPANION-SETUP.md",
  ].map((file) => read(file)))).join("\n");

  assert.doesNotMatch(
    text,
    /Intel Core [A-Za-z0-9 -]+|Windows 11 Pro\s+\d+\.\d+\.\d+|\d+ logical processors|\d+ GB RAM|BLE-only (?:service )?was sampled on 20\d{2}-\d{2}-\d{2}/iu,
  );
  const staleVisibility = ["repository is currently", "private"].join(" ");
  assert.equal(text.toLocaleLowerCase("en-US").includes(staleVisibility), false);
});

test("gallery labels simulator quotas and the hardware demonstration as synthetic", async () => {
  const gallery = await read("docs/SCREENSHOTS.md");
  assert.match(gallery, /They use synthetic accounts and quota data\./u);
  assert.match(gallery, /The QR code and network details are demo values/u);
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
