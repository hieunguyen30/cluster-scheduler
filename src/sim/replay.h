// Trace replay engine: a discrete-event simulation (virtual integer-microsecond clock, events
// ordered by (time, sequence)) that drives the SAME ClusterState / Scheduler / policies the real
// control plane uses.
//
// With failures enabled it also drives the real failure path: every live machine heartbeats
// (ClusterState::Heartbeat), a detector ticks (ClusterState::CheckWorkers), a REMOVEd machine
// simply stops heartbeating and its running work dies; it is declared SUSPECT/DEAD by the normal
// thresholds, its jobs are LOST and requeued, and a re-ADDed machine re-registers (new epoch,
// reconcile). Nothing in the failure path is special-cased for the simulator.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/scheduler.h"
#include "core/types.h"

namespace csched::sim {

struct ReplayMachine {
  std::string name;
  Resources capacity;
  TimeUs join = 0;  // registers with the scheduler at this time
};

struct ReplayMachineEvent {
  enum Kind { REMOVE, ADD } kind = REMOVE;
  TimeUs time = 0;
  size_t machine = 0;  // index into ReplayInput::machines
};

struct ReplayJob {
  TimeUs submit = 0;
  TimeUs runtime = 0;
  Resources request;
  uint64_t trace_job = 0;
  uint32_t trace_task = 0;
};

struct ReplayInput {
  std::vector<ReplayMachine> machines;
  std::vector<ReplayMachineEvent> events;  // used only when failures are enabled
  std::vector<ReplayJob> jobs;             // any order; submit times decide arrival
  TimeUs window_start = 0;                 // utilization is reported over [start, end)
  TimeUs window_end = 0;
};

// Heartbeat / detection settings, in replay time. With a time-compressed trace these are the
// real system's settings; in trace time they correspond to (setting x compression factor).
struct FailureModel {
  bool enabled = false;
  TimeUs heartbeat = 1 * kSecond;
  TimeUs suspect_after = 3 * kSecond;
  TimeUs dead_after = 5 * kSecond;
  TimeUs detector_interval = 250 * kMillisecond;
  uint64_t seed = 1;  // heartbeat phases
};

struct ReplayOptions {
  std::string policy = "best-fit";
  SchedulerOptions scheduler;  // backfill and heartbeat-freshness settings
  FailureModel failures;
  int max_attempts = 10;  // per job; only machine losses consume attempts
  bool check_invariants = false;
};

struct ReplayResult {
  std::string policy;
  size_t jobs = 0, completed = 0, failed = 0, stranded = 0;
  TimeUs makespan = 0;       // first submit -> last completion
  // Time-averaged allocation / capacity of machines that are up, over [window_start, end).
  double cpu_util_window = 0, mem_util_window = 0;
  double cpu_util_busy = 0, mem_util_busy = 0;  // only while the pending queue is non-empty
  double busy_fraction = 0;                      // of the window
  // Fragmentation: share of busy time in which the queue head fits in the AGGREGATE free capacity
  // of up machines but on no single machine (head-of-line blocked by fragmentation, not by
  // lack of capacity). Head only: jobs behind it are not examined.
  double frag_fraction_busy = 0;
  // Queue wait: submit -> first assignment.
  TimeUs wait_p50 = 0, wait_p95 = 0, wait_p99 = 0, wait_max = 0;
  double wait_mean = 0;
  size_t max_queue_depth = 0;
  uint64_t escalated_passes = 0;  // passes that skipped backfill (SchedulerOptions::escalate_after)
  TimeUs head_blocked_max = 0;    // longest any one queue head sat blocked

  // ---- failures (zero when disabled) ----
  size_t removals_applied = 0;        // REMOVE events that hit a registered, live machine
  size_t readds_applied = 0;
  size_t workers_declared_dead = 0;
  size_t false_dead = 0;              // declared DEAD without having been removed (should be 0)
  size_t killed_attempts = 0;         // attempts that were running when their machine went away
  size_t attempts_on_dead_machine = 0;  // placed on a removed machine before it was detected
  size_t lost_attempts = 0;           // LOST transitions (each costs the job one attempt)
  size_t jobs_rerun = 0;              // jobs with more than one attempt
  double wasted_task_seconds = 0;     // runtime thrown away by killed attempts
  double wasted_cpu_seconds = 0;      // same, weighted by CPU request (normalized machines x s)
  double extra_queue_wait_seconds = 0;  // sum over reruns: requeue -> next assignment
  std::vector<TimeUs> detection_delays;  // removal -> DEAD, per removal
  std::vector<TimeUs> recovery_times;    // work lost -> running again, per lost attempt
  // Exactly-once completion: FINISH records committed to the journal per job.
  size_t jobs_with_one_finish = 0;
  size_t jobs_with_multiple_finish = 0;
  size_t completions_dropped = 0;     // completions of attempts whose machine had died
  uint64_t stale_reports_ignored = 0;
};

ReplayResult RunReplay(const ReplayInput& input, const ReplayOptions& options);

}  // namespace csched::sim
