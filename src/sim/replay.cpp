#include "sim/replay.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <queue>
#include <unordered_map>

#include "core/cluster_state.h"
#include "core/scheduler.h"
#include "sim/rng.h"
#include "sim/simulator.h"  // Percentile

namespace csched::sim {

namespace {

enum class Kind { JOIN, ARRIVAL, COMPLETION, REMOVE, ADD, HEARTBEAT, DETECT };

struct Event {
  TimeUs time;
  uint64_t seq;
  Kind kind;
  size_t index = 0;  // machine or job index
  JobId job = 0;
  uint64_t generation = 0;
  uint64_t incarnation = 0;
};

struct Later {
  bool operator()(const Event& a, const Event& b) const {
    return a.time != b.time ? a.time > b.time : a.seq > b.seq;
  }
};

// Counts FINISH records per job as they are committed: the exactly-once check.
class CountingJournal : public Journal {
 public:
  Status Append(std::span<const Record> records) override {
    for (const Record& r : records)
      if (r.type == RecordType::FINISH) ++finishes[r.job];
    return Status::Ok();
  }
  std::unordered_map<JobId, int> finishes;
};

struct MachineRun {
  bool registered = false;
  bool removed = false;     // physically down (may not be detected yet)
  bool undetected = false;  // removed and not yet declared DEAD or re-registered
  uint64_t incarnation = 0;
  WorkerId worker = 0;
  Epoch epoch = 0;
  TimeUs removed_at = 0;
};

[[noreturn]] void Die(const std::string& msg) {
  std::fprintf(stderr, "replay fatal: %s\n", msg.c_str());
  std::abort();
}

}  // namespace

ReplayResult RunReplay(const ReplayInput& in, const ReplayOptions& opt) {
  ReplayResult res;
  auto policy = MakePolicy(opt.policy);
  if (!policy) Die("unknown policy " + opt.policy);
  res.policy = policy->Name();
  res.jobs = in.jobs.size();
  const FailureModel& fm = opt.failures;

  CountingJournal journal;
  ClusterState state(&journal);
  SchedulerOptions sopt = opt.scheduler;
  // Without the failure model nothing heartbeats, so every machine would look stale.
  if (!fm.enabled) sopt.fresh_heartbeat = 0;
  Scheduler scheduler(std::move(policy), sopt);
  std::vector<MachineRun> mr(in.machines.size());
  std::unordered_map<WorkerId, size_t> machine_of;
  std::vector<size_t> job_index;  // JobId - 1 -> index into in.jobs
  job_index.reserve(in.jobs.size());

  // Lost-work bookkeeping for recovery metrics.
  std::unordered_map<JobId, TimeUs> loss_start;    // when its running work died
  std::unordered_map<JobId, TimeUs> requeued_at;   // when it went back to the queue

  std::priority_queue<Event, std::vector<Event>, Later> pq;
  uint64_t seq = 0;
  size_t outstanding = 0;  // non-periodic events still queued
  auto push = [&](Event e, bool periodic = false) {
    e.seq = seq++;
    if (!periodic) ++outstanding;
    pq.push(e);
  };

  for (size_t i = 0; i < in.machines.size(); ++i)
    push(Event{in.machines[i].join, 0, Kind::JOIN, i});
  std::vector<size_t> by_submit(in.jobs.size());
  for (size_t i = 0; i < by_submit.size(); ++i) by_submit[i] = i;
  std::stable_sort(by_submit.begin(), by_submit.end(),
                   [&](size_t a, size_t b) { return in.jobs[a].submit < in.jobs[b].submit; });
  for (size_t i : by_submit) push(Event{in.jobs[i].submit, 0, Kind::ARRIVAL, i});
  Rng rng(fm.seed);
  if (fm.enabled) {
    for (const ReplayMachineEvent& e : in.events)
      push(Event{e.time, 0, e.kind == ReplayMachineEvent::REMOVE ? Kind::REMOVE : Kind::ADD,
                 e.machine});
    push(Event{in.window_start + fm.detector_interval, 0, Kind::DETECT}, true);
  }

  auto schedule_heartbeat = [&](size_t idx, TimeUs now) {
    const TimeUs phase = static_cast<TimeUs>(rng.Uniform(1, static_cast<uint64_t>(fm.heartbeat)));
    push(Event{now + phase, 0, Kind::HEARTBEAT, idx}, true);
  };
  auto register_machine = [&](size_t idx, TimeUs now) {
    const ReplayMachine& m = in.machines[idx];
    // A machine coming (back) up runs nothing: its old processes died with it, so it reports an
    // empty set and reconcile marks whatever we thought it held as LOST.
    std::vector<JobId> held;
    if (const Worker* w = state.FindWorkerByName(m.name)) held.assign(w->jobs.begin(), w->jobs.end());
    auto r = state.RegisterWorker(m.name, m.capacity, {}, {}, now);
    if (!r.ok()) Die(r.status().message());
    for (JobId j : held)
      if (state.FindJob(j)->state == JobState::PENDING) requeued_at[j] = now;
    mr[idx].registered = true;
    mr[idx].removed = false;
    mr[idx].undetected = false;
    mr[idx].worker = r.value().worker;
    mr[idx].epoch = r.value().epoch;
    machine_of[mr[idx].worker] = idx;
    if (fm.enabled) schedule_heartbeat(idx, now);
  };

  TimeUs prev = in.window_start;
  TimeUs first_submit = in.jobs.empty() ? 0 : in.jobs[by_submit.front()].submit;
  TimeUs last_completion = first_submit;
  double cpu_num = 0, cpu_den = 0, mem_num = 0, mem_den = 0;
  double cpu_num_b = 0, cpu_den_b = 0, mem_num_b = 0, mem_den_b = 0;
  TimeUs busy = 0, frag = 0;
  size_t undetected = 0;

  // Integrates the (constant) allocation over [prev, upto) restricted to the reporting window.
  auto integrate = [&](TimeUs upto) {
    const TimeUs lo = std::max(prev, in.window_start), hi = std::min(upto, in.window_end);
    if (hi > lo) {
      const double dt = static_cast<double>(hi - lo);
      double ac = 0, am = 0, cc = 0, cm = 0;
      Resources free_up;
      for (size_t i = 0; i < mr.size(); ++i) {
        if (!mr[i].registered || mr[i].removed) continue;
        const Worker* w = state.FindWorker(mr[i].worker);
        ac += static_cast<double>(w->allocated.cpu_millis);
        am += static_cast<double>(w->allocated.mem_mib);
        cc += static_cast<double>(w->capacity.cpu_millis);
        cm += static_cast<double>(w->capacity.mem_mib);
        if (w->status == WorkerStatus::ALIVE) free_up += w->Free();
      }
      cpu_num += ac * dt; cpu_den += cc * dt; mem_num += am * dt; mem_den += cm * dt;
      if (auto head = state.PendingHead()) {
        busy += hi - lo;
        if (state.FindJob(*head)->spec.request.FitsIn(free_up)) frag += hi - lo;
        cpu_num_b += ac * dt; cpu_den_b += cc * dt; mem_num_b += am * dt; mem_den_b += cm * dt;
      }
    }
    prev = std::max(prev, upto);
  };

  while (!pq.empty()) {
    if (outstanding == 0 && undetected == 0) break;  // only periodic events left
    const TimeUs now = pq.top().time;
    integrate(now);  // 1. the state was constant since the previous event

    // 2. Apply every event at this timestamp.
    while (!pq.empty() && pq.top().time == now) {
      Event e = pq.top();
      pq.pop();
      const bool periodic = e.kind == Kind::HEARTBEAT || e.kind == Kind::DETECT;
      if (!periodic) --outstanding;
      switch (e.kind) {
        case Kind::JOIN:
          register_machine(e.index, now);
          break;
        case Kind::ARRIVAL: {
          const ReplayJob& rj = in.jobs[e.index];
          JobSpec spec;
          spec.command = "trace-task";
          spec.request = rj.request;
          spec.max_attempts = opt.max_attempts;
          auto id = state.Submit(spec, now);
          if (!id.ok()) Die(id.status().message());
          if (id.value() != job_index.size() + 1) Die("job id sequence assumption violated");
          job_index.push_back(e.index);
          break;
        }
        case Kind::COMPLETION: {
          const MachineRun& m = mr[e.index];
          if (m.removed || m.incarnation != e.incarnation) {
            ++res.completions_dropped;  // the attempt died with its machine
            break;
          }
          Status s = state.ReportFinished(e.job, e.generation, m.worker, 0, now);
          if (!s.ok()) Die(s.message());
          last_completion = std::max(last_completion, now);
          break;
        }
        case Kind::REMOVE: {
          MachineRun& m = mr[e.index];
          if (!m.registered || m.removed) break;  // not up: nothing to remove
          m.removed = true;
          m.undetected = true;
          ++undetected;
          ++m.incarnation;
          m.removed_at = now;
          ++res.removals_applied;
          const Worker* w = state.FindWorker(m.worker);
          for (JobId j : w->jobs) {
            const Job* job = state.FindJob(j);
            const double secs = static_cast<double>(now - job->scheduled) / 1e6;
            res.wasted_task_seconds += secs;
            res.wasted_cpu_seconds += secs * static_cast<double>(job->spec.request.cpu_millis) /
                                      1e6;  // 1e6 units == the largest machine (trace scale)
            ++res.killed_attempts;
            loss_start.try_emplace(j, now);
          }
          break;
        }
        case Kind::ADD: {
          MachineRun& m = mr[e.index];
          if (m.registered && !m.removed) break;  // already up
          if (m.undetected) --undetected;
          if (m.removed) ++res.readds_applied;
          register_machine(e.index, now);
          break;
        }
        case Kind::HEARTBEAT: {
          MachineRun& m = mr[e.index];
          if (m.removed) break;  // a dead machine stops heartbeating; ADD restarts it
          std::vector<RunningReport> running;
          for (JobId j : state.FindWorker(m.worker)->jobs)
            running.push_back({j, state.FindJob(j)->generation});
          HeartbeatResult hb = state.Heartbeat(m.worker, m.epoch, running, {}, now);
          if (hb.reregister) {
            // Declared dead although alive (a false positive): re-register reporting what it
            // runs; reconcile kills superseded attempts.
            auto r = state.RegisterWorker(in.machines[e.index].name, in.machines[e.index].capacity,
                                          running, {}, now);
            if (!r.ok()) Die(r.status().message());
            m.epoch = r.value().epoch;
          }
          push(Event{now + fm.heartbeat, 0, Kind::HEARTBEAT, e.index}, true);
          break;
        }
        case Kind::DETECT: {
          // Remember what each undetected-dead machine holds, to timestamp the requeue.
          std::map<WorkerId, std::vector<JobId>> held;
          for (size_t i = 0; i < mr.size(); ++i)
            if (mr[i].undetected) {
              const Worker* w = state.FindWorker(mr[i].worker);
              held[mr[i].worker].assign(w->jobs.begin(), w->jobs.end());
            }
          for (WorkerId wid : state.CheckWorkers(now, fm.suspect_after, fm.dead_after)) {
            ++res.workers_declared_dead;
            MachineRun& m = mr[machine_of[wid]];
            if (m.undetected) {
              m.undetected = false;
              --undetected;
              res.detection_delays.push_back(now - m.removed_at);
            } else {
              ++res.false_dead;
            }
            for (JobId j : held[wid])
              if (state.FindJob(j)->state == JobState::PENDING) requeued_at[j] = now;
          }
          push(Event{now + fm.detector_interval, 0, Kind::DETECT}, true);
          break;
        }
      }
    }

    // 3. One scheduling pass; placed jobs start immediately.
    for (JobId id : scheduler.RunPass(state, now)) {
      const Job* j = state.FindJob(id);
      const size_t midx = machine_of[j->assigned_worker];
      MachineRun& m = mr[midx];
      if (auto it = requeued_at.find(id); it != requeued_at.end()) {
        res.extra_queue_wait_seconds += static_cast<double>(now - it->second) / 1e6;
        requeued_at.erase(it);
      }
      if (m.removed) {
        // Placed on a machine that is down but not yet detected: the work never starts.
        ++res.attempts_on_dead_machine;
        loss_start.try_emplace(id, now);
        continue;
      }
      if (auto it = loss_start.find(id); it != loss_start.end()) {
        res.recovery_times.push_back(now - it->second);
        loss_start.erase(it);
      }
      state.ReportStarted(id, j->generation, j->assigned_worker, now);
      push(Event{now + in.jobs[job_index[id - 1]].runtime, 0, Kind::COMPLETION, midx, id,
                 j->generation, m.incarnation});
    }
    res.max_queue_depth = std::max(res.max_queue_depth, state.Pending().size());
    if (opt.check_invariants) {
      std::string err = state.CheckInvariants();
      if (!err.empty()) Die("invariant violated at t=" + std::to_string(now) + ": " + err);
    }
  }

  // The last event may come before the window ends: count the remaining (idle or stranded) time.
  integrate(in.window_end);

  // Collect.
  std::vector<TimeUs> waits;
  double wait_sum = 0;
  for (const Job& j : state.ListJobs()) {
    if (j.state == JobState::SUCCEEDED) ++res.completed;
    else if (j.state == JobState::FAILED) ++res.failed;
    else ++res.stranded;  // never finished: e.g. fits no machine that is still up
    if (j.attempts > 1) ++res.jobs_rerun;
    if (j.first_scheduled != kUnsetTime) {
      waits.push_back(j.first_scheduled - j.submitted);
      wait_sum += static_cast<double>(j.first_scheduled - j.submitted);
    }
    auto it = journal.finishes.find(j.id);
    const int n = it == journal.finishes.end() ? 0 : it->second;
    if (n == 1) ++res.jobs_with_one_finish;
    if (n > 1) ++res.jobs_with_multiple_finish;
  }
  res.lost_attempts = state.counters().jobs_lost;
  res.stale_reports_ignored = state.counters().stale_reports_ignored;
  res.makespan = last_completion - first_submit;
  if (cpu_den > 0) res.cpu_util_window = cpu_num / cpu_den;
  if (mem_den > 0) res.mem_util_window = mem_num / mem_den;
  if (cpu_den_b > 0) res.cpu_util_busy = cpu_num_b / cpu_den_b;
  if (mem_den_b > 0) res.mem_util_busy = mem_num_b / mem_den_b;
  if (busy > 0) res.frag_fraction_busy = static_cast<double>(frag) / static_cast<double>(busy);
  if (in.window_end > in.window_start)
    res.busy_fraction = static_cast<double>(busy) / static_cast<double>(in.window_end - in.window_start);
  res.wait_p50 = Percentile(waits, 0.50);
  res.wait_p95 = Percentile(waits, 0.95);
  res.wait_p99 = Percentile(waits, 0.99);
  for (TimeUs w : waits) res.wait_max = std::max(res.wait_max, w);
  if (!waits.empty()) res.wait_mean = wait_sum / static_cast<double>(waits.size());
  res.escalated_passes = scheduler.escalated_passes();
  res.head_blocked_max = scheduler.head_blocked_max();
  return res;
}

}  // namespace csched::sim
