// Turns a TraceWindow into scheduler input: picks the machine sample, applies time compression
// and produces a sim::ReplayInput.
#pragma once

#include <map>
#include <vector>

#include "sim/replay.h"
#include "trace/trace_source.h"

namespace kestrel::trace {

struct MachineSample {
  std::vector<size_t> machines;   // indices into TraceWindow::machines
  size_t removed_in_window = 0;   // distinct machines with a REMOVE in [start, end]
  size_t removed_in_sample = 0;   // of those, how many have known capacity (all are sampled)
  size_t remove_events_in_sample = 0;  // REMOVE events in [start, end] on sampled machines
};

// Every machine REMOVEd during [start, end] is included (so the failure experiment sees all real
// removals), then the sample is filled up to `m` with machines that were up at the window start,
// in a seeded random order. If m is smaller than the number of removed machines, the sample is
// just the removed machines.
MachineSample SampleMachines(const TraceWindow& w, size_t m, uint64_t seed);

// Offered load of the window's jobs on a sample: max over CPU and memory of
//   sum(request x runtime) / (window length x sum(capacity)).
double OfferedLoad(const TraceWindow& w, const MachineSample& s);

// Smallest m whose sample has offered load <= target (samples grow by prefix, so load falls as m
// grows). Returns at least the number of removed machines.
size_t ChooseMachineCount(const TraceWindow& w, double target_load, uint64_t seed);

struct BuildStats {
  size_t jobs_in = 0;
  size_t jobs_dropped_too_big = 0;  // request exceeds every sampled machine: could never run
  size_t remove_events = 0;         // REMOVEs of sampled machines in [start, end]
  size_t readd_events = 0;          // ADDs of sampled machines after a removal, up to the horizon
  size_t update_events_ignored = 0; // capacity UPDATEs are not replayed
  std::map<std::pair<int64_t, int64_t>, size_t> capacity_mix;  // sampled (cpu, mem) -> count
};

// Times become (t - window start) / compression, in microseconds. Runtimes are divided too (min
// 1 us). Machines are named "m<trace id>".
sim::ReplayInput BuildReplayInput(const TraceWindow& w, const MachineSample& s, double compression,
                                  BuildStats* stats);

}  // namespace kestrel::trace
