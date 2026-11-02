// Replay engine: hand-computed timelines, determinism, and the failure path driven by machine
// REMOVE/ADD events (heartbeats stop, detector declares DEAD, jobs requeue, exactly one FINISH).
#include <gtest/gtest.h>

#include "sim/replay.h"
#include "sim/rng.h"

using namespace csched;
using namespace csched::sim;

namespace {

constexpr TimeUs S = kSecond;

ReplayMachine M(const std::string& name, int64_t cpu, int64_t mem = 1000) {
  ReplayMachine m;
  m.name = name;
  m.capacity = {cpu, mem};
  return m;
}
ReplayJob J(TimeUs submit, TimeUs runtime, int64_t cpu, int64_t mem = 100) {
  ReplayJob j;
  j.submit = submit;
  j.runtime = runtime;
  j.request = {cpu, mem};
  return j;
}
ReplayOptions Opts(const std::string& policy = "best-fit", bool failures = false) {
  ReplayOptions o;
  o.policy = policy;
  o.failures.enabled = failures;
  o.check_invariants = true;
  return o;
}

TEST(Replay, HandComputedSerialJobs) {
  ReplayInput in;
  in.machines = {M("a", 1000)};
  in.jobs = {J(0, 10 * S, 1000), J(0, 10 * S, 1000)};
  in.window_end = 20 * S;
  ReplayResult r = RunReplay(in, Opts());
  EXPECT_EQ(r.completed, 2u);
  EXPECT_EQ(r.makespan, 20 * S);
  EXPECT_EQ(r.wait_p50, 0);         // waits {0, 10 s}, nearest rank
  EXPECT_EQ(r.wait_p95, 10 * S);
  EXPECT_NEAR(r.cpu_util_window, 1.0, 1e-9);
  EXPECT_NEAR(r.busy_fraction, 0.5, 1e-9);
  EXPECT_EQ(r.jobs_with_one_finish, 2u);
}

TEST(Replay, UtilizationOnlyCountsTheReportingWindow) {
  ReplayInput in;
  in.machines = {M("a", 1000)};
  in.jobs = {J(0, 10 * S, 500)};
  in.window_end = 20 * S;  // job runs for half the window at half the machine
  ReplayResult r = RunReplay(in, Opts());
  EXPECT_NEAR(r.cpu_util_window, 0.25, 1e-9);
}

// Two 1000-CPU machines; 600 and 600 land on different machines (first-fit), then 800 fits on
// neither although 800 is free in aggregate: the whole 10 s wait is fragmentation.
TEST(Replay, HeadBlockedByFragmentationIsMeasured) {
  ReplayInput in;
  in.machines = {M("a", 1000), M("b", 1000)};
  in.jobs = {J(0, 10 * S, 600), J(0, 10 * S, 600), J(0, 5 * S, 800)};
  in.window_end = 15 * S;
  ReplayResult r = RunReplay(in, Opts("first-fit"));
  EXPECT_NEAR(r.frag_fraction_busy, 1.0, 1e-9);
  EXPECT_NEAR(r.busy_fraction, 10.0 / 15.0, 1e-9);
  EXPECT_EQ(r.wait_p95, 10 * S);
}

TEST(Replay, MachinesJoiningLaterOnlyCountOnceUp) {
  ReplayInput in;
  in.machines = {M("a", 1000), M("b", 1000)};
  in.machines[1].join = 10 * S;
  in.jobs = {J(0, 20 * S, 1000), J(0, 20 * S, 1000)};
  in.window_end = 20 * S;
  ReplayResult r = RunReplay(in, Opts());
  EXPECT_EQ(r.completed, 2u);
  EXPECT_EQ(r.wait_p95, 10 * S);  // the second job waits for b to join
  // [0,10): 1000/1000 on a, b not up. [10,20): 2000/2000. Fully used throughout.
  EXPECT_NEAR(r.cpu_util_window, 1.0, 1e-9);
}

TEST(Replay, SameInputSameResult) {
  Rng rng(3);
  ReplayInput in;
  for (int i = 0; i < 6; ++i) in.machines.push_back(M("m" + std::to_string(i), 1000 * (1 + i % 3)));
  for (int i = 0; i < 300; ++i)
    in.jobs.push_back(J(static_cast<TimeUs>(rng.Uniform(0, 100)) * S,
                        static_cast<TimeUs>(rng.Uniform(1, 30)) * S,
                        static_cast<int64_t>(rng.Uniform(1, 9)) * 100,
                        static_cast<int64_t>(rng.Uniform(1, 9)) * 100));
  in.window_end = 100 * S;
  for (const char* p : {"best-fit", "first-fit", "round-robin"}) {
    ReplayResult a = RunReplay(in, Opts(p)), b = RunReplay(in, Opts(p));
    EXPECT_EQ(a.makespan, b.makespan) << p;
    EXPECT_EQ(a.wait_p95, b.wait_p95) << p;
    EXPECT_EQ(a.cpu_util_window, b.cpu_util_window) << p;
    EXPECT_EQ(a.completed, in.jobs.size()) << p;
  }
}

TEST(Replay, RemovalEventsAreIgnoredWhenFailuresAreOff) {
  ReplayInput in;
  in.machines = {M("a", 1000)};
  in.jobs = {J(0, 100 * S, 900)};
  in.events = {{ReplayMachineEvent::REMOVE, 10 * S, 0}};
  in.window_end = 100 * S;
  ReplayResult r = RunReplay(in, Opts("best-fit", false));
  EXPECT_EQ(r.removals_applied, 0u);
  EXPECT_EQ(r.completed, 1u);
  EXPECT_EQ(r.lost_attempts, 0u);
}

// One job on machine a; a is removed at 10 s. Heartbeat 1 s, DEAD after 5 s of silence, detector
// every 250 ms: a is declared dead 4-5.25 s after the removal, the job is requeued and runs on b.
TEST(Replay, RemovedMachineIsDetectedAndItsJobRerunsElsewhere) {
  ReplayInput in;
  in.machines = {M("a", 1000), M("b", 1000)};
  in.jobs = {J(0, 100 * S, 900)};
  in.events = {{ReplayMachineEvent::REMOVE, 10 * S, 0}};
  in.window_end = 100 * S;
  ReplayResult r = RunReplay(in, Opts("best-fit", true));
  EXPECT_EQ(r.removals_applied, 1u);
  EXPECT_EQ(r.workers_declared_dead, 1u);
  EXPECT_EQ(r.false_dead, 0u);
  ASSERT_EQ(r.detection_delays.size(), 1u);
  EXPECT_GE(r.detection_delays[0], 4 * S);
  EXPECT_LE(r.detection_delays[0], 5 * S + 250 * kMillisecond);
  EXPECT_EQ(r.killed_attempts, 1u);
  EXPECT_NEAR(r.wasted_task_seconds, 10.0, 1e-9);  // it had run 10 s
  EXPECT_EQ(r.lost_attempts, 1u);
  EXPECT_EQ(r.jobs_rerun, 1u);
  EXPECT_EQ(r.completions_dropped, 1u);  // the original attempt's completion never counts
  ASSERT_EQ(r.recovery_times.size(), 1u);
  EXPECT_EQ(r.recovery_times[0], r.detection_delays[0]);  // b is free: restarts at detection
  EXPECT_EQ(r.completed, 1u);
  EXPECT_EQ(r.jobs_with_one_finish, 1u);
  EXPECT_EQ(r.jobs_with_multiple_finish, 0u);
  EXPECT_EQ(r.makespan, 10 * S + r.detection_delays[0] + 100 * S);
}

// b dies while empty; before it is detected, a job is placed on it (a is full). That attempt
// never runs; after detection the job waits for a.
TEST(Replay, PlacementOnAnUndetectedDeadMachineIsLostAndRetried) {
  ReplayInput in;
  in.machines = {M("a", 1000), M("b", 1000)};
  in.jobs = {J(0, 1000 * S, 900), J(2 * S, 10 * S, 900)};
  in.events = {{ReplayMachineEvent::REMOVE, 1 * S, 1}};
  in.window_end = 100 * S;
  ReplayResult r = RunReplay(in, Opts("best-fit", true));
  EXPECT_EQ(r.attempts_on_dead_machine, 1u);
  EXPECT_EQ(r.lost_attempts, 1u);
  EXPECT_EQ(r.killed_attempts, 0u);  // nothing was running on b when it died
  EXPECT_EQ(r.completed, 2u);
  EXPECT_EQ(r.jobs_with_multiple_finish, 0u);
  EXPECT_EQ(r.makespan, 1010 * S);  // job 2 runs on a after job 1 finishes at 1000 s
}

// a is removed at 10 s and back at 12 s, before detection: re-registration reconciles (its old
// job is LOST at 12 s) and nothing is ever declared dead.
TEST(Replay, MachineThatComesBackBeforeDetectionIsReconciledByRegistration) {
  ReplayInput in;
  in.machines = {M("a", 1000)};
  in.jobs = {J(0, 100 * S, 900)};
  in.events = {{ReplayMachineEvent::REMOVE, 10 * S, 0}, {ReplayMachineEvent::ADD, 12 * S, 0}};
  in.window_end = 100 * S;
  ReplayResult r = RunReplay(in, Opts("best-fit", true));
  EXPECT_EQ(r.readds_applied, 1u);
  EXPECT_EQ(r.workers_declared_dead, 0u);
  EXPECT_EQ(r.lost_attempts, 1u);
  ASSERT_EQ(r.recovery_times.size(), 1u);
  EXPECT_EQ(r.recovery_times[0], 2 * S);
  EXPECT_EQ(r.makespan, 112 * S);
  EXPECT_EQ(r.jobs_with_one_finish, 1u);
}

TEST(Replay, JobThatFitsOnlyARemovedMachineIsStrandedAndTheRunEnds) {
  ReplayInput in;
  in.machines = {M("big", 1000), M("small", 100)};
  in.jobs = {J(20 * S, 10 * S, 900)};
  in.events = {{ReplayMachineEvent::REMOVE, 1 * S, 0}};
  in.window_end = 100 * S;
  ReplayResult r = RunReplay(in, Opts("best-fit", true));
  EXPECT_EQ(r.stranded, 1u);
  EXPECT_EQ(r.completed, 0u);
}

// Same scenario as above, with the freshness filter: b has been silent for 2 s when job 2
// arrives, so job 2 waits for a instead of being lost on b.
TEST(Replay, FreshHeartbeatFilterKeepsWorkOffAnUndetectedDeadMachine) {
  ReplayInput in;
  in.machines = {M("a", 1000), M("b", 1000)};
  in.jobs = {J(0, 1000 * S, 900), J(3 * S, 10 * S, 900)};
  in.events = {{ReplayMachineEvent::REMOVE, 1 * S, 1}};
  in.window_end = 100 * S;
  ReplayOptions o = Opts("best-fit", true);
  o.scheduler.fresh_heartbeat = 1500 * kMillisecond;
  ReplayResult r = RunReplay(in, o);
  EXPECT_EQ(r.attempts_on_dead_machine, 0u);
  EXPECT_EQ(r.lost_attempts, 0u);
  EXPECT_EQ(r.completed, 2u);
  EXPECT_EQ(r.makespan, 1010 * S);
}

TEST(Replay, FreshHeartbeatFilterIsIgnoredWithoutTheFailureModel) {
  ReplayInput in;
  in.machines = {M("a", 1000)};
  in.jobs = {J(10 * S, 5 * S, 100)};
  in.window_end = 100 * S;
  ReplayOptions o = Opts("best-fit", false);
  o.scheduler.fresh_heartbeat = 1500 * kMillisecond;  // nothing heartbeats when failures are off
  ReplayResult r = RunReplay(in, o);
  EXPECT_EQ(r.completed, 1u);
  EXPECT_EQ(r.wait_p50, 0);
}

TEST(Replay, BackfillRunsSmallJobsWhileTheHeadWaits) {
  ReplayInput in;
  in.machines = {M("a", 1000)};
  in.jobs = {J(0, 100 * S, 700), J(1 * S, 10 * S, 800), J(2 * S, 10 * S, 300)};
  in.window_end = 200 * S;
  ReplayResult fifo = RunReplay(in, Opts("first-fit"));
  ReplayOptions o = Opts("first-fit");
  o.scheduler.backfill = Backfill::GREEDY;
  ReplayResult bf = RunReplay(in, o);
  // FIFO: the 300 waits behind the 800 until 110 s. Backfill: it runs at 2 s.
  EXPECT_EQ(fifo.wait_max, 108 * S);
  EXPECT_EQ(bf.wait_max, 99 * S);  // the 800 still waits for the 700 to finish
  EXPECT_EQ(bf.completed, 3u);
}

// Many random removals and re-adds: every job still completes, and exactly once, with and
// without backfill and the freshness filter.
TEST(Replay, RandomFailuresNeverProduceTwoCompletions) {
  for (uint64_t seed = 1; seed <= 10; ++seed)
  for (Backfill bf : {Backfill::NONE, Backfill::GREEDY, Backfill::RESERVE})
  for (TimeUs fresh : {TimeUs{0}, 1500 * kMillisecond}) {
    Rng rng(seed);
    ReplayInput in;
    for (int i = 0; i < 8; ++i) in.machines.push_back(M("m" + std::to_string(i), 1000, 1000));
    for (int i = 0; i < 200; ++i)
      in.jobs.push_back(J(static_cast<TimeUs>(rng.Uniform(0, 200)) * S,
                          static_cast<TimeUs>(rng.Uniform(1, 40)) * S,
                          static_cast<int64_t>(rng.Uniform(1, 5)) * 100,
                          static_cast<int64_t>(rng.Uniform(1, 5)) * 100));
    for (int k = 0; k < 12; ++k) {
      size_t m = static_cast<size_t>(rng.Uniform(1, 7));  // machine 0 never fails
      TimeUs t = static_cast<TimeUs>(rng.Uniform(0, 300)) * S;
      in.events.push_back({ReplayMachineEvent::REMOVE, t, m});
      if (rng.Uniform(0, 1))
        in.events.push_back({ReplayMachineEvent::ADD,
                             t + static_cast<TimeUs>(rng.Uniform(1, 30)) * S, m});
    }
    std::sort(in.events.begin(), in.events.end(),
              [](auto& a, auto& b) { return a.time < b.time; });
    in.window_end = 200 * S;
    ReplayOptions o = Opts("best-fit", true);
    o.max_attempts = 100;
    o.scheduler.backfill = bf;
    o.scheduler.fresh_heartbeat = fresh;
    ReplayResult r = RunReplay(in, o);
    const std::string tag = "seed " + std::to_string(seed) + " backfill " + BackfillName(bf) +
                            " fresh " + std::to_string(fresh);
    EXPECT_EQ(r.completed, in.jobs.size()) << tag;
    EXPECT_EQ(r.jobs_with_one_finish, in.jobs.size()) << tag;
    EXPECT_EQ(r.jobs_with_multiple_finish, 0u) << tag;
    EXPECT_EQ(r.false_dead, 0u) << tag;
  }
}

}  // namespace
