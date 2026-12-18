# Recovering an installed companion

Run the public installer in a terminal and choose **Install the companion service
only** (or pass `--service-only`). Recovery never needs USB, account login, or a
new pairing. Keep the installation directory and all pairing/settings files.

When a standalone `node src/daemon.mjs --bind=0.0.0.0` occupies TCP 8787 while
the registered Windows service is stopped, the installer can offer an inline
recovery menu. **Cancel is selected by default.** Choosing recovery briefly
interrupts display updates, stops only the verified standalone Node process, and
starts the installed version using its existing service definition. It does not
update the release, edit settings, reinstall the service, or adopt that process.

The Windows check requires the signed-in owner's SID, the exact native service
registry definition and stopped SCM state, the registered Node executable,
process SID ownership, an exact standalone command, the actual TCP listening PID,
and matching saved pairing identity through the existing loopback checks. The
process handle stays open throughout consent. Before termination the helper
checks the listener, creation time, executable, command, ownership, and service
state again. It terminates through that pinned handle rather than looking up a
PID again. A new listener is never terminated. After restart the installer checks
loopback release health, pairing identity and the worker's relationship to the
registered service, including its supervisor. Failures are reported without claiming success.

| Situation | Safe outcome |
| --- | --- |
| Port free; recorded installation | Existing Cancel/Start menu. Start preserves installed release and settings. |
| Verified native managed worker | Existing release and update workflow; no recovery termination. |
| Matching standalone; stopped verified native service | Explicit Cancel/recover menu, with identity checked again after consent. |
| Standalone from a previous release | Recovery starts the recorded installed version; it does not adopt the older daemon. |
| Unmanaged-only companion with matching saved identity | Existing read-only reuse; update using its original installation method. |
| Foreign listener, wrong owner, extra Node options, changed PID/command, missing or different service definition | Refuse automatic recovery and provide manual guidance. |
| Legacy service/task, inaccessible metadata, or no verifiable saved pairing identity | Manual stop required; never infer identity from a health response alone. |
| Interrupted signed update | Existing signed update recovery path; standalone recovery is not offered. |
| Linux/macOS with a conflicting listener | Guided manual stop. A healthy managed installation keeps its normal update path. |

For guided repair, stop the standalone daemon with **Ctrl+C in its original
terminal**, or stop it through its original service manager. If you cannot
identify it, inspect it locally or ask your administrator; do not kill processes
by name or terminate an arbitrary PID from a port listing. Rerun `--service-only`
after the port is free and choose **Start the installed service**. A missing
service definition may require the existing explicit-version installation flow;
retain pairing and settings and follow the installer's error guidance. An older
listener without identity support must be stopped manually even if its UI looks
familiar. No blind adoption is offered.

There is no atomic operating-system transaction spanning a TCP listener and SCM.
If another listener wins the port during recovery, validation fails and the
installer leaves that listener alone. If recovery stopped the verified daemon
but the service cannot start or pass verification, the display remains offline;
inspect the registered service and rerun after resolving the reported problem.
No automatic rollback launches an unmanaged process.

## Enable recovery on an existing Windows installation

After updating the companion to 1.3.6 or newer, run the launcher, select **Install the companion service only**, then **Enable automatic crash recovery and restart service**. Approve Windows' administrator prompt. This one-time step configures Windows itself to restart a crashed service after 5, 30 and then 60 seconds. Normal stops are intentional and stay stopped. New installations include the policy. Background updates never request elevation.

Validation uses synthetic fixtures only: `python test/companion-repair-test.py`.
The Python bootstrap uses only the standard library and built-in Windows
PowerShell/CIM facilities. The synthetic tests do not establish native Windows
integration, administrator policy behavior, or real-device/account success.

## Implementation validation (synthetic environment)

- Repair fixtures: 18 passed; installer regression subset: 20 passed; signed
  update security subset (signing epochs, owner lock/key, supply-chain failures):
  3 passed. Python syntax and diff whitespace checks passed.
- Full installer/launcher runs could not pass here: loopback socket creation is
  denied; a package test encountered a file missing from HEAD; bootstrap pins
  intentionally await the coordinator. An existing disposable-clone regression
  failed with a cross-device-link error and was excluded from subsequent runs.
- Native Windows PowerShell, SCM permissions, actual SID/process metadata and
  handle behavior remain untested. No host service operations or real accounts
  were used. Native Windows validation is required before shipping recovery.
