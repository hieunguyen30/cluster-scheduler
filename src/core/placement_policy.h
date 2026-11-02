// Placement policies. A policy answers one question: given a job's
// request and the current workers, which worker (if any) should run it?
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "core/model.h"

namespace csched {

// True if `w` may receive a job of this size right now.
inline bool CanPlace(const Worker& w, const Resources& request) {
  return w.status == WorkerStatus::ALIVE && request.FitsIn(w.Free());
}

// Extra restrictions the scheduler puts on a placement, on top of CanPlace. The default
// restricts nothing.
struct PlacementFilter {
  TimeUs min_heartbeat = INT64_MIN;  // skip workers whose last heartbeat is older than this
  WorkerId exclude = 0;              // skip this worker (a backfill reservation); 0 = none
};

class PlacementPolicy {
 public:
  virtual ~PlacementPolicy() = default;
  virtual const char* Name() const = 0;
  // Returns the chosen worker, or nullopt if no ALIVE worker has room. Policies never mutate
  // cluster state. Only ALIVE workers are candidates (SUSPECT workers get no new placements),
  // and only those the current filter allows.
  virtual std::optional<WorkerId> Select(const Resources& request,
                                         std::span<const Worker> workers) = 0;

  void SetFilter(PlacementFilter f) { filter_ = f; }
  const PlacementFilter& filter() const { return filter_; }

 protected:
  bool Candidate(const Worker& w, const Resources& request) const {
    return CanPlace(w, request) && w.last_heartbeat >= filter_.min_heartbeat &&
           w.id != filter_.exclude;
  }

 private:
  PlacementFilter filter_;
};

// Baseline. Rotating start cursor; takes the first worker at or after the cursor that fits.
class RoundRobinPolicy : public PlacementPolicy {
 public:
  const char* Name() const override { return "round-robin"; }
  std::optional<WorkerId> Select(const Resources& request,
                                 std::span<const Worker> workers) override;

 private:
  size_t cursor_ = 0;
};

// First worker (in registration order) with enough free CPU and memory.
class FirstFitPolicy : public PlacementPolicy {
 public:
  const char* Name() const override { return "first-fit"; }
  std::optional<WorkerId> Select(const Resources& request,
                                 std::span<const Worker> workers) override;
};

// Spreading baseline: among workers that fit, the one whose current load is lowest, where
// load = max(allocated_cpu / capacity_cpu, allocated_mem / capacity_mem) (the dominant share).
// Ties go to the lowest worker id.
class LeastLoadedPolicy : public PlacementPolicy {
 public:
  const char* Name() const override { return "least-loaded"; }
  std::optional<WorkerId> Select(const Resources& request,
                                 std::span<const Worker> workers) override;
  static double Load(const Worker& w);
};

// Among workers that fit, the one left with the least free capacity after placement.
// Score = leftover_cpu/capacity_cpu + leftover_mem/capacity_mem, each normalised by that
// worker's own capacity so differently sized workers are comparable. Equal CPU/memory weight
// is a simplification. Ties go to the lowest worker id.
class BestFitPolicy : public PlacementPolicy {
 public:
  const char* Name() const override { return "best-fit"; }
  std::optional<WorkerId> Select(const Resources& request,
                                 std::span<const Worker> workers) override;
  static double Score(const Worker& w, const Resources& request);
};

// "round-robin" | "first-fit" | "best-fit" | "least-loaded" (also rr / ff / bf / ll).
// nullptr if unknown.
std::unique_ptr<PlacementPolicy> MakePolicy(std::string_view name);

}  // namespace csched
