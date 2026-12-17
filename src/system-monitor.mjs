import os from 'node:os';
import { statfs } from 'node:fs/promises';

// Host aggregate only: never send paths, process names or hardware identifiers.
export function createSystemMonitor({ host = os, disk = statfs, now = Date.now } = {}) {
  let previous, cpu, drive, pending, lastDisk = -Infinity, lastCpu = -Infinity;
  const used = (free,total) => total > 0 && free >= 0 && free <= total ? Math.round(100*(1-free/total)) : undefined;
  const pct = n => n == null ? '--' : `${n}%`;
  return { snapshot() {
    const time = now();
    if (time-lastCpu >= 1000) {
      let idle = 0, total = 0;
      const cores = host.cpus();
      for (const {times} of cores) {
        idle += times.idle;
        for (const n of Object.values(times)) total += n;
      }
      cpu = previous?.count === cores.length && time-lastCpu < 120000 ? used(idle-previous.idle,total-previous.total) : undefined;
      previous = {idle,total,count:cores.length};
      lastCpu = time;
    }
    if (!pending && time-lastDisk >= 30000) {
      lastDisk = time;
      pending = Promise.resolve().then(() => disk(host.homedir())).then(fs => {
        drive = used(fs.bfree,fs.blocks);
      }).catch(() => { drive = undefined; }).finally(() => { pending = null; });
    }
    const ram = used(host.freemem(),host.totalmem());
    const samples = [cpu,ram,time-lastDisk > 90000 ? undefined : drive];
    return { value:pct(cpu),label:'CPU usage',detail:`RAM ${pct(ram)}   Disk ${pct(samples[2])}`,note:'Companion computer',
      chart:samples.every(Number.isFinite) ? samples.map(n=>Math.round(n*9/100)).join('') : '' };
  }};
}
