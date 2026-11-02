#include "trace/google_trace.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <optional>
#include <unordered_map>
#include <unordered_set>

#include "trace/gz_lines.h"

namespace kestrel::trace {

namespace {

constexpr TimeUs kMaxInt = INT64_MAX;  // "after the end of the trace window"

// Task event types (format doc, "Job and task life cycles and event types").
enum TaskEvent : int {
  SUBMIT = 0, SCHEDULE = 1, EVICT = 2, FAIL = 3, FINISH = 4, KILL = 5, LOST = 6,
  UPDATE_PENDING = 7, UPDATE_RUNNING = 8,
};

// 0-based field positions (schema.csv numbers them from 1).
constexpr size_t kTime = 0, kMissingInfo = 1, kJobId = 2, kTaskIndex = 3, kEventType = 5,
                 kPriority = 8, kCpuRequest = 9, kMemRequest = 10;
constexpr size_t kMachTime = 0, kMachId = 1, kMachEventType = 2, kMachCpu = 4, kMachMem = 5;

template <typename T>
std::optional<T> ParseInt(std::string_view s) {
  if (s.empty()) return std::nullopt;
  T v{};
  auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (ec != std::errc() || p != s.data() + s.size()) return std::nullopt;
  return v;
}

std::optional<double> ParseDouble(std::string_view s) {
  if (s.empty()) return std::nullopt;
  double v = 0;
  auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (ec != std::errc() || p != s.data() + s.size()) return std::nullopt;
  return v;
}

int64_t ToUnits(double normalized) {
  return static_cast<int64_t>(std::llround(normalized * static_cast<double>(kUnitsPerMachine)));
}

struct TaskKey {
  uint64_t job;
  uint32_t task;
  bool operator==(const TaskKey& o) const { return job == o.job && task == o.task; }
};
struct TaskKeyHash {
  size_t operator()(const TaskKey& k) const {
    return std::hash<uint64_t>()(k.job * 1000003u ^ k.task);
  }
};

struct TaskState {
  int first_event = -1;
  TimeUs first_submit = kUnsetTime;
  std::optional<double> cpu, mem;          // latest request seen
  std::optional<double> sched_cpu, sched_mem;  // request as of the latest SCHEDULE
  TimeUs last_schedule = kUnsetTime;
  int last_terminal = -1;  // EVICT/FAIL/KILL/LOST, cleared by a new SUBMIT
  bool finished = false;
  TimeUs runtime = 0;
  int priority = 0;        // latest seen
  int sched_priority = 0;  // as of the latest SCHEDULE (what the replayed attempt ran with)
  int schedules = 0;
  bool had_evict = false, had_fail = false, synthesized = false;
};

struct PartScan {
  TimeUs min_time = kUnsetTime, max_time = kUnsetTime;
};

void NoteTime(PartScan* s, TimeUs t) {
  if (t == 0 || t == kMaxInt) return;  // special values, not real times
  if (s->min_time == kUnsetTime || t < s->min_time) s->min_time = t;
  if (s->max_time == kUnsetTime || t > s->max_time) s->max_time = t;
}

}  // namespace

bool GoogleWindowPreset(const std::string& name, GoogleWindowConfig* cfg) {
  int part;
  if (name == "A") part = 1;
  else if (name == "B") part = 4;
  else if (name == "C") part = 7;
  else return false;
  cfg->submit_part = part;
  cfg->finish_part = part + 1;
  cfg->previous_part = part - 1;
  return true;
}

std::string GoogleTraceSource::TaskPart(int n) const {
  char buf[64];
  std::snprintf(buf, sizeof buf, "part-%05d-of-%05d.csv.gz", n, cfg_.total_parts);
  return cfg_.data_dir + "/task_events/" + buf;
}

Result<TraceWindow> GoogleTraceSource::Load() {
  TraceWindow w;
  LoadStats& st = w.stats;
  std::string line;
  std::vector<std::string_view> f;

  // 1. Tasks seen in the previous part existed before the window.
  std::unordered_set<TaskKey, TaskKeyHash> seen_before;
  if (cfg_.previous_part >= 0) {
    GzLineReader in(TaskPart(cfg_.previous_part));
    if (!in.ok()) return Status::Error("cannot open " + TaskPart(cfg_.previous_part));
    while (in.Next(&line)) {
      SplitCsv(line, &f);
      if (f.size() <= kMemRequest) continue;
      auto job = ParseInt<uint64_t>(f[kJobId]);
      auto task = ParseInt<uint32_t>(f[kTaskIndex]);
      if (job && task) seen_before.insert({*job, *task});
    }
  }

  // 2. Submission part (new tasks) then finish part (only tasks already known).
  std::unordered_map<TaskKey, TaskState, TaskKeyHash> tasks;
  std::vector<TaskKey> order;  // first-seen order, for deterministic iteration
  PartScan submit_scan, finish_scan;
  auto scan = [&](int part, bool admit_new, PartScan* ps) -> Status {
    GzLineReader in(TaskPart(part));
    if (!in.ok()) return Status::Error("cannot open " + TaskPart(part));
    while (in.Next(&line)) {
      ++st.task_event_rows;
      SplitCsv(line, &f);
      if (f.size() <= kMemRequest) continue;
      auto t = ParseInt<int64_t>(f[kTime]);
      auto job = ParseInt<uint64_t>(f[kJobId]);
      auto task = ParseInt<uint32_t>(f[kTaskIndex]);
      auto type = ParseInt<int>(f[kEventType]);
      if (!t || !job || !task || !type) continue;
      NoteTime(ps, *t);
      TaskKey key{*job, *task};
      auto it = tasks.find(key);
      if (it == tasks.end()) {
        if (!admit_new) continue;
        it = tasks.emplace(key, TaskState{}).first;
        order.push_back(key);
        it->second.first_event = *type;
      }
      TaskState& s = it->second;
      if (s.finished) continue;  // only the first FINISH counts
      if (!f[kMissingInfo].empty()) s.synthesized = true;
      if (auto c = ParseDouble(f[kCpuRequest])) s.cpu = c;
      if (auto m = ParseDouble(f[kMemRequest])) s.mem = m;
      if (auto p = ParseInt<int>(f[kPriority])) s.priority = *p;
      switch (*type) {
        case SUBMIT:
          if (s.first_submit == kUnsetTime) s.first_submit = *t;
          s.last_terminal = -1;  // resubmitted: alive again
          break;
        case SCHEDULE:
          s.last_schedule = *t;
          s.sched_cpu = s.cpu;
          s.sched_mem = s.mem;
          s.sched_priority = s.priority;
          ++s.schedules;
          break;
        case EVICT: s.had_evict = true; s.last_terminal = EVICT; break;
        case FAIL: s.had_fail = true; s.last_terminal = FAIL; break;
        case KILL: s.last_terminal = KILL; break;
        case LOST: s.last_terminal = LOST; break;
        case FINISH:
          if (s.last_schedule != kUnsetTime) {
            s.finished = true;
            s.runtime = std::max<TimeUs>(1, *t - s.last_schedule);
          }
          break;
        default: break;  // UPDATE_PENDING / UPDATE_RUNNING: request already captured above
      }
    }
    return Status::Ok();
  };
  Status s1 = scan(cfg_.submit_part, true, &submit_scan);
  if (!s1.ok()) return s1;
  finish_scan = submit_scan;
  if (cfg_.finish_part >= 0) {
    Status s2 = scan(cfg_.finish_part, false, &finish_scan);
    if (!s2.ok()) return s2;
  }
  if (submit_scan.min_time == kUnsetTime) return Status::Error("submission part has no events");
  w.start = submit_scan.min_time;
  w.end = submit_scan.max_time;
  w.horizon = finish_scan.max_time;

  // 3. Decide each task.
  st.tasks_seen = order.size();
  for (const TaskKey& key : order) {
    const TaskState& s = tasks[key];
    if (seen_before.count(key)) { ++st.dropped_seen_in_previous_part; continue; }
    if (s.first_event != SUBMIT) { ++st.dropped_not_submitted_in_window; continue; }
    if (!s.finished) {
      switch (s.last_terminal) {
        case FAIL: ++st.dropped_ended_fail; break;
        case KILL: ++st.dropped_ended_kill; break;
        case LOST: ++st.dropped_ended_lost; break;
        case EVICT: ++st.dropped_ended_evict; break;
        default: ++st.dropped_still_running; break;
      }
      continue;
    }
    if (!s.sched_cpu || !s.sched_mem) { ++st.dropped_no_request; continue; }
    TraceJob j;
    j.trace_job_id = key.job;
    j.task_index = key.task;
    j.submit = s.first_submit;
    j.runtime = s.runtime;
    j.request = {ToUnits(*s.sched_cpu), ToUnits(*s.sched_mem)};
    if (j.request.cpu_millis <= 0) { j.request.cpu_millis = 1; ++st.clamped_zero_cpu; }
    if (j.request.mem_mib <= 0) { j.request.mem_mib = 1; ++st.clamped_zero_mem; }
    j.priority = s.sched_priority;
    j.trace_attempts = s.schedules;
    if (s.had_evict) ++st.kept_after_evict;
    if (s.had_fail) ++st.kept_after_fail;
    if (s.synthesized) ++st.kept_with_synthesized_event;
    w.jobs.push_back(j);
  }
  st.kept = w.jobs.size();
  std::sort(w.jobs.begin(), w.jobs.end(), [](const TraceJob& a, const TraceJob& b) {
    if (a.submit != b.submit) return a.submit < b.submit;
    if (a.trace_job_id != b.trace_job_id) return a.trace_job_id < b.trace_job_id;
    return a.task_index < b.task_index;
  });

  // 4. Machines: state at window start, then events in [start, horizon].
  GzLineReader mach_in(cfg_.data_dir + "/machine_events/part-00000-of-00001.csv.gz");
  if (!mach_in.ok()) return Status::Error("cannot open machine_events");
  struct MState { bool alive = false; std::optional<double> cpu, mem; TimeUs added = 0; };
  std::unordered_map<uint64_t, MState> ms;
  std::vector<uint64_t> morder;
  std::unordered_set<uint64_t> joined_later;
  while (mach_in.Next(&line)) {
    SplitCsv(line, &f);
    if (f.size() <= kMachMem) continue;
    auto t = ParseInt<int64_t>(f[kMachTime]);
    auto id = ParseInt<uint64_t>(f[kMachId]);
    auto type = ParseInt<int>(f[kMachEventType]);
    if (!t || !id || !type) continue;
    if (*t > w.horizon) break;  // rows are sorted by time
    auto [it, fresh] = ms.try_emplace(*id);
    if (fresh) morder.push_back(*id);
    MState& m = it->second;
    auto c = ParseDouble(f[kMachCpu]);
    auto mm = ParseDouble(f[kMachMem]);
    if (*t < w.start) {  // build the state as of the window start
      if (*type == MachineEvent::ADD) { m.alive = true; if (c) m.cpu = c; if (mm) m.mem = mm; }
      else if (*type == MachineEvent::REMOVE) m.alive = false;
      else if (*type == MachineEvent::UPDATE) { if (c) m.cpu = c; if (mm) m.mem = mm; }
      continue;
    }
    MachineEvent e;
    e.time = *t;
    e.machine = *id;
    e.type = static_cast<MachineEvent::Type>(*type);
    if (c && mm) e.capacity = {ToUnits(*c), ToUnits(*mm)};
    w.machine_events.push_back(e);
    ++st.machine_events_in_window;
    // `alive` still describes the state at window start here (it is not updated in-window).
    if (e.type == MachineEvent::ADD && !m.alive && !joined_later.count(*id)) {
      // Not up at the window start, ADDed during it: a machine that joins mid-window.
      if (c) m.cpu = c;
      if (mm) m.mem = mm;
      m.added = *t;
      joined_later.insert(*id);
    }
  }
  for (uint64_t id : morder) {
    const MState& m = ms[id];
    const bool later = joined_later.count(id) > 0;
    if (!m.alive && !later) continue;  // gone before the window, never back
    if (!m.cpu || !m.mem) { ++st.machines_without_capacity; continue; }
    TraceMachine tm;
    tm.id = id;
    tm.capacity = {ToUnits(*m.cpu), ToUnits(*m.mem)};
    tm.alive_at_start = m.alive;
    tm.added_at = m.alive ? w.start : m.added;
    if (tm.capacity.cpu_millis <= 0 || tm.capacity.mem_mib <= 0) {
      ++st.machines_without_capacity;
      continue;
    }
    if (tm.alive_at_start) ++st.machines_alive_at_start;
    w.machines.push_back(tm);
  }
  char desc[160];
  std::snprintf(desc, sizeof desc, "google task_events part %d (+%d for finishes)",
                cfg_.submit_part, cfg_.finish_part);
  w.description = desc;
  return w;
}

}  // namespace kestrel::trace
