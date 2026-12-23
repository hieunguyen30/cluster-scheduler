// One scheduling pass: FIFO from the head of the queue, optionally followed by backfill.
#pragma once

#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "core/cluster_state.h"
#include "core/placement_policy.h"

namespace csched {

// What happens to the jobs behind a head that fits nowhere.
enum class Backfill {
  // Strict FIFO: they wait (head-of-line blocking). Starvation-free, simple.
  NONE,
  // Any job behind the head that fits somewhere is placed. Can starve a large head: small jobs
  // keep taking the capacity it is waiting for. Kept as a reference point, not recommended.
  GREEDY,
  // The head gets a reservation on one machine, the one closest to fitting it (smallest
  // remaining shortfall); jobs behind the head may be placed anywhere except on that machine.
  // The reserved machine only drains, so its shortfall never grows and the head runs once the
  // jobs already on it finish. Needs no runtime estimates.
  RESERVE,
};

std::optional<Backfill> ParseBackfill(std::string_view name);  // "none" | "greedy" | "reserve"
const char* BackfillName(Backfill b);

struct SchedulerOptions {
  Backfill backfill = Backfill::NONE;
  // Jobs behind the head examined per pass; 0 = the whole queue.
  size_t backfill_depth = 0;
  // > 0: while the blocked head has waited this long since SUBMISSION, do not backfill. Every
  // machine then drains toward the head, as under strict FIFO. Backfill's tail on the trace is
  // not one head blocked for long (RESERVE keeps that to ~2 min) but large jobs queued behind
  // other large heads, each of which drains only its one reserved machine; age, not blocked
  // time, is what catches that. Uses Job::submitted, which is journaled, so the limit survives
  // a control-plane restart. A job requeued after its machine died keeps its submit time and
  // so escalates at once. No runtime estimates. 0 = off.
  TimeUs escalate_after = 0;
  // > 0: place only on workers that heartbeated within this long. A worker that has silently
  // died stops heartbeating, so this keeps new work off it in the seconds before the detector
  // marks it SUSPECT. Must exceed the heartbeat interval plus its jitter, or healthy workers
  // are skipped; a skipped healthy worker is eligible again at its next heartbeat. No fallback
  // to stale workers: on a busy cluster a stale worker with free room is exactly the one that
  // died and stopped finishing work. 0 = off.
  TimeUs fresh_heartbeat = 0;
};

class Scheduler {
 public:
  explicit Scheduler(std::unique_ptr<PlacementPolicy> policy, SchedulerOptions opts = {})
      : policy_(std::move(policy)), opts_(opts) {}

  // Place jobs from the head of the pending queue until the head fits nowhere (or the queue is
  // empty); then, if backfill is on, try the jobs behind the head. Returns the jobs placed, in
  // placement order.
  std::vector<JobId> RunPass(ClusterState& state, TimeUs now);

  PlacementPolicy& policy() { return *policy_; }
  const SchedulerOptions& options() const { return opts_; }
  // The worker reserved for the blocked head in the last pass (RESERVE only); 0 if none.
  WorkerId last_reservation() const { return last_reservation_; }
  // Whether the last pass skipped backfill because the head was older than escalate_after.
  bool escalated() const { return escalated_; }
  // Passes that skipped backfill for that reason, over this scheduler's lifetime.
  uint64_t escalated_passes() const { return escalated_passes_; }
  // Longest any one head has been seen blocked, over this scheduler's lifetime.
  TimeUs head_blocked_max() const { return head_blocked_max_; }

 private:
  enum class Outcome { PLACED, NO_FIT, ERROR };
  Outcome Place(ClusterState& state, JobId job, TimeUs now, WorkerId exclude,
                std::vector<JobId>& placed);
  std::unique_ptr<PlacementPolicy> policy_;
  SchedulerOptions opts_;
  WorkerId last_reservation_ = 0;
  // The head last seen blocked, and since when (for head_blocked_max).
  JobId blocked_head_ = 0;
  TimeUs blocked_since_ = 0;
  bool escalated_ = false;
  uint64_t escalated_passes_ = 0;
  TimeUs head_blocked_max_ = 0;
  std::vector<JobId> scratch_;
};

}  // namespace csched
