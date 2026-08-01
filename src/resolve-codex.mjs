import { access } from "node:fs/promises";
import path from "node:path";
import { fileURLToPath } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url));
const packageRoot = path.resolve(here, "..");

export async function resolveCodexCommand(options = {}) {
  const environment = options.env ?? process.env;
  const root = options.packageRoot ?? packageRoot;
  const platform = options.platform ?? process.platform;
  const checkAccess = options.access ?? access;
  const executableName = platform === "win32" ? "codex.exe" : "codex";
  const explicit = environment.CODEX_EXECUTABLE;
  if (explicit) {
    try {
      await checkAccess(explicit);
      return explicit;
    } catch {
      throw new Error(
        "The runtime selected by CODEX_EXECUTABLE is unavailable. " +
          "Correct or remove the explicit override.",
      );
    }
  }

  const prepared = path.join(root, ".runtime", executableName);
  try {
    await checkAccess(prepared);
    return prepared;
  } catch {
    throw new Error(
      "Codex runtime is unavailable. Run scripts/prepare-windows.ps1 first, " +
        "or set CODEX_EXECUTABLE explicitly for development.",
    );
  }
}
