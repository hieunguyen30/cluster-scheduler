// TraceSource / GoogleTraceSource and the trace -> replay-input builder.
// Fixtures are tiny hand-written .csv.gz files in the trace's exact layout; one optional test
// reads the real trace in data/ when it is present (skipped otherwise: trace files are never
// committed).
#include <gtest/gtest.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "trace/google_trace.h"
#include "trace/gz_lines.h"
#include "trace/replay_builder.h"

using namespace csched;
using namespace csched::trace;

namespace {

constexpr int64_t S = 1'000'000;  // one second in trace microseconds

void WriteGz(const std::string& path, const std::vector<std::string>& lines) {
  gzFile f = gzopen(path.c_str(), "wb");
  ASSERT_NE(f, nullptr) << path;
  for (const auto& l : lines) {
    gzputs(f, l.c_str());
    gzputs(f, "\n");
  }
  gzclose(f);
}

// time, missing info, job, task, machine, type, user, class, priority, cpu, mem, disk, diff-machine
std::string Task(int64_t t, uint64_t job, int task, int type, const std::string& cpu = "",
                 const std::string& mem = "", int prio = 0, const std::string& missing = "") {
  return std::to_string(t) + "," + missing + "," + std::to_string(job) + "," +
         std::to_string(task) + ",123," + std::to_string(type) + ",user,0," +
         std::to_string(prio) + "," + cpu + "," + mem + ",0,0";
}
// time, machine, type, platform, cpus, memory
std::string Machine(int64_t t, uint64_t id, int type, const std::string& cpu = "",
                    const std::string& mem = "") {
  return std::to_string(t) + "," + std::to_string(id) + "," + std::to_string(type) + ",plat," +
         cpu + "," + mem;
}

enum { SUBMIT, SCHEDULE, EVICT, FAIL, FINISH, KILL, LOST, UPDATE_PENDING };

class TraceFixture : public ::testing::Test {
 protected:
  void SetUp() override {
    dir_ = ::testing::TempDir() + "csched_trace_" + std::to_string(::getpid()) + "_" +
           ::testing::UnitTest::GetInstance()->current_test_info()->name();
    ::mkdir(dir_.c_str(), 0755);
    ::mkdir((dir_ + "/task_events").c_str(), 0755);
    ::mkdir((dir_ + "/machine_events").c_str(), 0755);
    // Part 0 (previous): job 900 already existed.
    WriteGz(dir_ + "/task_events/part-00000-of-00500.csv.gz",
            {Task(0, 900, 0, SUBMIT, "0.1", "0.1"), Task(100 * S, 900, 0, SCHEDULE)});
    std::vector<std::pair<int64_t, std::string>> p1 = {
        // t1: the simple case
        {1000 * S, Task(1000 * S, 1, 0, SUBMIT, "0.1", "0.2", 2)},
        {1001 * S, Task(1001 * S, 1, 0, SCHEDULE, "0.1", "0.2", 2)},
        {1011 * S, Task(1011 * S, 1, 0, FINISH)},
        // same submit time as t1 but a lower job id: must sort first
        {1000 * S, Task(1000 * S, 0, 5, SUBMIT, "0.05", "0.05")},
        {1000 * S, Task(1000 * S, 0, 5, SCHEDULE)},
        {1500 * S, Task(1500 * S, 0, 5, FINISH)},
        // t2: evicted, resubmitted, finishes in the next part; runtime = final attempt
        {1005 * S, Task(1005 * S, 1, 1, SUBMIT, "0.05", "0.05")},
        {1006 * S, Task(1006 * S, 1, 1, SCHEDULE)},
        {1100 * S, Task(1100 * S, 1, 1, EVICT)},
        {1101 * S, Task(1101 * S, 1, 1, SUBMIT)},
        {1200 * S, Task(1200 * S, 1, 1, SCHEDULE)},
        // dropped: FAIL, KILL, LOST, EVICT without return, still running
        {1010 * S, Task(1010 * S, 2, 0, SUBMIT, "0.1", "0.1")},
        {1011 * S, Task(1011 * S, 2, 0, SCHEDULE)},
        {1020 * S, Task(1020 * S, 2, 0, FAIL)},
        {1012 * S, Task(1012 * S, 3, 0, SUBMIT, "0.1", "0.1")},
        {1013 * S, Task(1013 * S, 3, 0, SCHEDULE)},
        {1014 * S, Task(1014 * S, 3, 0, KILL)},
        {1015 * S, Task(1015 * S, 10, 0, SUBMIT, "0.1", "0.1")},
        {1016 * S, Task(1016 * S, 10, 0, SCHEDULE)},
        {1017 * S, Task(1017 * S, 10, 0, LOST)},
        {1018 * S, Task(1018 * S, 12, 0, SUBMIT, "0.1", "0.1")},
        {1019 * S, Task(1019 * S, 12, 0, SCHEDULE)},
        {1021 * S, Task(1021 * S, 12, 0, EVICT)},
        {1030 * S, Task(1030 * S, 4, 0, SUBMIT, "0.1", "0.1")},
        {1031 * S, Task(1031 * S, 4, 0, SCHEDULE)},
        // dropped: first event in window is not SUBMIT (it existed before)
        {1040 * S, Task(1040 * S, 5, 0, SCHEDULE, "0.1", "0.1")},
        {1041 * S, Task(1041 * S, 5, 0, FINISH)},
        // dropped: seen in the previous part
        {1050 * S, Task(1050 * S, 900, 0, SUBMIT, "0.1", "0.1")},
        {1051 * S, Task(1051 * S, 900, 0, SCHEDULE)},
        {1052 * S, Task(1052 * S, 900, 0, FINISH)},
        // dropped: no request
        {1060 * S, Task(1060 * S, 6, 0, SUBMIT)},
        {1061 * S, Task(1061 * S, 6, 0, SCHEDULE)},
        {1062 * S, Task(1062 * S, 6, 0, FINISH)},
        // kept, CPU 0 clamped to 1 unit
        {1070 * S, Task(1070 * S, 7, 0, SUBMIT, "0", "0.01")},
        {1071 * S, Task(1071 * S, 7, 0, SCHEDULE)},
        {1072 * S, Task(1072 * S, 7, 0, FINISH)},
        // kept, request changed by UPDATE_PENDING before scheduling
        {1080 * S, Task(1080 * S, 8, 0, SUBMIT, "0.1", "0.1")},
        {1081 * S, Task(1081 * S, 8, 0, UPDATE_PENDING, "0.3", "0.4")},
        {1082 * S, Task(1082 * S, 8, 0, SCHEDULE)},
        {1090 * S, Task(1090 * S, 8, 0, FINISH)},
        // kept, FINISH synthesized by Google (missing-info field set)
        {1095 * S, Task(1095 * S, 11, 0, SUBMIT, "0.1", "0.1")},
        {1096 * S, Task(1096 * S, 11, 0, SCHEDULE)},
        {1099 * S, Task(1099 * S, 11, 0, FINISH, "", "", 0, "1")},
        // kept, needs a big machine (CPU 0.6)
        {1097 * S, Task(1097 * S, 13, 0, SUBMIT, "0.6", "0.1")},
        {1098 * S, Task(1098 * S, 13, 0, SCHEDULE)},
        {1150 * S, Task(1150 * S, 13, 0, FINISH)},
    };
    std::stable_sort(p1.begin(), p1.end(), [](auto& a, auto& b) { return a.first < b.first; });
    std::vector<std::string> lines;
    for (auto& [t, l] : p1) lines.push_back(l);
    WriteGz(dir_ + "/task_events/part-00001-of-00500.csv.gz", lines);
    WriteGz(dir_ + "/task_events/part-00002-of-00500.csv.gz",
            {Task(2000 * S, 50, 0, SUBMIT, "0.1", "0.1"),  // new in finish part: not admitted
             Task(2001 * S, 50, 0, SCHEDULE), Task(2002 * S, 50, 0, FINISH),
             Task(2100 * S, 1, 1, FINISH)});
    WriteGz(dir_ + "/machine_events/part-00000-of-00001.csv.gz",
            {Machine(0, 101, 0, "0.5", "0.5"), Machine(0, 102, 0),  // 102: no capacity
             Machine(0, 103, 0, "1", "1"), Machine(0, 105, 0, "0.5", "0.25"),
             Machine(500 * S, 105, 1),                       // removed before the window
             Machine(1100 * S, 103, 1),                      // removed in the window
             Machine(1150 * S, 104, 0, "0.25", "0.25"),      // joins mid-window
             Machine(1150 * S, 101, 2, "0.5", "0.75"),       // UPDATE: not applied
             Machine(1800 * S, 103, 0, "1", "1"),            // comes back
             Machine(2500 * S, 101, 1)});                    // after the horizon: ignored
  }

  GoogleWindowConfig Config() const {
    GoogleWindowConfig c;
    c.data_dir = dir_;
    c.previous_part = 0;
    c.submit_part = 1;
    c.finish_part = 2;
    return c;
  }

  std::string dir_;
};

const TraceJob* Find(const TraceWindow& w, uint64_t job, uint32_t task) {
  for (const TraceJob& j : w.jobs)
    if (j.trace_job_id == job && j.task_index == task) return &j;
  return nullptr;
}

TEST(GzLines, ReadsLinesAndSplitsCsv) {
  std::string p = ::testing::TempDir() + "csched_gz_" + std::to_string(::getpid()) + ".gz";
  WriteGz(p, {"a,b,,d", "", "x"});
  GzLineReader r(p);
  ASSERT_TRUE(r.ok());
  std::string l;
  std::vector<std::string_view> f;
  ASSERT_TRUE(r.Next(&l));
  SplitCsv(l, &f);
  EXPECT_EQ(f, (std::vector<std::string_view>{"a", "b", "", "d"}));
  ASSERT_TRUE(r.Next(&l));
  EXPECT_EQ(l, "");
  ASSERT_TRUE(r.Next(&l));
  EXPECT_EQ(l, "x");
  EXPECT_FALSE(r.Next(&l));
  GzLineReader missing("/definitely/missing.gz");
  EXPECT_FALSE(missing.ok());
}

TEST_F(TraceFixture, EveryTaskIsKeptOrDroppedForExactlyOneReason) {
  GoogleTraceSource src(Config());
  auto r = src.Load();
  ASSERT_TRUE(r.ok()) << r.status().message();
  const LoadStats& s = r.value().stats;
  EXPECT_EQ(s.tasks_seen, 15u);
  EXPECT_EQ(s.kept, 7u);
  EXPECT_EQ(s.dropped_seen_in_previous_part, 1u);
  EXPECT_EQ(s.dropped_not_submitted_in_window, 1u);
  EXPECT_EQ(s.dropped_ended_fail, 1u);
  EXPECT_EQ(s.dropped_ended_kill, 1u);
  EXPECT_EQ(s.dropped_ended_lost, 1u);
  EXPECT_EQ(s.dropped_ended_evict, 1u);
  EXPECT_EQ(s.dropped_still_running, 1u);
  EXPECT_EQ(s.dropped_no_request, 1u);
  EXPECT_EQ(s.kept + s.dropped_seen_in_previous_part + s.dropped_not_submitted_in_window +
                s.dropped_ended_fail + s.dropped_ended_kill + s.dropped_ended_lost +
                s.dropped_ended_evict + s.dropped_still_running + s.dropped_no_request,
            s.tasks_seen);
  EXPECT_EQ(s.kept_after_evict, 1u);
  EXPECT_EQ(s.clamped_zero_cpu, 1u);
  EXPECT_EQ(s.kept_with_synthesized_event, 1u);
  EXPECT_EQ(Find(r.value(), 50, 0), nullptr);  // first seen in the finish part: not a candidate
}

TEST_F(TraceFixture, ParsesTimesRuntimesRequestsAndPriority) {
  auto r = GoogleTraceSource(Config()).Load();
  ASSERT_TRUE(r.ok());
  const TraceWindow& w = r.value();
  EXPECT_EQ(w.start, 1000 * S);
  EXPECT_EQ(w.end, 1500 * S);       // last timestamp of the submission part
  EXPECT_EQ(w.horizon, 2100 * S);   // last timestamp of the finish part
  const TraceJob* t1 = Find(w, 1, 0);
  ASSERT_NE(t1, nullptr);
  EXPECT_EQ(t1->submit, 1000 * S);
  EXPECT_EQ(t1->runtime, 10 * S);   // SCHEDULE 1001 -> FINISH 1011
  EXPECT_EQ(t1->request, (Resources{100000, 200000}));  // normalized 0.1 / 0.2
  EXPECT_EQ(t1->priority, 2);
  const TraceJob* t2 = Find(w, 1, 1);
  ASSERT_NE(t2, nullptr);
  EXPECT_EQ(t2->submit, 1005 * S);  // first SUBMIT, not the resubmission
  EXPECT_EQ(t2->runtime, 900 * S);  // final attempt: SCHEDULE 1200 -> FINISH 2100
  EXPECT_EQ(t2->trace_attempts, 2);
  const TraceJob* t7 = Find(w, 7, 0);
  ASSERT_NE(t7, nullptr);
  EXPECT_EQ(t7->request, (Resources{1, 10000}));  // CPU 0 clamped to one unit
  const TraceJob* t8 = Find(w, 8, 0);
  ASSERT_NE(t8, nullptr);
  EXPECT_EQ(t8->request, (Resources{300000, 400000}));  // UPDATE_PENDING value wins
}

TEST_F(TraceFixture, JobsAreOrderedBySubmitTimeThenId) {
  auto r = GoogleTraceSource(Config()).Load();
  ASSERT_TRUE(r.ok());
  const auto& jobs = r.value().jobs;
  for (size_t i = 1; i < jobs.size(); ++i) {
    const auto& a = jobs[i - 1];
    const auto& b = jobs[i];
    EXPECT_TRUE(a.submit < b.submit ||
                (a.submit == b.submit && (a.trace_job_id < b.trace_job_id ||
                                          (a.trace_job_id == b.trace_job_id &&
                                           a.task_index < b.task_index))));
  }
  ASSERT_GE(jobs.size(), 2u);
  EXPECT_EQ(jobs[0].trace_job_id, 0u);  // same submit time as job 1, lower id
  EXPECT_EQ(jobs[1].trace_job_id, 1u);
}

TEST_F(TraceFixture, MachinesStateAtWindowStartAndEventsInside) {
  auto r = GoogleTraceSource(Config()).Load();
  ASSERT_TRUE(r.ok());
  const TraceWindow& w = r.value();
  EXPECT_EQ(w.stats.machines_alive_at_start, 2u);    // 101 and 103 (105 was removed earlier)
  EXPECT_EQ(w.stats.machines_without_capacity, 1u);  // 102
  ASSERT_EQ(w.machines.size(), 3u);                  // 101, 103, and 104 which joins later
  for (const TraceMachine& m : w.machines) {
    if (m.id == 101) {
      EXPECT_EQ(m.capacity, (Resources{500000, 500000}));  // UPDATE not applied
    }
    if (m.id == 104) {
      EXPECT_FALSE(m.alive_at_start);
      EXPECT_EQ(m.added_at, 1150 * S);
    }
  }
  EXPECT_EQ(w.stats.machine_events_in_window, 4u);  // REMOVE 103, ADD 104, UPDATE 101, ADD 103
}

TEST_F(TraceFixture, SampleAlwaysContainsRemovedMachines) {
  auto r = GoogleTraceSource(Config()).Load();
  ASSERT_TRUE(r.ok());
  const TraceWindow& w = r.value();
  MachineSample one = SampleMachines(w, 1, 7);
  ASSERT_EQ(one.machines.size(), 1u);
  EXPECT_EQ(w.machines[one.machines[0]].id, 103u);
  EXPECT_EQ(one.removed_in_window, 1u);
  EXPECT_EQ(one.remove_events_in_sample, 1u);
  MachineSample all = SampleMachines(w, 100, 7);
  EXPECT_EQ(all.machines.size(), 2u);  // 103 + 101; 104 was not up at the start
  EXPECT_EQ(SampleMachines(w, 2, 7).machines, SampleMachines(w, 2, 7).machines);  // seeded
}

TEST_F(TraceFixture, BuilderCompressesTimeAndKeepsOnlyJobsThatFitAMachine) {
  auto r = GoogleTraceSource(Config()).Load();
  ASSERT_TRUE(r.ok());
  const TraceWindow& w = r.value();
  MachineSample s = SampleMachines(w, 2, 7);  // 103 (1.0 CPU) + 101 (0.5 CPU)
  BuildStats bs;
  sim::ReplayInput in = BuildReplayInput(w, s, 10.0, &bs);
  EXPECT_EQ(in.window_start, 0);
  EXPECT_EQ(in.window_end, 50 * S);  // 500 s of trace / 10
  EXPECT_EQ(bs.jobs_dropped_too_big, 0u);
  ASSERT_EQ(in.jobs.size(), 7u);
  EXPECT_EQ(in.jobs[1].runtime, 1 * S);  // job 1 task 0: 10 s / 10
  ASSERT_EQ(in.events.size(), 2u);       // REMOVE 103 at 100 s, ADD 103 at 800 s (trace)
  EXPECT_EQ(in.events[0].kind, sim::ReplayMachineEvent::REMOVE);
  EXPECT_EQ(in.events[0].time, 10 * S);
  EXPECT_EQ(in.events[1].kind, sim::ReplayMachineEvent::ADD);
  EXPECT_EQ(in.events[1].time, 80 * S);

  // Only machine 101 (0.5 CPU): the 0.6-CPU task can never run and is dropped.
  MachineSample small;
  for (size_t i = 0; i < w.machines.size(); ++i)
    if (w.machines[i].id == 101) small.machines.push_back(i);
  sim::ReplayInput in2 = BuildReplayInput(w, small, 1.0, &bs);
  EXPECT_EQ(bs.jobs_dropped_too_big, 1u);
  EXPECT_EQ(in2.jobs.size(), 6u);
}

TEST_F(TraceFixture, MissingFilesAreReportedNotCrashed) {
  GoogleWindowConfig c = Config();
  c.submit_part = 9;
  auto r = GoogleTraceSource(c).Load();
  EXPECT_FALSE(r.ok());
}

TEST(GoogleWindows, PresetsMatchTheBrief) {
  GoogleWindowConfig c;
  ASSERT_TRUE(GoogleWindowPreset("A", &c));
  EXPECT_EQ(c.submit_part, 1);
  EXPECT_EQ(c.finish_part, 2);
  EXPECT_EQ(c.previous_part, 0);
  ASSERT_TRUE(GoogleWindowPreset("C", &c));
  EXPECT_EQ(c.submit_part, 7);
  EXPECT_FALSE(GoogleWindowPreset("Z", &c));
}

// Against the real files, if present. Expected values were measured independently with
// scripts/trace_inspect.py (Python, separate parser).
TEST(RealTrace, WindowARemovalCountMatchesIndependentScan) {
  GoogleWindowConfig c;
  c.data_dir = CSCHED_TRACE_DIR;
  ASSERT_TRUE(GoogleWindowPreset("A", &c));
  FILE* probe = std::fopen((c.data_dir + "/machine_events/part-00000-of-00001.csv.gz").c_str(), "rb");
  if (probe == nullptr) GTEST_SKIP() << "trace not downloaded into " << c.data_dir;
  std::fclose(probe);
  auto r = GoogleTraceSource(c).Load();
  ASSERT_TRUE(r.ok()) << r.status().message();
  const TraceWindow& w = r.value();
  EXPECT_NEAR(w.start / 1e6, 5611.8, 0.1);
  EXPECT_NEAR(w.end / 1e6, 10622.4, 0.1);
  size_t removes = 0;
  for (const MachineEvent& e : w.machine_events)
    if (e.type == MachineEvent::REMOVE && e.time >= w.start && e.time <= w.end) ++removes;
  EXPECT_EQ(removes, 14u);
  EXPECT_GT(w.jobs.size(), 0u);
  for (const TraceJob& j : w.jobs) {
    ASSERT_GT(j.runtime, 0);
    ASSERT_GT(j.request.cpu_millis, 0);
    ASSERT_GT(j.request.mem_mib, 0);
    ASSERT_GE(j.submit, w.start);
    ASSERT_LE(j.submit, w.end);
  }
}

}  // namespace

namespace {

// Regression: removed machines must not all be registered first (see docs/BUGS.md).
TEST(Sampling, RemovedMachinesAreNotRegisteredFirst) {
  using namespace csched::trace;
  TraceWindow w;
  w.start = 0;
  w.end = 100;
  for (uint64_t id = 1; id <= 200; ++id) {
    TraceMachine m;
    m.id = id;
    m.capacity = {500000, 500000};
    m.alive_at_start = true;
    w.machines.push_back(m);
  }
  for (uint64_t id = 1; id <= 20; ++id) {  // machines 1..20 are removed in the window
    MachineEvent e;
    e.time = 50;
    e.machine = id;
    e.type = MachineEvent::REMOVE;
    w.machine_events.push_back(e);
  }
  MachineSample s = SampleMachines(w, 100, 3);
  ASSERT_EQ(s.machines.size(), 100u);
  EXPECT_EQ(s.removed_in_sample, 20u);
  size_t removed_in_first_20 = 0;
  for (size_t k = 0; k < 20; ++k) removed_in_first_20 += w.machines[s.machines[k]].id <= 20;
  EXPECT_LT(removed_in_first_20, 15u);  // ~4 expected for a random order; 20 before the fix
  size_t removed_total = 0;
  for (size_t i : s.machines) removed_total += w.machines[i].id <= 20;
  EXPECT_EQ(removed_total, 20u);  // still all included
}

}  // namespace

namespace {

// End to end on the real trace (skipped without data/): window A with its real machine removals,
// best-fit, a fixed sample. Every job completes and commits exactly one FINISH.
TEST(RealTrace, WindowAWithRealRemovalsCompletesEveryJobExactlyOnce) {
  using namespace csched::trace;
  GoogleWindowConfig c;
  c.data_dir = CSCHED_TRACE_DIR;
  ASSERT_TRUE(GoogleWindowPreset("A", &c));
  FILE* probe = std::fopen((c.data_dir + "/machine_events/part-00000-of-00001.csv.gz").c_str(), "rb");
  if (probe == nullptr) GTEST_SKIP() << "trace not downloaded into " << c.data_dir;
  std::fclose(probe);
  auto r = GoogleTraceSource(c).Load();
  ASSERT_TRUE(r.ok());
  MachineSample s = SampleMachines(r.value(), 100, 1);
  BuildStats bs;
  csched::sim::ReplayInput in = BuildReplayInput(r.value(), s, 60.0, &bs);
  csched::sim::ReplayOptions o;
  o.policy = "best-fit";
  o.failures.enabled = true;
  csched::sim::ReplayResult res = csched::sim::RunReplay(in, o);
  EXPECT_EQ(res.removals_applied, 14u);
  EXPECT_GT(res.lost_attempts, 0u);
  EXPECT_EQ(res.completed, in.jobs.size());
  EXPECT_EQ(res.jobs_with_one_finish, in.jobs.size());
  EXPECT_EQ(res.jobs_with_multiple_finish, 0u);
  EXPECT_EQ(res.false_dead, 0u);
}

}  // namespace
