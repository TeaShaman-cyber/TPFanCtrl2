# Offline tests for the three EC changes

Run with Python 3 and g++ (C++17), without EC hardware:
- python tests/check_fan_commands.py
- python tests/check_transport.py
- python tests/check_tach_status.py

The first commit checks selector and command-confirmation behavior using a fake EC.
The second adds checked PawnIO operations and optional OBF wait (StrictEcReadObf=0
by default). The TVicPort API cannot report per-operation errors.
The third appends an optional IPC diagnostic suffix. Existing offsets are unchanged.
A new reader must map the extended size successfully and check tachVersion == 1.
Each atomic LONG contains the raw tach word in bits 0..15 and status in bits
16..23: 0 unknown, 1 stale, 2 outside the existing 0x1fff display limit,
3 new successful sample without OBF validation, 4 new successful sample with
OBF wait enabled. Fresh means the last successful polling result, not physical
truth or a guaranteed simultaneous snapshot of both fans. Failed polls mark
the diagnostic words stale without changing the prior raw value or legacy
stateSeq; readers must inspect the diagnostic words even if stateSeq is unchanged.
A single-fan system retains the existing duplicated fan2 value. The status is
diagnostic only; it does not override thermal protection or change the UI.
No real laptop operation is performed by these tests.

The fourth commit handles WAIT_ABANDONED as acquired, logs recovery for EC
callers and balances ownership. Run python tests/check_mutex.py for seven
deterministic ownership scenarios including worker exit, dialog-to-worker
handoff, timeout, failed wait and recursive close. This is a fake WinAPI test,
not an actual Windows threading or hardware test. Controller readiness
is still checked by the existing EC transaction path.

The separate close-deadlock fix queues UI traces and drains them on the
dialog thread. Run python tests/check_trace_thread.py for seven offline
checks (fake UI ownership, bounded queue, delivery, no duplicate drain).
File and IPC diagnostics are retained. Windows wait-chain and hardware
shutdown verification are separate from these tests.

Qualified single-fan RPM display (non-TWR, EC telemetry enabled): the engine
publishes a versioned, aligned 64-bit RPM/quality/acquisition-time snapshot in
an optional IPC suffix. Legacy offsets, raw diagnostic words, CSV, pipes and
control inputs are unchanged. The client never reads EC hardware for this UI.
D = dual confirmed, S = single confirmed, U = two consistent fresh raw words
with no observed OBF (unverified, display only; U ~Ns when aged over 2 seconds,
expires after 5 seconds or failed poll),
~Ns = last qualified value aged N
whole seconds (not current), -- RPM = unavailable. Failed acquisition marks
the previous value stale immediately; 2 seconds from oldest acquisition is
the freshness limit and 5 seconds the display expiry, independent of Cycle.
A new poll in flight does not refresh the previous timestamp. Existing 500ms
UI timer reevaluates age even without another successful poll. Suspend/resume
and Modern S0 exit invalidate the snapshot; the engine publishes enabled/disabled once after configuration. An explicit
disabled state retains legacy RPM; enabled without a fresh or retained qualified value or a consistent fresh raw pair
shows unavailable. Older clients treat the new U quality encoding as unavailable.
For older mappings or startup before the engine declares its mode, the local
configuration selects legacy or qualified display. Other modes
retain their legacy display. No extra EC I/O or polling timer changes.
Offline: pytest tests/test_tach_display.py; tests model the dialog and IPC
publisher, not a real Windows UI or cross-process scheduling.

Dialog dispatch coverage: `pytest tests/test_dialog_dispatch.py` compiles
the exact production HandleData, OnNewData, ObserveEcTachQuality and display
helper bodies against deterministic WinAPI, IPC, policy and EC boundary
doubles. No device access. The scenarios check displayed/legacy RPM,
failed poll accounting, BIOS handback requests, resume barriers, Smart/Manual
routing, client publication boundaries, command acknowledgements, sensor
quarantine and manual exit. This is orchestration evidence, not real WinAPI
scheduling, transport or thermal-policy correctness. See the advisory CRAP
report for individual harness branch coverage; UNKNOWN stays UNKNOWN.

### R17 floor GUI candidate (local-lab #289)

The field PWM floor is present in all four native dialog resources. It is
refreshed by the existing 500ms UI timer; the client never opens the EC.
An optional IPC suffix contains one atomic floor/ceiling/tick word, preserving
prior offsets and mapping compatibility. Display: 25/500, 500/500 MAX,
old after 60s, -- after 120s or missing evidence; EC FAULT for uncertain
transport. Only matching bounds (4 bytes per read, not the full 10-byte row) from a completed dual observation with
restored state qualify. No inferred floor from RPM.

The candidate worker reuses the reviewed strict row56 transport after the
normal poll and temperature measurement, max one attempted observation per
60s, stable acknowledged level1, supported platform, durable crash marker.
No additional process, timer or cloud traffic. Fault-injection tests verify
both port operations are quarantined after a transport uncertainty; this
does not establish safe BIOS handback or automatic recovery across restart.
The hardware producer remains deliberately disabled (no config opt-in) in
this draft until that safety boundary is qualified. Do not deploy as a
working live monitor. No actual laptop I/O in the tests.

The monitor trace is separately tagged EcPair r17-floor v1; it is not a full
row and must not be interpreted as one by the warehouse. The bounds-only
path retains the before/after state and selector checks. It omits the six
bytes of target, feedback and output on each of the two reads.

Deferred close coverage: the same exact-source dispatcher harness checks a
running worker (zero-time wait; no EC access or ownership loss), missing
completion, delayed successful handback, failed handback with no worker,
failed dismissal post, late queued GETDATA, client/passive close and service
stop dispatch. Pending close suppresses normal poll dispatch and preserves
retry timers until a dismissal is queued. These are fake WinAPI checks, not
proof of cancellation of blocked driver I/O, timely BIOS handback, actual
SCM shutdown, or safe destructor behavior on every exit path.

### Upstream v2.8.1 integration (local-lab #350)

Sync target: upstream tag v2.8.1 (8db499b). Verify ancestry on the real
remote PR head with `git merge-base --is-ancestor 8db499b <head>` after
fetching the upstream tag. A patch-only review checkout need not preserve
the actual remote commit graph.
The four SetFan failures fixed by upstream aab5336 are covered by the existing
command harness. Preserve the fork's checked selector readback, per-fan state,
FanCommandPending and immediate exit after a failed I/O operation. Retry only a
completed round with mismatching readback; upstream instead retries failed
operations up to five times. Neither implementation proves physical ownership.

Deliberate conflict resolution for upstream 209e1e5: retain the fork's opt-in
three-valued readiness observations and paired raw evidence, not upstream's
unconditional sample rejection/retry policy. The latter would change qualified
polling, including E490's observed missing OBF and unverified display path.
The existing revision probe, sensor classification, transport error handling and
selector-before-status ordering stay intact. The exact upstream stale-sample
policy remains a separate hardware qualification experiment, not enabled by
this merge. The version metadata tracks the upstream baseline; this is still
the Theseus fork, not an official upstream binary. No deployment is implied.
