// Trace input for the scheduler. TraceSource is the only thing the replay harness depends on, so a
// different trace (e.g. Alibaba's) can be added as another implementation without touching the
// scheduler or the harness.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/types.h"

namespace kestrel::trace {

// Traces publish resources normalized so the largest machine is 1.0. The scheduler counts in
// integers, so 1.0 maps to this many units (enough to keep the trace's ~1e-6 precision).
constexpr int64_t kUnitsPerMachine = 1'000'000;

struct TraceJob {
  uint64_t trace_job_id = 0;
  uint32_t task_index = 0;
  TimeUs submit = 0;   // trace time of the first SUBMIT
  TimeUs runtime = 0;  // final attempt: last SCHEDULE -> FINISH
  Resources request;   // normalized units (kUnitsPerMachine == the largest machine)
  int priority = 0;    // parsed, NOT used by the FIFO scheduler
  int trace_attempts = 0;  // how many times the trace scheduled it (evictions/failures + 1)
};

struct TraceMachine {
  uint64_t id = 0;
  Resources capacity;        // at window start (or at its ADD if it joins later)
  bool alive_at_start = false;
  TimeUs added_at = 0;       // window start for alive_at_start machines
};

struct MachineEvent {
  enum Type : int { ADD = 0, REMOVE = 1, UPDATE = 2 };
  TimeUs time = 0;
  uint64_t machine = 0;
  Type type = ADD;
  Resources capacity;  // ADD/UPDATE only, when present
};

// What the loader kept and dropped, by reason. Every task seen in the window lands in exactly one
// of: kept, or one of the dropped_* counters.
struct LoadStats {
  uint64_t tasks_seen = 0;
  uint64_t kept = 0;
  uint64_t dropped_seen_in_previous_part = 0;  // existed before the window (resubmission)
  uint64_t dropped_not_submitted_in_window = 0;  // first event in window was not SUBMIT
  uint64_t dropped_ended_fail = 0;   // last terminal event FAIL, never FINISHed
  uint64_t dropped_ended_kill = 0;
  uint64_t dropped_ended_lost = 0;
  uint64_t dropped_ended_evict = 0;  // evicted and never rescheduled to a FINISH
  uint64_t dropped_still_running = 0;  // no terminal event in window + following part
  uint64_t dropped_no_request = 0;     // CPU or memory request never given
  // Informational (subsets of kept):
  uint64_t kept_after_evict = 0;  // finished after at least one EVICT
  uint64_t kept_after_fail = 0;   // finished after at least one FAIL
  uint64_t clamped_zero_cpu = 0;  // CPU request of 0 raised to 1 unit
  uint64_t clamped_zero_mem = 0;
  uint64_t kept_with_synthesized_event = 0;  // some event had a non-empty "missing info"
  uint64_t task_event_rows = 0;
  // Machines
  uint64_t machines_alive_at_start = 0;
  uint64_t machines_without_capacity = 0;  // excluded
  uint64_t machine_events_in_window = 0;
};

struct TraceWindow {
  std::string description;
  TimeUs start = 0;    // first submission-part timestamp
  TimeUs end = 0;      // last submission-part timestamp
  TimeUs horizon = 0;  // last timestamp examined for finishes
  std::vector<TraceJob> jobs;              // sorted by (submit, job id, task index)
  std::vector<TraceMachine> machines;      // alive at start, or ADDed during [start, horizon]
  std::vector<MachineEvent> machine_events;  // in [start, horizon], time order
  LoadStats stats;
};

class TraceSource {
 public:
  virtual ~TraceSource() = default;
  virtual std::string Name() const = 0;
  virtual Result<TraceWindow> Load() = 0;
};

}  // namespace kestrel::trace
