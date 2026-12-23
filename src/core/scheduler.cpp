#include "core/scheduler.h"

#include <algorithm>

namespace csched {

namespace {

// How far `w` is from fitting `request`: the larger of the per-resource shortfalls, each as a
// fraction of the worker's capacity. 0 = fits now. Non-increasing while nothing new is placed
// on the worker, which is what makes a RESERVE reservation starvation-free.
double Shortfall(const Worker& w, const Resources& request) {
  const Resources free = w.Free();
  const double cpu = std::max<int64_t>(0, request.cpu_millis - free.cpu_millis);
  const double mem = std::max<int64_t>(0, request.mem_mib - free.mem_mib);
  return std::max(cpu / static_cast<double>(w.capacity.cpu_millis),
                  mem / static_cast<double>(w.capacity.mem_mib));
}

// The ALIVE worker closest to fitting `request` among those big enough to ever fit it; ties go
// to the earliest worker. 0 if no ALIVE worker is big enough.
WorkerId Reserve(std::span<const Worker> workers, const Resources& request) {
  const Worker* best = nullptr;
  double best_short = 0;
  for (const Worker& w : workers) {
    if (w.status != WorkerStatus::ALIVE || !request.FitsIn(w.capacity)) continue;
    const double s = Shortfall(w, request);
    if (best == nullptr || s < best_short) {
      best = &w;
      best_short = s;
    }
  }
  return best == nullptr ? 0 : best->id;
}

// Per-resource maximum free capacity over ALIVE workers other than `exclude`: a job asking for
// more of either resource fits nowhere, so it can be skipped without asking the policy.
Resources MaxFree(std::span<const Worker> workers, WorkerId exclude) {
  Resources m;
  for (const Worker& w : workers) {
    if (w.status != WorkerStatus::ALIVE || w.id == exclude) continue;
    const Resources f = w.Free();
    m.cpu_millis = std::max(m.cpu_millis, f.cpu_millis);
    m.mem_mib = std::max(m.mem_mib, f.mem_mib);
  }
  return m;
}

}  // namespace

std::optional<Backfill> ParseBackfill(std::string_view name) {
  if (name == "none") return Backfill::NONE;
  if (name == "greedy") return Backfill::GREEDY;
  if (name == "reserve") return Backfill::RESERVE;
  return std::nullopt;
}

const char* BackfillName(Backfill b) {
  switch (b) {
    case Backfill::NONE: return "none";
    case Backfill::GREEDY: return "greedy";
    case Backfill::RESERVE: return "reserve";
  }
  return "?";
}

Scheduler::Outcome Scheduler::Place(ClusterState& state, JobId job, TimeUs now, WorkerId exclude,
                                    std::vector<JobId>& placed) {
  const Resources& request = state.FindJob(job)->spec.request;
  PlacementFilter f;
  f.exclude = exclude;
  if (opts_.fresh_heartbeat > 0) f.min_heartbeat = now - opts_.fresh_heartbeat;
  policy_->SetFilter(f);
  const std::optional<WorkerId> choice = policy_->Select(request, state.Workers());
  policy_->SetFilter({});
  if (!choice) return Outcome::NO_FIT;
  if (!state.Assign(job, *choice, now).ok()) return Outcome::ERROR;  // e.g. journal failure
  placed.push_back(job);
  return Outcome::PLACED;
}

std::vector<JobId> Scheduler::RunPass(ClusterState& state, TimeUs now) {
  std::vector<JobId> placed;
  last_reservation_ = 0;
  escalated_ = false;
  Outcome o = Outcome::PLACED;
  while (auto head = state.PendingHead()) {
    o = Place(state, *head, now, 0, placed);
    if (o != Outcome::PLACED) break;
  }
  // The head (if any) fits nowhere: start its blocked clock if it is a new head.
  const std::deque<JobId>& q = state.Pending();
  if (o == Outcome::NO_FIT && q.front() != blocked_head_) {
    blocked_head_ = q.front();
    blocked_since_ = now;
  }
  if (o == Outcome::NO_FIT) head_blocked_max_ = std::max(head_blocked_max_, now - blocked_since_);
  if (o == Outcome::ERROR || opts_.backfill == Backfill::NONE || q.size() < 2) return placed;

  // The head has waited too long since submission: let every machine drain toward it instead of
  // backfilling. The queue is FIFO, so the head is the oldest pending job and capping its age
  // caps everyone's.
  if (opts_.escalate_after > 0 &&
      now - state.FindJob(q.front())->submitted >= opts_.escalate_after) {
    escalated_ = true;
    ++escalated_passes_;
    return placed;
  }

  // Try the jobs behind the head, in queue order.
  const Resources& head_request = state.FindJob(q.front())->spec.request;
  if (opts_.backfill == Backfill::RESERVE) last_reservation_ = Reserve(state.Workers(), head_request);
  size_t n = q.size() - 1;
  if (opts_.backfill_depth > 0) n = std::min(n, opts_.backfill_depth);
  scratch_.assign(q.begin() + 1, q.begin() + 1 + static_cast<std::ptrdiff_t>(n));
  Resources max_free = MaxFree(state.Workers(), last_reservation_);
  for (JobId id : scratch_) {
    const Resources& r = state.FindJob(id)->spec.request;
    if (r.cpu_millis > max_free.cpu_millis || r.mem_mib > max_free.mem_mib) continue;
    o = Place(state, id, now, last_reservation_, placed);
    if (o == Outcome::ERROR) break;
    if (o == Outcome::PLACED) max_free = MaxFree(state.Workers(), last_reservation_);
  }
  return placed;
}

}  // namespace csched
