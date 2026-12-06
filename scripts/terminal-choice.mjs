import { createInterface, emitKeypressEvents } from "node:readline";

export function ask(question) {
  // Numeric and text prompts use canonical lines, not platform-specific raw Enter events.
  const input = createInterface({ input: process.stdin, output: process.stderr, terminal: false });
  let timer;
  return new Promise((resolve, reject) => {
    timer = setTimeout(() => reject(new Error("Timed out waiting for terminal input.")), 15 * 60_000);
    input.once("close", () => reject(new Error("Terminal input closed before an answer was received.")));
    input.once("SIGINT", () => reject(new Error("Terminal input interrupted.")));
    input.question(question, resolve);
  }).finally(() => { clearTimeout(timer); input.close(); });
}

// Keep display text on a single row, including when a USB description contains control characters.
function display(label, columns = Infinity) {
  let text = "", width = 0;
  for (const char of label.replace(/[\p{Cc}\p{Cf}\p{Zl}\p{Zp}]/gu, " ")) {
    width += char.codePointAt(0) > 0xff ? 2 : 1;
    if (width > columns) return `${text}…`;
    text += char;
  }
  return text;
}

export async function choose(question, options) {
  const input = process.stdin, output = process.stderr;
  if (!input.isTTY || !output.isTTY) throw new Error("Auswahl benötigt ein interaktives Terminal.");
  if (process.platform !== "win32") {
    output.write(`${display(question)}\n${options.map(([, label], i) => `  ${i + 1}. ${display(label)}`).join("\n")}\n`);
    const answer = (await ask("Nummer eingeben (Enter = 1): ")).trim();
    return options.find((_, i) => (answer || "1") === String(i + 1))?.[0] ?? null;
  }

  const wasRaw = input.isRaw;
  let selected = 0, rows = 0, timer;
  let cleanup = () => {};
  function render() {
    const count = Math.min(options.length, Math.max(1, Math.min(7, (output.rows ?? 24) - 3)));
    const first = Math.max(0, Math.min(selected, options.length - count));
    const width = Math.max(0, (output.columns ?? 80) - 5);
    const labels = options.slice(first, first + count).map(([, label], i) =>
      `${first + i === selected ? "> " : "  "}${display(label, width)}`);
    output.write(`${rows ? `\x1b[${rows}A\r\x1b[J` : ""}${labels.join("\r\n")}\r\n`);
    rows = labels.length;
  }
  return new Promise((resolve, reject) => {
    const closed = () => reject(new Error("Terminal input closed before an answer was received."));
    const finish = (answer) => { cleanup(); resolve(answer); };
    const keypress = (_, key) => {
      if (!key) return;
      if (key.name === "escape" || (key.ctrl && key.name === "c")) return finish(null);
      if (key.name === "return" || key.name === "enter") return finish(options[selected][0]);
      const next = Math.max(0, Math.min(options.length - 1, selected + (key.name === "up" ? -1 : key.name === "down" ? 1 : 0)));
      if (next !== selected) { selected = next; render(); }
    };
    cleanup = () => {
      cleanup = () => {};
      clearTimeout(timer);
      input.off("keypress", keypress);
      input.off("end", closed);
      input.off("error", reject);
      input.pause();
      if (input.isRaw !== wasRaw) input.setRawMode(wasRaw);
    };
    emitKeypressEvents(input);
    input.setRawMode(true);
    input.on("keypress", keypress);
    input.once("end", closed);
    input.once("error", reject);
    input.resume();
    timer = setTimeout(() => reject(new Error("Timed out waiting for terminal input.")), 15 * 60_000);
    output.write(`${display(question)}\r\nPfeiltasten: Auswahl | Enter: OK | Esc: Abbrechen\r\n`);
    render();
  }).finally(() => cleanup());
}
