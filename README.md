# cluster-scheduler

A small Borg/Kubernetes-inspired cluster scheduler in C++20. Clients submit jobs with CPU/memory
requests; a control plane places them on worker agents using a pluggable bin-packing policy
(round-robin, first-fit, least-loaded, best-fit); dead workers are detected by heartbeat and their
jobs rescheduled (at-least-once execution, exactly one committed result, with epoch/generation
fencing); a write-ahead log lets the control plane survive a crash.

**Trace-driven simulation replaying 47,766 jobs from Google's 2011 cluster trace**
(ClusterData2011_2, three 83.5-minute windows, with the trace's real machine-removal events driving
the failure path). Why: a synthetic workload made best-fit look like a clear winner; on real
tasks it is not (see [Results](#results)).

Docs: [docs/DESIGN.md](docs/DESIGN.md) (decisions and reasoning), [docs/BENCHMARKS.md](docs/BENCHMARKS.md)
(measured numbers only), [docs/BUGS.md](docs/BUGS.md) (dated bug log), [docs/GKE.md](docs/GKE.md)
(container image, Kubernetes manifests, Terraform and Cloud Build for GKE Autopilot).

## Architecture

```
   cschedctl / csched_loadgen  --gRPC-->  csched_control (one process, one mutex)
                                              ClusterState + FIFO queue + PlacementPolicy
                                              threads: gRPC handlers, scheduler, failure detector
                                              WAL file (CRC32C frames, fdatasync)  /metrics :9090
                                                 ^ Register / Heartbeat (replies carry assignments,
                                                 |   kill orders, acks)
                                         csched_worker x N  (runs each job as a subprocess)

   data/*.csv.gz --> TraceSource --> sample M machines --> replay engine (virtual clock) driving the
                     (Google 2011)   + time compression     SAME ClusterState / Scheduler / policies
```

* **Failure model:** SUSPECT after 3 s of silence (no new placements), DEAD after 5 s (jobs requeued
  at the front). Each registration gets a new epoch (fences zombie workers); each assignment a new
  generation (fences zombie results).
* **Restart:** replay the WAL, invalidate all epochs, workers re-register reporting what they run;
  matching jobs are adopted, unknown ones killed.
* **Trace replay:** one trace task = one job; requests are normalized (1.0 = the largest machine);
  priority is parsed but ignored (FIFO). The loader sits behind a `TraceSource` interface so
  another trace can be added without touching the scheduler.

## Results

Measured; details, seeds and caveats in [docs/BENCHMARKS.md](docs/BENCHMARKS.md), raw outputs in
[results/](results/).

* **Placement on the real trace (3 windows x 5 machine samples).** Best-fit does **not** win. It was
  the worst of four policies in all 5 samples of window B (about 16% higher median queue wait than
  round-robin, 2.5 points lower utilization), slightly worse in A, and best only on tail wait in C
  (3-12% lower p95), where a lighter load reverses it again.
* **Backfill fixes what placement could not.** Strict FIFO's head-of-line blocking, not machine
  choice, dominated waiting. Backfill with a one-machine reservation for the blocked head (no
  runtime estimates needed, starvation-free) cut **median queue wait 78-87%** in the two loaded
  windows and **p95 wait 77-80%** in the third, raised utilization 4-5 points; these gains held for every
  policy in every seed. Cost: the longest wait grew 6% (A) and 22-39% (B).
* **Heartbeat-freshness filter.** Placing only on machines that heartbeated in the last 1.5 s cut
  placements onto already-dead machines by 24-62%; it barely changes wasted work (that comes from
  work already running when a machine dies).
* **Real machine removals (14 / 13 / 19 per window).** Detection took 4.6-4.7 s for a 5 s timeout
  (set by the heartbeat settings, scaled by the time compression); 140-270 jobs were rerun per
  window; **every one of 955,320 job completions across 60 runs (3 windows x 4 policies x 5
  samples) was committed exactly once.**
* **Earlier synthetic benchmark (simulator, 50 seeds).** Best-fit beat first-fit and round-robin with
  95% CIs excluding zero, but by about 1 point of utilization: the result that the trace replay
  did not confirm.
* **Real processes (local, loopback):** a killed worker is detected in 4.5-6 s and every job still
  finishes; a frozen agent's duplicate jobs are fenced 0.06 s after it resumes; `kill -9` of the
  control plane lost and duplicated nothing in 5 runs; an fsync per WAL append caps the control
  plane at about 255 mutations/s on this disk.

## Build and run (WSL2 Ubuntu 24.04)

```bash
sudo apt-get install -y build-essential clang cmake ninja-build pkg-config \
     libgrpc++-dev libprotobuf-dev protobuf-compiler-grpc zlib1g-dev python3
scripts/build.sh plain|asan|tsan   # build into ~/csched-build/<mode> and run ctest
scripts/exp_trace_placement.sh     # trace placement benchmark (needs data/, see below)
scripts/exp_trace_failures.sh      # trace failure-recovery benchmark
scripts/exp_trace_backfill.sh      # backfill and heartbeat-freshness benchmark
scripts/demo_local.sh              # control plane + 2 workers + CLI on this machine
scripts/demo_restart.sh            # kill -9 the control plane mid-run, restart from the WAL
```

One replay by hand: `~/csched-build/plain/src/trace_bench --data data --window A --failures on`.

**156 tests** pass in plain, ASan+UBSan and TSan builds (unit, trace-loader fixtures, replay
engine, WAL truncation sweep, real-gRPC integration, failure, restart and reconnect tests). TSan
runs with `ignore_noninstrumented_modules` and three narrow suppressions for the distro's
uninstrumented gRPC ([tests/tsan.supp](tests/tsan.supp)): no race was found in this project's own
code, but TSan cannot see inside gRPC.

## Trace data

The trace is not in this repository (`data/` is git-ignored). It is public and needs no account:
bucket `clusterdata-2011-2`, about 41 GB in total, of which this project uses about 22 MB.

```bash
mkdir -p data/task_events data/job_events data/machine_events
base=https://commondatastorage.googleapis.com/clusterdata-2011-2
curl -fsSL -o data/schema.csv "$base/schema.csv"
curl -fsSL -o data/README "$base/README"
curl -fsSL -o data/machine_events/part-00000-of-00001.csv.gz "$base/machine_events/part-00000-of-00001.csv.gz"
for i in 0 1 2 3 4 5 6 7 8 9; do
  for t in task_events job_events; do
    curl -fsSL -o "data/$t/part-0000$i-of-00500.csv.gz" "$base/$t/part-0000$i-of-00500.csv.gz"
  done
done
```

(`gsutil cp gs://clusterdata-2011-2/...` works too; the bucket also has a `SHA256SUM` file for
`sha256sum --check`.)

**Citation and license.** Google cluster-usage trace `clusterdata-2011-2`, by John Wilkes and
Charles Reiss, licensed CC-BY 4.0 (https://creativecommons.org/licenses/by/4.0/); described at
https://github.com/google/cluster-data/blob/master/ClusterData2011_2.md. Format: C. Reiss,
J. Wilkes, J. L. Hellerstein, *Google cluster-usage traces: format + schema*, Google Inc.,
version 2.1, revised 2014-11-17.

## Layout

```
proto/  src/{core,sim,trace,wal,control,worker,cli,common}  tests/  scripts/  results/
deploy/{k8s,kind}  terraform/  Dockerfile  cloudbuild.yaml  docs/
```
