# Bug log

One dated entry per real bug: symptom, cause, fix, and how it is tested.

## 2026-10-12: failure detector declared every worker dead after a control-plane stall

* **Symptom:** a control-plane restart test failed about 2 runs in 25; both workers were declared
  DEAD with identical silence (~1.36 s) shortly after re-registering.
* **Cause:** the write-ahead-log `fdatasync` runs under the control plane's single mutex. A slow
  fsync froze heartbeat handling; the detector thread woke up late, saw every worker "silent" for
  longer than the dead timeout, and killed them before the queued heartbeats were processed.
* **Fix:** the detector measures its own tick lateness and credits that stall back to every live
  worker's last-heartbeat time (`ClusterState::CreditSilence`); stalls are counted in a metric.
* **Test:** `DetectorSelfMonitoring.*` freezes the control plane through a slow journal; it fails
  with the fix disabled and passes with it. The formerly flaky test then passed 40/40 runs.

## 2026-10-12: workers took 5-8 s to reconnect after the control-plane pod died

* **Symptom:** on a local kind cluster, killing the control-plane pod made the restarted control
  plane declare live workers dead and requeue running jobs.
* **Cause:** deleting a pod removes its IP without sending TCP resets. Workers' gRPC connections
  were black-holed; without keepalive they kept writing into them until the dead-worker timeout
  had already passed on the new control plane.
* **Fix:** workers rebuild their gRPC channel after 3 consecutive failed RPCs and send keepalive
  pings; the control plane gives replayed workers a recovery grace period before they can be
  declared dead.
* **Test:** `Reconnect.WorkerRecoversPromptlyFromABlackholedConnection` (black-holing TCP proxy);
  re-measured on kind: all workers re-registered in 3.2 s instead of 5-8 s.

## 2026-11-02: `.gitignore` pattern would have hidden the new docs/DESIGN.md

* **Symptom:** none yet; found while adding `docs/DESIGN.md`.
* **Cause:** the ignore rule `DESIGN.md` (meant for a private note in the repo root) has no
  leading slash, so git applies it in every directory, including `docs/`.
* **Fix:** anchored the private-note patterns to the root (`/DESIGN.md`), and added `data/` so
  trace files can never be committed. Verified with `git check-ignore -v`.

## 2026-11-02: replay over-reported utilization when the window ended idle

* **Symptom:** `Replay.UtilizationOnlyCountsTheReportingWindow` measured 0.50 for a job using half
  a machine for half the window (expected 0.25).
* **Cause:** allocation was integrated only between events. After the last event nothing
  integrated the rest of the window, so an idle tail was simply missing from the average.
* **Fix:** integration is a function called before each event batch and once more up to the window
  end after the loop.
* **Test:** the test above, written with the expected value worked out by hand before running it.

## 2026-11-02: trace loader took a task's priority from its last event, not its scheduled attempt

* **Symptom:** a fixture task submitted and scheduled at priority 2 was loaded with priority 0.
* **Cause:** every event overwrote the stored priority, including the FINISH row.
* **Fix:** priority (like the resource request) is captured at the final SCHEDULE, i.e. what the
  replayed attempt ran with. Priority is not used for placement, so no benchmark was affected.
* **Test:** `TraceFixture.ParsesTimesRuntimesRequestsAndPriority`.
