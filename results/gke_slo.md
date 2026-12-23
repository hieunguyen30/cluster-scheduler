# GKE Autopilot run: scheduling SLO (p99 submit -> assignment < 2 s)

Date: 2026-11-22. Cluster: GKE Autopilot, us-central1, project conte-515519. Image `slo1`.
1 control plane (best-fit, WAL sync=every, PD `standard-rwo`), 9 workers (3 x 2c/8GiB, 4c/16GiB,
8c/32GiB logical), heartbeat 200 ms. Load from `csched_loadgen` as an in-cluster Job, time-scale 5.
`queue_wait` = submit -> first assignment, measured by the load generator.

| run | backfill | load | jobs | seed | wait p50 (s) | wait p99 (s) | SLO met |
|---|---|---|---|---|---|---|---|
| fifo | none | 0.85 | 200 | 1 | 0.004 | 0.189 | yes |
| fifo-l85 | none | 0.85 | 300 | 1 | 0.004 | 0.296 | yes |
| fifo-l85 | none | 0.85 | 300 | 2 | 0.433 | **3.034** | no |
| fifo-l85 | none | 0.85 | 300 | 3 | 1.226 | 1.766 | yes |
| fifo-l115 | none | 1.15 | 300 | 1 | 0.818 | 1.975 | yes (barely) |
| fifo-l115 | none | 1.15 | 300 | 2 | 1.474 | **5.418** | no |
| bf-l85 | reserve | 0.85 | 300 | 1 | 0.004 | 0.334 | yes |
| bf-l85 | reserve | 0.85 | 300 | 2 | 0.066 | **2.795** | no |
| bf-l85 | reserve | 0.85 | 300 | 3 | 0.636 | 1.753 | yes |
| bf-l115 | reserve | 1.15 | 300 | 1 | 0.004 | 1.765 | yes |
| bf-l115 | reserve | 1.15 | 300 | 2 | 0.367 | **5.024** | no |

All 3,200 jobs succeeded; 0 failed, 0 retried. One run per row: n is tiny, no CI claimed.

Findings:
* The SLO breaks under load (2 of 5 FIFO runs at 300 jobs), always on the seeds where the queue
  is non-empty for most of the run. It is queueing for capacity, not control-plane latency: at
  low occupancy p50 is ~4 ms.
* Backfill cuts the median sharply (seed 2 at 0.85: 0.433 -> 0.066 s; seed 1 at 1.15:
  0.818 -> 0.004 s) but barely moves p99 (3.03 -> 2.80 s, 5.42 -> 5.02 s). The tail is the
  large jobs themselves waiting for a whole machine, which backfill does not speed up; this matches
  the trace replay (median wait down, worst case not).
* Control-plane kill (`kubectl delete pod --force`): replayed 9,618 WAL records (3,200 jobs);
  all 9 workers re-registered 1.63-1.67 s after the new control plane was listening; 0 workers
  marked dead, 0 jobs lost. (kind: 3.2 s after the D38 fix.)

## Run 2: SLO split (image `slo2`)

The first SLO mixed scheduler latency with waiting for capacity. New metrics:
`csched_scheduling_latency_fit_seconds` (SLO: submit -> first assignment, only jobs that fitted on
some ALIVE worker at submission; target 99% <= 0.5 s) and `csched_queue_wait_seconds{size=...}`
(SLI, all jobs). Per-run values are bucket deltas of `/metrics` before/after each run; "p99 <=" is
the histogram bucket bound. Same seeds and load as run 1.

| seed / load | FIFO: fit jobs <= 0.5 s | backfill: fit jobs <= 0.5 s | FIFO p99 large | backfill p99 small / large |
|---|---|---|---|---|
| 1 / 0.85 | 100.0% (n=282) | 100.0% (n=279) | <= 0.5 s | <= 0.1 / <= 0.5 s |
| 2 / 0.85 | 64.5% (n=220) | 88.6% (n=220) | <= 5 s | <= 1 / <= 5 s |
| 3 / 0.85 | 30.8% (n=214) | 50.5% (n=206) | <= 2.5 s | <= 2 / <= 2.5 s |
| 1 / 1.15 | 52.0% (n=246) | 86.2% (n=239) | <= 2.5 s | <= 1 / <= 5 s |
| 2 / 1.15 | 40.2% (n=219) | 58.1% (n=203) | <= 5 s | <= 5 / <= 10 s |

* Under FIFO, most jobs that FIT when submitted still waited > 0.5 s: they queued behind a head
  that fitted nowhere. The split SLO makes head-of-line blocking visible as a scheduler failure.
* Backfill raises SLO attainment in every loaded run (+18 to +34 points) and small jobs' p99
  drops (e.g. <= 5 s -> <= 1 s), while large jobs wait as long or longer (the reservation cost).
* Still short of 99% under load. Remaining causes, not separated by this metric: the job fitted
  only on the reserved machine, or earlier queued jobs claimed the space it fitted into.

Deploy bugs found on first apply (fixed): Autopilot rejected `monitoring_config` without
`enable_components`; `gke_deploy.sh` did not rewrite the `:dev`-tagged image; the PodMonitoring
CRD was not yet installed on a fresh cluster (re-run); a StatefulSet pod stuck in ImagePullBackOff
had to be deleted to pick up the fixed image. Also: the scheduling-latency histogram had no 2 s
bucket (1 -> 2.5 s), added so the SLO can be read exactly.
