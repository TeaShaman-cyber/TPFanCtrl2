# E490 fixed RPM experimental UI

Scope: standalone single-fan TPFanControl, ThinkPad type 20N8, BIOS
R0YET55W, EC firmware 1.23. Disabled by default; not for service/client
or slim dialog. Use only on the investigated machine. The normal Manual
dropdown accepts 2800/3000/3300/3700/4200/4700 RPM in addition to legacy
levels. Selecting one delegates exclusive EC ownership to the existing
strict RPM research executor, with no normal duration limit. Selecting
BIOS, Smart or another speed stops the executor, confirms recovery, and
resumes native polling. Selecting a different fixed speed starts a new
session after recovery. Do not run another direct EC tool simultaneously.

Deployment for issue local-lab#348: copy this exact rpm_pilot.py alongside
TPFanControl.exe in C:/Theseus/E490/TPFan, using existing Python 3.12 venv
C:/Theseus/E490/venv. Enable E490Rpm=1 in INI only after the signed module
hashes and platform have been verified. The executor uses the existing
LpcACPIEC.bin and IntelMSR.bin, qualified EC reads, temperature limit
85 C, tachometer guard and independent stale-heartbeat watchdog. A
pending restoration marker blocks normal EC polling; do not delete it
to bypass an unresolved recovery. Do not deploy over an active lab
session. Process exit triggers restoration. OS/driver lockup recovery
cannot be guaranteed.

During delegation ordinary EC polls/warehouse rows are paused, and the
main window shows the executor's qualified RPM and maximum CPU/EC
temperature. The separate JSONL research log continues in the firmware
directory. Long-duration operation and OS ACPI competition remain
research questions. A timeout is not silently interpreted as fresh data.
