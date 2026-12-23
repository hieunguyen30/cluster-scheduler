# Kestrel

A small cluster scheduler in C++20: you submit jobs that need some CPU and memory, and Kestrel decides which machine runs each one, keeps them running when machines die, and survives its own crashes.

## Motivation

I wanted to understand why jobs on a busy cluster spend so long waiting. Choosing which machine a job goes to seemed like the obvious lever, so I built a scheduler, replayed real job data from Google's 2011 cluster trace through it, and measured where the time actually went.

## What I found

The placement strategy barely mattered. A smarter "best fit" policy beat simpler ones by only about 1 point of CPU utilization on made-up workloads, and on the real trace it didn't win at all. The real problem was the queue itself: a large job at the front blocked everything behind it, even when the cluster had enough free space for those smaller jobs.

Letting small jobs jump ahead (backfill scheduling), while reserving room so the big job still gets its turn, cut median wait time by about 80%.

That made the single longest wait worse (up to 30% longer). I measured why instead of guessing: the big job at the front wasn't stuck long, but big jobs queued behind other big jobs aged before they reached the front. Pausing backfill once the front job has waited past an age limit fixed it: in the busiest window, wait time beat the plain queue at every percentile, worst case included, in 20 of 20 runs, and the median was still 70% lower.

## How it works

```mermaid
flowchart LR
    CLI[kestrelctl] -->|submit job| CP[Control plane<br/>queue + placement policy]
    CP --> WAL[(Write-ahead log)]
    CP -->|assignments| W1[Worker]
    CP -->|assignments| W2[Worker]
    W1 -->|heartbeat| CP
    W2 -->|heartbeat| CP
```

- **Control plane:** keeps the job queue and places each job on a worker using a pluggable policy (round-robin, first-fit, best-fit).
- **Backfill:** when the front job doesn't fit, smaller jobs behind it can go ahead; one machine is held for the front job, and backfill pauses once the front job is older than an age limit.
- **Workers:** run jobs as processes and send heartbeats. A worker that goes silent for 5 seconds is marked dead, and its jobs are rescheduled.
- **Crash recovery:** every change is written to a log first, so if the control plane is killed it replays the log and picks up where it left off.
- **No double runs:** each worker registration and job assignment gets a version number, so a frozen worker that comes back can't keep running stale copies.
- **Simulator:** the same scheduler core runs in a fast simulator, so policies can be compared across many randomized workloads.

## Results

- **Backfill:** median queue wait about **80% shorter** on the Google trace.
- **Age limit:** in the busiest window, better than the plain queue at **every percentile in 20 of 20 runs**, with the median still **70% lower**.
- **Worker failures:** with machines killed mid-run, every job still finished in **15 of 15 runs**, with no job running twice at once.
- **Control-plane crash:** killing the control plane mid-run lost **0 jobs** and ran **0 jobs twice**.
- **On GKE:** 3,200 jobs across 9 workers all succeeded; after the control-plane pod was deleted, every worker re-registered within **1.7 s** and no jobs were lost.

Full setup and raw outputs are in [results/](results/).

## Quick start

```bash
scripts/build.sh plain       # build and run tests
scripts/demo_local.sh        # control plane + 2 workers + CLI
scripts/demo_restart.sh      # kill the control plane mid-run and recover from the log
```

Also runs on Kubernetes (GKE Autopilot) with Terraform and Cloud Build. See [docs/GKE.md](docs/GKE.md).

**Stack:** C++20, gRPC, Protocol Buffers, CMake, Docker, Kubernetes, Terraform.

## Limitations

- The trace experiments are simulations, and the failure tests ran as local processes on one machine. The GKE run was small (9 workers, one run per setting).
- The age limit is a dial: set too low it falls back to the plain queue, and in the most overloaded window it fixes the worst case but gives back the gain at the 95th percentile.
- One global lock plus a disk sync on every log write caps throughput at roughly 255 changes per second.
