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

 private:
  enum class Outcome { PLACED, NO_FIT, ERROR };
  Outcome Place(ClusterState& state, JobId job, TimeUs now, WorkerId exclude,
                std::vector<JobId>& placed);
  std::unique_ptr<PlacementPolicy> policy_;
  SchedulerOptions opts_;
  WorkerId last_reservation_ = 0;
  std::vector<JobId> scratch_;
};

}  // namespace csched
