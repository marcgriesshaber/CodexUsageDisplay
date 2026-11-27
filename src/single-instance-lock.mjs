import { createHash } from "node:crypto";
import { mkdir, realpath } from "node:fs/promises";
import net from "node:net";

function pipeNameFor(canonicalStateDirectory) {
  const digest = createHash("sha256")
    .update(canonicalStateDirectory.toLowerCase())
    .digest("hex")
    .slice(0, 32);
  return `\\\\.\\pipe\\codex-usage-meter-${digest}`;
}

export async function acquireSingleInstanceLock({
  stateDirectory,
  platform = process.platform,
  createServer = net.createServer,
} = {}) {
  if (!stateDirectory) throw new Error("Single-instance lock needs a state directory");
  if (platform !== "win32") {
    throw new Error("The CodexMeter single-instance lock requires Windows");
  }

  await mkdir(stateDirectory, { recursive: true });
  const canonicalStateDirectory = await realpath(stateDirectory);
  const pipeName = pipeNameFor(canonicalStateDirectory);
  const server = createServer((socket) => socket.destroy());

  await new Promise((resolve, reject) => {
    const onError = (error) => {
      if (error.code === "EADDRINUSE") {
        const lockError = new Error("CodexMeter is already running");
        lockError.code = "EALREADYRUNNING";
        lockError.cause = error;
        reject(lockError);
        return;
      }
      reject(error);
    };
    server.once("error", onError);
    server.listen(pipeName, () => {
      server.off("error", onError);
      resolve();
    });
  });
  server.unref();

  let released = false;
  return {
    pipeName,
    async release() {
      if (released) return;
      released = true;
      await new Promise((resolve, reject) => {
        server.close((error) => {
          if (error && error.code !== "ERR_SERVER_NOT_RUNNING") {
            reject(error);
          } else {
            resolve();
          }
        });
      });
    },
  };
}
