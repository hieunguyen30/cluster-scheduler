// trace_bench: replay a window of a real cluster trace through the scheduler.
//
//   trace_bench --data data --window A [--policies best-fit,first-fit,...] [--machines M |
//               --target-load 0.85] [--seed 1] [--compression 60] [--failures off|on]
//               [--csv out.csv] [--check]
//
// Prints what the loader kept and dropped, the machine sample, and one RESULT line per policy.
// Queue waits and makespan are in TRACE seconds. Failure detection/recovery times are printed in
// trace seconds and in replay seconds (the time a real deployment replaying at --compression
// would see; the heartbeat settings are in replay time).
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

#include "common/flags.h"
#include "core/placement_policy.h"
#include "sim/replay.h"
#include "sim/simulator.h"
#include "trace/google_trace.h"
#include "trace/replay_builder.h"

using namespace kestrel;

namespace {

std::vector<std::string> SplitList(const std::string& s) {
  std::vector<std::string> out;
  std::stringstream ss(s);
  std::string item;
  while (std::getline(ss, item, ','))
    if (!item.empty()) out.push_back(item);
  return out;
}

double Mean(const std::vector<TimeUs>& v) {
  if (v.empty()) return 0;
  double s = 0;
  for (TimeUs x : v) s += static_cast<double>(x);
  return s / static_cast<double>(v.size());
}
TimeUs Max(const std::vector<TimeUs>& v) {
  TimeUs m = 0;
  for (TimeUs x : v) m = std::max(m, x);
  return m;
}

}  // namespace

int main(int argc, char** argv) {
  Flags f(argc, argv, {"check"});
  const std::string window = f.Str("window", "A");
  trace::GoogleWindowConfig gc;
  gc.data_dir = f.Str("data", "data");
  if (!trace::GoogleWindowPreset(window, &gc)) {
    std::fprintf(stderr, "unknown window %s (use A, B or C)\n", window.c_str());
    return 2;
  }
  const double compression = f.Double("compression", 60.0);
  const uint64_t seed = static_cast<uint64_t>(f.Int("seed", 1));
  const bool failures = f.Str("failures", "off") == "on";
  const auto policies =
      SplitList(f.Str("policies", "best-fit,first-fit,least-loaded,round-robin"));

  trace::GoogleTraceSource src(gc);
  auto loaded = src.Load();
  if (!loaded.ok()) {
    std::fprintf(stderr, "load failed: %s\n", loaded.status().message().c_str());
    return 1;
  }
  const trace::TraceWindow& w = loaded.value();
  const trace::LoadStats& ls = w.stats;

  size_t m = static_cast<size_t>(f.Int("machines", 0));
  const double target = f.Double("target-load", 0.85);
  if (m == 0) m = trace::ChooseMachineCount(w, target, seed);
  trace::MachineSample sample = trace::SampleMachines(w, m, seed);
  trace::BuildStats bs;
  sim::ReplayInput input = trace::BuildReplayInput(w, sample, compression, &bs);

  std::printf("# trace_bench source=%s window=%s (%s) start=%.1fs end=%.1fs horizon=%.1fs\n",
              src.Name().c_str(), window.c_str(), w.description.c_str(), w.start / 1e6,
              w.end / 1e6, w.horizon / 1e6);
  std::printf("# tasks: seen=%llu kept=%llu | dropped: in_previous_part=%llu not_submitted_in_window=%llu "
              "ended_fail=%llu ended_kill=%llu ended_lost=%llu ended_evict=%llu still_running=%llu "
              "no_request=%llu\n",
              (unsigned long long)ls.tasks_seen, (unsigned long long)ls.kept,
              (unsigned long long)ls.dropped_seen_in_previous_part,
              (unsigned long long)ls.dropped_not_submitted_in_window,
              (unsigned long long)ls.dropped_ended_fail, (unsigned long long)ls.dropped_ended_kill,
              (unsigned long long)ls.dropped_ended_lost, (unsigned long long)ls.dropped_ended_evict,
              (unsigned long long)ls.dropped_still_running, (unsigned long long)ls.dropped_no_request);
  std::printf("# kept detail: after_evict=%llu after_fail=%llu clamped_cpu0=%llu clamped_mem0=%llu "
              "with_synthesized_event=%llu task_event_rows=%llu\n",
              (unsigned long long)ls.kept_after_evict, (unsigned long long)ls.kept_after_fail,
              (unsigned long long)ls.clamped_zero_cpu, (unsigned long long)ls.clamped_zero_mem,
              (unsigned long long)ls.kept_with_synthesized_event,
              (unsigned long long)ls.task_event_rows);
  std::printf("# machines: known=%zu alive_at_start=%llu without_capacity=%llu | sample M=%zu "
              "(target_load=%.2f offered_load=%.3f seed=%llu) removed_in_window=%zu "
              "removed_in_sample=%zu remove_events_in_sample=%zu readd_events=%zu "
              "update_events_ignored=%zu\n",
              w.machines.size(), (unsigned long long)ls.machines_alive_at_start,
              (unsigned long long)ls.machines_without_capacity, sample.machines.size(), target,
              trace::OfferedLoad(w, sample), (unsigned long long)seed, sample.removed_in_window,
              sample.removed_in_sample, sample.remove_events_in_sample, bs.readd_events,
              bs.update_events_ignored);
  std::printf("# sample capacity mix (normalized cpu, mem: count):");
  for (const auto& [cap, n] : bs.capacity_mix)
    std::printf(" (%.4g, %.4g):%zu", cap.first / 1e6, cap.second / 1e6, n);
  std::printf("\n# jobs: loaded=%zu dropped_fit_no_sampled_machine=%zu replayed=%zu "
              "compression=%.0f failures=%s\n",
              bs.jobs_in, bs.jobs_dropped_too_big, input.jobs.size(), compression,
              failures ? "on" : "off");

  std::ofstream csv;
  if (f.Has("csv")) {
    csv.open(f.Str("csv"), std::ios::app);
    csv.seekp(0, std::ios::end);
    if (csv.tellp() == 0)
      csv << "window,policy,failures,compression,seed,machines,jobs,completed,stranded,failed,"
             "wait_p50_s,wait_p95_s,wait_p99_s,wait_mean_s,cpu_util,mem_util,cpu_util_busy,"
             "busy_fraction,makespan_s,removals_applied,readds,lost_attempts,jobs_rerun,"
             "killed_attempts,attempts_on_dead_machine,wasted_task_s,wasted_cpu_s,"
             "extra_queue_wait_s,detect_mean_real_s,detect_max_real_s,recover_mean_real_s,"
             "recover_max_real_s,jobs_one_finish,jobs_multi_finish,false_dead\n";
  }

  const double to_trace_s = compression / 1e6;  // replay microseconds -> trace seconds
  for (const std::string& p : policies) {
    sim::ReplayOptions o;
    o.policy = p;
    o.failures.enabled = failures;
    o.failures.heartbeat = f.Int("heartbeat-ms", 1000) * kMillisecond;
    o.failures.suspect_after = f.Int("suspect-ms", 3000) * kMillisecond;
    o.failures.dead_after = f.Int("dead-ms", 5000) * kMillisecond;
    o.failures.detector_interval = f.Int("detector-ms", 250) * kMillisecond;
    o.failures.seed = seed;
    o.check_invariants = f.Has("check");
    if (!MakePolicy(p)) {
      std::fprintf(stderr, "unknown policy %s\n", p.c_str());
      return 2;
    }
    sim::ReplayResult r = sim::RunReplay(input, o);
    char line[2048];
    std::snprintf(line, sizeof line,
                  "RESULT window=%s policy=%s failures=%s machines=%zu jobs=%zu completed=%zu "
                  "stranded=%zu failed=%zu wait_p50_s=%.1f wait_p95_s=%.1f wait_p99_s=%.1f "
                  "wait_mean_s=%.1f cpu_util=%.4f mem_util=%.4f cpu_util_busy=%.4f "
                  "busy_fraction=%.4f makespan_s=%.0f",
                  window.c_str(), r.policy.c_str(), failures ? "on" : "off",
                  input.machines.size(), r.jobs, r.completed, r.stranded, r.failed,
                  r.wait_p50 * to_trace_s, r.wait_p95 * to_trace_s, r.wait_p99 * to_trace_s,
                  r.wait_mean * to_trace_s, r.cpu_util_window, r.mem_util_window,
                  r.cpu_util_busy, r.busy_fraction, r.makespan * to_trace_s);
    std::string out = line;
    if (failures) {
      char fl[1024];
      std::snprintf(fl, sizeof fl,
                    " removals=%zu readds=%zu lost_attempts=%zu jobs_rerun=%zu killed_attempts=%zu "
                    "on_dead_machine=%zu wasted_task_s=%.0f wasted_cpu_s=%.1f extra_wait_s=%.0f "
                    "detect_mean_real_s=%.2f detect_max_real_s=%.2f recover_mean_real_s=%.2f "
                    "recover_max_real_s=%.2f jobs_one_finish=%zu jobs_multi_finish=%zu "
                    "dropped_completions=%zu false_dead=%zu",
                    r.removals_applied, r.readds_applied, r.lost_attempts, r.jobs_rerun,
                    r.killed_attempts, r.attempts_on_dead_machine,
                    r.wasted_task_seconds * compression, r.wasted_cpu_seconds * compression,
                    r.extra_queue_wait_seconds * compression, Mean(r.detection_delays) / 1e6,
                    Max(r.detection_delays) / 1e6, Mean(r.recovery_times) / 1e6,
                    Max(r.recovery_times) / 1e6, r.jobs_with_one_finish,
                    r.jobs_with_multiple_finish, r.completions_dropped, r.false_dead);
      out += fl;
    }
    std::printf("%s\n", out.c_str());
    std::fflush(stdout);
    if (csv.is_open()) {
      csv << window << "," << r.policy << "," << (failures ? "on" : "off") << "," << compression
          << "," << seed << "," << input.machines.size() << "," << r.jobs << "," << r.completed
          << "," << r.stranded << "," << r.failed << "," << r.wait_p50 * to_trace_s << ","
          << r.wait_p95 * to_trace_s << "," << r.wait_p99 * to_trace_s << ","
          << r.wait_mean * to_trace_s << "," << r.cpu_util_window << "," << r.mem_util_window
          << "," << r.cpu_util_busy << "," << r.busy_fraction << "," << r.makespan * to_trace_s
          << "," << r.removals_applied << "," << r.readds_applied << "," << r.lost_attempts << ","
          << r.jobs_rerun << "," << r.killed_attempts << "," << r.attempts_on_dead_machine << ","
          << r.wasted_task_seconds * compression << "," << r.wasted_cpu_seconds * compression
          << "," << r.extra_queue_wait_seconds * compression << ","
          << Mean(r.detection_delays) / 1e6 << "," << Max(r.detection_delays) / 1e6 << ","
          << Mean(r.recovery_times) / 1e6 << "," << Max(r.recovery_times) / 1e6 << ","
          << r.jobs_with_one_finish << "," << r.jobs_with_multiple_finish << "," << r.false_dead
          << "\n";
    }
  }
  return 0;
}
