"""Exercise production LVGL timers, touch and BSP brightness requests without hardware."""
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timezone
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def run(case):
    script, expected = case
    with tempfile.TemporaryDirectory() as folder:
        fixture = Path(folder) / 'events.txt'
        fixture.write_text(script.strip() + '\n')
        output = subprocess.check_output([sys.argv[1], '--scenario', 'parallel', '--interaction-script', fixture],
                                         text=True, timeout=85, env=dict(os.environ, SDL_VIDEODRIVER='dummy'))
    states = {}
    for line in output.splitlines():
        if line.startswith('Remote fixture:'):
            assert line.endswith(' 1'), output
        if line.startswith('Automation:'):
            _, label, page, brightness, config = line.split()
            states[label] = (page, int(brightness), config)
    for label, (page, brightness, suffix) in expected.items():
        actual, level, config = states[label]
        assert actual == page and (brightness is None or level == brightness) and config.endswith(suffix), output
    return states


# Use a wide interval centered on current UTC; includes midnight when appropriate.
now = datetime.now(timezone.utc)
minute = now.hour * 60 + now.minute
window = f'{(minute - 60) % 1440}-{(minute + 60) % 1440}-8-721'
cases = [
    (f'''
100 remote brightness-75
200 remote schedule-1-{window}
1400 automation capped
1500 remote night-1
1700 remote schedule-0-{window}
2900 automation manual
3000 remote night-0
4200 automation restored
4300 end -
''', {'capped': ('r', 8, f'1-{window}-0-1-1-0-10'), 'manual': ('r', 20, '-0-1-0-0-10'),
      'restored': ('r', 75, '-0-1-0-0-10')}),
    ('''
100 remote pages-rb
200 remote carousel-3
2300 automation before
4500 automation next
8400 automation loop
8500 remote carousel-0
12600 automation stopped
12700 end -
''', {'before': ('r', None, '-3-1-0-0-10'), 'next': ('b', None, '-3-1-0-0-10'),
      'loop': ('r', None, '-3-1-0-0-10'), 'stopped': ('r', None, '-0-1-0-0-10')}),
    ('''
100 remote pages-rb
200 remote carousel-3
2000 down 350,180
2100 move 240,180
2200 move 110,180
2300 up 110,180
4400 automation manual
4600 page 2
8800 automation settings
9000 page 0
9200 remote pages-r
13400 automation single
13500 end -
''', {'manual': ('b', None, '-3-1-0-0-10'), 'settings': ('b', None, '-3-1-0-0-10'),  # Settings overlays the last widget.
      'single': ('r', None, '-3-1-0-0-10')}),
    # Drive real elapsed time without NTP, a browser or another command at the deadline.
    (f'''
100 connection up
200 remote dim-0
300 remote brightness-75
400 remote offline-1-7
500 connection down
2500 connection up
4000 connection down
30000 connection down
62000 automation restarted
64500 page 2
64800 automation editing
64900 page 0
65200 automation disconnected
65400 remote schedule-1-{window}
65800 automation lowest
66000 connection up
66500 automation scheduled
66800 remote schedule-0-{window}
67300 automation online
67500 end -
''', {'restarted': ('r', 75, '-0-1-0-1-7'), 'editing': ('r', 75, '-0-1-0-1-7'),
      'disconnected': ('r', 7, '-0-1-0-1-7'),
      'lowest': ('r', 7, '-0-1-1-1-7'), 'scheduled': ('r', 8, '-0-1-1-1-7'),
      'online': ('r', 75, '-0-1-0-1-7')})]
with ThreadPoolExecutor(max_workers=len(cases)) as pool:
    for result in pool.map(run, cases):
        print('PASS:', result)
