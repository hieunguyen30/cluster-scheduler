#include "trace/replay_builder.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

#include "sim/rng.h"

namespace kestrel::trace {

namespace {

std::unordered_set<uint64_t> RemovedInWindow(const TraceWindow& w) {
  std::unordered_set<uint64_t> out;
  for (const MachineEvent& e : w.machine_events)
    if (e.type == MachineEvent::REMOVE && e.time >= w.start && e.time <= w.end) out.insert(e.machine);
  return out;
}

// Removed machines first (in window order), then the shuffled filler candidates.
std::vector<size_t> SampleOrder(const TraceWindow& w, uint64_t seed, size_t* n_removed,
                                size_t* removed_total) {
  const auto removed = RemovedInWindow(w);
  *removed_total = removed.size();
  std::vector<size_t> rem, other;
  for (size_t i = 0; i < w.machines.size(); ++i) {
    if (removed.count(w.machines[i].id)) rem.push_back(i);
    else if (w.machines[i].alive_at_start) other.push_back(i);
  }
  sim::Rng rng(seed);
  for (size_t i = other.size(); i > 1; --i) {  // Fisher-Yates with the portable sampler
    size_t j = static_cast<size_t>(rng.Uniform(0, i - 1));
    std::swap(other[i - 1], other[j]);
  }
  *n_removed = rem.size();
  rem.insert(rem.end(), other.begin(), other.end());
  return rem;
}

}  // namespace

MachineSample SampleMachines(const TraceWindow& w, size_t m, uint64_t seed) {
  MachineSample s;
  size_t n_removed = 0;
  std::vector<size_t> order = SampleOrder(w, seed, &n_removed, &s.removed_in_window);
  s.removed_in_sample = n_removed;
  const size_t take = std::min(order.size(), std::max(m, n_removed));
  s.machines.assign(order.begin(), order.begin() + static_cast<long>(take));
  // The selection puts the removed machines first; the replay registers machines in this order,
  // and first-fit (and every policy's lowest-id tie-break) prefers early registrations. Without
  // this shuffle those policies would systematically load the machines that are about to fail.
  sim::Rng order_rng(seed * 0x9E3779B97F4A7C15ull + 1);
  for (size_t i = s.machines.size(); i > 1; --i)
    std::swap(s.machines[i - 1], s.machines[static_cast<size_t>(order_rng.Uniform(0, i - 1))]);
  std::unordered_set<uint64_t> ids;
  for (size_t i : s.machines) ids.insert(w.machines[i].id);
  for (const MachineEvent& e : w.machine_events)
    if (e.type == MachineEvent::REMOVE && e.time >= w.start && e.time <= w.end && ids.count(e.machine))
      ++s.remove_events_in_sample;
  return s;
}

double OfferedLoad(const TraceWindow& w, const MachineSample& s) {
  double cap_cpu = 0, cap_mem = 0;
  for (size_t i : s.machines) {
    cap_cpu += static_cast<double>(w.machines[i].capacity.cpu_millis);
    cap_mem += static_cast<double>(w.machines[i].capacity.mem_mib);
  }
  double work_cpu = 0, work_mem = 0;
  for (const TraceJob& j : w.jobs) {
    work_cpu += static_cast<double>(j.request.cpu_millis) * static_cast<double>(j.runtime);
    work_mem += static_cast<double>(j.request.mem_mib) * static_cast<double>(j.runtime);
  }
  const double span = static_cast<double>(std::max<TimeUs>(1, w.end - w.start));
  if (cap_cpu <= 0 || cap_mem <= 0) return 0;
  return std::max(work_cpu / (span * cap_cpu), work_mem / (span * cap_mem));
}

size_t ChooseMachineCount(const TraceWindow& w, double target_load, uint64_t seed) {
  size_t n_removed = 0, removed_total = 0;
  std::vector<size_t> order = SampleOrder(w, seed, &n_removed, &removed_total);
  // Prefix capacity sums give the load of every candidate m in one pass.
  double work_cpu = 0, work_mem = 0;
  for (const TraceJob& j : w.jobs) {
    work_cpu += static_cast<double>(j.request.cpu_millis) * static_cast<double>(j.runtime);
    work_mem += static_cast<double>(j.request.mem_mib) * static_cast<double>(j.runtime);
  }
  const double span = static_cast<double>(std::max<TimeUs>(1, w.end - w.start));
  double cap_cpu = 0, cap_mem = 0;
  for (size_t k = 0; k < order.size(); ++k) {
    cap_cpu += static_cast<double>(w.machines[order[k]].capacity.cpu_millis);
    cap_mem += static_cast<double>(w.machines[order[k]].capacity.mem_mib);
    if (k + 1 < n_removed) continue;
    const double load = std::max(work_cpu / (span * cap_cpu), work_mem / (span * cap_mem));
    if (load <= target_load) return k + 1;
  }
  return order.size();
}

sim::ReplayInput BuildReplayInput(const TraceWindow& w, const MachineSample& s, double compression,
                                  BuildStats* st) {
  BuildStats local;
  if (st == nullptr) st = &local;
  *st = BuildStats{};
  if (compression <= 0) compression = 1;
  auto scale = [&](TimeUs t) { return static_cast<TimeUs>(static_cast<double>(t - w.start) / compression); };

  sim::ReplayInput in;
  in.window_start = 0;
  in.window_end = scale(w.end);
  std::unordered_map<uint64_t, size_t> idx_of;  // trace machine id -> replay machine index
  for (size_t i : s.machines) {
    const TraceMachine& m = w.machines[i];
    sim::ReplayMachine rm;
    rm.name = "m" + std::to_string(m.id);
    rm.capacity = m.capacity;
    rm.join = scale(std::max(m.added_at, w.start));
    idx_of[m.id] = in.machines.size();
    in.machines.push_back(rm);
    ++st->capacity_mix[{m.capacity.cpu_millis, m.capacity.mem_mib}];
  }

  // Machine events of sampled machines: REMOVEs inside the window; re-ADDs (after a removal)
  // up to the horizon so removed machines can come back while the tail of the work runs.
  std::unordered_set<uint64_t> removed_once;
  for (const MachineEvent& e : w.machine_events) {
    auto it = idx_of.find(e.machine);
    if (it == idx_of.end()) continue;
    if (e.type == MachineEvent::UPDATE) { ++st->update_events_ignored; continue; }
    if (e.type == MachineEvent::REMOVE) {
      if (e.time < w.start || e.time > w.end) continue;
      in.events.push_back({sim::ReplayMachineEvent::REMOVE, scale(e.time), it->second});
      removed_once.insert(e.machine);
      ++st->remove_events;
    } else if (e.type == MachineEvent::ADD && removed_once.count(e.machine)) {
      in.events.push_back({sim::ReplayMachineEvent::ADD, scale(e.time), it->second});
      ++st->readd_events;
    }
  }

  st->jobs_in = w.jobs.size();
  for (const TraceJob& j : w.jobs) {
    bool fits_some = false;  // must fit ONE machine, not the per-dimension maxima
    for (const auto& [cap, n] : st->capacity_mix)
      if (j.request.FitsIn({cap.first, cap.second})) { fits_some = true; break; }
    if (!fits_some) { ++st->jobs_dropped_too_big; continue; }
    sim::ReplayJob rj;
    rj.submit = scale(j.submit);
    rj.runtime = std::max<TimeUs>(1, static_cast<TimeUs>(static_cast<double>(j.runtime) / compression));
    rj.request = j.request;
    rj.trace_job = j.trace_job_id;
    rj.trace_task = j.task_index;
    in.jobs.push_back(rj);
  }
  return in;
}

}  // namespace kestrel::trace
