<!--
Copyright (c) 2026
Author(s): The Jamulus Development Team
Licensed under AGPL 3.0 or any later version. See COPYING for details.
-->

# Raw-audio packet-loss timing test plan

This directory is reserved for tooling and evidence to assess worst-case timing
for raw-audio packet-loss interpolation on `packet-loss-interpolation`. It
contains build, smoke, loss and channel-level timing tooling plus the shared
Step 5 probe implementation. The original Steps 1–5 were completed; their
fade-in rework is complete. Step 5a is complete; Step 5b revision-history
automation is not complete. The
remaining plan has been reviewed against the fade; remaining conversion
coverage and its acceptance implications are recorded below.
Step 6 is broken down [below](#step-6-matrix-runner-and-evidence-format).
Implement and verify **one numbered step per turn**,
unless a step explicitly says it can be run in parallel. An agent should not
start the next step after completing its assigned step. Steps 5a/5b finish
all tooling before Step 6; Steps 6 onwards run the tools and capture evidence,
not implement new tooling.

## Recovery fade-in revision (2026-12-31)

The production revision `e23e0602a89b9a7917ce6f72cadfb37d151451dc` changes
behaviour after the earlier evidence was collected. At review time the
branch tip was `c12295cafad7973232f1e4761ec5b0ca9668f9e5` (2027-01-01);
it adds only test/tooling and plan changes after that revision (including
`6f446afa0f0ea07fa122916a09f054bbee2946d2`,
`250695c3e1d6d7ae68bc035267e715fe02d231ce` and
`47cf68f730638758dc51646b7f124d9b6e55f78a`). No production source differs
between `e23e0602` and `c12295ca`.
The earlier branch pin
`21f223aca84b787b179753817a9c7a8ffd6810d3` remains the pre-fade control;
do not relabel its results as the current branch. The new code returns a flag
from `CChannel::ProcessRawAudio()` when a received frame follows a concealed
frame whose next frame was unavailable. The client fades that received frame
in at once; the server applies the fade after emitting the unmodified received
frame to the jam recorder, and before mixing. The intended fade is 16 raw
samples (or the whole raw frame when shorter), with gains `1/16` through
`16/16`; it adds no delay and is not applied when look-ahead supplied the
next frame. The flag is
cleared after the first received frame and reset on disable or transport
changes. These facts are implemented in [channel.cpp](../../src/channel.cpp),
[client.cpp](../../src/client.cpp) and [server.cpp](../../src/server.cpp).
The server's 128-raw/64-timer case has not yet verified unavailable
look-ahead fade PCM; see [below](#server-fade-at-128-raw64-timer).

Earlier Step 1–5 builds, smoke, loss and timing evidence are historical only.
Before running Step 6 or later against the current branch, complete the
[fade-in rework checklist](#fade-in-rework-for-steps-15) for all five steps:
fresh clean and instrumented builds, connected smoke, loss verification,
channel timing and calibration. These are now complete; Step 5a has finished
the runner and Step 5b still needs to finish history automation. The original Step 6 runner-verification pin
is separately allowed below. The current production fade is unconditional;
there is no production build flag to select it. The older branch remains the
control for behaviour without a fade, not a no-fade build of the current
production revision. The December harness gated fade-specific tests on
`RAW_FADE_IN_SAMPLES` to overlay it on that older revision. The Step 4
rework uses an explicit separate legacy adapter instead; current-revision
tests exercise the fade without a feature or test-build flag and without
conditional compilation for the fade itself.
Step 6's required clean run can stay on
the pinned `main` for runner verification, but it is not evidence for the
fade. The matrix must explicitly select the current branch for current-branch
acceptance; include pre-fade branch controls for changed results rather than
mixing pins in one comparison. The recorder's unmodified input and the
server's faded mix are distinct observations and must not be substituted for
each other. The earlier reported 300 jumps were not independently reproduced
here; the separate recovery-jump investigation still needs adjacent PCM and
a periodic loss schedule. The following additional cases apply to the current
branch: a single loss with next-frame unavailable and recovery, bursts and
sustained loss followed by recovery, alternating losses, and a next-frame
buffered control. Verify mono/stereo at 64/128, 64-sample raw in a 128-sample
server timer (including a recovery in the second block), and a 128-sample
raw client in a 64-sample server timer. The channel fixture now uses a
separate explicit legacy adapter to compare pre-fade and post-fade PCM/timing.
The probe overlay supports both old and new raw receive shapes. The client's
`receive-raw` span includes its fade; the server's `receive-raw` span ends
after queuing the fade, while its whole callback includes the actual fade
after recorder export. Record that boundary difference, and do not treat
server `receive-raw` as a measurement of the fade itself.

The December current branch QtTest passed 69 entries; the same harness overlaid on
the pre-fade branch passed 65 and on pinned `main`
`bd8d053231096383f45b8700c796b5cc534de0b3` with
`CONFIG+=rawaudio_baseline` passed 57. These are Qt 6.11.2 release runs on
Linux; each retained 52 timing JSONL files (not all callbacks or executable
timing). The commands and logs are under
`build/packet-loss-timing/runs/fade-20261231/{qt6,pre-fade,main}/`.
The January Step 4 rework supersedes that harness: the default current build
now tests fade unconditionally and the historical branch uses a separate
explicit legacy adapter; see [Step 4 rework evidence](#step-4-fade-in-rework-evidence).
The December Python tooling suite passed 36 tests; pylint and C++ formatting passed.
The instrumented builds for pinned `main` and the current branch passed
under `fade-instrumented-20261231`; both client and server startup checks
also passed. The initial attempts retained a tracked overlay mismatch and a
porcelain-status marker failure before retrying. These checks do not establish
a fresh clean build, connected smoke/loss, or connected Step 5 calibration for
the fade revision. The successful `step5-calibration-manual-20261227` used
the pre-fade branch; it is not current-branch calibration. The January
matched `58f5ab29` instrumented build and connected Step 5 rework are
recorded [below](#step-5-fade-in-rework-evidence).
The build helper now explicitly updates tracked overlay files from the
tooling checkout and preserves Git's leading status marker; unrelated
tracked changes are still rejected.

```sh
repo=$PWD
run=$repo/build/packet-loss-timing/runs/fade-20261231
main=$repo/build/packet-loss-timing/sources/step1-20261221/main
branch=$repo/build/packet-loss-timing/sources/step1-20261221/branch
mkdir -p "$main/test" "$branch/test" "$run/qt6" "$run/pre-fade" "$run/main"
cp test/rawaudio.pro test/tst_rawaudio.cpp test/rawaudio_receive.h "$main/test/"
cp test/rawaudio.pro test/tst_rawaudio.cpp test/rawaudio_receive.h "$branch/test/"
(cd "$run/qt6" && qmake "$repo/test/rawaudio.pro" CONFIG+=release && make -j2 && ./rawaudio-test)
(cd "$run/pre-fade" && qmake "$branch/test/rawaudio.pro" CONFIG+=release && make -j2 && ./rawaudio-test)
(cd "$run/main" && qmake "$main/test/rawaudio.pro" CONFIG+=release CONFIG+=rawaudio_baseline && make -j2 && ./rawaudio-test)
python3 test/packet-loss-timing/build.py build --build-id fade-instrumented-20261231 --jobs 2 --mode instrumented --main bd8d053231096383f45b8700c796b5cc534de0b3 --branch e23e0602a89b9a7917ce6f72cadfb37d151451dc
python3 test/packet-loss-timing/build.py check --build-id fade-instrumented-20261231 --dummy-pipewire
python3 -m unittest discover -s test/packet-loss-timing -p 'test_*.py'
pylint test/packet-loss-timing/build.py test/packet-loss-timing/production.py test/packet-loss-timing/test_build.py
clang-format --dry-run --Werror test/rawaudio_receive.h test/tst_rawaudio.cpp
git diff --check
```

### Server fade at 128 raw/64 timer

Source review found no fade-length mismatch at `e23e0602` (still present at
`c12295ca`). In [server.cpp](../../src/server.cpp#L763) the fade is called
with `SYSTEM_FRAME_SIZE_SAMPLES` (64), not the raw client's 128 samples. In
[server.cpp](../../src/server.cpp#L1042), the 128-sample raw frame is split
into two 64-sample output blocks; the fade position is set in the first
output block and reset at each decode, so the second block is not faded.
[channel.cpp](../../src/channel.cpp#L707) caps that supplied length at 16:
64 therefore still gives `1/16` through `16/16` (sample 15 is full gain).
The 64-raw/128-timer path calls the same helper with 64 samples and the
position of either raw block; 64/64 and 128/128 also have a 16-sample fade
in source. The 128-raw/64-timer Step 5 run checked raw receive/callback
cadence and ordinary buffered recovery only; it did not force an unavailable
next frame and has not verified that conversion's fade PCM. It remains a
requirement for later current-branch verification, not a reason to discard
completed Steps 1–5 or implement a production change in Step 6. Step 7 must
retain adjacent PCM and label it unavailable unless it is actually captured.

### Fade-in rework for Steps 1–5

This is a second itemisation, not a replacement for the original step
acceptance criteria. Preserve the original pins and runs; use a fresh ID for
each rework build or run, record the actual application revision and tooling
checkout separately, and retain failures. Use
`e23e0602a89b9a7917ce6f72cadfb37d151451dc` as the current production pin
and `21f223aca84b787b179753817a9c7a8ffd6810d3` as the historical pre-fade
control unless a newer production revision is explicitly selected and
recorded. The original clean and instrumented comparison pins `main` to
`bd8d053231096383f45b8700c796b5cc534de0b3`. For Step 1 rework, select
`58f5ab290dc5bc3458dff754789bf7ad810575e9`: it is local `main`, the branch
merge base, and the remote `main` of both `origin` and `upstream` (verified
with `git ls-remote`). That same main build is the merge-base control; no
separate base build is needed. Keep the earlier `bd8d0532` evidence labelled
as its own pin. The rework
column in the implementation table tracks this checklist, not the December
original completion marks.

1. **Step 1 – clean builds and startup.** Build fresh clean `main` and
   fade-enabled `branch` binaries under a new ID; do not reuse
   `step1-20261221` as current-branch evidence. Run both client and server
   startup checks, retain manifest, build logs and versions, and record the
   pinned main/branch revisions and tooling checkout. Use the same release
   configuration as the original clean baseline. The instrumented build
   already retained under `fade-instrumented-20261231` is separate; it does
   not satisfy this clean-build requirement.
2. **Step 2 – connected no-loss smoke.** Run the real client/server smoke
   against the fresh clean build for `main`/`main` and `branch`/`branch`.
   Verify final raw negotiation and a non-silent signal in both UDP
   directions and JACK, and retain teardown. The ordinary no-loss path must
   remain unchanged. The earlier 64/stereo smoke is a prerequisite; keep
   128/mono coverage and mismatched server timers separately labelled if
   exercised here, or leave them for the later explicit cases.
3. **Step 3 – deterministic loss and receiver verification.** Rerun the
   injector on the fresh clean branch and pinned main: single loss 42 in
   each direction and the combined wrap/burst schedule, forwarding controls
   and retaining receiver evidence, logs and teardown. Verify the single
   loss reaches the receiver as loss, then verify recovery, not just a
   dropped datagram: `main` fills the missing frame with silence, the
   pre-fade branch interpolates it, and both copy the recovered frame
   un-faded. The current branch must show a fade on recovery only when the
   last missing frame had no next-frame look-ahead. Keep
   client-to-server echo gain and server-to-client client output distinct;
   inspect the echo before reverse loss when both directions are selected.
   Retain adjacent recovery PCM where needed rather than inferring it from
   a peak or a receiver match on the missing frame alone. The existing
   fixed injector is sufficient for this rework; periodic loss remains the
   separate jump investigation, not a prerequisite to Step 6.
4. **Step 4 – channel timing and PCM.** Retain and, where needed, rerun
   the current branch, historical pre-fade branch and pinned baseline with
   separate output directories and the applicable adapter. Use the current
   branch's default test build without a fade-in feature/test flag or
   conditional compilation for the fade itself. If legacy compatibility
   guards are needed, isolate them from the current-revision tests (for
   example, in a separate explicitly labelled legacy adapter); do not use
   the guarded overlay as a substitute for this requirement. Keep
   ordinary packets, missing-frame interpolation, single recovery with
   next-frame unavailable, next-frame-buffered recovery, alternating loss,
   bursts and sustained loss followed by recovery, reset/transport changes,
   and mono/stereo at 64/128. Ensure fixture schedules distinguish a last
   missing frame with look-ahead from one ending in silence; do not call a
   buffered recovery a fade case.    The 69/65/57 December runs are retained
   partial evidence; [January reruns and explicit cases](#step-4-fade-in-rework-evidence)
   complete this item. The channel harness is not evidence for whole-endpoint
   or server timer conversion/recorder ordering.
5. **Step 5 – instrumented builds and connected calibration.** Retain or
   rebuild `fade-instrumented-20261231` only with a fresh ID if tooling or
   application changes; its December build/startup passed, but it is only
   partial evidence. Rerun connected clean-versus-instrumented comparison
   for the current branch and pinned main: disabled, probe-only and record
   modes, standalone probe overhead, matched short loss in both directions
   and bounded contention, preserving cadence, complete callback counts,
   teardown and failures. Use the fresh clean build for comparison and
   record probe boundaries: client `receive-raw` includes its fade; server
   `receive-raw` ends after queuing it, and server `callback` includes the
   fade after recorder export. Keep external JACK intervals distinct from
   clean application callback durations. The current branch must exercise
   recovery with the fade unconditionally; historical `21f223ac` is the
   control for un-faded recovery, not a production flag. The plan's
   64/128 server-timer mismatches are explicit endpoint checks: for a
   64-sample raw client with a 128-sample server timer include recovery in
   the second block; for a 128-sample raw client with a 64-sample server
   timer verify the actual received frame and output cadence. Record
   unavailable cases explicitly; do not mark the rework complete if a
   required check was skipped or relabel historical calibration. January
   completion and the separately retained failed attempts are recorded
   [below](#step-5-fade-in-rework-evidence).
   The 128-raw/64-timer check exercised the required cadence and a buffered
   (un-faded) recovery; unavailable-next-frame fade PCM in that conversion
   remains a later requirement, not a claim of Step 5 completion.

Example rework invocations (substitute a unique date/ID on each retry;
retain the prior output and the actual commands in the history):

```sh
main=58f5ab290dc5bc3458dff754789bf7ad810575e9
branch=e23e0602a89b9a7917ce6f72cadfb37d151451dc
python3 test/packet-loss-timing/build.py build --build-id fade-clean-YYYYMMDD --jobs 2 --main "$main" --branch "$branch"
python3 test/packet-loss-timing/build.py check --build-id fade-clean-YYYYMMDD --dummy-pipewire
python3 test/packet-loss-timing/smoke.py --build-id fade-clean-YYYYMMDD --run-id fade-smoke-YYYYMMDD --dummy-pipewire
python3 test/packet-loss-timing/loss.py --build-id fade-clean-YYYYMMDD --run-id fade-loss-c2s-YYYYMMDD --direction client_to_server --schedule 42 --schedule-id single-42 --dummy-pipewire
python3 test/packet-loss-timing/loss.py --build-id fade-clean-YYYYMMDD --run-id fade-loss-s2c-YYYYMMDD --direction server_to_client --schedule 42 --schedule-id single-42 --dummy-pipewire
python3 test/packet-loss-timing/loss.py --build-id fade-clean-YYYYMMDD --run-id fade-loss-both-YYYYMMDD --direction both --dummy-pipewire
python3 test/packet-loss-timing/calibration.py --run-id fade-calibration-YYYYMMDD --clean-build-id fade-clean-YYYYMMDD --instrumented-build-id fade-instrumented-20261231 --dummy-pipewire --duration 4 --loss
```

The QtTest commands and comparison runs are retained above; use fresh
output directories for reruns. The example connected commands use the
existing 64/stereo setup; record separate runs or explicit tooling changes
for the additional recovery and mismatched-timer checks. The calibration
command as written is a starting point, not proof of those extra cases.

## Agent hand-off and knowledge persistence

- Read this plan before running commands, including the
  [generalised reusable knowledge](#generalised-reusable-knowledge), the
  notes for the assigned step and any earlier steps it depends on. Reuse
  verified tooling and evidence rather than rediscovering them from scratch.
- **Persist reusable knowledge in this plan before handing off each turn**,
  even if the assigned step is incomplete or blocked. The final chat message
  and ignored build output alone are not a hand-off: future agents may not
  see them. Review what this chat session actually did and found, not what
  might happen in unstarted steps. Keep step-specific commands, results and
  evidence with that step; put generalised lessons in the shared section
  linked above, never only under the step that happened to uncover them.
  If there is nothing new to preserve, say so rather than duplicating
  existing notes.
- Capture **what went well**, **what problems arose**, and **how each was
  solved or remains blocked**. Generalise reusable solutions into guidance
  for later steps (for example, what to verify, what not to infer, and when
  a workaround is safe to reuse). State why it matters and what evidence
  supports it; label untested ideas and remaining limitations explicitly.
  Do not assume that a later agent will read another step's notes; use the
  shared section for knowledge that could apply beyond its origin.
- Record reproducible commands, required environment and dependencies,
  revision IDs and output paths, and relevant source links. Explain pitfalls,
  workarounds and failed attempts, distinguishing verified facts from
  assumptions and untested ideas. Keep older history and evidence intact.
- Flag prerequisites or limitations that later steps need to know, but do
  not start those steps in the same turn. Mark a step complete only when its
  stated acceptance criteria are met; record partial results and blockers
  explicitly.

## Generalised reusable knowledge

Read this section regardless of the assigned step: its lessons are not
step-specific. The examples below come from the
[connected smoke test](#step-2-implementation-and-evidence),
[Step 3 injector verification](#step-3-deterministic-udp-loss-injector),
[Step 4 channel timing](#step-4-channel-level-timing-tests-complete) and
[Step 5 probe/build hand-off](#points-12-implementation-and-hand-off-2026-12-27).
Step 5a implements the matrix-specific interface below; Step 6 runs it.

- Verify negotiation and signal separately from process startup. The first
  transport announcement can still describe raw PCM without a counter
  (`base_size=256`, `flags=0`); the final announcement for these builds used
  `base_size=257`, `flags=1`. The final run saw a few early unnumbered raw
  packets in the client-to-server direction. For later loss tests, wait for
  the final properties, track the transition explicitly and do not assume
  every packet has a counter just because the final negotiation does.
- Client and server audio counters are independent; equal numbers in both
  directions do not identify the same audio frame. In the single-loss retry
  for input sequence 42, `main`'s matched echo was outgoing sequence 42 but
  `branch`'s was 41. Correlate receiver evidence by time and PCM rather than
  relying on equal counters. The fixed schedule is applied independently in
  each direction; it does not synchronise the two endpoints' counters.
- Allow for startup fade-in when testing signal strength. The final run had
  1,858/2,420 and 1,856/2,420 server-to-client packets above the smoke
  signal threshold for `main` and `branch` respectively; early packets were
  silent or still fading. The JACK helper's cumulative RMS included that
  period and was close to the test threshold on one run, while its rolling
  RMS and packet peaks showed the expected full signal. Use post-warm-up
  windows or rolling RMS and retain the startup samples separately; do not
  use an all-run RMS alone to reject a working echo. See the server's
  [fade-in gain](../../src/server.cpp#L916).
- Keep real-time signal generation and capture separate from Python
  orchestration, logging and analysis. The JACK helper runs in C++; Python
  manages processes and observes UDP outside the Jamulus callback. This
  separation worked with the existing JACK development library, but it is
  not proof of timing neutrality: later timing runs must account for or
  remove observer/helper overhead rather than treating this smoke setup as
  an acceptance baseline. The Step 3 observer additionally computes peaks
  and selected PCM samples; it is a functional verifier, not a timing probe.
- A failed setup attempt is still useful evidence: the first D-Bus wrapper
  attempt failed before PipeWire started because parent and child both tried
  to create the run directory exclusively. The general pattern is to reserve
  a unique run ID once, then allow only the explicitly marked child to reuse
  it; preserve failed and successful attempts under separate IDs. Likewise,
  when passive capture is unavailable, a forward-only loopback relay is a
  viable unprivileged observation method, but it must not silently become a
  loss injector or be mistaken for a zero-overhead measurement.
- A test-only compatibility guard is not a production fade switch. The
  current branch fades unconditionally when the receive flag is set; a
  pre-fade branch pin is the control for no fade. Keep current-branch
  test runs separate from any legacy overlay that needs conditional
  compilation, and do not report an old pin as the current branch. Step 4
  now uses a separate legacy adapter and explicit `CONFIG+=rawaudio_legacy`;
  the default current harness has no feature/test flag for fade.
- The JACK helper's optional `--frames` capture can verify a client receive
  loss without production instrumentation. It records frame index, monotonic
  timestamp, stereo peaks and eight stereo PCM sample positions at 64/128:
  the callback fills a bounded ring and the reader logs it outside the
  callback. The real
  client's baseline fills a missing raw frame with silence; the branch may
  instead interpolate or fade. Frame peaks are supporting evidence, not proof
  of a single loss or of a recovery jump; the latter requires adjacent PCM
  samples and an explicit metric. The original runs retained five positions;
  the Step 3 rework captures `0,1,2,15,16,32,62,63` at 64 samples and
  `0,1,2,15,16,32,126,127` at 128 samples. It is still not a complete
  adjacent-sample trace for a periodic jump investigation.
- The server echo is subject to fade-in gain; it is not necessarily identical
  in amplitude to the client's input. When verifying a single client-to-server
  loss against known input PCM, estimate the gain from nearby non-silent echo
  frames and compare both silence and interpolation. The observed echo may
  itself be dropped by a simultaneous server-to-client schedule: inspect it
  before applying that second loss, not only in the forwarded packet list.
- The server's connection/startup fade-in gain is separate from the raw
  recovery fade. The recovery fade also happens after recorder export and
  before mixing; a recorder capture is not an observation of the faded mix.
- The server passes its 64-sample output block length to the raw fade even
  for 128-sample raw input; the helper caps that at 16 samples. Source
  review confirmed the intended ramp, but a cadence check or a buffered,
  ordinary recovery does not verify that fade in the converted output; see
  [conversion coverage](#server-fade-at-128-raw64-timer).
- Keep application revisions separate from the tooling revision. Step 3's
  real runs reused Step 1's pinned application binaries; committing or
  rebasing the test tooling did not rebuild those binaries. Record both
  revision sets when they differ rather than treating the branch tip as the
  executable revision.
- A delayed packet can discard an earlier queued frame: in both pinned
  revisions, [CNetBuf::Put()](../../src/buffer.cpp#L211) invalidates the
  current get-position slot when moving the buffer window backwards. The
  Step 4 reorder case reproduces it; do not infer that an early queued frame
  remains available after a delayed predecessor arrives, or classify that
  resulting underrun as a dropped UDP packet.
- Retain failed output before rerunning: Step 4's QtTest overwrites each
  scenario's JSONL file, and the shell redirection to `test.log` also
  overwrites its previous contents. Use a fresh run ID or copy both before a
  retry. The initial reorder failure retained only an excerpt, not the full
  log; the final run is retained separately from that excerpt.
- Step 4's timing fixtures and Step 5's executable probes are not
  interchangeable. The former compare `GetData()` plus receive-side
  processing and are not whole-callback acceptance evidence; the latter must
  retain every callback and calibrate their own overhead. In channel
  schedules, a recovery fade opportunity is a present frame immediately
  after a missing frame with no buffered next frame; look-ahead recovery is
  a distinct control, not a fade case. The January Step 4 fixture also
  checks adjacent PCM across unavailable-next-frame recovery schedules.
- Distinguish recorder completeness, expected cadence and a deadline overrun.
  `complete=true` plus `dropped_callbacks=0` means the recorder retained
  everything it saw; it is not proof that the application invoked every
  scheduled callback. Step 5 compares exact 64-sample cadence separately.
  The manual retry had no mismatch; an earlier run recorded 4,772 server
  callbacks against 4,773 expected, although the recorder had no drops.
  The reason was not diagnosed; do not report it as a dropped diagnostic
  sample or as a duration overrun. The external JACK helper has its own
  startup/shutdown edges and may differ by one from the application span.
- The silent shell wrapper and Python runner must not both reserve the same
  directory exclusively: the wrapper creates it for logs, then marks only
  its parent process to allow reuse. The D-Bus child is allowed to reuse it
  as before; unmarked direct runs still reject an existing directory. Use a
  fresh ID for a retry, and retain failed evidence before deleting it.
- The external JACK helper and the Jamulus `jack-callback` can show the same
  approximately 2.7 ms gap at startup; application `callback` cadence can
  then differ by one from its span-based prediction although the recorder
  reports complete and zero dropped callbacks. Keep the external and nested
  spans, retry with a fresh run ID, and do not call that a passed cadence.
  The 64-raw/128-server diagnostic also showed that a recovery in the second
  raw block can be ordinary when the preceding missing first block had
  buffered look-ahead; it is not a fade case.
- The smoke and loss entry points currently launch only `main`/`main` and
  `branch`/`branch`, using a single binary per session. Mixed pairs need
  separate client and server binary selection, commands and versions; do not
  run two same-revision sessions to simulate a mixed pair. The pinned clean
  build manifest records paths from its original checkout; resolve binaries
  from the current checkout's output root and record the paths actually run.
- Clean external JACK helper starts measure intervals, not Jamulus client
  callback duration, server callback duration or server timer cadence.
  Keep unavailable durations and acceptance explicitly separate from observed
  intervals; a clean run cannot produce those callback percentiles from the
  Step 5 instrumented recorder. The server's `-F` setting is independent of
  client transport frame size.
- The existing injector selects each configured sequence once per direction
  per run; it is not a periodic loss schedule. Its group verifier currently
  checks only the first frame of a group shorter than four and expects
  `min(4, group length)` silent frames for longer groups (four for groups
  of length four or more). Do not report that as per-frame receiver
  verification or assume it passes for a short branch burst: the branch can
  interpolate where the baseline is silent. The separate recovery-jump
  investigation needs a periodic schedule, not a reuse of this one-shot
  schedule.
- The default server timer can emit two 64-sample raw echo frames within
  about 0.3 ms, followed by a gap of about 2.4 ms. When matching immediate
  recovery, compare the next outgoing echo sequence, not a fixed 0.3 ms
  minimum interval; outgoing and incoming counters are independent. The
  64-sample JACK receiver is separate and has about 1.33 ms between frames.
  To test unavailable look-ahead without introducing out-of-order packets,
  the Step 3 injector can hold subsequent audio in order for 16 ms after
  dropping the selected frame. It does not drop or alter those held frames
  or delay control traffic; this is a diagnostic, not a periodic schedule.
- An isolated instrumentation overlay can be reproducible without modifying
  the pinned `Jamulus.pro`: Step 5 uses an untracked root qmake wrapper
  that includes the revision's unchanged project and conditionally adds the
  probe. Both builds retained `APP_VERSION` with their pinned short IDs and
  no `-dirty` suffix; `-DPACKET_LOSS_TIMING` was the only added probe
  compiler flag. Validate explicit untracked overlay paths and hashes rather
  than disabling the tracked-change guard. The same `--build-id` cannot
  mix overlay hashes: choose a new ID when the overlay changes.
- Keep clean and instrumented runtime modes separate, and run sequentially.
  In Step 5, a run while the user reported heavy network load had external
  contention tails around 21 ms and server callback duration overruns on
  both revisions; an outside-VS-Code rerun had external maxima around
  1.5 ms and no server callback duration overruns. Do not attribute the
  earlier tails to interpolation or to the probe without independent evidence.
- The probe's runtime output is per process: recording truncates the JSONL
  and status files on open, so give a connected client and server distinct
  paths and preserve separate run IDs. A startup check establishes process
  startup only; it does not negotiate raw audio or produce callback samples.
  The Step 5 startup checks used the default-disabled probe, not active
  application recording. A standalone probe test is not a probe-overhead
  benchmark or a measurement of production mutex contention.
- The [latest PR follow-up](https://github.com/jamulussoftware/jamulus/pull/4042#discussion_r5064225047)
  reports recovery jumps, not a blocker for that PR. The reviewer measured
  about 300 jumps in 19 seconds on Linux at 128 samples, using a sine tone,
  no jitter and every 20th packet dropped; they report that fading the first
  good frame in over 16 samples removed them and added no delay. These are
  reported results, not independent verification here. The current branch
  now implements the fade; the separate PR for a follow-up remains distinct
  from the timing work. See the
  [recovery-jump investigation](#recovery-jump-follow-up-separate-pr) for
  how to reproduce and evaluate it without conflating it with timing.

## Goal and acceptance criteria

Determine whether recovering from packet loss changes the real-time behaviour
of either endpoint, and identify which work or contention accounts for any
increase. The requirement is that audio processing remains viable for **every
frame** at the minimum supported cycle time, not just that an average is below
the deadline. At 48 kHz, 64 samples give **1.333 ms** and 128 samples give
**2.667 ms**. The applicable deadline is the actual audio callback/server
cycle, not merely the frame size used for a single network packet. Record
deadline overruns and audio underruns/overruns explicitly; do not treat a
sampled run without overruns as proof that none can occur.

## Implementation steps

The steps are ordered so each has a testable hand-off. The technical sections
below are shared specifications, not extra steps to implement in the same
turn. Start on **Linux** using a headless server and real clients, with dummy
JACK if necessary. Windows/macOS and real audio devices are follow-up
platform checks, not prerequisites for the initial Linux implementation.
Steps 5a/5b finish tooling before Step 6. From Step 6 onwards, use the
existing tooling and capture evidence; if a required capability is missing,
return to the pre-matrix tooling step instead of adding it mid-matrix.

### Original Steps 1–5 and fade-in rework

| Step | Scope for one turn | Done when | Original completion | Fade-in rework completed |
| --- | --- | --- | --- | --- |
| 1. Build clean executables | Add build tooling for `main` and `branch`; do not implement instrumentation or history automation yet. | Both builds pass and can start in client and server modes; the commands, commit IDs and output paths are recorded. If `main` has moved since divergence, also build the base as a control. | ✅ | ✅ `fade-clean-20270101`: clean `main`/`branch`; all four startup checks passed; `main` is the merge-base control |
| 2. Run a no-loss smoke test | Add the smallest setup to start a headless server and a real client, and verify raw audio and a non-silent signal. | One `main`/`main` session and one `branch`/`branch` session connect; both directions have verified raw audio and signal, and the commands and logs are retained. | ✅ | ✅ `fade-smoke-20270101`: both fresh clean pairs passed 64/stereo raw and signal in both UDP directions and JACK; teardown passed |
| 3. Add a deterministic loss injector | Implement and test the test-side UDP injector or equivalent hook, without adding timing probes. | A fixed schedule can drop selected audio packets by direction and sequence number, forward control traffic unchanged, and log forwarded/dropped packets. Test wrap and the no-sequence fallback; verify a selected drop reaches the receive path as a loss. | ✅ | ✅ `fade-loss-final-{c2s,s2c,both}-20270101` and `fade-loss-held-{c2s,s2c}-20270101`; default and held recovery verified, historical pre-fade control separately verified |
| 4. Add channel-level timing tests | Extend QtTest for the exact loss cases and a comparable receive/processing boundary for both versions. | The focused timing tests pass on both versions, distinguish the required cases and emit timing samples outside the timed region. The baseline need not expose a new helper. | ✅ | ✅ `fade-step4-final-20270101`: default current 90 passed; explicit legacy 86 passed/4 skipped; current and pinned baseline 78 passed each |
| 5. Add comparable instrumentation | Add equivalent hot-path probes to both versions and a way to build their instrumented variants; calibrate them, without implementing the matrix runner or running a full matrix. | `main-instrumented` and `branch-instrumented` build; a probe-only calibration and clean-versus-instrumented comparison are recorded, including any added contention. | ✅ | ✅ `fade-instrumented-20270101`, `fade-calibration-connected-20270101`, `fade-calibration-held-20270101`, `fade-calibration-mismatch-128-20270101`, `fade-calibration-second-{main,branch}-1-20270101`; historical control `fade-calibration-prefade-final-20270101` |

The rework column is separate from original completion: `—` means no
current-revision rework evidence for that step; `Partial` means only the
listed evidence exists. All five rework items are complete; unavailable
look-ahead fade PCM at 128 raw/64 timer is an explicit later verification,
not a reason to rerun those completed prerequisites. Steps 5a/5b are
additional tooling prerequisites for Step 6.
Follow the [rework checklist](#fade-in-rework-for-steps-15); do not carry
forward historical runs as current evidence.

### Pre-matrix tooling (Steps 5a–5b)

| Step | Scope for one turn | Done when | &nbsp; |
| --- | --- | --- | --- |
| 5a. Finish the matrix and capture tooling | Implement the one-scenario runner, evidence format, burst receiver verification and native recorder capture described below; provide any tooling needed for later runs. | Focused tests pass; pair selection, schedules, frame/channel selectors, ordered hold, group verification, native WAV capture/alignment, resources and clean/instrumented evidence formats are implemented and verified. A short connected native-recorder self-check verifies finalised WAV and aligned recovery PCM; the required matrix-runner evidence run remains Step 6. | ✅ `step5a-recorder-verified-20270101`; focused suite and lint passed; details below |
| 5b. Automate revision history | Move the original Step 11 implementation here; add automatic history updates to build/run and rebase tooling. It can follow Step 1 independently, but must be complete before Step 6. | A test verifies that a build attempt (including failure) and a successful rebase append the correct IDs without replacing older rows. The matrix then only runs and records evidence. | &nbsp; |

Step 5a must also provide the tooling needed for the planned Step 9 scaling
and Step 10 controls: verify the existing contention runner's ability to
launch/select 2, 10 and near 150 raw clients, select server thread/frame
modes, and inject simultaneous loss where required; do not assume Step 5's
four-client calibration already covers it. Likewise, implement any missing
mixed raw/Opus control or required evidence handling here, and identify
optional platform/device checks that require no new local tooling. The
existing nftables tool is a separate optional 2% loss control; any fix
needed for that control belongs before Step 6, not in the matrix.
Step 5b is separate from the matrix runner: preserve the original Step 11
acceptance criterion and keep revision history complete from Step 6 onward.

### Later steps (original completion tracking)

| Step | Scope for one turn | Done when | &nbsp; |
| --- | --- | --- | --- |
| 6. Verify the matrix runner and evidence format | Run the finished Step 5a tooling for one pair, direction and scenario and collect its outputs; see the [Step 6 hand-off](#step-6-matrix-runner-and-evidence-format). | One clean scenario can be run by a documented command and produces the evidence files defined below, with a clear pass/fail and teardown. A full matrix run is not required yet; use the pinned-main runner check, not a current-branch fade claim. | &nbsp; |
| 7. Run the clean matrix | Run all four pairs with no loss, then deterministic loss in each direction and both directions; cover 64/128 samples and mono/stereo, and repeat scenarios. | All required combinations have results or explicit failures; repeat runs, logs and loss verification are retained, including unavailable-next-frame fade in the 128-raw/64-timer conversion. No instrumentation is used for acceptance. | &nbsp; |
| 8. Run the instrumented matrix | Repeat the same matrix with the matching instrumented builds, using the same schedules and settings. | Diagnostic results are recorded and compared with step 7; differences attributable to probes are identified or marked unresolved. | &nbsp; |
| 9. Run scaling and stress cases | Run 2, 10 and near 150 clients; include server thread and frame-size modes. | The workload results and any failures are retained; `main`/`main` versus `branch`/`branch` is sufficient at full load. | &nbsp; |
| 10. Run optional controls and report | Run the separate random 2% loss test, mixed raw/Opus control and real-device/platform checks where available; summarise all evidence. | The report distinguishes measured results from unavailable controls and explains any overruns without attributing them to interpolation without evidence. | &nbsp; |
| 11. Revision history (moved) | The original tooling task moved to Step 5b; no post-Step-6 implementation remains. | Step 5b has passed; Steps 6–10 retain the resulting history. | Moved to 5b |

The recovery-jump investigation below is a separate follow-up to
[PR #4042](https://github.com/jamulussoftware/jamulus/pull/4042), not a new
numbered step or a blocker for this PR. It can inform the timing scenarios,
but does not replace their acceptance criteria.

If a prerequisite is missing, implement or rerun only the failing step and
report the blocker; do not silently skip it. For a separate agent turn, select
one step by number. For the fade-in rework, select a numbered item from the
rework checklist and record it in that step's rework column; do not start
Step 6 before the required Steps 1–5 rework and Steps 5a/5b are complete.
Once tooling exists, a timing run may select one scenario from that step and
record it as a partial run; it must not claim that the whole step is complete.

## A. Build comparable executables

Provide tooling that builds and names two clean executables:

| Name | Source | Purpose |
| --- | --- | --- |
| `main` | `main` | Baseline: behaviour and timing as it is |
| `branch` | `packet-loss-interpolation` | Behaviour and timing with interpolation |

Both must support client **and** server mode: a `serveronly` build cannot run
client tests. Use separate build directories and the same release/optimised
configuration, compiler, Qt version, flags and target platform. Record the
commit IDs and build commands; if `main` has moved since the branch diverged,
also build and report the branch's base commit as a control for unrelated
changes. If a divergence is found, pin the `main` commit for the comparison
rather than silently switching baselines mid-run. For original Step 5, use
the pinned application revisions from Step 1 for comparability, not the
branch tip, which also contains test-only commits. For fade-in rework, use
the fresh Step 1 clean build and pin the current production revision
`e23e0602a89b9a7917ce6f72cadfb37d151451dc`; retain the old branch pin as
the pre-fade control. The current `main` and branch
merge base is `58f5ab290dc5bc3458dff754789bf7ad810575e9`. Relative to the
historical main pin it changes `src/util.h` and adds `src/README.md`. The
Step 1 rework uses this current main as its own base control; no separate
build is required. Step 5's historical pinned comparison remains distinct.
See
[COMPILING.md](../../COMPILING.md) for platform instructions. Use
`build/packet-loss-timing/` for builds and generated evidence; it is ignored
by Git. Keep tooling in `test/packet-loss-timing/`.

Record the full `main` commit ID in this plan whenever a `main` build runs
(even if it fails), and whenever `packet-loss-interpolation` is rebased.
Until Step 5b, do this manually. That step should make the build/run tooling
append a row to the history below before starting the build and make the
rebase workflow append a row after a successful rebase. The history table
belongs to this plan, not the ignored build directory.
For a build, record the ID actually checked out for that build, not a later
`main` tip. For a rebase, record the `main` tip that was used as the rebase
base; if a different base was used, record that separately and say so. Include
the branch and merge-base IDs, UTC date/time, event and run/build ID where
applicable. Retain earlier rows when IDs change, so timing results can be
traced to their baseline. The commands to obtain the IDs are:

```sh
git rev-parse --verify refs/heads/main
git rev-parse --verify refs/heads/packet-loss-interpolation
git merge-base refs/heads/main refs/heads/packet-loss-interpolation
```

### Recorded `main` commits

| Event | UTC date/time | `main` commit | Branch commit | Merge base | Run/build ID or rebase base |
| --- | --- | --- | --- | --- | --- |
| Plan updated; repository state checked (no timing run) | 2026-12-21T19:20:00Z | `bd8d053231096383f45b8700c796b5cc534de0b3` | `e610705638d9eae648a33118a5d5085e65e92ae2` | `bd8d053231096383f45b8700c796b5cc534de0b3` | — |
| Plan updated; repository state checked after rebase (no timing run) | 2026-12-21T19:47:50Z | `bd8d053231096383f45b8700c796b5cc534de0b3` | `a37c58bc78231c05f1528e92bbefa96041b0bed2` | `bd8d053231096383f45b8700c796b5cc534de0b3` | `bd8d053231096383f45b8700c796b5cc534de0b3` (rebase base) |
| Step 1 clean build attempt | 2026-12-21T20:02:45Z | `bd8d053231096383f45b8700c796b5cc534de0b3` | `21f223aca84b787b179753817a9c7a8ffd6810d3` | `bd8d053231096383f45b8700c796b5cc534de0b3` | `step1-20261221` |
| Step 1 clean build resumed with `-j2` | 2026-12-21T20:06:56Z | `bd8d053231096383f45b8700c796b5cc534de0b3` | `21f223aca84b787b179753817a9c7a8ffd6810d3` | `bd8d053231096383f45b8700c796b5cc534de0b3` | `step1-20261221` |
| Step 1 tooling committed; no new executable build | 2026-12-21T20:38:28Z | `bd8d053231096383f45b8700c796b5cc534de0b3` | `a57ed86782e45fd64af3adf60e7c797e12474d59` | `bd8d053231096383f45b8700c796b5cc534de0b3` | — |
| Step 2 connected smoke; reused pinned step 1 executables | 2026-12-21T20:56:15Z | `bd8d053231096383f45b8700c796b5cc534de0b3` | `21f223aca84b787b179753817a9c7a8ffd6810d3` | `bd8d053231096383f45b8700c796b5cc534de0b3` | `step2-20261221-final` |
| Step 3 partial injector verification; reused pinned step 1 executables | 2026-12-24 | `bd8d053231096383f45b8700c796b5cc534de0b3` | `21f223aca84b787b179753817a9c7a8ffd6810d3` | `bd8d053231096383f45b8700c796b5cc534de0b3` | `step3-20261224-c2s` (application revisions); checkout `f9e96a9a0407ade6d91650075346493c4391eae2` changed only test tooling |
| Branch rebased onto local `main`; Step 3 working changes stashed and restored | 2026-12-25T09:47:39Z | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | `48ee1f7eb0f9c5f834dc7798778e0690266eb0d7` | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | `58f5ab290dc5bc3458dff754789bf7ad810575e9` (rebase base) |
| Step 2 smoke retry; reused pinned step 1 executables | 2026-12-27T12:05:20Z | `bd8d053231096383f45b8700c796b5cc534de0b3` | `21f223aca84b787b179753817a9c7a8ffd6810d3` | `bd8d053231096383f45b8700c796b5cc534de0b3` | `step2-20261227-main-retry` (application revisions; no new executable build) |
| Step 3 completion verification; reused pinned step 1 executables | 2026-12-27T12:27:29Z | `bd8d053231096383f45b8700c796b5cc534de0b3` | `21f223aca84b787b179753817a9c7a8ffd6810d3` | `bd8d053231096383f45b8700c796b5cc534de0b3` | `step3-20261227-final-both`; single runs `step3-20261227-fixed-single-c2s-retry` and `step3-20261227-final-single-s2c` (application revisions; no new executable build) |
| Step 3 tooling committed; no new application executable build | 2026-12-27T12:31:44Z | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | `2c38a6d1735450da09dd487a50509da0755cb25d` | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | `2c38a6d1735450da09dd487a50509da0755cb25d` (test-only commit; replaced `506cabf7`) |
| Step 4 adapter QtTest build; no application executable build | 2026-12-27T13:18:04Z | `bd8d053231096383f45b8700c796b5cc534de0b3` | `21f223aca84b787b179753817a9c7a8ffd6810d3` | `bd8d053231096383f45b8700c796b5cc534de0b3` | `step4-adapter-20261227`; working checkout `e49a32f43c730a4d40210039cfc1772cb92c1991` plus uncommitted test changes |
| Step 4 timing QtTest build; no application executable build | 2026-12-27T13:32:36Z | `bd8d053231096383f45b8700c796b5cc534de0b3` | `21f223aca84b787b179753817a9c7a8ffd6810d3` | `bd8d053231096383f45b8700c796b5cc534de0b3` | `step4-timing-20261227`; working checkout `e49a32f43c730a4d40210039cfc1772cb92c1991` plus uncommitted test changes |
| Step 4 tooling committed; Step 5 plan clarified (no build) | 2026-12-27 | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | `c9c5c37e8cb54d8e6ab2aab55f16ac72ed14adbf` | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | Working checkout `c9c5c37e8cb54d8e6ab2aab55f16ac72ed14adbf` plus uncommitted plan; no new build; Step 5 still unstarted |
| Step 5 points 1/2 instrumented build; pinned application revisions | 2026-12-27T14:18:03Z | `bd8d053231096383f45b8700c796b5cc534de0b3` | `21f223aca84b787b179753817a9c7a8ffd6810d3` | `bd8d053231096383f45b8700c796b5cc534de0b3` | `step5-20261227`; tooling checkout `c926de0d30ddb12924c7be369e0dae08b8645fd0` plus uncommitted Step 5 files |
| Step 5 production-overlay build attempt; Qt keyword conflict | 2026-12-27 | `bd8d053231096383f45b8700c796b5cc534de0b3` | `21f223aca84b787b179753817a9c7a8ffd6810d3` | `bd8d053231096383f45b8700c796b5cc534de0b3` | `step5-boundaries-20261227`; baseline failed; branch not reached |
| Step 5 production-overlay build retry; pinned revisions | 2026-12-27 | `bd8d053231096383f45b8700c796b5cc534de0b3` | `21f223aca84b787b179753817a9c7a8ffd6810d3` | `bd8d053231096383f45b8700c796b5cc534de0b3` | `step5-boundaries2-20261227`; both built and passed startup |
| Step 5 final instrumented build; pinned application revisions | 2026-12-27T15:29:51Z | `bd8d053231096383f45b8700c796b5cc534de0b3` | `21f223aca84b787b179753817a9c7a8ffd6810d3` | `bd8d053231096383f45b8700c796b5cc534de0b3` | `step5-final-20261227`; tooling checkout `496b204afb7208d464971295dbec0bd50579eca8` plus uncommitted Step 5 changes |
| Step 5 tooling committed; Step 6 plan clarified (no build) | 2026-12-27T17:38:47Z | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | `b79c9e0e3293d794f2c60959f86f13d4c7a6825c` | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | Working checkout `b79c9e0e3293d794f2c60959f86f13d4c7a6825c` plus uncommitted plan; no new build |
| Recovery fade-in: current and pre-fade QtTest; no new executable build | 2026-12-31 | `bd8d053231096383f45b8700c796b5cc534de0b3` (pinned baseline checkout) | `e23e0602a89b9a7917ce6f72cadfb37d151451dc` | `bd8d053231096383f45b8700c796b5cc534de0b3` (pinned comparison) | `fade-20261231`; current checkout plus uncommitted compatibility updates; historical pin `21f223aca84b787b179753817a9c7a8ffd6810d3`; local `main`/branch merge base was `58f5ab290dc5bc3458dff754789bf7ad810575e9` |
| Recovery fade-in: instrumented build attempt failed; tracked branch overlay hash mismatch | 2026-12-31T19:32:59Z | `bd8d053231096383f45b8700c796b5cc534de0b3` | `e23e0602a89b9a7917ce6f72cadfb37d151451dc` | `bd8d053231096383f45b8700c796b5cc534de0b3` | `fade-instrumented-20261231`; `manifest-attempt-1.json` |
| Recovery fade-in: instrumented build retry failed; Git status marker on main checkout | 2026-12-31T19:36:18Z | `bd8d053231096383f45b8700c796b5cc534de0b3` | `e23e0602a89b9a7917ce6f72cadfb37d151451dc` | `bd8d053231096383f45b8700c796b5cc534de0b3` | `fade-instrumented-20261231`; `manifest-attempt-2.json` |
| Recovery fade-in: instrumented build passed; both client/server startup checks passed | 2026-12-31T19:38:58Z | `bd8d053231096383f45b8700c796b5cc534de0b3` | `e23e0602a89b9a7917ce6f72cadfb37d151451dc` | `bd8d053231096383f45b8700c796b5cc534de0b3` | `fade-instrumented-20261231`; build passed `19:40:55Z`; startup `19:41:35Z`; tooling checkout `e23e0602a89b9a7917ce6f72cadfb37d151451dc` plus uncommitted overlay/tooling changes |
| Recovery fade-in: compatibility and plan updates committed; no new executable build | 2026-12-31T19:44:40Z | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | `6f446afa0f0ea07fa122916a09f054bbee2946d2` | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | `ec51515de258afdd7a17b9dc5900e56dbcd7cbba` (test compatibility), then `6f446afa0f0ea07fa122916a09f054bbee2946d2` (plan/tooling); production still `e23e0602a89b9a7917ce6f72cadfb37d151451dc` |
| Recovery fade-in: Step 1 clean rework passed, including all four startup checks | 2027-01-01T10:20:52Z (build); 10:24:50Z (startup) | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | `e23e0602a89b9a7917ce6f72cadfb37d151451dc` | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | `fade-clean-20270101`; build finished `10:24:50Z`, startup `10:24:53Z`; tooling checkout `250695c3e1d6d7ae68bc035267e715fe02d231ce` plus uncommitted plan; no separate base build |
| Recovery fade-in: Step 2 connected no-loss smoke passed for both clean pairs | 2027-01-01T10:29:17Z–10:29:24Z | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | `e23e0602a89b9a7917ce6f72cadfb37d151451dc` | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | `fade-smoke-20270101` (reused clean `fade-clean-20270101`); tooling checkout `250695c3e1d6d7ae68bc035267e715fe02d231ce` plus uncommitted plan |
| Recovery fade-in: Step 3 fixed loss and held recovery passed | 2027-01-01T11:42:28Z–11:43:15Z | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | `e23e0602a89b9a7917ce6f72cadfb37d151451dc` | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | `fade-loss-final-{c2s,s2c,both}-20270101`, `fade-loss-held-{c2s,s2c}-20270101`; reused `fade-clean-20270101`; tooling checkout `250695c3e1d6d7ae68bc035267e715fe02d231ce` plus uncommitted Step 3 tooling and plan |
| Recovery fade-in: Step 3 historical pre-fade control passed | 2027-01-01T11:12:23Z–11:12:32Z; 11:15:30Z–11:15:39Z | `bd8d053231096383f45b8700c796b5cc534de0b3` | `21f223aca84b787b179753817a9c7a8ffd6810d3` | `bd8d053231096383f45b8700c796b5cc534de0b3` | `fade-loss-prefade-{c2s,s2c}-20270101`; reused historical `step1-20261221`; tooling checkout `250695c3e1d6d7ae68bc035267e715fe02d231ce` plus uncommitted Step 3 tooling and plan |
| Recovery fade-in: Step 4 channel timing/PCM rework passed | 2027-01-01T13:01:25Z–13:06:17Z | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | `e23e0602a89b9a7917ce6f72cadfb37d151451dc` | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | `fade-step4-final-20270101`; historical pre-fade `21f223aca84b787b179753817a9c7a8ffd6810d3` and pinned baseline `bd8d053231096383f45b8700c796b5cc534de0b3` separately; tooling checkout `47cf68f730638758dc51646b7f124d9b6e55f78a` plus uncommitted Step 4 harness and plan; warning-only first run retained as `fade-step4-20270101` |
| Recovery fade-in: Step 5 matched instrumented build/startup and connected rework passed | 2027-01-01T13:23:42Z–14:03:32Z | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | `e23e0602a89b9a7917ce6f72cadfb37d151451dc` | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | `fade-instrumented-20270101`, `fade-calibration-connected-20270101`, `fade-calibration-held-20270101`, `fade-calibration-mismatch-128-20270101`, `fade-calibration-second-{main,branch}-1-20270101`; historical pins `bd8d053231096383f45b8700c796b5cc534de0b3`/`21f223aca84b787b179753817a9c7a8ffd6810d3` in `fade-calibration-prefade-final-20270101`; tooling checkout `47cf68f730638758dc51646b7f124d9b6e55f78a` plus uncommitted Step 4/5 changes |

Provide a way to build matching **instrumented** variants, `main-instrumented`
and `branch-instrumented`. The clean builds are the acceptance baseline; the
instrumented builds are for diagnosis. Keep their output separate and do not
substitute an instrumented `main` for a clean `main`.

### Step 1: clean Linux builds and startup checks

Run from the repository root:

```sh
python3 test/packet-loss-timing/build.py build --build-id step1-20261221 --jobs 2
python3 test/packet-loss-timing/build.py check --build-id step1-20261221 --dummy-pipewire
python3 -m unittest discover -s test/packet-loss-timing -p 'test_*.py'
pylint test/packet-loss-timing/build.py test/packet-loss-timing/test_build.py
```

The build uses the default `qmake` and `make`; override them with `--qmake`
and `--make`. It runs `qmake Jamulus.pro CONFIG+=release` followed by
`make -j2 release` (the default; `--jobs` overrides it). Both builds use the
same commands and toolchain. Each revision is checked out in an isolated local
clone under `build/packet-loss-timing/sources/<build-id>/`, leaving the working
tree alone.
The release executables are copied to
`build/packet-loss-timing/bins/<build-id>/main` and `branch` (plus `base` if
the merge base differs from `main`). The manifest and logs are under
`build/packet-loss-timing/runs/<build-id>/`. The startup check runs server
and client separately, not a connected smoke test; it retains logs and
`startup.json`. It waits for startup output, requires the process to remain
alive, and then stops it. The client uses JACK; the optional `--client-prefix`
is passed as a command prefix, so other JACK wrappers can also be used.
`--main <commit>` and `--branch <commit>` pin revisions; if `main` moves, keep
the same explicit main commit for subsequent comparisons. The helper does not
update the history table: add a row manually before a build attempt.
`--dummy-pipewire` starts a private PipeWire daemon under a fresh D-Bus
session and temporary runtime directory. It uses the system configuration
(`/usr/share/pipewire/pipewire.conf`, or `--pipewire-config`) rather than
user-specific mandatory modules, and stops the daemon on exit. To use an
already running JACK/PipeWire instance instead, omit it and pass
`--client-prefix 'pw-jack -p 64'`.

For the fade-in rework, use a new build ID and explicit `--main`/`--branch`
pins as itemised [above](#fade-in-rework-for-steps-15); the fresh clean build
is a separate prerequisite from the retained instrumented build.

The Step 1 rework completed on 2027-01-01 under `fade-clean-20270101`:

```sh
git ls-remote origin refs/heads/main
git ls-remote upstream refs/heads/main
python3 test/packet-loss-timing/build.py build --build-id fade-clean-20270101 --jobs 2 --main 58f5ab290dc5bc3458dff754789bf7ad810575e9 --branch e23e0602a89b9a7917ce6f72cadfb37d151451dc
python3 test/packet-loss-timing/build.py check --build-id fade-clean-20270101 --dummy-pipewire
python3 -m unittest discover -s test/packet-loss-timing -p 'test_*.py'
pylint test/packet-loss-timing/build.py test/packet-loss-timing/test_build.py
```

Both remote main refs returned `58f5ab290dc5bc3458dff754789bf7ad810575e9`;
it is also local `main` and the merge base with the fade revision. The build
helper therefore built just `main` and `branch`; no separate `base` binary was
needed. The checkout for the tooling was
`250695c3e1d6d7ae68bc035267e715fe02d231ce` (plan updates uncommitted);
the production pins were `58f5ab290dc5bc3458dff754789bf7ad810575e9` and
`e23e0602a89b9a7917ce6f72cadfb37d151451dc`.
The build passed at `2027-01-01T10:24:50Z`; both standalone headless server
and real client checks passed for each binary at `10:24:53Z`. The versions
were `3.12.6dev-58f5ab29` and `3.12.6dev-e23e0602`. The same release
configuration as the original clean baseline was used: `/usr/bin/qmake
Jamulus.pro CONFIG+=release` and `/usr/bin/make -j2 release`, on Linux
x86_64, Qt 6.11.2 (`/opt/Qt/6.11.2/gcc_64`), GCC 15.2.0 and JACK 1.9.22.
The startup helper used `pw-jack -p 64` with a private D-Bus/PipeWire session
and the system configuration; this verifies startup only, not a connected
raw session or an actual 64-sample callback. The 36 Python tooling tests
passed; pylint scored 10/10. No build or startup failure occurred.

The clean binaries are `build/packet-loss-timing/bins/fade-clean-20270101/{main,branch}`;
the evidence is under `build/packet-loss-timing/runs/fade-clean-20270101/`:
`manifest.json`, `main-build.log`, `branch-build.log`, `startup.json`,
`main-server.log`, `main-client.log`, `branch-server.log`, `branch-client.log`
and `pipewire-dbus.log`. The original clean main `bd8d0532` and the
instrumented `fade-instrumented-20261231` main are not the same revision as
this fresh `58f5ab29` main. If Step 5 uses this clean main for a matched
comparison, its instrumented main must also use `58f5ab29`; retain the old
instrumented pin separately rather than relabelling it.

The `step1-20261221` clean builds passed for `main`
(`bd8d053231096383f45b8700c796b5cc534de0b3`) and `branch`
(`21f223aca84b787b179753817a9c7a8ffd6810d3`). The binaries are
`build/packet-loss-timing/bins/step1-20261221/main` and `branch`; the build
manifest is `build/packet-loss-timing/runs/step1-20261221/manifest.json`.
The toolchain was Linux x86_64, Qt 6.11.2 (`/opt/Qt/6.11.2/gcc_64`),
GCC 15.2.0 and JACK 1.9.22 development libraries; the private daemon was
PipeWire 1.6.2. The application versions report `3.12.6dev-bd8d0532` and
`3.12.6dev-21f223ac`; these are short Git descriptions, not full revision IDs.
Use the manifest's full IDs for comparisons. The isolated clones share Git
objects with the checkout but keep their sources and outputs separate; running
qmake in each clone lets [Jamulus.pro](../../Jamulus.pro#L16) embed that
revision's Git description instead of `-nogit`. The later branch commit
`a57ed86782e45fd64af3adf60e7c797e12474d59` changed only this test directory,
not application sources. Reuse the existing binaries only when pinning that
earlier branch revision; otherwise build a new ID from the current refs.
Both headless servers and both real clients passed startup. The default
PipeWire user service was unavailable because its mandatory NetJACK2 module
could not join multicast; the private system-configuration/D-Bus run passed.
Its log is `build/packet-loss-timing/runs/step1-20261221/pipewire-dbus.log`,
and the four startup results are in `startup.json` in the same directory.
Earlier attempts are retained as `manifest-attempt-*.json` and
`startup-attempt-*`; the build logs are appended to on retries. Five focused
helper tests passed and pylint scored 10/10. If the managed service fails on
another host, `systemctl --user status pipewire.service pipewire.socket` and
`journalctl --user -u pipewire.service` can identify the underlying error.

`pw-jack -p 64` selects PipeWire's JACK compatibility library and requests
64 samples at 48 kHz; it does **not** start a daemon. The private run gave
PipeWire a temporary `XDG_RUNTIME_DIR` and `PIPEWIRE_REMOTE=pipewire-0`,
under a fresh `DBUS_SESSION_BUS_ADDRESS`. Any generator, capture helper or
JACK diagnostic for that run must inherit the same environment; a separate
shell using the default runtime will not see the private daemon. The PipeWire
core still reported a default quantum of 1024 in `pw-cli info 0`; the wrapper
request and the startup checks did not verify that Jamulus actually used
64 samples. Step 2 must measure the JACK buffer and negotiated transport
frame separately. The private daemon also logged that it could not set
nice level `-11`; this did not block startup, but is not evidence of
real-time scheduling for acceptance.

## B. Client/server setup and matrix

Use an isolated, repeatable setup: a headless server (`-s -n`) and real
clients (for example, `-n -c localhost`); on Linux, use `jackd -d dummy` if no
audio device is available. Use distinct, non-silent signals and verify that
raw audio is actually negotiated on both ends. The server must advertise raw
support; a client may fall back to Opus. Keep an unaffected client as a
reference where practical. See [AGENTS.md](../../AGENTS.md) and
[JSON-RPC.md](../../docs/JSON-RPC.md) for headless operation and session
control.

The client defaults to normal Opus quality and mono; `-n -c localhost` alone
does not select raw audio. Pass `-i <client-ini>` and supply a separate
settings file per client. For example, a raw stereo client with a 64-sample
sound-card preference and small-network-buffer mode enabled can use:

```xml
<client>
 <audioquality>3</audioquality>
 <audiochannels>2</audiochannels>
 <enableopussmall>1</enableopussmall>
 <prefsndcrdbufidx>1</prefsndcrdbufidx>
 <autojitbuf>0</autojitbuf>
 <jitbuf>10</jitbuf>
 <jitbufserver>10</jitbufserver>
</client>
```

For mono use `audiochannels` `0`; for 128-sample raw frames use a 128-sample
sound-card buffer (`prefsndcrdbufidx` `2`). The `enableopussmall` flag alone
does not guarantee a 64-sample frame; verify the actual sound-card/transport
frame size. The server's `-F`/`--fastupdate` controls its timer, not the
client's network frame size. Verify the raw-audio capability and transport
properties: the raw payload size is `samples × audio channels × 2` bytes,
plus an optional one-byte sequence number; for example, raw stereo 64 is 256
bytes, or 257 with the counter. A distinct signal should be visible in the
unaffected reference or captured at the receive path; do not infer audio from
the setting alone. See [settings.cpp](../../src/settings.cpp#L629),
[client.cpp](../../src/client.cpp#L1294) and
[util.h](../../src/util.h#L524).

### Step 2: connected Linux smoke test

The fade-in rework reruns this connected check on the fresh clean build;
see [rework item 2](#fade-in-rework-for-steps-15). Historical smoke evidence
does not verify the current branch. The rework completed on 2027-01-01;
the commands and results are recorded [below](#step-2-implementation-and-evidence).

Step 1's `check` command only starts each binary separately: the server gets
no client, and the client gets no `-c` argument. It waits for startup log
markers and 0.5 seconds of process survival, then stops it. The client uses
an empty INI file and is not configured for raw audio. The existing
`startup.json` and logs therefore do not establish a connection, raw
negotiation or signal. Reuse the [build helper](build.py) for locating the
clean binaries and starting private PipeWire, but do not treat its startup
check as the smoke test. The private driver setup is currently coupled to
`check_startups()`; the smoke runner reuses it with its own callback and
preserves the same environment for all JACK processes.

- Run one `main`/`main` session and one `branch`/`branch` session, sequentially.
  Bind the headless server to loopback with
  `-s -n --noipv6 --serverbindip4 127.0.0.1 -p <server-port>` and use a
  separate port per session. Use
  `-n -j -c 127.0.0.1:<server-port> -p 0 -i <client-ini>` for the real
  headless client. The client port `0` is permitted; the server port must be
  nonzero. `--clientname <name>` sets the window title suffix and JACK
  client name; the JACK name is `Jamulus <name>` and it is not the
  musician/channel name. Use distinct names if running multiple clients. See
  [main.cpp](../../src/main.cpp#L532), [util.cpp](../../src/util.cpp#L875),
  [clientdlg.cpp](../../src/clientdlg.cpp#L972) and
  [sound.h](../../src/sound/jack/sound.h#L94).
- The JACK backend registers `input left`, `input right`, `output left` and
  `output right`. Use `-j`/`--nojackconnect` to prevent automatic physical
  connections and explicitly connect the test generator to the client's inputs
  and the client's outputs to a capture helper. Do not connect the generator
  directly to the capture helper or to the client's outputs. The backend
  requires 48 kHz; the step 1 private PipeWire setup passed with
  `pw-jack -p 64`. `pw-top` and `pw-dump` were available on the step 1 host;
  `jack_bufsize` was not. Where needed, use the JACK API's
  `jack_get_buffer_size()` (the backend calls it during `CSound::Init()`)
  and the negotiated transport properties to verify the frame, rather than
  relying on the PipeWire core's default quantum. See
  [sound.cpp](../../src/sound/jack/sound.cpp#L93) and
  [the buffer-size query](../../src/sound/jack/sound.cpp#L345).
- A single client can verify both directions through its own echo: by default
  it hears itself in the server mix. Do not use `--mutemyown` (which suppresses
  that echo) or `-M`/`--mutestream` (which transmits silence and can add local
  audio back to the output). Generate a known, non-silent signal and check it
  in client-to-server packets and in server-to-client packets; also capture
  the JACK output to verify the client receives it. Distinct left/right
  signals can also check stereo routing. Record signal checks such as
  peak/RMS or a known tone/frequency
  and the observed values, not only that a packet or a connection existed.
  A second client is optional for an unaffected reference; it is not required
  for this step. See [client.cpp](../../src/client.cpp#L1023) and
  [the transmit/receive path](../../src/client.cpp#L1665).
- JSON-RPC is useful to wait for `jamulusclient/getClientInfo` to report
  `connected` and `jamulusserver/getClients` to list the expected client and
  channel count. It does **not** expose raw-audio capability, frame size or
  payload samples; the client channel-level notification is only an integer
  from 0 to 9 and is not a raw-audio or signal-content check. See
  [JSON-RPC.md](../../docs/JSON-RPC.md#L157) and
  [the server RPC fields](../../docs/JSON-RPC.md#L396).
- Observe `PROTMESSID_RAWAUDIO_SUPPORTED` (ID 36, empty body) from the server,
  then `PROTMESSID_NETW_TRANSPORT_PROPS` (ID 20) from the client. The server
  requests these properties on connection; the client can send an initial
  Opus fallback and updated properties after learning raw support, so wait for
  the final values. The body has 19 bytes: 4-byte base packet size, 2-byte
  block-size factor, 1-byte channel count, 4-byte sample rate, 2-byte audio
  coding type, 2-byte flags and 4-byte audio-coder argument. Protocol fields
  are little-endian; `CT_OPUS` is 2 (128 samples), `CT_OPUS64` is 3
  (64 samples), and `NF_WITH_COUNTER` is 1. The codec type is still
  `CT_OPUS`/`CT_OPUS64` for raw audio; the raw mode is recognised from the
  payload size. The server and client both use this size to select raw versus
  Opus. See [protocol.cpp](../../src/protocol.cpp#L1441),
  [util.h](../../src/util.h#L533), [channel.cpp](../../src/channel.cpp#L460),
  [server.cpp](../../src/server.cpp#L984) and
  [client.cpp](../../src/client.cpp#L1368).
- When observing UDP, recognise protocol frames before treating a datagram as
  audio: two-byte tag `0`, two-byte ID, one-byte message counter, two-byte
  body length and two-byte CRC. The frame header is 7 bytes plus the CRC;
  use the CRC as well as the tag and length, not a size-only guess. Audio is
  native-endian signed 16-bit PCM, interleaved for stereo; if the transport
  flag is set, the one-byte audio sequence number is appended after the PCM
  data. It is distinct from the
  protocol message counter and is not part of the PCM. Check packets in both
  directions against the negotiated size and signal. A passive observer is
  enough for step 2; do not implement the deterministic loss injector (step 3).
  See [the frame parser](../../src/protocol.cpp#L2720),
  [the frame format](../../src/protocol.cpp#L55) and
  [the sequence-number layout](../../src/buffer.h#L387).
- Retain commands, logs and verification evidence for both sessions (including
  failures and teardown); use a unique run ID, not the step 1 evidence
  directory. The no-loss smoke test is not a timing measurement and does not
  replace steps 6–8. The [unit-testing PR](https://github.com/jamulussoftware/jamulus/pull/3828)
  provides a QtTest/Python pattern for unit tests and CI result collection;
  its real client/server smoke test is listed as separate future work, not as
  tooling provided by that PR.

#### Step 2 implementation and evidence

Run from the repository root:

```sh
python3 test/packet-loss-timing/smoke.py --build-id step1-20261221 --run-id step2-20261221-final --dummy-pipewire
python3 -m unittest discover -s test/packet-loss-timing -p 'test_*.py'
pylint test/packet-loss-timing/build.py test/packet-loss-timing/smoke.py test/packet-loss-timing/test_build.py test/packet-loss-timing/test_smoke.py
clang-format --dry-run --Werror test/packet-loss-timing/smoke_jack.cpp
```

The smoke runner compiles [smoke_jack.cpp](smoke_jack.cpp) with `c++`,
`-std=c++11`, and the existing JACK development library (`-ljack`); it needs
no new dependency. The JACK helper generates 440 Hz left and 660 Hz right
at amplitudes 0.25 and 0.20, connects only to the real Jamulus client's
input/output ports, and captures its output. The runner verifies actual JACK
buffer size 64, raw negotiation (ID 36, then ID 20), 48 kHz stereo, 257-byte
raw packets (256 PCM plus counter), known tones in both UDP directions, and
the captured JACK output. It waits for counter-enabled transport before
starting the default three-second observation period. The UDP observer is a
forward-only loopback relay: it sends every datagram unchanged and does not
implement loss injection. This avoids a privilege requirement; creating an
`AF_PACKET` socket for passive loopback capture returned `EPERM` on this
host. The observer's source port differs from the real client and server
ports; it does not require elevated privileges.

The `step2-20261221-final` run passed for both `main`/`main` and `branch`/`branch`
using the pinned step 1 application binaries. The later plan-only commit
`8a5cf088fcc2729eac109815e3fc4444504450e8` changed no application sources.
Both pairs saw 2,419 or more counter-bearing packets in each direction, no
sequence gaps, and fitted tone amplitudes of 0.24997 / 0.19998. The JACK
helper reported 64 samples and peak capture levels of about 0.25 / 0.20;
server, JACK helper and client all exited with status 0 in both pairs.
Evidence: `build/packet-loss-timing/runs/step2-20261221-final/status.json`,
`main/` and `branch/` (each containing `status.json`, `packets.jsonl`,
`client.ini`, `client.log`, `server.log`, `jack.log`), plus `pipewire.log`
and `jack-build.log`. The UDP observer and JACK helper add their own load;
this is connectivity and signal evidence, not timing or real-device
scheduling acceptance. The 10 Python tests passed, pylint scored 10/10, and
the C++ formatter check passed.
The first wrapper attempt (`step2-20261221-attempt1`) failed before starting
PipeWire because both the parent and D-Bus child tried to create the run
directory exclusively. The runner now allows re-entry only under its D-Bus
marker; the earlier empty directory is retained, and subsequent attempts
used new run IDs.

On 2026-12-27, a fresh no-loss retry reused the pinned step 1 executables:

```sh
python3 test/packet-loss-timing/smoke.py --build-id step1-20261221 --run-id step2-20261227-main-retry --dummy-pipewire
```

Both `main`/`main` and `branch`/`branch` passed; the runner always exercises
both pairs. `main` observed 2,418 counter-bearing packets in each direction,
no sequence gaps, and the same fitted tones (0.24997 / 0.19998). JACK captured
2,433 callbacks at 64 samples; all three child processes exited 0. This
confirms the original pinned `main` still passes Step 2, not a new build of
the current `main` tip. Evidence:
`build/packet-loss-timing/runs/step2-20261227-main-retry/status.json`.

The fade-in Step 2 rework passed on 2027-01-01 under `fade-smoke-20270101`,
using the fresh clean `fade-clean-20270101` executables. The application
revisions were `58f5ab290dc5bc3458dff754789bf7ad810575e9` (`main`) and
`e23e0602a89b9a7917ce6f72cadfb37d151451dc` (`branch`); the tooling
checkout was `250695c3e1d6d7ae68bc035267e715fe02d231ce` plus uncommitted
plan changes. The command ran for three seconds of observation per pair
after negotiation, plus startup and teardown:

```sh
python3 test/packet-loss-timing/smoke.py --build-id fade-clean-20270101 --run-id fade-smoke-20270101 --dummy-pipewire
python3 -m unittest discover -s test/packet-loss-timing -p 'test_*.py'
pylint test/packet-loss-timing/build.py test/packet-loss-timing/smoke.py test/packet-loss-timing/test_build.py test/packet-loss-timing/test_smoke.py
clang-format --dry-run --Werror test/packet-loss-timing/smoke_jack.cpp
git diff --check
```

Both pairs connected; in each, server message 36 advertised raw support
before client message 20, which first advertised 256 bytes with no counter
and finally 257 bytes with counter. The final transport was 48 kHz, stereo,
64 samples, factor 1, codec 3, flags 1. The UDP observer forwarded datagrams
unchanged; it injected no loss. No counter gaps were observed in either
direction. The known 440/660 Hz tones were verified in both directions and
the captured JACK output. The first client-to-server packet in each pair was
uncountered; this is included in the raw packet total but not the counter
total.

| Pair | UDP client → server (raw/countered) | UDP server → client (raw/countered) | UDP peak (L/R), both directions | UDP fitted tone (L/R), both directions | JACK 64-sample frames | JACK peak (L/R) | JACK rolling RMS (L/R) | Teardown |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `main`/`main` | 2418/2417 | 2417/2417 | 0.24997/0.19998 | 0.24997/0.19998 | 2245 | 0.24741/0.19785 | 0.16768/0.13406 | server/client/JACK: 0/0/0 |
| `branch`/`branch` | 2421/2420 | 2420/2420 | 0.24997/0.19998 | 0.24997/0.19998 | 2246 | 0.24741/0.19794 | 0.16750/0.13411 | server/client/JACK: 0/0/0 |

The JACK status snapshots above were taken before teardown; each pair's log
also retained a final rolling RMS of about 0.1766/0.1413 and peaks of
0.24998/0.19999. The startup echo fade explains the lower all-run RMS;
the rolling RMS and packet peaks verify signal without treating startup
silence as a failure. The Python suite passed 36 tests; pylint scored
10/10; C++ formatting and `git diff --check` passed. No smoke-run failure
or tooling change was required. No generalised new lesson was found; the
existing startup-fade and transport-transition guidance applied.

Evidence: `build/packet-loss-timing/runs/fade-smoke-20270101/status.json`,
`main/` and `branch/` (each containing `status.json`, `packets.jsonl`,
`client.ini`, `client.log`, `server.log` and `jack.log`), plus `pipewire.log`
and `jack-build.log`. This verifies the ordinary no-loss path at 64/stereo
only; 128/mono and mismatched server timers were not exercised and remain
for their explicit later checks. This is connectivity and signal evidence,
not a timing measurement or recovery-fade verification.

| Client | Server | Why |
| --- | --- | --- |
| `main` | `main` | Baseline |
| `branch` | `branch` | Full change |
| `main` | `branch` | Isolates the branch's server-side concealment |
| `branch` | `main` | Isolates the branch's client-side concealment |

### Step 3: deterministic UDP loss injector

The fade-in rework reruns single loss in each direction and the wrap/burst
schedule on the current branch and baseline; see
[rework item 3](#fade-in-rework-for-steps-15). Verify recovery separately
from selecting a dropped packet and from silence/interpolation on the
missing frame itself. The rework completed on 2027-01-01; final evidence
and the held-recovery diagnostic are recorded [below](#step-3-fade-in-rework-evidence).

The [injector](loss.py) reuses the real client/server and JACK setup from step 2.
It logs every datagram's action, direction, monotonic timestamp, schedule ID
and sequence/observed order where applicable to `loss.jsonl`. CRC-validated
control frames are always forwarded unchanged. It selects raw frames only after
final negotiated properties and an explicit warm-up/arm boundary; each target
sequence is dropped once per direction per run, including 255-to-0 wrap.
Ranges are inclusive and may wrap (e.g. `252-3`); groups are separated by
commas. The no-sequence default forwards counterless raw frames unchanged. The
explicit `observed-order` mode is unit-tested but intentionally not available
for real endpoint verification from the CLI: it has no sequence accuracy and
requires a separate explicitly labelled legacy setup if end-to-end coverage
is needed. Multi-frame packets expose all their counters and a selected frame
drops the entire datagram; do not treat this as frame-level injection when
the transport factor is greater than one. The logs and verification distinguish
dropped datagrams from selected frames, including when several schedule groups
share one datagram. The real endpoint runner negotiates factor 1; factor 2
accounting is unit-tested.

Verified commands and outputs:

```sh
python3 -m unittest discover -s test/packet-loss-timing -p 'test_*.py'
python3 test/packet-loss-timing/loss.py --build-id step1-20261221 --run-id step3-20261224-c2s --direction client_to_server --dummy-pipewire
clang-format --dry-run --Werror test/packet-loss-timing/smoke_jack.cpp
```

The 18 Python tests passed (8 new injector tests); the C++ formatter passed.
The real client-to-server run passed on `main` and `branch`: 16 selected
losses per pair (252–255, 0–3, then 80–87), no drops in the reverse direction,
and both directions forwarded control traffic. The baseline echo showed 8
consecutive silent packets for each burst; the branch showed 6, because its
concealment interpolates from the last and next buffered sample. All six child
processes exited 0. Evidence: `build/packet-loss-timing/runs/step3-20261224-c2s/`
(`status.json`, per-pair `status.json`, `loss.jsonl`, `packets.jsonl` and logs).
Earlier pylint reported 9.99/10 for an unused import; it was removed. The
first server-to-client attempt was interrupted, but the later
`step3-20261224-s2c` run passed on both builds. Despite the `20261224`
names, both that run and the original combined run `step3-20261224-both`
actually ran on 2026-12-27; use the timestamps in their status files. The
combined run failed only on `main`: it examined the server echo after applying
reverse loss and could not see its silent packets. That failed run is
retained; it was not an expected production failure.

```sh
pylint test/packet-loss-timing/build.py test/packet-loss-timing/smoke.py test/packet-loss-timing/loss.py test/packet-loss-timing/test_build.py test/packet-loss-timing/test_smoke.py test/packet-loss-timing/test_loss.py
python3 test/packet-loss-timing/loss.py --build-id step1-20261221 --run-id step3-20261227-final-both --direction both --dummy-pipewire
python3 test/packet-loss-timing/loss.py --build-id step1-20261221 --run-id step3-20261227-fixed-single-c2s-retry --direction client_to_server --schedule 42 --schedule-id single-42 --dummy-pipewire
python3 test/packet-loss-timing/loss.py --build-id step1-20261221 --run-id step3-20261227-final-single-s2c --direction server_to_client --schedule 42 --schedule-id single-42 --dummy-pipewire
```

The CLI currently rejects `--mode observed-order` for real endpoint runs;
unit tests explicitly exercise forwarding in default sequence mode when
counterless raw audio arrives, and the observed-order fallback selects only
counterless raw packets by their order. No timing probes were added.

Completion evidence (2026-12-27): all 24 Python tests passed (14 injector tests,
including six new regressions) and pylint scored 10/10; the C++ formatter
passed. The final combined run dropped 16 packets in
each direction on both builds, forwarded 22 client-to-server and 36
server-to-client control packets on each, and all children exited 0. The
server echo was observed before reverse loss; `main` showed 8 silent frames
per burst and `branch` 6. The single runs separately dropped sequence 42 in
each direction on both builds: `main` matched silence and `branch` matched
non-silent interpolation, with the known ordinary frame distinguishable in
each case. The receiver check records the sequence, matching mode, distance
from loss/ordinary PCM, receiver timestamp and echo gain. The initial single
client-to-server branch run `step3-20261227-fixed-single-c2s` failed because
the echo was still fading; the retained retry accounts for that gain (about
0.70) and passes. The original JACK helper recorded five positions per stereo frame
(0, 1, 16, 32 and 63 at 64 samples); the rework extends this to eight
positions, including both sides of the fade and adjacent recovery PCM.
Runs extend observation
120 ms after the last selected drop when the requested duration is shorter.
Evidence for each run is under `build/packet-loss-timing/runs/<run-id>/`.
The earlier local Step 3 commit `506cabf7` (`3: work in progress`) was not
present on the PR head checked earlier that day, `48ee1f7e`. The fixes were
folded into `2c38a6d1735450da09dd487a50509da0755cb25d` (`3: deterministic
loss injector`), committed at 12:31:44Z; the PR head and local branch both
pointed to it when reviewed. This commit changes only test tooling and the
plan; it does not rebuild the pinned application executables.

#### Step 3 fade-in rework evidence

The current-branch runs reused `fade-clean-20270101`: main
`58f5ab290dc5bc3458dff754789bf7ad810575e9`, branch
`e23e0602a89b9a7917ce6f72cadfb37d151451dc`, merge base equal to main.
The tooling checkout was `250695c3e1d6d7ae68bc035267e715fe02d231ce`
plus uncommitted Step 3 observer/tests and plan changes; no production code
was changed. The pre-fade control reused the historical `step1-20261221`
binaries: main `bd8d053231096383f45b8700c796b5cc534de0b3`, branch
`21f223aca84b787b179753817a9c7a8ffd6810d3`. All runs used the existing
64/stereo/factor-1 setup, default jitter 10 unless stated, and private
dummy PipeWire/JACK. The current default server timer emitted paired raw
frames (about 0.3 ms apart); client JACK remained at 64 samples.

```sh
python3 test/packet-loss-timing/loss.py --build-id fade-clean-20270101 --run-id fade-loss-final-c2s-20270101 --direction client_to_server --schedule 42 --schedule-id single-42 --dummy-pipewire
python3 test/packet-loss-timing/loss.py --build-id fade-clean-20270101 --run-id fade-loss-final-s2c-20270101 --direction server_to_client --schedule 42 --schedule-id single-42 --dummy-pipewire
python3 test/packet-loss-timing/loss.py --build-id fade-clean-20270101 --run-id fade-loss-final-both-20270101 --direction both --dummy-pipewire
python3 test/packet-loss-timing/loss.py --build-id fade-clean-20270101 --run-id fade-loss-held-c2s-20270101 --direction client_to_server --schedule 42 --schedule-id single-42 --delay-next 16 --dummy-pipewire
python3 test/packet-loss-timing/loss.py --build-id fade-clean-20270101 --run-id fade-loss-held-s2c-20270101 --direction server_to_client --schedule 42 --schedule-id single-42 --delay-next 16 --dummy-pipewire
python3 test/packet-loss-timing/loss.py --build-id step1-20261221 --run-id fade-loss-prefade-c2s-20270101 --direction client_to_server --schedule 42 --schedule-id single-42 --pre-fade --dummy-pipewire
python3 test/packet-loss-timing/loss.py --build-id step1-20261221 --run-id fade-loss-prefade-s2c-20270101 --direction server_to_client --schedule 42 --schedule-id single-42 --pre-fade --dummy-pipewire
python3 -m unittest discover -s test/packet-loss-timing -p 'test_*.py'
pylint test/packet-loss-timing/loss.py test/packet-loss-timing/smoke.py test/packet-loss-timing/test_loss.py test/packet-loss-timing/test_smoke.py
clang-format --dry-run --Werror test/packet-loss-timing/smoke_jack.cpp
git diff --check
```

| Run | UTC | Main receiver: missing → recovery | Current branch receiver: missing → recovery |
| --- | --- | --- | --- |
| `fade-loss-final-c2s-20270101` | 11:42:28Z–11:42:37Z | silence → ordinary; loss/ordinary RMS 0/0.120854, recovery ordinary/fade RMS 0.000629/0.058416 | interpolation → ordinary; loss/ordinary RMS 0.000650/0.037774, recovery ordinary/fade RMS 0.000669/0.058720 |
| `fade-loss-final-s2c-20270101` | 11:42:38Z–11:42:47Z | silence → ordinary; loss/ordinary RMS 0/0.125996, recovery ordinary/fade RMS 0.000004/0.074210 | interpolation → ordinary; loss/ordinary RMS 0.000003/0.106641, recovery ordinary/fade RMS 0.000004/0.052764 |
| `fade-loss-final-both-20270101` | 11:42:47Z–11:42:56Z | 16 drops per direction; echo 8 silent frames per burst, JACK 10 per burst | 16 drops per direction; echo 6 silent frames per burst, JACK 9 per burst |
| `fade-loss-held-c2s-20270101` | 11:42:56Z–11:43:06Z | silence → ordinary; loss/ordinary RMS 0/0.104856, recovery ordinary/fade RMS 0.000253/0.050820 | interpolation to zero → fade; loss/ordinary RMS 0.000218/0.074623, recovery ordinary/fade RMS 0.058214/0.000287 |
| `fade-loss-held-s2c-20270101` | 11:43:06Z–11:43:15Z | silence → ordinary; loss/ordinary RMS 0/0.097329, recovery ordinary/fade RMS 0.000003/0.053226 | interpolation to zero → fade; loss/ordinary RMS 0.000002/0.077504, recovery ordinary/fade RMS 0.059498/0.000003 |
| `fade-loss-prefade-c2s-20270101` (historical pins) | 11:12:23Z–11:12:32Z | silence → ordinary; loss/ordinary RMS 0/0.096566, recovery ordinary/fade RMS 0.000546/0.053130 | pre-fade interpolation → ordinary; loss/ordinary RMS 0.000404/0.115953, recovery ordinary/fade RMS 0.000524/0.053060 |
| `fade-loss-prefade-s2c-20270101` (historical pins) | 11:15:30Z–11:15:39Z | silence → ordinary; loss/ordinary RMS 0/0.101849, recovery ordinary/fade RMS 0.000004/0.052764 | pre-fade interpolation → ordinary; loss/ordinary RMS 0.000003/0.106586, recovery ordinary/fade RMS 0.000003/0.052736 |

Each final run passed both pairs, forwarded 22 client-to-server and 36
server-to-client control datagrams per pair, and all server/client/JACK
children exited 0. The fixed schedule selected sequence 42 once in each
requested direction; combined loss selected 252–255, 0–3 and 80–87 in both
directions. The pre-fade `--pre-fade` selector labels the historical branch,
not a production switch. The echo was observed before reverse loss; its
gain was about 0.69–0.70 and is retained separately from JACK gain 1.
The held case queues subsequent audio in order for 16 ms, without dropping
or modifying it and without delaying control traffic. The current branch
then showed `interpolation_zero` followed by a faded frame in each
direction; `main` showed silence followed by an ordinary frame. The
default case showed that a buffered next frame produced ordinary recovery
on the current branch, not a fade.

The observer retains input, neighbouring PCM, receiver PCM, prediction and
distance in `receiver_checks` in each pair's `status.json`. `recovery`
includes `positions`, `input_samples`, `receiver_samples`,
`preceding_receiver`, and separate ordinary/fade RMS distances. JACK and
UDP PCM capture `0,1,2,15,16,32,62,63` at 64 samples: samples 0/1/2
verify the fade start, 15/16 straddle its end, and 62/63 are adjacent to
the frame boundary. The output is under
`build/packet-loss-timing/runs/<run-id>/`: `status.json`,
`{main,branch}/status.json`, `loss.jsonl`, `packets.jsonl`, `jack.log`,
`client.log`, `server.log`, `client.ini`, plus `pipewire.log` and
`jack-build.log`. All 41 Python tooling tests passed; pylint scored 10/10;
C++ formatting and `git diff --check` passed.

Retained failures:

- `fade-loss-c2s-20270101`: the initial 0.3 ms recovery cutoff excluded a
  paired echo frame 0.29 ms after the missing frame. The observer now
  compares the next outgoing echo sequence for immediate recovery; the
  final `fade-loss-final-c2s-20270101` passed.
- `fade-loss-jitter1-c2s-20270101`: explicitly setting both jitter settings
  to 1 caused insufficient JACK signal (main 0; branch rolling RMS
  0.056/0.045). The diagnostic is not acceptance evidence; the default
  jitter-10 held-audio runs passed instead.
- `fade-loss-delayed-{c2s,s2c}-20270101`: delaying only the next frame
  while forwarding later frames out of order failed branch echo and client
  recovery checks. The observer now holds subsequent audio in order.
- `fade-loss-delayed-{c2s,s2c}-retry-20270101`: a race between checking
  and returning the pending deadline produced a negative `select` timeout.
  The observer now clamps it to zero; the later ordered-delay runs passed.

This is receiver/PCM and forwarding evidence, not whole-endpoint timing
or a periodic recovery-jump investigation. No Step 4 or Step 5 work was
started here.

Run the four pairs in this order of stages:

1. No loss, as a clean baseline for all four pairs.
2. Deterministic loss, client-to-server only.
3. Deterministic loss, server-to-client only.
4. Deterministic loss in both directions.
5. Optionally, repeat with the existing 2% random network-loss tool as a
   separate realistic-load test, not as a substitute for deterministic loss.

Run the clean matrix first. Repeat it with the matching instrumented builds
for diagnostics, not as a replacement for the clean results. Run combinations
sequentially, not concurrently, and alternate baseline/branch order across
repeats to reduce systematic bias.

Multi-client tests are for **server scaling and correlated loss**, not for
measuring the per-client cost of interpolation. One client is enough to
measure client-side concealment: each client receives one mixed stream from
the server, not separate streams for every musician. Use the four-pair matrix
above for the small setup; the full-load comparison can be limited to
`main`/`main` versus `branch`/`branch`.

### Step 4: channel-level timing tests (complete)

The original implementation and the current-branch fade-in rework are
complete. See [rework item 4](#fade-in-rework-for-steps-15) and the
[January evidence](#step-4-fade-in-rework-evidence) for the explicit recovery
cases and the current/default versus legacy test paths.

This step adds comparable QtTest timing coverage; it does not add production
instrumentation or run the executable matrix. The original
[QtTest harness](../tst_rawaudio.cpp) tested behaviour only; the original
Step 4 had eight branch-specific behaviour cases, three shared receive tests
and 52 timing rows. The fade revision adds four branch-specific tests
described above. The fixture preallocates its packet and receive buffers and
initialises a fixed four-frame jitter buffer. The existing
[qmake project](../rawaudio.pro) is available on the pinned branch revision
`21f223aca84b787b179753817a9c7a8ffd6810d3`, but the pinned `main` revision
`bd8d053231096383f45b8700c796b5cc534de0b3` has no `test/` tree. It also
lacks `CChannel::ProcessRawAudio()` and `CNetBuf::PeekNextValid()`.
Do not assume the current harness can compile unchanged on `main`.

- Keep the production sources for each revision separate. Overlay only the
  test project and harness sources into an isolated baseline checkout, not
  production files. Prefer a common timing test source that builds on both
  revisions, with a test-only adapter for their different loss paths; either
  gate the existing branch-only Qt tests explicitly or put them in a separate
  test target. Do not add a new helper to baseline production merely to make
  the benchmark compile.
- The common public boundary is `CChannel::GetData()` followed by the
  receive-side raw processing. On pinned `main`, both
  [client](https://github.com/jamulussoftware/jamulus/blob/bd8d053231096383f45b8700c796b5cc534de0b3/src/client.cpp#L1734)
  and
  [server](https://github.com/jamulussoftware/jamulus/blob/bd8d053231096383f45b8700c796b5cc534de0b3/src/server.cpp#L1010)
  copy valid raw PCM and explicitly zero-fill a missing frame. The branch
  calls [ProcessRawAudio()](../../src/channel.cpp#L661) after `GetData()`
  in both paths; it copies valid data and interpolates missing data using
  the previous output and, when valid, the next buffered frame. A test-only
  baseline adapter should reproduce its `memcpy`/`memset` boundary, not
  call a branch-only function or time only `GetData()`.
- Preallocate packet, receive and output buffers and packet patterns outside
  the timed region. The channel's `GetData()` acquires a per-channel mutex
  and invokes `CNetBufWithStats::Get()`, which updates simulation buffers;
  keep that shared work in both variants and do not silently substitute a
  bare `CNetBuf`. Set `iAudioFrameSizeSamples` explicitly to 64 or 128 in
  the fixture: `CChannel` defaults it to 128 and `GetData()` subtracts it
  from the connection timeout. Reset that timeout outside timing and assert
  that each measured call is still connected; otherwise long runs can drift
  into `GS_CHAN_NOT_CONNECTED`. Keep buffer size fixed and `bDoAutoSockBufSize`
  disabled; automatic resizing is a separate diagnostic case.
- Explicitly arrange `Put()` and `Get()` order. In sequence mode, a failed
  `Get()` advances the get position; the branch's `PeekNextValid()` then
  sees the next frame if it was already put. Thus “next buffered” and “next
  unavailable” must use distinct, asserted setups, not a generic loss flag.
  In legacy mode, an empty buffer does not provide look-ahead; the branch
  can still interpolate from the previous output towards zero, whereas the
  baseline immediately fills silence. Cover 64/128 samples and mono/stereo
  for each case; record the network frame size and audio channels separately.
- For simultaneous loss on several clients, a Step 4 fixture can exercise
  separate channel objects with a coordinated schedule. Do not present that
  as server-global mutex contention or scheduling evidence: those belong to
  Step 5/9. Likewise, the mixed raw/Opus executable control belongs to
  Step 10; keep this focused harness raw-only unless a separate control is
  explicitly added.
- Use a monotonic clock (C++11 `std::chrono::steady_clock`), warm up, and
  retain individual nanosecond samples in preallocated storage; Qt's
  `QBENCHMARK` alone is not a substitute for individual samples. Keep
  Qt assertions, logging and result formatting outside the timed region;
  verify output and the actual case before/after timing, not on every timed
  iteration. Report sample count, p99, p99.9 and maximum plus the applicable
  1.333 ms / 2.667 ms reference. These channel tests cannot establish
  whole-endpoint deadline acceptance or every-frame behaviour; that belongs
  to the later clean matrix. Record commands, revisions and output paths for
  both builds, including failures; see the timing evidence below.

#### Adapter implementation and evidence (2026-12-27)

The [test-only receive boundary](../rawaudio_receive.h) calls `CChannel::GetData()`
and then, for `CONFIG+=rawaudio_baseline`, copies raw PCM with `memcpy` or
zero-fills missing frames with `memset`, matching the pinned baseline client
and server. The default calls `CChannel::ProcessRawAudio()` on the branch.
The explicit baseline option also gates the eight branch-only tests. The three
shared QtTests check copying, a missing frame with the next frame either
buffered or unavailable, and legacy mode without sequence numbers, in mono
and stereo at 64 and 128 samples. The baseline adapter is also tested against
the branch checkout to confirm it selects silence rather than interpolation.
No production files were changed. At this adapter-only stage no timing
samples were collected; the subsequent timing run below collected and
retained them.

The build used Qt 6.11.2 and GCC 15.2.0. From the repository root, the
following commands retain the output under `build/packet-loss-timing/`:

```sh
repo=$PWD
run=$repo/build/packet-loss-timing/runs/step4-adapter-20261227
main=$repo/build/packet-loss-timing/sources/step1-20261221/main
branch=$repo/build/packet-loss-timing/sources/step1-20261221/branch
mkdir -p "$main/test" "$run/branch" "$run/main" "$run/branch-baseline" "$run/pinned-branch"
cp test/rawaudio.pro test/tst_rawaudio.cpp test/rawaudio_receive.h "$main/test/"
cp test/rawaudio.pro test/tst_rawaudio.cpp test/rawaudio_receive.h "$branch/test/"
(cd "$run/branch" && qmake "$repo/test/rawaudio.pro" CONFIG+=release && make -j2 > build.log 2>&1 && ./rawaudio-test > test.log 2>&1)
(cd "$run/main" && qmake "$main/test/rawaudio.pro" CONFIG+=release CONFIG+=rawaudio_baseline && make -j2 > build.log 2>&1 && ./rawaudio-test > test.log 2>&1)
(cd "$run/branch-baseline" && qmake "$repo/test/rawaudio.pro" CONFIG+=release CONFIG+=rawaudio_baseline && make -j2 > build.log 2>&1 && ./rawaudio-test > test.log 2>&1)
(cd "$run/pinned-branch" && qmake "$branch/test/rawaudio.pro" CONFIG+=release && make -j2 > build.log 2>&1 && ./rawaudio-test > test.log 2>&1)
clang-format --dry-run --Werror test/rawaudio_receive.h test/tst_rawaudio.cpp
git diff --check
```

The current and pinned branch each passed 13 QtTest entries (11 tests plus
setup/cleanup); the pinned baseline passed 5 (3 tests plus setup/cleanup),
as did the baseline adapter on the current branch. The pinned branch result
is retained under `pinned-branch/`. The two initial branch build invocations
used an incorrect relative project path (`../../../../test/rawaudio.pro`);
they failed before building, and were corrected to the absolute paths shown
above. The only compiler warning observed was Qt 6 deprecating
`QLibraryInfo::location()` in `src/util.cpp`.

#### Timing implementation and evidence (2026-12-27)

The QtTest `Timing` data covers all 13 scenarios: no loss; single loss with
and without next-frame look-ahead; alternating loss; bursts of 2, 3 and 5;
12-frame sustained outage; coordinated loss on four channel objects;
reordering, delay and sequence wrap; near-empty and full jitter buffers; and
legacy mode without sequence numbers. Every scenario covers 64/128 samples and
mono/stereo. The fixed jitter size is four frames and automatic resizing is
disabled. The near-empty case queues one frame in sequence mode; the full
case uses legacy mode and verifies that an extra `Put()` is rejected when all
four frames are queued. The four simultaneous channels are driven sequentially
with identical schedules: this does not measure server-global contention or
thread scheduling.

The timing boundary is `CChannel::GetData()` plus receive-side processing via
the adapter, including the real per-channel mutex and `CNetBufWithStats`.
`std::chrono::steady_clock` brackets that call only; packet setup, assertions,
file I/O and result formatting are outside it. Each row warms up 128 cycles
and records 1,024 receive calls per channel (4,096 samples for simultaneous
loss). The output files are `rawaudio-timing-<case>-<samples>-<channels>.jsonl`
in the binary's working directory. They contain monotonic timestamp,
nanosecond duration, deadline, overrun flag, frame, 8-bit sequence, client,
case, frame size, audio channels, jitter size, status and next-frame flag.
Qt logs sample count, present/missing counts, look-ahead count, p99, p99.9,
maximum and overrun count. The percentiles use nearest rank. The reference
deadlines are 1,333,333 ns at 64 samples and 2,666,666 ns at 128.
The timestamp is `steady_clock::now().time_since_epoch()`, not wall time;
`frame` includes warm-up, so measured samples begin at 128. The logged
present/missing counts exclude warm-up; Qt still checks all statuses.
An overrun is reported, not a failing Qt assertion: the channel test is
diagnostic and does not implement whole-endpoint acceptance.
In the JSONL, `status` and `next_buffered` are the scheduled expectations:
Qt checks the actual `EGetDataStat` against the former outside the timed
region and verifies PCM at designated warm-up and final frames. The latter
records whether the fixture queued the next frame before the receive call;
it is not an independent production-buffer probe. `sequence` is the
expected get-frame index modulo 256, not an observed UDP counter.

The following commands use the same pinned production revisions as Step 1;
the checkout overlays are test files only. Run baseline and branch
sequentially so the timing runs do not compete:

```sh
repo=$PWD
run=$repo/build/packet-loss-timing/runs/step4-timing-20261227
main=$repo/build/packet-loss-timing/sources/step1-20261221/main
branch=$repo/build/packet-loss-timing/sources/step1-20261221/branch
mkdir -p "$main/test" "$run/main" "$run/branch"
cp test/rawaudio.pro test/tst_rawaudio.cpp test/rawaudio_receive.h "$main/test/"
cp test/rawaudio.pro test/tst_rawaudio.cpp test/rawaudio_receive.h "$branch/test/"
(cd "$run/main" && qmake "$main/test/rawaudio.pro" CONFIG+=release CONFIG+=rawaudio_baseline > configure.log 2>&1 && make -j2 > build.log 2>&1 && ./rawaudio-test > test.log 2>&1)
(cd "$run/branch" && qmake "$branch/test/rawaudio.pro" CONFIG+=release > configure.log 2>&1 && make -j2 > build.log 2>&1 && ./rawaudio-test > test.log 2>&1)
clang-format --dry-run --Werror test/rawaudio_receive.h test/tst_rawaudio.cpp
git diff --check
```

Both focused runs passed: baseline 57 entries (3 receive tests, 52 timing
rows and setup/cleanup); branch 65 entries (the same plus 8 branch-only
tests). Independent Python verification read all 52 JSONL files per revision
and confirmed 65,536 samples each, required field types and values, deadline
calculations, 255-to-0 wrap, the four simultaneous client IDs and the logged
nearest-rank percentiles. No channel duration exceeded its reference deadline
in these runs; this is not evidence of whole-endpoint scheduling or of
every-frame acceptance. The retained
`test.log`, `build.log` and timing JSONL files are under
`build/packet-loss-timing/runs/step4-timing-20261227/{main,branch}/`.
Only Linux with Qt 6.11.2 was exercised; Qt 5, other platforms, instrumented
variants, the executable matrix, automatic resizing and mixed raw/Opus were
not run. Instrumented variants are Step 5, not a Step 4 prerequisite.

To reproduce the independent evidence check from the repository root:

```sh
python3 - <<'PY'
import json, math, re
from pathlib import Path
root = Path("build/packet-loss-timing/runs/step4-timing-20261227")
for revision in ("main", "branch"):
    folder = root / revision
    summaries = {}
    for line in (folder / "test.log").read_text().splitlines():
        if "timing case=" in line:
            fields = dict(re.findall(r"([\w.]+)=(\S+)", line))
            summaries[(fields["case"], int(fields["samples"]), int(fields["channels"]))] = fields
    files = sorted(folder.glob("rawaudio-timing-*.jsonl"))
    assert len(files) == len(summaries) == 52
    total = 0
    for file in files:
        rows = [json.loads(line) for line in file.read_text().splitlines()]
        first = rows[0]
        key = (first["case"], first["network_frame_samples"], first["audio_channels"])
        summary = summaries[key]
        values = sorted(row["duration_ns"] for row in rows)
        assert len(rows) == int(summary["count"]) == (4096 if key[0] == "simultaneous" else 1024)
        assert all(r["network_frame_samples"] in (64, 128) and r["audio_channels"] in (1, 2)
                   and r["jitter_frames"] == 4 and r["timestamp_ns"] > 0 and r["duration_ns"] >= 0
                   and r["deadline_ns"] == r["network_frame_samples"] * 1000000000 // 48000
                   and r["overrun"] == (r["duration_ns"] > r["deadline_ns"]) for r in rows)
        for name, field, value in (("present", "status", "ok"), ("missing", "status", "underrun"),
                                   ("look_ahead", "next_buffered", True), ("overruns", "overrun", True)):
            assert sum(r[field] == value for r in rows) == int(summary[name])
        for name, numerator, denominator in (("p99_ns", 99, 100), ("p99.9_ns", 999, 1000)):
            assert values[math.ceil(len(values) * numerator / denominator) - 1] == int(summary[name])
        assert values[-1] == int(summary["max_ns"])
        if key[0] == "reorder-delay-wrap":
            assert {255, 0}.issubset({r["sequence"] for r in rows})
        if key[0] == "simultaneous":
            assert {r["client"] for r in rows} == {0, 1, 2, 3}
        total += len(rows)
    assert total == 65536
    print(f"{revision}: {len(files)} scenarios, {total} samples; evidence verified")
PY
```

The first test run failed only the four reorder rows on each revision; an
excerpt is retained as `attempt1.log` in that run directory. Moving the
jitter window backwards for the delayed packet invalidates the get-position
slot, discarding an earlier queued packet there. The second run explicitly
asserted that loss and its PCM on both revisions and passed. This is a
buffer-window consequence, not a new production change. The first run's
full log was overwritten by the successful rerun; only the excerpt survives.
The earlier adapter runs used two incorrect relative project paths that
failed before compilation; the commands above use absolute paths instead.

#### Step 4 fade-in rework evidence

The current/default [receive adapter](../rawaudio_receive.h) now calls
`CChannel::ProcessRawAudio()` and applies `FadeInRawAudio()` on its flag
unconditionally; no fade feature/test flag is passed to qmake. The
[explicit legacy adapter](../rawaudio_receive_legacy.h) preserves the
historical `void` API and no fade, and is selected only by
`CONFIG+=rawaudio_legacy`. The current-only fade flag/reset tests are
explicitly skipped on that historical revision; the shared recovery PCM test
runs there and asserts un-faded recovery. The baseline still selects the
test-only silence adapter with `CONFIG+=rawaudio_baseline`.

[QtTest](../tst_rawaudio.cpp) adds `RecoveryPcm()` and five timing scenarios:
alternating, bursts of 2/3/5 and sustained loss, each with the last missing
frame's next frame unavailable; the original buffered controls are retained.
The recovery test checks adjacent PCM for every frame across two full
schedule periods, including the first received frame (no extra frame), all
16 fade samples (and the remaining full-level samples), and subsequent
ordinary frames. It covers mono/stereo at 64/128 and checks single, buffered
and unavailable alternating/burst/sustained schedules, and legacy mode
without sequence numbers. The baseline is silent for loss and copies the
first recovered frame unchanged; the pre-fade branch interpolates to zero
and copies recovery unchanged; the current branch fades that recovery only
when the preceding missing frame ended in silence. The reset/disable and
transport-change tests also passed on the current branch. The new timing
rows retain `fade_opportunity`: it is scheduled evidence, not an application
probe or a claim that the historical branch faded. The expected PCM history
now tracks the preceding frame's actual scheduled output, including
consecutive concealment, rather than treating every missing frame as if its
preceding frame were raw.

Run from the repository root (the baseline/legacy checkouts are isolated;
only the four test files are overlaid):

```sh
repo=$PWD
run=$repo/build/packet-loss-timing/runs/fade-step4-final-20270101
historical=$repo/build/packet-loss-timing/sources/step1-20261221
clean=$repo/build/packet-loss-timing/sources/fade-clean-20270101
mkdir -p "$run/current" "$run/pre-fade" "$run/main" "$run/pinned-main"
mkdir -p "$historical/main/test" "$historical/branch/test" "$clean/main/test"
cp test/rawaudio.pro test/tst_rawaudio.cpp test/rawaudio_receive.h test/rawaudio_receive_legacy.h "$historical/main/test/"
cp test/rawaudio.pro test/tst_rawaudio.cpp test/rawaudio_receive.h test/rawaudio_receive_legacy.h "$historical/branch/test/"
cp test/rawaudio.pro test/tst_rawaudio.cpp test/rawaudio_receive.h test/rawaudio_receive_legacy.h "$clean/main/test/"
(cd "$run/current" && qmake "$repo/test/rawaudio.pro" CONFIG+=release > configure.log 2>&1 && make -j2 > build.log 2>&1 && ./rawaudio-test > test.log 2>&1)
(cd "$run/pre-fade" && qmake "$historical/branch/test/rawaudio.pro" CONFIG+=release CONFIG+=rawaudio_legacy > configure.log 2>&1 && make -j2 > build.log 2>&1 && ./rawaudio-test > test.log 2>&1)
(cd "$run/main" && qmake "$clean/main/test/rawaudio.pro" CONFIG+=release CONFIG+=rawaudio_baseline > configure.log 2>&1 && make -j2 > build.log 2>&1 && ./rawaudio-test > test.log 2>&1)
(cd "$run/pinned-main" && qmake "$historical/main/test/rawaudio.pro" CONFIG+=release CONFIG+=rawaudio_baseline > configure.log 2>&1 && make -j2 > build.log 2>&1 && ./rawaudio-test > test.log 2>&1)
clang-format --dry-run --Werror test/rawaudio_receive.h test/rawaudio_receive_legacy.h test/tst_rawaudio.cpp
git diff --check
python3 -m unittest discover -s test/packet-loss-timing -p 'test_*.py'
```

| Output directory | Application revision | QtTest | Maximum 64 ns | Maximum 128 ns |
| --- | --- | --- | ---: | ---: |
| `current/` | `e23e0602a89b9a7917ce6f72cadfb37d151451dc` | 90 passed | 21,293 | 15,891 |
| `pre-fade/` | `21f223aca84b787b179753817a9c7a8ffd6810d3` | 86 passed, 4 explicitly skipped | 16,428 | 18,476 |
| `main/` | `58f5ab290dc5bc3458dff754789bf7ad810575e9` | 78 passed | 313 | 4,814 |
| `pinned-main/` | `bd8d053231096383f45b8700c796b5cc534de0b3` | 78 passed | 4,831 | 56,791 |

The current checkout was `47cf68f730638758dc51646b7f124d9b6e55f78a`
plus uncommitted Step 4 harness/plan changes; production files were
unchanged from `e23e0602`. All runs used Qt 6.11.2 release, GCC 15.2.0 on
Linux. Independent Python verification retained in `verification.log`
checked 72 JSONL files and 86,016 samples for **each** revision, including
field types/ranges, status and look-ahead counts, fade opportunity counts,
deadlines, wrap, client IDs, and nearest-rank p99/p99.9/maxima from Qt's
summaries. No reference deadline was exceeded (64: 1,333,333 ns; 128:
2,666,666 ns). For each mono/stereo/size combination the unavailable single,
burst 2/3/5 and sustained schedules had 64 fade opportunities each;
alternating-unavailable had 448, legacy no-sequence had 192, and the
buffered controls had zero. The `reorder-delay-wrap` second loss (after the
buffered frame was invalidated) also had 64; that is not a UDP-loss claim.
Each timing row retained 1,024 receives except simultaneous loss (4,096
across four channels), with 128 warm-up cycles. The 41 Python tooling tests
passed; clang-format and `git diff --check` passed. The only remaining
compiler warning was the existing Qt 6 `QLibraryInfo::location()` deprecation
in `src/util.cpp`. An earlier passing run `fade-step4-20270101` retained
test-only division-by-zero warnings in the legacy/baseline variants; the
safe zero-fade denominator was fixed and the final output above is from a
fresh ID. No Qt 5, other platform or real device was exercised. The channel
fixture is not evidence for whole-endpoint timing, server timer conversion
or recorder ordering; Step 5 still has its own rework.

To repeat the independent counts and fade-schedule check:

```sh
python3 - <<'PY'
import json, re
from pathlib import Path
root = Path('build/packet-loss-timing/runs/fade-step4-final-20270101')
for name in ('current', 'pre-fade', 'main', 'pinned-main'):
    folder = root / name
    files = sorted(folder.glob('rawaudio-timing-*.jsonl'))
    assert len(files) == 72
    assert sum(len(f.read_text().splitlines()) for f in files) == 86016
    for file in files:
        rows = [json.loads(line) for line in file.read_text().splitlines()]
        summary = next(line for line in (folder / 'test.log').read_text().splitlines() if f"timing case={rows[0]['case']} samples={rows[0]['network_frame_samples']} channels={rows[0]['audio_channels']} " in line)
        fields = dict(re.findall(r'([\w.]+)=(\S+)', summary))
        assert sum(r['fade_opportunity'] for r in rows) == int(fields['fade_opportunities'])
        assert all(not a['next_buffered'] and a['status'] == 'underrun' for a, b in zip(rows, rows[1:]) if b['fade_opportunity'])
        assert all(r['status'] == 'ok' for r in rows if r['fade_opportunity'])
        assert not any(r['overrun'] for r in rows)
    print(name, 'verified')
PY
```

### Step 5: comparable executable instrumentation (complete)

The original implementation and historical calibration are complete; the
fade-in rework is complete. See [rework item 5](#fade-in-rework-for-steps-15)
and [January evidence](#step-5-fade-in-rework-evidence).

Implement only Step 5 in this turn. Its output is a reproducible build mode
and calibration evidence, not the Step 6 matrix runner or a claim of
whole-endpoint acceptance. Reuse [Step 4's timing boundary](#step-4-channel-level-timing-tests-complete),
[the build helper](build.py) and [the smoke setup](smoke.py); do not
retime the QtTest as a substitute for this step. The
[unit-testing PR](https://github.com/jamulussoftware/jamulus/pull/3828)
offers QtTest/Python and evidence-collection patterns, not a real
client/server timing harness; use the existing Python tests and retain
machine-readable evidence here.

1. **Make the build mode reproducible.** Extend `build.py` with an explicit
   instrumented mode and separate build ID; keep the clean mode unchanged.
   For the original comparison pin `--main bd8d053231096383f45b8700c796b5cc534de0b3`
   and `--branch 21f223aca84b787b179753817a9c7a8ffd6810d3`.
   For fade-in rework use the current production pin from the checklist and
   the matching fresh clean build; do not reuse that old branch as current.
   Use new isolated checkouts, not the clean Step 1 sources;
   the helper currently rejects tracked modifications, so make the overlay
   explicit and validate it rather than disabling that guard. The overlay
   must be sourced from the tooling checkout and applied identically to both
   pinned revisions; it must not change feature behaviour or require
   `CChannel::ProcessRawAudio()` on the baseline. Preserve application
   revisions separately from the tooling revision and overlay hashes, and
   record the exact command, compiler, Qt version and build logs. Build
   `main-instrumented` and `branch-instrumented` with client and server
   support; `base-instrumented` is needed only if selecting a divergent
   baseline. Keep the clean executable names and their existing users
   compatible; if instrumented runs need to reuse `smoke.py`/`loss.py`,
   provide a selector that still resolves `main`/`branch` for clean builds.
   The manifest must identify probe mode, binary paths and whether startup
   passed for each instrumented binary in both modes.

2. **Add one shared, opt-in probe implementation.** Put the probe sources in
   `test/packet-loss-timing/`, and add a named qmake configuration, e.g.
   `CONFIG+=packet_loss_timing`, to include them in the isolated builds
   without changing clean builds. The probe must compile out when disabled.
   Use `std::chrono::steady_clock`, a bounded preallocated store and
   lock-free hand-off if needed; no allocation, file I/O, logging or
   synchronous output on any hot path. Drain/flush outside callbacks (e.g.
   on a separate thread or at shutdown); a full store must not silently
   discard callbacks or block the audio thread. Record a separate count of
   dropped diagnostic samples and report it as incomplete; for whole-callback
   acceptance, retain every callback or fail the run explicitly. Preallocate
   before measurement and provide a runtime output path, plus disabled and
   probe-only modes to separate binary/branch overhead from active recording.
   Ensure clean and instrumented builds use the same compiler flags apart
   from the explicit probe switch; do not add timing flags only to one
   revision. Keep API and build machinery testable; add focused tests for
   capture modes, overflow, deadlines and output fields.

3. **Place comparable boundaries in both revisions.** Use the same names and
   strategy on both endpoints and versions; preserve return paths and avoid
   adding a branch-only call to the baseline. The pinned baseline and branch
   both have the following boundaries:

   | Probe | Boundary | Required evidence |
   | --- | --- | --- |
   | Client `callback` | `CClient::AudioCallback()` in [client.cpp](../../src/client.cpp#L1539), which calls `ProcessSndCrdAudioData()` | Every entry, duration and start-to-start interval; record device buffer samples and deadline |
   | Client `jack-callback` | The Linux JACK entry `CSound::process()` in [sound.cpp](../../src/sound/jack/sound.cpp#L360), including its callback mutex and conversion around the application callback | Every entry, duration and start-to-start interval; use the JACK frame count for its deadline; separately retain driver errors/underruns/overruns where observable. Keep this distinct from the application callback so nested spans are not added together |
   | Client `get-data` and `receive-raw` | In `ProcessAudioDataIntern()`: `Channel.GetData()` and then the raw receive branch, spanning the baseline's copy/zero-fill or the branch's `ProcessRawAudio()` call | Label status, and time only the raw branch for `receive-raw`; use the same end boundary, before subsequent processing; record an `Opus`/`raw` label if useful for controls |
   | Server `callback` | `CServer::OnTimer()` in [server.cpp](../../src/server.cpp#L653), including the global-mutex acquisition and both thread-pool waits | Every entry, duration and start-to-start interval; use the actual server cycle and record thread mode and connected-client count |
   | Server `get-data` and `receive-raw` | In `DecodeReceiveData()`: per-channel `GetData()` and the raw receive branch, spanning copy/zero-fill or `ProcessRawAudio()` | Tag channel ID and status; skip non-raw decoding for `receive-raw`; include the real channel mutex but do not wrap the whole decode phase as `receive-raw` |

   For `get-data` and `receive-raw`, use separate adjacent spans if possible:
   the former ends immediately after `GetData()`; the latter starts immediately
   before raw processing and ends after it. Do not include the intervening
   status/codec handling in either span. Where it is impossible to retain
   that boundary on a pinned revision, report the exact common span instead
   and do not call it equivalent. The server's `GetData()` and processing
   may execute in the timer thread or a pool worker; record thread context
   where useful. The global `Mutex` is held across decode in `OnTimer()`;
   `PutAudioData()` also takes it on the server side, while `GetData()` and
   the branch's look-ahead take the channel's `MutexSocketBuf`. Label these
   separately; do not attribute all mutex waiting to look-ahead.
   An optional branch-only `ProcessRawAudio()`/look-ahead probe is diagnostic
   only and must not enter a baseline comparison. It is not a prerequisite.

4. **Calibrate the probes and compare clean versus instrumented.** Add a
   small, repeatable calibration command, reusing the Step 2 real
   client/server and JACK setup if needed. Record at least:
   - A standalone probe-only benchmark (no production work): disabled
     versus active recording, including clock reads, storage and drain
     overhead; retain sample count, p99, p99.9 and maximum plus command.
   - Connected no-loss runs for both clean and instrumented variants on both
     pinned revisions, sequentially, with matched settings and at least
     64 samples; record raw negotiation, verified signal and teardown. A
     matched short loss calibration (e.g. the Step 3 single loss in each
     direction) is recommended to exercise look-ahead/lock contention and
     the loss-status fields; it is not the full matrix. Report it separately
     if not run. If an external observer can measure clean callback timing
     without a production probe, retain it; otherwise explicitly state that
     the clean comparison uses the existing common test boundary/external
     diagnostics, and do not claim clean callback percentiles from an
     instrumented binary. Use the [Step 4 fixture](#timing-implementation-and-evidence-2026-12-27)
     for a comparable channel boundary if useful; its samples are not
     whole-endpoint evidence.
   - A bounded concurrent receive workload to expose channel-mutex contention
     (client receive and simultaneous arrivals at the server). Do not claim
     the global server mutex is measured by a sequential QtTest. If no
     contention is observable, record the workload, sample count and
     limitation rather than inferring zero contention.
   - Check the probe's own overhead against the external/clean observations.
     If an instrumented build misses a deadline that the clean build does
     not, investigate the probe before attributing it to interpolation.
     Record which measurements were unavailable or incomplete, and do not
     claim the comparison passed if there is no comparable clean evidence.

5. **Verify and hand off.** Run the focused Python tests, formatter checks
   and `git diff --check`; run the actual instrumented builds and startup
   checks, and retain failed attempts. For a connected calibration, use a
   unique `run-id`; record evidence under `runs/<run-id>/` (Step 5 can use
   its own `calibration/` subdirectory, but must retain commands, manifests,
   raw samples and summaries). Record the actual 64/128-sample cycle
   (1,333,333 / 2,666,666 ns at 48 kHz), distinguish callback duration from
   interval, and report p99, p99.9, maximum, overrun count and sample count
   for each probe plus expected/observed callback counts. Verify that all
   whole callbacks were retained (or explicitly mark the run incomplete),
   that no probe writes on the hot path, and that clean and instrumented
   results are labelled separately. Compare each revision's instrumented
   output with its clean control, and explain any difference, including any
   added contention, or mark it unresolved. No Step 6 tooling or full matrix
   is required; record the commands, paths and blockers in this plan and
   mark Step 5 complete only once these criteria pass.

#### Points 1/2 implementation and hand-off (2026-12-27)

The [build helper](build.py) now accepts `--mode instrumented`. It creates
new isolated checkouts, copies a root qmake wrapper and the probe files from
the tooling checkout, validates SHA-256 hashes and rejects unexpected tracked
or untracked checkout changes, and names the outputs `main-instrumented` and
`branch-instrumented`. The wrapper includes the pinned revision's unchanged
`Jamulus.pro`, then conditionally includes [probe.pri](probe.pri) for
`CONFIG+=packet_loss_timing`. The clean command, names and selector remain
unchanged. The smoke and loss scripts accept `--instrumented` explicitly.
The manifest records application revisions separately from the tooling HEAD,
working-tree status, overlay hashes, binaries, compiler, Qt and startup.
Use a fresh build ID if overlay hashes change; a retry with a different
overlay is rejected, not silently mixed.

The shared [probe API](probe.h) compiles out without `PACKET_LOSS_TIMING`.
With the instrumented build, `JAMULUS_PACKET_LOSS_PROBE` defaults to
`disabled`; `probe-only` reads the monotonic clock and tracks callback
intervals without recording, and `record` also stores samples. Only `record`
increments `seen`/`retained`; disabled and probe-only do not provide expected
callback counts. `callback` and `jack-callback` have separate previous-start
state per endpoint; their first interval is zero. `get-data` and
`receive-raw` always have interval zero. `overrun` compares duration with
the supplied deadline; `interval_overrun` compares start-to-start interval
with it separately. Recording
requires `JAMULUS_PACKET_LOSS_PROBE_OUTPUT=/absolute/path/timing.jsonl`;
the parent directory must exist and be writable. The recorder
initialises before `main()`, preallocates a 262,144-slot bounded ring, and
drains outside callbacks on a separate thread, plus at shutdown. Hot calls
use atomic operations and the steady clock only; they perform no allocation,
file I/O or logging. Ring overflow never blocks and increments separate
sample and whole-callback drop counters; `dropped_callbacks` combines
`callback` and `jack-callback`, while `seen` and `retained` are separate
per probe. The matching
`timing.jsonl.status.json` records completeness and per-probe seen/retained
counts; `retained` counts acceptance into the ring, not proof of disk writes
when an output failure is reported. Check completeness and the JSONL together.
Overflow is also reported on stderr at shutdown. The API provides
separate `callback`, `jack-callback`, `get-data` and `receive-raw` labels;
the status is an integer (`-1` for unknown), with codec and context fields.
Thread ID/mode and connected-client count are supplied by the caller; the
probe does not discover them itself.
The standalone [C++ test](probe_test.cpp) and [Python runner](test_probe.py)
exercise disabled, probe-only, active recording, overflow, ring wrap,
concurrent producers, deadlines and JSONL fields. They do not establish
probe overhead or application callback timing. The concurrency test submits
4,000 `get-data` samples from four threads to a direct recorder instance;
it does not exercise the server's global mutex or channel mutex.

Commands from the repository root:

```sh
python3 test/packet-loss-timing/build.py build --mode instrumented --build-id step5-20261227 --main bd8d053231096383f45b8700c796b5cc534de0b3 --branch 21f223aca84b787b179753817a9c7a8ffd6810d3 --jobs 2
python3 test/packet-loss-timing/build.py check --build-id step5-20261227 --dummy-pipewire
python3 -m unittest discover -s test/packet-loss-timing -p 'test_*.py'
pylint test/packet-loss-timing/build.py test/packet-loss-timing/smoke.py test/packet-loss-timing/loss.py test/packet-loss-timing/test_build.py test/packet-loss-timing/test_probe.py
clang-format --dry-run --Werror test/packet-loss-timing/probe.h test/packet-loss-timing/probe.cpp test/packet-loss-timing/probe_test.cpp
git diff --check
```

The build used Linux x86_64, GCC 15.2.0, Qt 6.11.2 and JACK 1.9.22;
`-DPACKET_LOSS_TIMING` is the only added probe compiler flag. Build logs
are `build/packet-loss-timing/runs/step5-20261227/{main,branch}-instrumented-build.log`;
the manifest is in that directory. Binaries are
`build/packet-loss-timing/bins/step5-20261227/{main,branch}-instrumented`.
The build passed at `2026-12-27T14:22:43Z`; startup passed at
`2026-12-27T14:23:17Z`. The focused suite passed 29 tests; the Python
runner compiles the probe fixture twice with `-std=c++11 -O2 -Wall -Wextra
-Werror -pthread`, with and without `-DPACKET_LOSS_TIMING`. The first
compilation failed because standard-library includes had been placed inside
the `PacketLossTiming` namespace; moving them above the namespace fixed it.
The standalone Python runner now surfaces compiler output on failure.
An early startup invocation while `branch-instrumented` was still compiling
was rejected before starting either process; it did not create `startup.json`.
The retry passed client and server startup for both instrumented binaries;
`startup.json` and the manifest's `startup` field retain all four results.
At this points 1/2 hand-off the probe had no production call sites;
points 3–5 were implemented subsequently (see below). No clean executable
was rebuilt or rerun in this points 1/2 turn; no connected instrumented
smoke or loss run was performed then. The default-disabled instrumented
build is not evidence of clean callback timing or of whole-endpoint acceptance.

The manifest records these overlay hashes for this build:

| Overlay target | SHA-256 |
| --- | --- |
| `packet-loss-timing.pro` | `de095a51e814ed3a53cd55d1aaa4be15d15c133d251851163f6aecf68e1a1eed` |
| `test/packet-loss-timing/probe.pri` | `5fd0d187bcb9a39e22f3c88af40c7308fbc3d4cc98c09f8670bd49e0b76c0cd5` |
| `test/packet-loss-timing/probe.h` | `f4e96be529195226d800dc191b7a4d35385ce0e788e3d1aecf7d25a2adf89f81` |
| `test/packet-loss-timing/probe.cpp` | `8c8553413cb64527daa42332eab6452993876487ecdc25d9837a50a76455d5de` |

#### Points 3–5 implementation and evidence (2026-12-27)

The [production overlay](production.py) applies exactly three tracked source
edits to each isolated pinned checkout: `src/client.cpp`, `src/server.cpp` and
`src/sound/jack/sound.cpp`. The tracked edits are validated against the
original revision and are not applied to the clean builds. The baseline's raw
copy/zero-fill and branch's `ProcessRawAudio()` are preserved; the adjacent
receive spans end immediately after `GetData()` and immediately after raw
processing. `get-data` records the actual `EGetDataStat` and codec. The
server's raw span is skipped for Opus and for disconnected channels. The
outer JACK span includes the callback mutex and conversion; the application
callback is separately labelled and is not added to it. Server `callback`
includes global locking and both pool waits; separate `server-mutex` and
`put-audio` spans measure timer and network-side global acquisition. The
channel mutex remains inside `get-data`/`receive-raw`, not `server-mutex`.
Server pool workers are labelled with a thread ID. JACK xrun callbacks are
counted separately in the recorder status. The qmake wrapper removes the
`-dirty` suffix caused by the explicit overlay; the application versions
still contain their pinned short IDs and do not change the clean binaries.

The recorder now publishes status by writing and closing a temporary file
before renaming it to the status path. A prior regular status file is removed
at recording startup so a failed publication cannot leave stale success.
Status-write and publication failures are tested separately, including
failure to open the temporary file and failure to rename it. The standalone
fixture also tests JACK driver-error counting and a repeatable benchmark.

The [calibration runner](calibration.py) runs, in order, standalone disabled,
probe-only and recording modes; connected clean, instrumented-disabled,
instrumented-probe-only and instrumented-record pairs; clean and recorded
four-client contention; and, with `--loss`, a single loss in each direction
on both instrumented revisions. The server is run at 64 samples (`-F`);
contention uses `-T`. Client and server output paths are distinct, as are
extra client paths. The external JACK helper captures frame starts and
intervals; these are external scheduling diagnostics, not clean Jamulus
callback durations. The runner verifies status completeness and expected
whole-callback counts from external JACK starts (client) and timer cadence
(server), plus signal and raw negotiation from the existing smoke/loss
tooling. It retains raw samples and summaries, without implementing Step 6.

For a run outside VS Code, use [calibrate.sh](calibrate.sh):

```sh
cd /home/peter/git/Jamulus-packet-loss-interpolation
bash test/packet-loss-timing/calibrate.sh
```

It creates a unique `step5-calibration-<UTC>-<PID>` run ID, writes all
stdout/stderr to `runner.log`, and emits nothing to the terminal. The
outer status, raw samples and summaries are under
`build/packet-loss-timing/runs/<run-id>/`. `runner.txt` records the ID and
command; `exit.txt` is published on completion and contains the exit code
and finish time. Exit 0 means the runner passed; 1 means it reported a
failure; 2 means setup failed (for example, an existing explicit ID).
An explicit ID is optional: `bash test/packet-loss-timing/calibrate.sh
--run-id my-run`; `--duration 4` is also supported. The shell script
continues subsequent scenarios after a callback-cadence mismatch so that
both loss directions are still captured, but records the mismatch and exits
non-zero. It does not suppress missing output, dropped samples or other
failures. The earlier `step5-calibration-retry-20261227` is retained; its
main server loss run recorded 4,772 callbacks where cadence predicted 4,773.
The first manual wrapper attempt, `step5-calibration-manual-20261227`,
failed at setup because the wrapper created the run directory and the
Python runner rejected it as already existing; the wrapper now explicitly
marks ownership so that only its parent process may reuse that directory.
The failed attempt was removed before reusing that ID; the same ID was
then rerun successfully outside VS Code. The successful evidence replaced
the failed attempt at that ID; the failure is described here.
The shell test uses a mocked Python process to verify zero stdout/stderr,
log capture and exit-code propagation without competing with timing runs.

Commands from the repository root:

```sh
python3 test/packet-loss-timing/build.py build --mode instrumented --build-id step5-final-20261227 --main bd8d053231096383f45b8700c796b5cc534de0b3 --branch 21f223aca84b787b179753817a9c7a8ffd6810d3 --jobs 2
python3 test/packet-loss-timing/build.py check --build-id step5-final-20261227 --dummy-pipewire
python3 test/packet-loss-timing/calibration.py --run-id step5-calibration-final2-20261227 --instrumented-build-id step5-final-20261227 --dummy-pipewire --duration 4 --loss
python3 test/packet-loss-timing/calibration.py --run-id step5-calibration-final2-20261227 --instrumented-build-id step5-final-20261227 --summarise-existing
./test/packet-loss-timing/calibrate.sh --run-id step5-calibration-manual-20261227
python3 -m unittest discover -s test/packet-loss-timing -p 'test_*.py'
pylint test/packet-loss-timing/build.py test/packet-loss-timing/smoke.py test/packet-loss-timing/loss.py test/packet-loss-timing/production.py test/packet-loss-timing/calibration.py test/packet-loss-timing/test_build.py test/packet-loss-timing/test_probe.py test/packet-loss-timing/test_calibration.py
clang-format --dry-run --Werror test/packet-loss-timing/probe.h test/packet-loss-timing/probe.cpp test/packet-loss-timing/probe_test.cpp
shellcheck test/packet-loss-timing/calibrate.sh
shfmt -d test/packet-loss-timing/calibrate.sh
git diff --check
```

Earlier attempts are retained: `step5-boundaries-20261227` failed because Qt
defines `slots` as a keyword; the probe member was renamed `ring`.
`step5-boundaries2-20261227` then built and passed startup on both revisions.
`step5-calibration-20261227` failed because the new outer runner did not
forward PipeWire's private environment; forwarding it fixed the failure.
`step5-calibration2-20261227` passed clean, disabled, probe-only, recorded
and four-client contention pairs but stopped at loss because `schedule_id`
had not been forwarded to the loss runner; that is fixed.
`step5-calibration-final-20261227` passed those same modes but stopped at loss
because both runners supplied `--frames`; the loss runner now avoids the
duplicate flag. The complete run is `step5-calibration-final2-20261227`.

The manual rerun `step5-calibration-manual-20261227` passed at
`2026-12-27T16:30:23Z` (started `16:28:55Z`), exit 0, with all eight
connected modes passing and no cadence mismatches. The outer `status.json`,
per-pair `calibration.json`, raw timing and loss evidence are retained under
`runs/step5-calibration-manual-20261227/`. No-loss external JACK p99
intervals (clean/disabled/probe-only/record) were
1,442,761/1,442,244/1,441,866/1,441,336 ns on `main` and
1,449,928/1,380,211/1,388,244/1,448,027 ns on `branch`. The external
maximum was 1.50–1.51 ms across those runs, versus approximately 21 ms in
the earlier contention runs. The instrumented no-loss client callback
p99/max was 11,808/85,582 ns (`main`) and 12,061/71,880 ns (`branch`);
the server callback was 12,604/38,020 ns and 16,441/240,971 ns
respectively. Four-client server callback p99/max was 366,843/505,812 ns
(`main`) and 357,098/628,923 ns (`branch`); there were zero duration
overruns in either revision. The raw receive p99/max was 138/4,100 ns
and 413/4,764 ns; `get-data` was 740/21,336 ns and 739/24,875 ns.
The matched single loss passed in both directions on both revisions
(`main`: silence; `branch`: interpolation). Start-to-start intervals
still exceeded the exact 1,333,333 ns deadline in many callbacks; this
is recorded separately from duration. The 64-sample dummy-JACK run
does not establish every-frame acceptance or clean whole-callback timing.

The manual standalone benchmark retained all 16,384 recording samples.
For disabled/probe-only/record, p99/p99.9/max per four-span cycle were
32/41/344 ns, 178/181/335 ns and 324/554/3,499 ns. Explicit drain
p99/max was 228/228 ns, 121/121 ns and 791,997/791,997 ns; recording
finish was 70,728 ns. The drain runs outside callbacks. The manual no-loss
client and server whole-callback counts matched cadence exactly (client
application: 3,013 `main`, 3,012 `branch`; outer JACK: 3,136 each; server:
3,169 `main`, 3,166 `branch`). The corresponding four-client server counts
were 3,718 and 3,713. The `calibration.json` summaries report expected and
observed counts, p99, p99.9, maximum and both duration and interval
overruns for every populated probe; the JSONL retains individual samples.
All recorded endpoint statuses were complete, with zero dropped callbacks
and zero JACK xruns. All 16 pair teardown statuses were 0, including all
extra contention clients. The loss runs verified 22 forwarded controls
client-to-server and 44 server-to-client in each revision/direction.

The manual run used the existing pinned clean build `step1-20261221` and
final instrumented build `step5-final-20261227`; no clean executable was
rebuilt. The tooling checkout was `496b204afb7208d464971295dbec0bd50579eca8`
with uncommitted Step 5 changes. The final focused suite passed 35 tests;
Pylint, clang-format, shellcheck, shfmt and `git diff --check` passed.
The shell wrapper itself was exercised with a mocked process for silence
and exit propagation, and with the real manual run for end-to-end capture.

The earlier retry `step5-calibration-retry-20261227` ran at
`16:01:08Z`–`16:02:23Z` and was stopped after failing the `main` server
cadence check (4,772 observed, 4,773 predicted) in client-to-server loss;
the status is retained and no subsequent loss direction ran there. The
later manual run passed all scenarios. The earlier run's cause was not
diagnosed; it does not establish a missing probe sample or a loss of audio.
The shell runner's continuation option retains cadence failures and exits
non-zero after later scenarios; it does not turn a mismatch into a pass.

The final build passed at `2026-12-27T15:33:53Z`; all four startup checks
passed at `15:44:43Z`. The earlier VS Code calibration passed at `15:47:44Z`.
At `15:57Z` the user reported that the build/test box was under heavy
network load; the outside-VS-Code manual rerun above was requested after
that report.
Do not use these numbers to attribute contention or deadline overruns to
interpolation. The earlier run remains retained for comparison.
The build manifest and startup are under `runs/step5-final-20261227/`;
the standalone raw data, connected and contention logs, loss logs, probe
JSONL and per-pair `calibration.json` are under
`runs/step5-calibration-final2-20261227/`. The outer `status.json` records
the command modes and clean comparison. Linux x86_64, GCC 15.2.0, Qt 6.11.2
and JACK 1.9.22 were used; 64 samples are 1,333,333 ns at 48 kHz. The
standalone benchmark used 4,096 cycles (four spans per cycle); recording
retained all 16,384 samples. Its p99/p99.9/max cycle costs were
33/43/171 ns disabled, 182/210/1,019,449 ns probe-only and
399/689/94,744 ns recording. Explicit standalone drain p99/max was
476/476 ns disabled, 356/356 ns probe-only and 907,458/907,458 ns recording;
the latter is outside the timed callback, not an added hot-path duration.
The recording finish was 126,188 ns. The outliers are retained, not hidden.

Connected no-loss external JACK p99 intervals (clean/disabled/probe-only/
record) were 1,388,143/1,392,402/1,389,166/1,391,140 ns on `main` and
1,385,947/1,380,819/1,387,743/1,415,988 ns on `branch`. The clean p99.9
was 1,414,880 ns on `main` and 1,513,268 ns on `branch`; recording was
1,540,903 ns and 1,495,202 ns respectively. These are external helper
starts, not clean Jamulus callback percentiles. The instrumented client
`callback` p99/p99.9/max was 29,379/51,141/58,674 ns (`main`) and
24,028/40,140/57,900 ns (`branch`); the outer JACK span was
31,566/53,875/63,948 ns and 26,101/42,413/66,910 ns. The instrumented
server callback was 32,749/92,027/773,189 ns and 27,464/127,962/293,750 ns
respectively. There were no duration overruns in these no-loss runs.
Start-to-start intervals did exceed the exact 1,333,333 ns deadline; they
are separate from duration and are retained in each summary. The existing
[Step 4 channel results](#timing-implementation-and-evidence-2026-12-27)
remain the comparable clean channel boundary; they are not whole-callback
evidence. No clean whole-callback percentiles are claimed.

Four real clients, with server `-T`, exercised channel IDs 0–3 and distinct
pool thread IDs. The instrumented server callback had 4 duration overruns
on `main` (max 3,195,175 ns) and 6 on `branch` (max 5,592,462 ns). The
separate `put-audio` global-mutex wait had one overrun on `main` (max
1,481,206 ns) and none on `branch` (max 985,924 ns). The timer-side
`server-mutex` maxima were 515,360 and 576 ns respectively. The `get-data`
channel-mutex maxima were 120,096 ns (`main`) and 43,203 ns (`branch`);
raw processing maxima were 25,516 ns and 5,534 ns. The cause of the whole
server tails remains unresolved; both revisions exceeded the deadline and
the raw spans do not explain those tails. These short dummy-JACK diagnostic
runs do not establish whole-endpoint acceptance or attribute the difference
to interpolation. The external helper also recorded large startup tails in
both clean and instrumented contention runs; its maxima were approximately
21 ms and are not Jamulus callback durations.

Matched single loss 42 passed in each direction on both revisions. The
baseline matched silence; the branch matched interpolation. The recorder
status was complete for every connected instrumented endpoint, including
the loss and contention runs. Expected/observed cadence matched for every
whole callback; the server-to-client `main` loss run had one extra external
JACK edge frame (4,664 external versus 4,663 application callbacks). That
boundary-alignment difference is recorded explicitly, not treated as a lost
application callback; the recorder's seen/retained counts and cadence
matched exactly. No JACK xrun was observed. The 128-sample connected cycle,
other platforms and real devices were not exercised in Step 5.

Point 5 is complete as a diagnostic hand-off, not as whole-endpoint
acceptance or as Step 6. The remaining limits are: the external helper
cannot measure clean Jamulus callback duration; the 128-sample connected
cycle, mixed raw/Opus executable control, real devices and other platforms
were not run; no CPU/RAM/host resource series was recorded (the matrix
specification requires it later); and the short dummy-JACK calibration is
not a worst-case or every-frame acceptance test. The next original work was
Step 6. The later fade-in revision requires the separate Steps 1–5 rework
above before Step 6; this does not reopen the original Step 5 implementation
as uncompleted.

The final manifest records these overlay hashes (the earlier table above
describes only the original points 1/2 build):

| Overlay target | SHA-256 |
| --- | --- |
| `packet-loss-timing.pro` | `ae7e1ca367ee4d76842d3b073daabbfe1682a2e1b7b786343463b53273eb2d4f` |
| `test/packet-loss-timing/probe.pri` | `5fd0d187bcb9a39e22f3c88af40c7308fbc3d4cc98c09f8670bd49e0b76c0cd5` |
| `test/packet-loss-timing/probe.h` | `6cd52927cfb13cebd44ec1290ac3e9f406f7fc0a1d3ac6fd3d79f95774de0846` |
| `test/packet-loss-timing/probe.cpp` | `f57df66b59a3a910c644589323a8e7a92e69f3f3535c9f0c7911488e50d44ccc` |
| `test/packet-loss-timing/production.py` | `a2a4da8776ec7e5125d680588f33eb748a3130c897b5841a83958b93bc8c986f` |

#### Step 5 fade-in rework evidence

The matched application pins were `main`
`58f5ab290dc5bc3458dff754789bf7ad810575e9` and `branch`
`e23e0602a89b9a7917ce6f72cadfb37d151451dc` (merge base `58f5ab29`).
The fresh clean build was `fade-clean-20270101`; the fresh matching
instrumented build was `fade-instrumented-20270101`. The December
instrumented `bd8d0532` main remains separate; the historical pre-fade
control used clean `step1-20261221` and instrumented `step5-final-20261227`,
with `bd8d0532` main and `21f223ac` branch. The tooling checkout was
`47cf68f730638758dc51646b7f124d9b6e55f78a` plus uncommitted Step 4 and
Step 5 changes; no production sources were changed in this checkout.
Linux x86_64, GCC 15.2.0, Qt 6.11.2, JACK 1.9.22 and private dummy PipeWire
were used. The matched build started `13:23:42Z`, finished `13:27:40Z`, and
all four startup checks passed `13:27:40Z`–`13:27:43Z`. Its manifest hashes
the same production overlay as December (`c9e88300a14509ea12beb98c980e3ef2275dc44c0391c1c37e463a3f82a51487`);
the December build's old main pin was not relabelled.

Commands from the repository root (use a fresh ID for every retry):

```sh
python3 test/packet-loss-timing/build.py build --build-id fade-instrumented-20270101 --jobs 2 --mode instrumented --main 58f5ab290dc5bc3458dff754789bf7ad810575e9 --branch e23e0602a89b9a7917ce6f72cadfb37d151451dc
python3 test/packet-loss-timing/build.py check --build-id fade-instrumented-20270101 --dummy-pipewire
python3 test/packet-loss-timing/calibration.py --run-id fade-calibration-connected-20270101 --clean-build-id fade-clean-20270101 --instrumented-build-id fade-instrumented-20270101 --dummy-pipewire --duration 4
python3 test/packet-loss-timing/calibration.py --run-id fade-calibration-held-20270101 --clean-build-id fade-clean-20270101 --instrumented-build-id fade-instrumented-20270101 --dummy-pipewire --duration 4 --loss --loss-only --delay-next 16
python3 test/packet-loss-timing/calibration.py --run-id fade-calibration-mismatch-128-20270101 --clean-build-id fade-clean-20270101 --instrumented-build-id fade-instrumented-20270101 --dummy-pipewire --duration 4 --loss --loss-only --direction client_to_server --schedule 42 --frame-samples 128 --server-frame-samples 64
python3 test/packet-loss-timing/calibration.py --run-id fade-calibration-second-main-1-20270101 --clean-build-id fade-clean-20270101 --instrumented-build-id fade-instrumented-20270101 --dummy-pipewire --duration 4 --loss --loss-only --revision main --direction client_to_server --schedule 42,45,48,51,54 --delay-next 17 --frame-samples 64 --server-frame-samples 128 --second-block
python3 test/packet-loss-timing/calibration.py --run-id fade-calibration-second-branch-1-20270101 --clean-build-id fade-clean-20270101 --instrumented-build-id fade-instrumented-20270101 --dummy-pipewire --duration 4 --loss --loss-only --revision branch --direction client_to_server --schedule 42,45,48,51,54 --delay-next 17 --frame-samples 64 --server-frame-samples 128 --second-block
python3 test/packet-loss-timing/calibration.py --run-id fade-calibration-prefade-final-20270101 --clean-build-id step1-20261221 --instrumented-build-id step5-final-20261227 --dummy-pipewire --duration 4 --loss --loss-only --delay-next 16 --pre-fade
python3 -m unittest discover -s test/packet-loss-timing -p 'test_*.py'
pylint test/packet-loss-timing/build.py test/packet-loss-timing/smoke.py test/packet-loss-timing/loss.py test/packet-loss-timing/calibration.py test/packet-loss-timing/test_smoke.py test/packet-loss-timing/test_loss.py test/packet-loss-timing/test_calibration.py
clang-format --dry-run --Werror test/packet-loss-timing/smoke_jack.cpp
git diff --check
```

Passing evidence:

- `fade-calibration-connected-20270101`: `13:52:32Z`–`13:53:33Z`.
  Standalone disabled/probe-only/record p99/p99.9/max per four-span cycle
  were `33/43/343`, `182/225/18019`, `370/632/972` ns; 4,096 cycles per
  mode; recording retained all 16,384 samples. Connected clean, disabled,
  probe-only and record all passed for both revisions with raw negotiation
  and signal in both directions and JACK; every teardown status was 0.
  External JACK p99 intervals (clean/disabled/probe-only/record) were
  `1,388,809/1,385,843/1,395,147/1,390,358` ns on main and
  `1,396,421/1,394,207/1,389,551/1,389,048` ns on branch. These are
  external intervals, not clean Jamulus callback durations. External maxima
  were 21.29–21.44 ms at helper startup/shutdown; they are not application
  callback durations and are retained separately.
  Recorded no-loss client application/outer JACK/server callback counts were
  `3014/3140/3170` on main and `3012/3138/3167` on branch, all matching
  their expected counts; recorder status was complete, with zero dropped
  callbacks and zero JACK xruns. No-loss client callback p99/p99.9/max was
  `28,894/188,216/386,348` ns (main) and `27,051/53,540/77,566` ns
  (branch); server was `38,625/292,214/432,601` and
  `35,664/385,437/768,768` ns. No duration overruns occurred. Start-to-start
  interval overruns are separately retained (for example 1,526 client and
  1,552 server on main); they are not duration overruns.
- Bounded four-client contention in that same passing run exercised channel
  IDs 0–3 and distinct pool worker threads. All 12 child teardowns were 0.
  Main/branch recorded server callback p99/p99.9/max was
  `430,882/1,675,813/2,575,304` and `696,816/1,438,781/1,514,203` ns;
  there were 5 and 7 duration overruns respectively. Separate `get-data`
  maxima were `183,981` and `90,926` ns; raw receive maxima were `8,039`
  and `38,352` ns. The separate server `put-audio` global-mutex maxima
  were `899,159` and `1,321,649` ns; timer-side `server-mutex` maxima were
  `5,113` and `48,048` ns. The whole-callback tails are not explained by
  the raw spans; they are not attributed to interpolation or to the probe.
- `fade-calibration-held-20270101`: `13:41:40Z`–`13:42:35Z`. Clean and
  instrumented single loss 42 passed in both directions on both revisions;
  main showed silence → ordinary; current branch showed `interpolation_zero`
  → faded recovery in every case. The 16 ms ordered hold made next-frame
  look-ahead unavailable without dropping or modifying that frame. Recorded
  client/server callback counts (main c2s, branch c2s, main s2c, branch s2c)
  were `4546/4746`, `4545/4737`, `4539/4769`, `4543/4735`; all matched
  cadence, recorder status was complete, and teardown was 0 throughout.
- `fade-calibration-mismatch-128-20270101`: `13:41:13Z`–`13:41:40Z`.
  Clean and instrumented c2s loss passed at 128 raw/64 server samples.
  Negotiated `base_size=513`, factor 1, 48 kHz stereo; JACK measured 128.
  Actual received raw frame cadence was 2,666,666 ns; server callback
  cadence was 1,333,333 ns. Main/branch had `2341/2345` raw receives
  versus `4684/4693` connected server callbacks; the 1–2 edge difference
  is due to connection boundaries, not dropped diagnostics. Raw interval
  p99/p99.9/max was `2,734,447/3,032,354/3,330,746` ns (main) and
  `2,738,020/2,918,725/4,808,689` ns (branch). The default buffered
  recovery was ordinary for branch; main was silence → ordinary. Client
  application/outer JACK counts were `2262/2326` and `2265/2328`.
- `fade-calibration-second-main-1-20270101` and
  `fade-calibration-second-branch-1-20270101`: `14:03:03Z`–`14:03:32Z`.
  Revisions were run separately to retain a passing cadence for each.
  At 64 raw/128 server samples, each had 2,375 server callbacks and 4,748
  raw receives; 2,376 short intervals and 2,371 longer intervals, with the
  two connection edges explicit. The five loss targets were 42, 45, 48, 51
  and 54, separated so each selected loss could be verified independently;
  the 17 ms ordered hold varied their alignment with the server timer.
  Main recovery 52 (selected 51) was raw block 2 of 2; branch recoveries
  46 and 52 (selected 45/51) were raw block 2 of 2. They matched ordinary
  recovery, not fade: branch's preceding missing frames matched look-ahead
  interpolation. Its first-block recoveries 43, 49 and 55 matched
  `interpolation_zero` → fade. All clean and instrumented receiver checks
  passed, all whole callback counts matched, and teardown was 0.
- `fade-calibration-prefade-final-20270101`: `13:55:41Z`–`13:56:36Z`.
  Historical `21f223ac` clean and instrumented held loss 42 passed in both
  directions: `interpolation_zero` → ordinary, not fade; `bd8d0532` main
  was silence → ordinary. All recorded whole callback counts matched and
  teardown was 0. The earlier attempt `fade-calibration-prefade-20270101`
  retained a branch client cadence failure (4,548 observed/4,549 expected).

Retained failures: `fade-calibration-20270101`,
`fade-calibration-final-20270101` and `fade-calibration-pass-20270101`
had one or more one-callback client cadence mismatches; the passing connected
run above supersedes their failed outer status, not their evidence.
`fade-calibration-mismatch-64-20270101` initially verified only first-block
recoveries for main with 42/45 and a 16 ms hold;
`fade-calibration-mismatch-64-retry-20270101` verified second-block recovery
on both revisions but failed the overly strict initial 3.4 ms long-interval
cutoff; the checker now counts all non-short gaps and retains their maxima.
`fade-calibration-mismatch-64-final-20270101`,
`fade-calibration-mismatch-64-pass-20270101` and
`fade-calibration-mismatch-64-retry2-20270101` retained startup client
cadence mismatches; the separate passing revision runs above supersede them.
Some of those gaps were also visible in outer JACK and the external helper;
recorder status was complete and no diagnostics were dropped. This is not
whole-endpoint or every-frame acceptance; it is bounded diagnostic
calibration. Real 128/mono connected endpoint coverage, mixed raw/Opus,
real devices and other platforms remain untested. No Step 6 tooling or
matrix run was started.

The Python suite passed 45 tests; pylint scored 10/10, C++ formatting and
`git diff --check` passed. The observer now supports 128 raw frames and
retains positions 15/16 straddling the fade at either size. It records
matched clean and recorded loss, distinct raw/server cadence and raw-block
order; `--revision main|branch` is limited to loss-only diagnostic reruns.
The standalone probe's hot paths remain allocation-, I/O- and logging-free;
the status, timing and loss evidence are under
`build/packet-loss-timing/runs/<run-id>/`, including `runner.log`,
`status.json`, per-pair `calibration.json` and raw endpoint timing files.

Review of the completed rework (2027-01-01) checked the retained run
statuses and QtTest totals and compared production sources at `e23e0602`
and `c12295ca`. The 128-raw/64-timer case only verified buffered recovery;
the [server conversion fade coverage](#server-fade-at-128-raw64-timer)
remains open. The 64-raw/128-timer case verified a second-block recovery
for branch when look-ahead was available; a second-block fade when it is
unavailable is a separate later check. The recorder's unmodified input
versus the server mix was reviewed in source, not captured in these runs.
No implementation or test changes were made for this plan review.

The native server does support separate recorder-input capture: `-R` /
`--recording <directory>` is available on the current and historical
application builds and starts recording when a session is active. The server
[emits `AudioFrame` before fading](../../src/server.cpp#L747); the
[recorder writes WAV PCM](../../src/recorder/jamrecorder.cpp#L97), not the
server mix. The existing `FadeInLeftToCaller` QtTest passed again on
2027-01-01; it verifies the channel's unmodified frame and fade flag before
the caller applies the fade, not actual server or recorder ordering.
The connected harness already captures server-echo PCM before reverse loss
and client JACK output, but it does not pass `-R`, collect WAVs or align
and compare them with echo/JACK PCM. Its probe `record` mode records timing
only; it is not jam recording. Step 5a must wire the native option and
optional capture without adding a production probe; Step 7 must verify
the separation at an endpoint. Keep WAV alignment and finalisation explicit
and separate from the timing probe's completeness field.

### Step 6: matrix runner and evidence format

Step 5a implemented the tooling described below; Step 6 only runs it and
retains one verified clean scenario, not the full matrix, a timing conclusion
or a Step 5 rerun. The interface and commands are implemented in
`matrix.py` and `test_matrix.py`. The
[Steps 1–5 fade-in rework](#fade-in-rework-for-steps-15) is complete; the
[pre-matrix tooling](#pre-matrix-tooling-steps-5a5b) is still required. The original
`main` verification below may still use its old clean build solely to test
the runner; it does not count as current-branch or fade evidence. The
The current-branch conversion coverage is for Step 7 verification, not a
production change to make in Step 6. The numbered items below specify
Step 5a's implementation and focused validation; the final commands are
the Step 6 evidence run, with no tooling changes in that step.

1. **Select and start one pair (Step 5a).** Add `matrix.py`, reusing
   [build.py](build.py), [smoke.py](smoke.py), [loss.py](loss.py) and
   [calibration.py](calibration.py) where applicable. Use the pinned clean
   `--build-id step1-20261221` for the verification below, not a new
   application build. The current-branch clean build for later matrix
   acceptance is `fade-clean-20270101`; record its pins and do not silently
   use it for the historical runner-verification command. Provide
   `--pair main-main|branch-branch|main-branch|branch-main`,
   where the first name is the client and the second the server; `main-branch`
   and `branch-main` must launch distinct binaries, not just relabel a
   same-revision run. Keep the existing smoke and loss entry points and their
   default same-revision runs working. Resolve both paths from the build ID
   and record the selected commands, actual paths and application versions in
   the manifest. Record the full application branch revision and whether it
   is current/fade-enabled or the pre-fade control; do not silently switch
   between build IDs for a comparison. Expose `--direction client_to_server|server_to_client|both|none`;
   `none` is valid only for `no-loss`, and loss scenarios require a direction
   other than `none`. The direction names are from the existing injector.
   Use one headless server and one real JACK client for Step 6; no multi-client
   workload or concurrent scenarios. Retain the private PipeWire/D-Bus and
   teardown patterns from smoke; do not use the Step 5 shell wrapper unless
   adapting and testing its run-directory ownership.

2. **Select the scenario and transport (Step 5a).** Add `--scenario no-loss|single|alternating|burst-2|burst-3|burst-5|sustained|wrap`
   and optionally `--schedule` for a custom fixed schedule. Define and
   retain the exact groups: `single` = `42`; `alternating` =
   `40,42,44,46,48,50`; `burst-2` = `60-61`; `burst-3` = `70-72`;
   `burst-5` = `90-94`; `sustained` = `100-111` (12 frames);
   `wrap` = `252-3,80-87`. Use distinct 8-bit groups for single targets;
   `--schedule` can replace the preset, but a custom schedule must not
   silently replace the named preset in the evidence. Record a separate
   schedule ID and exact groups even when a preset is selected. These are
   fixed one-shot selections, not periodic loss. Reject overlap and invalid
   values via the existing parser. A loss scenario can be run in either
   direction or both; apply the same schedule independently in each.
   No loss must still forward and log control and audio, without requiring
   selected drops or a receiver-loss match.

   Provide `--frame-samples 64|128` and `--channels 1|2`, defaulting to
   64/stereo; `--server-frame-samples 64|128` defaults to the client frame
   size and controls `-F` (64 only). Provide `--jitter-frames` default `10`
   with auto-sizing disabled, and `--server-threads` for future use (the
   existing switch maps to `-T`). Provide `--delay-next` (milliseconds;
   default `0`) for the existing ordered hold after a selected loss; it
   must remain distinct from a drop and from reordering. Record hold events
   and actual forwarding times. A hold is a way to seek unavailable
   look-ahead, not proof that each last missing frame saw it; retain that
   distinction in receiver evidence. A `--recovery-mode` selector is not
   required: use explicit runs with and without `--delay-next` and verify
   the observed missing-frame/recovery PCM separately.
   Derive the client INI and `pw-jack -p <samples>` default from the selected
   frame size; an explicit `--client-prefix` must not be silently changed.
   The smoke session already derives its INI and raw checks from optional
   frame/channel settings, and the loss/calibration entry points already
   expose those selectors. Reuse them; expose the same options on the
   matrix entry point and verify that it actually passes them through.
   The smoke CLI itself still defaults to 64/stereo; preserve those defaults
   and existing tests rather than replacing them.
   For the current branch, default recovery fade is unconditional; do not
   add a production fade selector. Keep legacy test guards separate from
   runner selectors, and do not infer recovery from the frame-size setting.
   The JACK helper already registers stereo ports; for mono, validate the
   channel that Jamulus actually transmits/receives, not a second channel
   that does not exist in raw packets. The transport is raw only when its
   advertised payload matches `samples × channels × 2 + counter`; verify
   that the helper's measured JACK buffer, negotiated samples/channels and
   48 kHz agree. Keep 64/stereo as the one required real Step 6 run; use
   focused tests for the other selectors and leave real 128/mono coverage
   to Step 7, explicitly unverified until then, except for the explicit
   128/stereo raw–64-server and 64/stereo raw–128-server cadence/recovery
   checks in rework Step 5. Reordering, legacy observed-order selection and
   jitter-buffer availability remain separate cases; do not relabel a fixed
   drop as a reorder, or a held packet as a drop.

3. **Retain evidence in the matrix layout (Step 5a).** Use the exact top-level files
   defined [below](#evidence-layout-and-minimum-fields). The existing helpers
   have their own layouts and hard-coded per-pair names; adapt their hooks
   or route their outputs rather than assuming they already provide the
   matrix files. A single invocation selects one pair and owns a fresh
   `run-id`; no implicit whole-matrix loop. Keep raw process logs under
   `logs/` (including `client.log`, `server.log`, `jack.log` and
   `pipewire.log` when private); keep `packets.jsonl` there as supporting
   negotiation/PCM evidence. Add a loss-log hook if needed so Step 3's
   verified events are retained at the top-level `loss.jsonl`, including
   no-loss forwarding. For no loss, an empty schedule must still produce
   explicit no-selection and control-forwarding evidence; never imply that
   an empty file means no loss was observed. For loss, retain selected
   sequences, actions, arm time, wrap, the verification summary and control
   forwarding, as well as selected PCM/receiver evidence for a single loss.
   The existing injector's `single_verification()` can verify silence for
   baseline and interpolation for a branch single loss; it is not a group
   verifier. For short bursts it currently checks only the first target
   and assumes its next frame is present; for longer bursts it expects
   silence without accounting for branch interpolation. Do not reuse those
   checks unchanged as proof of each target: if exposing these presets,
   verify each target where possible and label any incomplete receiver check
   explicitly; do not let a group-level heuristic produce a false failure
   for branch interpolation or a false success for an unverified frame.
   Use the last selected frame plus the first present frame for burst
   recovery, not the frame immediately following the first selected target
   when that frame was itself dropped.
   For current-branch scenarios, distinguish the missing frame from its
   recovery: record next-frame buffered/unavailable and whether the fade
   was verified when applicable; a fade must not be inferred from silence
   or an ordinary frame match. Distinguish buffered/unavailable look-ahead
   from a scheduled opportunity; verify adjacent PCM where available and
   label the observation point. The server echo is not a jam-recorder
   capture; do not use it as evidence of unmodified recorder input.
   Add an optional recorder selector that passes the native server `-R`
   option, retains WAVs under `logs/`, and leaves recording off by default
   for timing runs. Verify finalisation and identify the affected recovery
   in the WAV by adjacent PCM or an explicit alignment; do not assume file
   start equals a network sequence. The default pinned-main runner check
   need not enable it; Step 5a must self-check it before Step 6, and Step 7
   must exercise it for separation checks.
   For the required pinned-main run there is
   no fade, so label that verification as baseline, not as current-branch
   recovery evidence.
   `status.json` must distinguish operational pass from receiver or timing
   evidence that was unavailable; failed attempts retain their logs and
   teardown, and never overwrite an existing run ID.

4. **Collect clean timing and resources without overstating them (Step 5a).** For clean
   runs capture the external JACK helper frame starts and use their adjacent
   intervals as `jack-callback-external`; it is not a clean Jamulus callback
   duration. Emit one `timing.jsonl` record per external frame, including
   the first with a null interval; retain all measured intervals and gaps.
   Its duration and duration-overrun fields are `null` for clean runs, not
   zero, and its source is `external-jack-helper`. Do not invent clean
   server timer cadence or server/client application callback durations.
   Keep callback and interval overruns distinct; explicitly record
   `whole_callback_acceptance` as `not_measured` for Step 6's clean run.
   The `status.json` summary must identify those limits, and a clean timing
   file must not silently become a copy of an instrumented one.

   Provide an explicit `--instrumented` selector for the Step 8 hand-off,
   reusing the Step 5 mode/endpoint paths and `calibration.timing()` if
   useful. It must select the matching build's `main-instrumented` and
   `branch-instrumented`, preserve endpoint timing/status separately under
   `logs/`, and combine rows in `timing.jsonl` with distinct sources.
   Validate selector/formatting with focused tests in Step 5a; do not run an
   instrumented scenario in Step 6. The Step 5 probe is opt-in and defaults
   to disabled; never mix an instrumented and clean binary in a pair.
   The current client's `receive-raw` includes its fade; the server's ends
   after queuing it, while server `callback` includes the fade after recorder
   export. Preserve these boundary descriptions in instrumented evidence;
   they do not independently prove the PCM fade length or recorder output.
   Clean acceptance remains the later Step 7 concern; if clean
   whole-callback duration cannot be observed externally, report that as
   unavailable rather than treating external intervals as proof.

   Sample resources outside callbacks, at a fixed 1-second default interval
   (configurable), from Linux `/proc` without adding a dependency. Keep
   per-process samples for the selected client and server (and JACK helper
   if practical) separate from host samples; capture their PIDs, roles,
   CPU utilisation and basis, RSS and, where available, peak RSS and major
   faults. Capture host CPU utilisation, available RAM and swap activity;
   record CPU model, logical/physical cores, affinity and container limits
   when available in the manifest. Sample at least once during the measured
   window and retain the sample interval and process/host peak/average
   summaries; unavailable fields must be `null` and noted, not fabricated.
   Separate warm-up from measured samples in status or with explicit time
   boundaries, and preserve child exit codes and failures in teardown.

5. **Verify tooling and hand off (Step 5a); run evidence (Step 6).** Add `test_matrix.py` for pair selection and
   distinct binaries/commands, loss direction and schedule selection,
   no-loss forwarding and evidence, frame/channel/INI selection, deadline
   calculation, clean timing's unavailable durations and first interval,
   receiver verification for a burst (including branch interpolation),
   resource fields and incomplete/failed teardown/status. Add focused tests
   for the ordered-hold selector and for a burst whose next frame after the
   first target is itself dropped; the recovery verifier must use the first
   present frame after the final selected target. Include focused tests for
   the native recorder selector and WAV alignment/finalisation. Add a focused
   test that reads the format and checks a short real run's files, or
   independently verify those files with a documented command; no test
   should assert that an instrumented callback duration is clean. Run the
   following commands from the repository root, substituting a fresh run ID
   on retries (including a date-specific ID rather than reusing the example).
   The first two are a single real clean loss run (one pair) for Step 6
   and an independent evidence check; `--summarise-existing` must not
   rerun the workload and must fail if evidence is missing or invalid. The
   remaining commands are validation and can be rerun without editing
   tooling in Step 6; Step 5a must already have passed them. Include any
   other Python files changed in the pylint invocation:

   ```sh
   python3 test/packet-loss-timing/matrix.py --build-id step1-20261221 --run-id step6-single-20261227 --pair main-main --scenario single --direction client_to_server --warmup 2 --duration 4 --dummy-pipewire
   python3 test/packet-loss-timing/matrix.py --run-id step6-single-20261227 --summarise-existing
   python3 -m unittest discover -s test/packet-loss-timing -p 'test_*.py'
   pylint test/packet-loss-timing/build.py test/packet-loss-timing/smoke.py test/packet-loss-timing/loss.py test/packet-loss-timing/calibration.py test/packet-loss-timing/matrix.py test/packet-loss-timing/test_matrix.py
   clang-format --dry-run --Werror test/packet-loss-timing/smoke_jack.cpp
   git diff --check
   ```

   The real run must produce all five top-level files and `logs/`, verify
   raw 64/stereo and a non-silent signal, verify that sequence 42 reaches the receiver
   as loss (silence for `main`), verify controls were forwarded and record
   each child exit/teardown. The clean timing file must contain external
   intervals and explicitly unavailable durations; resource sampling must
   contain at least one measured process and host sample. The operational
   status must be `passed` for that run, separately from whole-endpoint
   acceptance, which remains unmeasured. A fresh no-loss run is optional
   (not a second required Step 6 run); if performed, use a separate run ID
   and `--scenario no-loss --direction none`. Retain failed attempts and
   commands rather than deleting evidence to reuse an ID. The run is short
   evidence for the runner, not the 60-second repeated Step 7 matrix.

   Record the actual commands, revision IDs (including tooling checkout),
   run ID, paths, pass/fail, teardown, test and lint results, and any
   remaining limitations here before handing off. Step 6 must not change
   tooling: if a required capability fails, return to Step 5a. Mark Step 6 complete only
   when its single real run and evidence checks pass; then stop, without
   starting Step 7 or adding the unrelated nftables fix.

#### Step 5a implementation and evidence (2027-01-01)

`matrix.py` runs one pair/scenario and owns a fresh run ID. It routes the
selected client and server binaries separately, preserves all five top-level
files and raw logs, and records native endpoint timing separately when
`--instrumented` is selected. Clean timing is external JACK frame starts
only; application callback durations and whole-callback acceptance remain
unavailable. `--summarise-existing` validates existing files without running
the workload. The injector now verifies each target in matrix groups and
checks recovery from the first present frame after the final target; it no
longer relies on a group silence heuristic. Ordered holds are distinct from
drops and log actual forwarding. The native recorder option is off by default;
when selected it captures finalised WAVs under `logs/recording/` and aligns
adjacent forwarded PCM without assuming file start equals a network sequence.
The optional scaling selector supports 2, 10 and 150 clients; it passes `-u`
when capacity exceeds 10 and exposes `-T` and `-F` separately. The mixed
selector adds one Opus client to the raw pair and retains its transport
observation. Focused tests cover the scaling selectors and distinct extra
client schedules; real 10/150-client scaling and mixed raw/Opus remain Step 9/10
evidence, not claims from this step. A separate connected two-client no-loss
self-check passed: `step5a-scaling-2-20270101`, with raw 64/stereo negotiated
by the extra client and exit `0` for server, base client, base JACK, extra
client and extra JACK. The base observer forwarded 2,433 client-to-server
and 2,435 server-to-client packets. This is a tooling check, not Step 6 or 9.

The connected native self-check was run against `fade-clean-20270101`:
main `58f5ab290dc5bc3458dff754789bf7ad810575e9`; branch
`e23e0602a89b9a7917ce6f72cadfb37d151451dc`; merge base `58f5ab29`.
Tooling checkout was `70582107e2d8d3a0533e55729ae195f2e78e3afa` plus these
uncommitted Step 5a and CI-format changes. The connected run passed with
one selected client-to-server loss (42), 22/44 forwarded controls,
receiver `interpolation`, ordinary buffered recovery (43), and client/server/JACK
teardown exit codes `0/0/0`. The native WAV contained 304,000 stereo frames
at 48 kHz and was finalised; recovery sequence 43 aligned at WAV sample
352 with two adjacent forwarded frames (`error=0.0` each), ordinary
distance `0.0` versus faded distance `0.02988955209034588`. The initial
mono negotiation WAV was also finalised (64 frames); it was not used as
the stereo alignment. The clean file retained 4,681 external frames and
4,680 intervals; duration count was zero and all duration/overrun fields
were null. Five measured samples were retained separately for client, server,
JACK and host. The earlier `step5a-recorder-20270101` passed but aligned
only one frame; `step5a-recorder-final-20270101` aligned two frames and
`step5a-recorder-verified-20270101` additionally verifies measured-window
boundary sampling. The required
pinned-main Step 6 evidence run was not started.

```sh
python3 test/packet-loss-timing/matrix.py --build-id fade-clean-20270101 --run-id step5a-recorder-verified-20270101 --pair branch-branch --scenario single --direction client_to_server --recording --warmup 2 --duration 4 --dummy-pipewire
python3 test/packet-loss-timing/matrix.py --run-id step5a-recorder-verified-20270101 --summarise-existing
python3 test/packet-loss-timing/matrix.py --build-id fade-clean-20270101 --run-id step5a-scaling-2-20270101 --pair branch-branch --scenario no-loss --direction none --clients 2 --warmup 1 --duration 2 --dummy-pipewire
python3 test/packet-loss-timing/matrix.py --run-id step5a-scaling-2-20270101 --summarise-existing
python3 -m unittest discover -s test/packet-loss-timing -p 'test_*.py'
pylint test/packet-loss-timing/build.py test/packet-loss-timing/smoke.py test/packet-loss-timing/loss.py test/packet-loss-timing/calibration.py test/packet-loss-timing/matrix.py test/packet-loss-timing/test_matrix.py
/tmp/jamulus-matrix-format/bin/clang-format --dry-run --Werror test/rawaudio_receive.h test/packet-loss-timing/smoke_jack.cpp
git diff --check
```

The Python suite passed 54 tests. The initial focused suite had two failures
in group result traversal and recorder command assertions; those were fixed
and rerun. The initial lint run identified line widths and complexity
warnings; the final invocation passed. The upstream CI job at
`jamulussoftware/jamulus` run `53153760450`, job `164598637973`, failed
because `test/rawaudio_receive.h` had eight rather than nine spaces on
`FadeInRawAudio` inside `#else`. The change originated in `c12295ca`.
The exact CI formatter (clang-format 14.0.6) and `git diff --check` passed
after correcting it; the installed default formatter was 21 and did not
report that specific violation.

### Later-step fade-in updates (Steps 7–11)

These add current-branch requirements in situ; they do not change the
later table's original completion tracking or start any later step now.
Steps 1–5 are complete; Steps 5a/5b finish implementation, and Steps 6–10
run and record the tools without adding tooling.

- **Step 7 – clean matrix.** Run the required four pairs and directions
  with the fresh current-branch clean build. For changed results, retain
  explicitly labelled pre-fade branch controls under separate build/run IDs;
  do not mix revisions in one comparison. Include single loss with next
  frame unavailable and recovery, bursts of 2/3/5 and sustained loss followed
  by recovery, alternating losses, and a next-frame-buffered control.
  Cover mono/stereo at 64/128. Include a 64-sample raw client in a
  128-sample server timer (recovery in the second block) and a 128-sample
  raw client in a 64-sample server timer; record the separate client/server
  frame sizes and observed cadence. Verify the client output and server mix
  separately from unmodified recorder input. Explicitly force unavailable
  look-ahead for 128 raw/64 server in both mono and stereo: retain raw
  samples 0/1/2/15/16/17/32/62/63 and 64/65/126/127 across the split
  output; verify gains `1/16` through `16/16`, full gain after sample 15,
  and the second 64-sample block. The source caps the fade at 16 samples;
  the [conversion coverage](#server-fade-at-128-raw64-timer) is not
  independently verified yet. At 64 raw/128 server, explicitly
  check recovery in the second raw block when look-ahead is unavailable as
  well as the already-verified buffered control. Verify output PCM at the
  client and server mix, and capture native recorder input separately;
  do not infer recorder contents from an echo or the code path. If a
  production correction is needed, keep it as a separate change from the
  runner; rebuild the affected current revision and repeat comparisons
  before claiming acceptance. Do not call clean whole-callback acceptance
  measured if only external JACK intervals were available.
- **Step 8 – instrumented matrix.** Match Step 7's current-branch build
  selection, loss schedules, directions, frame/channel combinations and
  timer mismatches, with separate pre-fade controls for changed results.
  Keep client `receive-raw`, server `receive-raw` and server `callback`
  boundaries distinct as specified above; do not compare the server raw
  span as though it included the fade. Report per-endpoint recorder
  completeness and any probe overhead separately from the feature. Repeat
  the unavailable-next-frame 128-raw/64-timer conversion after any
  production correction; do not treat the existing buffered-cadence run
  as evidence for it.
- **Step 9 – scaling and stress.** Include current-branch recovery under
  simultaneous loss and compare pinned main and, where relevant, the
  pre-fade branch. Retain the 64/128 server timer modes and thread modes;
  record whether every affected client is raw and whether next frames were
  available. At 64 timer/128 raw, include unavailable look-ahead and
  distinguish fade output from recorder input; at 128 timer/64 raw, include
  a second-block recovery. A sequential channel fixture is not evidence of
  global server mutex contention or scheduling.
- **Step 10 – controls and report.** Retain separate current-branch and
  pre-fade labels; compare changed recovery observations with no-loss
  controls and report client output, server mix and recorder input
  independently. The separate periodic recovery-jump investigation remains
  distinct from the fixed-schedule timing matrix and optional 2% loss
  control. Do not claim it independently reproduced the reviewer’s jumps
  without adjacent PCM and a defined metric. Include the 128-raw/64-timer
  fade as verified or unavailable, not an unqualified pass.
- **Original Step 11 – revision history (moved to Step 5b).** Preserve original and rework
  completion separately; retain full application and tooling revisions,
  build/run IDs, and an explicit current/pre-fade label. When a revision
  changes, append evidence without relabelling historical runs; record the
  pinned comparison baseline separately from local `main` if they differ.
  Record the original fade revision `e23e0602` separately from any
  later conversion correction and from the tooling-only `c12295ca`.
  The automation is not a post-Step-6 implementation task.

## C. Deterministic loss and timing cases

Extend the existing [QtTest harness](../tst_rawaudio.cpp) for exact
channel-level cases. Its `CRawAudioChannel` can insert packets by sequence
number and can distinguish a missing frame from a missing next frame. The
baseline does not necessarily expose the new helper, so add an equivalent
receive/processing boundary that can be timed on both versions rather than
assuming identical helpers exist. Use the [Step 4 hand-off](#step-4-channel-level-timing-tests-complete)
for the baseline build and fixture constraints.

Provide a test-side UDP injector, proxy or equivalent hook for the executable
matrix. Select packets by direction and sequence number, log what was dropped
and forwarded, and keep the same loss schedule across builds. Do not drop
control traffic when targeting audio loss. Distinguish protocol messages from
audio using the [protocol frame format](../../docs/JAMULUS_PROTOCOL.md);
the transport properties identify whether the trailing counter is present.
Verify that the selected packets actually reached the receiver path as losses.
For the no-sequence legacy case, exclude it from sequence-based UDP selection:
cover it in QtTest, or use a separate explicitly labelled observed-order
injector mode if end-to-end coverage is needed. The latter must not claim
sequence-number accuracy. The existing
[nftables tool](../nft/nft_jamulus_loss) is suitable for a separate IPv4 2%
random-loss run; it does not provide exact packet scheduling, and its counters
include traffic on the selected ports, not just raw-audio frames. It also
does not schedule drops relative to the audio callback.

For timing tests, prebuild packet and output buffers, warm up and keep
allocation, logging and result formatting outside the timed region. Use a
monotonic clock and preserve individual samples, not just an average. The
baseline boundary should cover `GetData()` and the receive-side processing
that follows it: a no-loss copy plus the baseline's existing loss behaviour
versus the branch's copy/concealment. Do not require the baseline to expose
`ProcessRawAudio()`. A branch-only probe around that helper is diagnostic,
not a like-for-like comparison.

Cover these cases for 64- and 128-sample raw frames, mono and stereo:

| Case | What it exercises |
| --- | --- |
| No loss | The normal copy path and baseline cost |
| One missing frame, next frame already buffered | Look-ahead plus interpolation |
| One missing frame, next frame unavailable | Zero endpoint plus interpolation |
| Alternating missing and present frames | Repeated transitions and recovery |
| Bursts of 2, 3 and 5 consecutive missing frames | Repeated concealment, then recovery |
| A sustained outage | Repeated silence/endpoints and subsequent recovery |
| Simultaneous loss on several clients | Server-side load and scheduling |
| Reordering, delay and sequence-number wrap | Jitter-buffer timing and buffer-window movement |
| Near-empty and full jitter buffers | Different availability and look-ahead outcomes |
| No sequence numbers | Legacy mode: no look-ahead; falls back to zero endpoints |

For fade-in rework and later current-branch runs, distinguish the final
missing frame ending in silence from one whose next frame was buffered. The
first received frame is faded only in the former case; the latter is an
un-faded look-ahead control. The alternating fixture currently queues each
next frame, so it does not by itself test fade after an unavailable next
frame. For the fade-enabled branch, also assert adjacent PCM across the
recovery boundary, no added delay and that later ordinary frames are
unmodified. For bursts, add an unavailable-next-frame recovery schedule
alongside the existing buffered control; do not treat either as proof of
the other.

Use a fixed jitter-buffer size for comparable runs. Test automatic resizing
separately: it can allocate and copy, so report it separately from steady-state
concealment. Include a mixed raw/Opus workload as a control.

### Recovery-jump follow-up (separate PR)

The [reviewer’s follow-up](https://github.com/jamulussoftware/jamulus/pull/4042#discussion_r5064225047)
is not a blocker for PR #4042. It reports a jump when the next raw frame had
not arrived in time for the lost frame’s look-ahead. In
[the pre-fade channel.cpp](https://github.com/jamulussoftware/jamulus/blob/21f223aca84b787b179753817a9c7a8ffd6810d3/src/channel.cpp),
the lost frame interpolates towards zero, but the first recovered frame is
copied unchanged. The current branch adds the fade described above; the
[QtTest](../tst_rawaudio.cpp) checks the first recovered frame and a
next-frame-buffered control. The earlier
[review discussion](https://github.com/jamulussoftware/jamulus/pull/4042#discussion_r5006233757)
explicitly left this limitation and cross-fading outside the original PR.

The current [injector](loss.py#L54) selects each target sequence only once
per direction per run, so it cannot reproduce “every 20th packet” repeatedly
across 8-bit wrap. The [smoke runner](smoke.py#L217) defaults to 64/stereo;
the loss and calibration runners already accept 128 samples and mono/stereo.
The [JACK helper](smoke_jack.cpp#L28) can now capture eight selected PCM
positions, including both sides of the fade and frame boundaries, but still
not a complete adjacent-sample trace. To investigate independently:

- Add a periodic loss schedule with a defined phase and explicit direction;
  it must continue across sequence wrap and record the actual selected packets.
- Provide a 128-sample raw stereo configuration and verify the negotiated
  frame size. Run on Linux with a real client, a sine tone, no jitter and
  every 20th packet dropped, retaining commands, revision IDs and evidence.
  The Step 3 attempt with jitter 1 had insufficient signal and is not a
  no-jitter reproduction; if zero jitter is unusable, retain that failure
  and distinguish any separate diagnostic with a fixed positive jitter.
- Capture adjacent PCM samples across the loss/recovery boundary; define the
  jump metric and threshold before counting. Frame peaks or RMS alone cannot
  identify discontinuities. The fade's first/last samples and frame-boundary
  samples are useful controls, but for a jump count retain a complete
  adjacent trace. Report no-loss controls and compare next-frame buffered
  versus unavailable; include recovery after a single loss, bursts and
  sustained loss. Cover 64 and 128 samples, mono and stereo.
- Keep the reported 19-second reproduction separate from the longer timing
  runs. The reviewer reports about 300 jumps and says a 16-sample fade-in of
  the first good frame removed them without adding delay; independently
  reproduce before treating 16 samples as a requirement. Compare the
  pre-fade and current branch, as well as no-loss, and report jumps on the
  client output and server mix separately from recorder input.
- The proposed production follow-up should preserve ordinary packets and
  look-ahead interpolation, test reset/connection behaviour and assert that
  no delay is added. Keep any further production change in its own PR;
  it is not Step 3 and does not replace the timing tests. Step 4’s comparable
  boundary remains `GetData()`
  plus receive-side processing on both versions. The current branch has
  implemented a fade; do not report it as merely a proposal or assume that
  the reviewer's jump count verifies it. The periodic reproduction and
  adjacent-PCM jump metric remain separate work, not a requirement to
  complete Steps 1–5 rework or start Step 6. If it is to be exercised as
  part of Steps 6–10, finish its tooling before Step 6; otherwise keep it
  in its separate investigation/PR.

Use these server workloads in increasing order:

| Clients | Purpose |
| --- | --- |
| 1 | Per-client and single-channel timing; sufficient for client-side concealment |
| 2 | One affected and one unaffected client; verify that loss is isolated and the unaffected stream remains usable |
| 10 | The default server capacity; a representative multi-client comparison |
| Near 150 | The hard limit; a separate full-load stress test, not required for all four version pairs |

At full load, use raw stereo clients and drop packets for several clients in
the same server frame; compare that with the same client count and loss
schedule on `main`. Run the server single-threaded and multithreaded (`-T`),
including the 64-sample server timer (`-F`/`--fastupdate`). Record the actual
number of clients and whether every affected client uses raw audio. Mixing and
sending to all clients already scale with the client count; if both builds
miss a deadline at maximum load, that alone does not establish that
interpolation caused it.

## D. Instrument without confusing the probe with the feature

Use equivalent probes at equivalent boundaries on `main` and `branch`:

- Client: `GetData()` plus receive-side processing, and the whole audio
  callback; record start-to-start intervals and any audio-device errors.
- Server: `GetData()` plus receive-side processing, and the whole timer
  callback, including thread-pool waits; record start-to-start intervals.
- Branch only: optionally add a separate probe around `ProcessRawAudio()` and
  the look-ahead. It has no corresponding helper on `main`; never treat that
  branch-only measurement as a like-for-like baseline.
- The current branch's client `receive-raw` span includes the recovery fade.
  The server's `receive-raw` span ends after queuing the fade; its whole
  callback includes the actual fade after recorder export and before mixing.
  Keep these boundaries distinct in the evidence and do not measure the
  recorder's unmodified input as though it were the faded mix.
- Record a separate `GetData()` timing where practical, and note mutex
  contention separately. The server holds a global mutex across decoding;
  network reception and decoding can contend. Add a concurrent receive-side
  workload for the client and simultaneous arrivals for the server.

Use a monotonic clock and preallocated storage. Do not allocate, log, perform
file I/O or synchronously emit results from a hot path. Keep equivalent probe
locations and sampling strategies in both versions. Calibrate probe overhead
and any added contention separately: compare clean versus instrumented runs,
and measure probe-only overhead independently. If the instrumented build
misses deadlines that the clean build does not, investigate the probes rather
than attributing the difference to interpolation.

For acceptance, observe **all** callbacks for deadline overruns; sampling is
fine for diagnostic traces, not for a claim that no deadline was missed.
Separate callback duration from start-to-start intervals: a short callback
can still miss its intended deadline if scheduling delayed its start. Where
available, corroborate clean runs with external profiling or OS/audio-driver
diagnostics rather than adding hot-path code. Record client/device scheduling
and server timer scheduling separately.

## E. Repeat, report and interpret

- Start with at least 60 seconds per scenario after warm-up and repeat several
  times; increase the duration if it is needed to reproduce a tail event.
  This is an initial stress-test duration, not proof of an absolute worst case.
- Keep CPU affinity, hardware, OS, audio backend/device, build options, frame
  sizes, jitter settings, thread count and client load fixed within a
  comparison. Record all of them in the results, including whether dummy JACK
  was used. Do not run competing workloads on the same timing host.
- For each load run, record CPU and RAM statistics for the server process
  separately from the host (and from clients if they share the host). Record
  CPU model, logical/physical core count, available RAM and the CPU affinity
  or container limits used. Sample process CPU utilisation, RSS and, where
  available, peak RSS and major page faults; record host CPU utilisation,
  available RAM and swap activity to identify competing load or memory
  pressure. Report the sampling interval, average and peak process CPU and
  RSS, and state whether CPU percentages are per-core or normalised to the
  host. Sample from outside the audio callback, at a fixed interval (for
  example, once per second); capture baseline and peak usage during the
  measured run, not just at shutdown. Keep these statistics with the timing
  and loss logs so that resource pressure can be compared across builds.
- For every probe and whole-callback measurement report sample count, p99,
  p99.9, maximum, overrun count and applicable deadline. Keep raw samples,
  probe-overhead results and loss logs; report any failed runs or unavailable
  combinations instead of omitting them.
- Compare clean `main`/`branch` pairs, then the instrumented pairs, and
  explain differences between them. Keep the unaffected client and mixed
  raw/Opus controls separate. If an overrun occurs, preserve the trace and
  identify whether the time was in copying, concealment, lock contention,
  buffer resizing, scheduling or unrelated work before attributing it.
- For recovery-specific results keep the current-branch and pre-fade branch
  pins separate, and distinguish a missing frame from its first recovered
  frame. Retain the next-frame availability and whether recovery PCM was
  observed at the client, server mix or unmodified recorder input.
- Use real audio hardware on supported platforms where possible. Dummy JACK
  can exercise the pipeline, but cannot establish real-device scheduling
  behaviour; report that limitation. The existing [test project](../rawaudio.pro)
  provides a QtTest build; use the same release/optimisation settings for
  timing comparisons.

### Evidence layout and minimum fields

Keep generated output under `build/packet-loss-timing/` (ignored by Git);
place small, reviewable summaries or reproducible commands alongside this
plan if they need to be shared. Use a unique `run-id` per invocation:

Step 1 already uses `bins/<build-id>/<name>` and stores its manifest, flat
`<name>-build.log` / `<name>-server.log` / `<name>-client.log`, and
`startup.json` directly under `runs/<build-id>/`; it does not produce timing
or loss files. Keep that evidence separate from subsequent run IDs. The
layout below is for the matrix runner, not a requirement to rename step 1's
files. Step 4 instead writes `test.log`, `build.log` and one
`rawaudio-timing-<case>-<samples>-<channels>.jsonl` per QtTest data row under
`runs/<run-id>/{main,branch}/`; it has no matrix manifest or loss log.
Step 6 selects exactly one pair per run ID. The following paths are at the
run root, not in a pair subdirectory; preserve any helper-native files under
`logs/`. Create all five top-level files and `logs/` even on a failed run
if the run directory can be created; empty files must be explained in `status.json`.
Use a manifest `status` and `finished` timestamp even on failures, and
preserve failed attempts under their own run IDs.

```text
build/packet-loss-timing/
  bins/                       # clean and instrumented executables
  runs/<run-id>/
    manifest.json             # commits, commands, configuration, environment
    loss.jsonl                # direction, sequence/order, action, timestamps
    timing.jsonl              # normalised external or instrumented samples
    resources.jsonl           # external CPU/RAM/host samples
    status.json               # pass/fail, errors and teardown status
    logs/                     # native logs, packet capture and probe outputs
      client.log
      server.log
      jack.log
      pipewire.log            # when using the private driver
      packets.jsonl           # negotiation and supporting PCM observations
      client-timing.jsonl     # optional native Step 5 probe output
      client-timing.jsonl.status.json
      server-timing.jsonl     # optional native Step 5 probe output
      server-timing.jsonl.status.json
```

- `manifest.json`: run ID, step and scenario, UTC start/end, `main`, branch
  and merge-base IDs, executable paths and build IDs, command lines, tooling
  checkout revision, client and server versions, current/fade or pre-fade
  branch role, platform/toolchain/audio
  backend, frame sizes (client and server separately), channels, jitter
  settings, client count, thread mode and CPU affinity. Include clean versus
  instrumented mode, the selected pair and direction, schedule ID and groups,
  ordered-hold configuration and actual settings, and warm-up/measured
  boundaries. Record unavailable host
  fields explicitly rather than guessing; retain process PIDs in resource
  records and teardown.
- `loss.jsonl`: timestamp, direction, client ID, sequence or observed order,
  action (drop/forward), and schedule ID; record wrap and no-sequence mode
  explicitly. Include an arm record for loss, or an explicit no-selection
  record for no loss; include a verification summary (or a separate
  `loss_verification` object in `status.json`) showing whether selected
  losses reached the receiver path and control traffic was forwarded. Do not
  claim receiver verification for no loss or for unverified targets. For
  current-branch recovery scenarios retain next-frame availability and
  separate missing-frame/recovery evidence; identify whether any adjacent
  PCM is client output, server mix or unmodified recorder input. For a
  group, record the final missing target and first present frame separately
  from the group start; record hold/delayed-forward actions and timestamps
  independently of selected drops. Record whether look-ahead and fade PCM
  were verified or unavailable; for a mismatch, record raw and server
  frame sizes and the output block separately.
- `timing.jsonl`: timestamp, endpoint, probe/callback name, source,
  sample kind, duration in nanoseconds, cycle deadline, start-to-start
  interval where applicable, and separate `overrun` and `interval_overrun`
  flags; retain optional lock/contention or loss-scenario labels. For clean
  external helper intervals use `endpoint=client`,
  `probe=jack-callback-external`, `source=external-jack-helper`,
  `sample_kind=interval`, `duration_ns=null`, `overrun=null`, and null
  interval/interval-overrun for the first frame; `interval_overrun` compares
  the measured interval with the deadline. Do not treat a null as zero or
  claim clean callback duration. For instrumented native rows retain the
  endpoint and probe name, `source=production-probe`, durations and separate
  intervals; do not add nested JACK/application spans together. Retain
  every whole callback for instrumented acceptance and record recorder
  completeness, dropped samples and expected/observed counts. The external
  helper's start count is not a production callback count. For the current
  branch, label the distinct fade boundary of client/server `receive-raw`
  and the server whole callback as specified in Section D.
- `resources.jsonl`: timestamp, process/host, CPU utilisation and its basis
  (per-core or host-normalised), RSS, peak RSS where available, major page
  faults where available, host available RAM and swap activity, and the
  sampling interval. Identify process role and PID separately from `host`;
  state the CPU percentage basis and use null plus an explicit limitation
  for unavailable fields.
- `status.json`: selected pair, scenario and direction; expected versus
  observed scenario counts; timing source and `whole_callback_acceptance`
  (`not_measured` for Step 6 clean runs); summary statistics (sample count,
  p99, p99.9, maximum and overruns for each available measurement);
  loss verification, resource summaries, failures, unavailable checks and
  teardown status for each process. An operational pass is distinct from
  every-frame acceptance. Preserve failed attempts and logs; never present a
  partial run as a completed matrix. Label fade/recovery verification and
  its observation point separately from operational and timing status.

Steps 5a/5b should finish build/run tooling and timing tests alongside
this document; Steps 6 onwards record reproducible commands and evidence
when running those tools.
Step 4 channel timings and Step 5 diagnostic whole-endpoint measurements
exist. No executable-matrix timing or whole-endpoint acceptance is claimed.

### Other outstanding PR review finding

The [nftables IPv4 validator](../nft/nft_jamulus_loss#L243) still checks
network and broadcast addresses only when the final octet is `0` or `255`.
It misses boundaries such as `.127` and `.128` in `/25` networks. Check
connected prefixes directly while preserving valid hosts and the `/31` and
`/32` exceptions. The other two inline findings checked on 2026-12-27 were
already addressed: the integration-test namespace guard requires a distinct
namespace, and bare `delete` validates ownership before removing the table.
