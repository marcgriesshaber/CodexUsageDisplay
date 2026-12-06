// Compatibility sink for existing statusLine commands. Unbound session samples can never
// identify the active account. Drain without parsing, storing, logging, or publishing them.
process.stdin.resume();
