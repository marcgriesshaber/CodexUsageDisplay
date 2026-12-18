"""Synthetic SDL integration checks for the production automation runtime.
Run with a simulator supporting the automation interaction fixture.
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

sim = str(Path(sys.argv[1]).resolve())
with tempfile.TemporaryDirectory(prefix="automation-ui-") as temp:
    temp = Path(temp)
    script = temp / "events.txt"
    minute = (int(time.time()) // 60) % 1440
    end = (minute + 120) % 1440
    events = """100 remote pages-rb
200 remote carousel-3
500 automation start
3900 automation next
7400 automation loop
7500 down 240,190
7600 up 240,190
8000 automation manual
10300 automation restart
11200 automation resumed
11300 page 2
15000 automation settings
15100 page 0
17800 automation closed
18800 automation after-close
18900 remote pages-r
23000 automation single
23100 remote carousel-0
23200 remote schedule-1-0-1439-5-721
23400 automation capped
23500 remote schedule-01-0-1439-10-721
23600 automation rejected
23700 remote schedule-0-0-1439-5-721
23800 automation restored
23900 end done
"""
    if "--idle" in sys.argv:
        events = """100 remote carousel-3
61000 automation idle
61100 remote schedule-1-0-1439-5-721
61300 automation idle-capped
61400 remote schedule-0-0-1439-5-721
61600 automation idle-restored
61700 end done
"""
    if "--ota" in sys.argv:
        events = """100 remote pages-rb
200 remote carousel-3
1000 ota writing
1100 page 0
5000 automation ota-paused
5100 ota failed
5400 page 0
8000 automation ota-restart
9400 automation ota-resumed
9500 end done
"""
    if "--offline" in sys.argv:
        events = """100 connection down
200 remote offline-1-10
300 automation before
30000 connection down
59900 automation waiting
60300 automation offline
60400 connection up
60600 automation reconnected
60700 remote night-1
60900 connection down
61000 remote offline-0-5
61200 automation disabled
61300 end done
"""
    events = events.replace("0-1439", f"{minute}-{end}")
    script.write_text(events)
    result = subprocess.run([sim, "--scenario", "healthy", "--interaction-script", str(script)],
                            env={**os.environ, "SDL_VIDEODRIVER": "dummy"},
                            text=True, capture_output=True, timeout=75)
    assert result.returncode == 0, result.stderr
    states = {}
    for line in result.stdout.splitlines():
        if line.startswith("Automation: "):
            _, label, page, brightness, state = line.split()
            states[label] = (page, int(brightness), state)
    if "--offline" in sys.argv:
        assert states["before"][1] > 10, states
        assert states["waiting"][1] > 10, states
        assert states["offline"][1] == 10, states
        # Idle dimming remains in effect when just the offline ceiling is removed.
        assert states["reconnected"][1] == 30, states
        assert states["disabled"][1] > 5, states
        assert states["offline"][2].endswith("-1-10"), states
        assert states["disabled"][2].endswith("-0-5"), states
        print("automation SDL: continuous offline deadline, reconnect retains idle cap, disable")
        sys.exit(0)
    if "--idle" in sys.argv:
        assert states["idle"][1] == 30, states
        assert states["idle-capped"][1] == 5, states
        assert states["idle-restored"][1] == 30, states
        print("automation SDL: carousel leaves idle deadline intact; schedule retains idle ceiling")
        sys.exit(0)
    if "--ota" in sys.argv:
        assert states["ota-paused"][0] == "r", states
        assert states["ota-restart"][0] == "r", states
        assert states["ota-resumed"][0] == "b", states
        print("automation SDL: OTA pauses carousel with settings hidden, then restarts full interval")
        sys.exit(0)
    for label, page in {"start":"r", "next":"b", "loop":"r", "manual":"b",
                        "restart":"b", "resumed":"r", "settings":"r", "closed":"r",
                        "after-close":"b", "single":"r"}.items():
        assert states[label][0] == page, (label, states, result.stdout)
    assert states["capped"][1] == 5, states
    assert states["rejected"] == states["capped"], states
    assert states["restored"][1] > 5, states
    assert f"Remote fixture: schedule-01-{minute}-{end}-10-721 0" in result.stdout
    print("automation SDL: order/loop, manual restart, settings pause, single page, cap and validation passed")
