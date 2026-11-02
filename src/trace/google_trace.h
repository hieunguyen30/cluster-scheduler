// TraceSource for Google's ClusterData2011_2 trace (task_events + machine_events).
//
// Column numbers and event-type codes follow the trace's schema.csv and its format + schema
// document (v2.1); see docs/DESIGN.md section 1 for what was verified and how each event type is
// handled.
#pragma once

#include <string>

#include "trace/trace_source.h"

namespace kestrel::trace {

struct GoogleWindowConfig {
  std::string data_dir = "data";
  int submit_part = 1;    // tasks first SUBMITted in this task_events part are candidates
  int finish_part = 2;    // FINISH events are also looked up here (-1: submit part only)
  int previous_part = 0;  // tasks seen here are excluded as resubmissions (-1: skip the check)
  int total_parts = 500;  // "part-NNNNN-of-<total>"
};

// Window presets from the project brief, chosen before any results: A = part 1 (+2),
// B = part 4 (+5), C = part 7 (+8). Returns false for an unknown name.
bool GoogleWindowPreset(const std::string& name, GoogleWindowConfig* cfg);

class GoogleTraceSource : public TraceSource {
 public:
  explicit GoogleTraceSource(GoogleWindowConfig cfg) : cfg_(std::move(cfg)) {}
  std::string Name() const override { return "google-clusterdata-2011-2"; }
  Result<TraceWindow> Load() override;

 private:
  std::string TaskPart(int n) const;
  GoogleWindowConfig cfg_;
};

}  // namespace kestrel::trace
