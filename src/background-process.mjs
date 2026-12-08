// libuv maps windowsHide to CREATE_NO_WINDOW for piped children. Restricted
// owner tokens can fail in the console loader before the application starts.
// A detached process allocates no console and still inherits the SCM job; keep
// its handles and IPC referenced so the companion owns its lifetime.
export function backgroundProcessOptions() {
  return process.platform === 'win32' && process.env.METER_NATIVE_WINDOWS_SERVICE === '1'
    ? { detached: true, windowsHide: false }
    : { windowsHide: true };
}
