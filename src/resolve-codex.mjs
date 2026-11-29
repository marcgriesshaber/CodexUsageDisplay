import { constants } from "node:fs";
import { access, stat } from "node:fs/promises";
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
  const checkExecutable = async (candidate) => {
    await checkAccess(candidate, constants.X_OK);
    if (!(await stat(candidate)).isFile()) throw new Error("Not an executable file");
  };
  const explicit = environment.CODEX_EXECUTABLE;
  if (explicit) {
    try {
      if (platform === "win32") {
        await checkAccess(explicit);
        return explicit;
      }
      const candidate = path.resolve(explicit);
      await checkExecutable(candidate);
      return candidate;
    } catch {
      throw new Error(
        "The runtime selected by CODEX_EXECUTABLE is unavailable. " +
          "Correct or remove the explicit override.",
      );
    }
  }

  if (platform !== "win32") {
    for (const directory of (environment.PATH ?? "").split(path.delimiter)) {
      if (!path.isAbsolute(directory)) continue;
      const candidate = path.join(directory, executableName);
      try {
        await checkExecutable(candidate);
        return candidate;
      } catch {
        // A different PATH entry may provide the owner's CLI.
      }
    }
    throw new Error("Codex runtime is unavailable. Install Codex for this user and put it on PATH, or set CODEX_EXECUTABLE.");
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
