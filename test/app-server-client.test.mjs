import assert from "node:assert/strict";
import { EventEmitter } from "node:events";
import { PassThrough, Writable } from "node:stream";
import test from "node:test";

import { AppServerClient } from "../src/app-server-client.mjs";

test("merges a profile CODEX_HOME and removes conflicting credential variables", async () => {
  let observed;
  const spawnImpl = (command, args, options) => {
    observed = { command, args, options };
    const child = new EventEmitter();
    child.stdout = new PassThrough();
    child.stderr = new PassThrough();
    child.stdin = new Writable({
      write(chunk, _encoding, done) {
        const message = JSON.parse(chunk.toString("utf8"));
        setImmediate(() => {
          child.stdout.write(`${JSON.stringify({ id: message.id, result: {} })}\n`);
        });
        done();
      },
    });
    child.stdin.once("finish", () => setImmediate(() => child.emit("exit", 0, null)));
    child.kill = () => child.emit("exit", 0, null);
    return child;
  };
  const client = new AppServerClient({
    command: "codex",
    env: {
      CODEX_HOME: "C:\\isolated\\codex-home",
      OPENAI_API_KEY: "must-be-removed",
    },
    unsetEnv: ["OPENAI_API_KEY", "CODEX_API_KEY"],
    spawnImpl,
  });

  await client.start();
  assert.equal(observed.options.env.CODEX_HOME, "C:\\isolated\\codex-home");
  assert.equal("OPENAI_API_KEY" in observed.options.env, false);
  assert.equal("CODEX_API_KEY" in observed.options.env, false);
  const observedPath = Object.entries(observed.options.env)
    .find(([name]) => name.toLowerCase() === "path")?.[1];
  const processPath = Object.entries(process.env)
    .find(([name]) => name.toLowerCase() === "path")?.[1];
  assert.equal(observedPath, processPath);
  await client.stop();
});

test("an app-server that closes stdin rejects initialization without crashing the host", async () => {
  const child = new EventEmitter();
  child.stdout = new PassThrough();
  child.stderr = new PassThrough();
  child.stdin = new Writable({
    write(_chunk, _encoding, done) {
      done(Object.assign(new Error("broken pipe"), { code: "EPIPE" }));
    },
  });
  const client = new AppServerClient({ command: "codex", spawnImpl: () => child });
  await assert.rejects(client.start(), /app-server input closed/);
  child.emit("exit", 1, null);
});
