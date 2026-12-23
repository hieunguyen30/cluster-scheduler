#include <gtest/gtest.h>

#include "core/scheduler.h"
#include "test_util.h"

using namespace csched;
using namespace csched::testing_util;

namespace {

TEST(Scheduler, PlacesInFifoOrder) {
  ClusterState st;
  AddWorker(st, "w", R(1000, 1000));
  JobId a = SubmitJob(st, Spec(100, 100));
  JobId b = SubmitJob(st, Spec(100, 100));
  JobId c = SubmitJob(st, Spec(100, 100));
  Scheduler s(MakePolicy("first-fit"));
  EXPECT_EQ(s.RunPass(st, 1), (std::vector<JobId>{a, b, c}));
  EXPECT_TRUE(st.Pending().empty());
  EXPECT_EQ(st.CheckInvariants(), "");
}

TEST(Scheduler, HeadOfLineBlockingIsDeliberate) {
  ClusterState st;
  AddWorker(st, "w", R(1000, 1000));
  JobId fill = SubmitJob(st, Spec(700, 700));
  JobId big = SubmitJob(st, Spec(800, 800));    // cannot fit next to `fill`
  JobId small = SubmitJob(st, Spec(100, 100));  // would fit, but is behind `big`
  Scheduler s(MakePolicy("first-fit"));
  EXPECT_EQ(s.RunPass(st, 1), std::vector<JobId>{fill});
  EXPECT_EQ(st.FindJob(small)->state, JobState::PENDING);  // not skipped
  EXPECT_EQ(st.PendingHead(), big);
  // Free capacity: big goes first, then small.
  ASSERT_TRUE(st.ReportFinished(fill, 1, 1, 0, 2).ok());
  EXPECT_EQ(s.RunPass(st, 2), (std::vector<JobId>{big, small}));
}

TEST(Scheduler, NothingToDoWithoutWorkersOrJobs) {
  ClusterState st;
  Scheduler s(MakePolicy("best-fit"));
  EXPECT_TRUE(s.RunPass(st, 0).empty());
  SubmitJob(st, Spec(100, 100));
  EXPECT_TRUE(s.RunPass(st, 0).empty());  // no workers
  EXPECT_EQ(st.Pending().size(), 1u);
}

TEST(Scheduler, RequeuedJobGoesBeforeNewerJobs) {
  ClusterState st;
  WorkerId w1 = AddWorker(st, "w1", R(1000, 1000));
  AddWorker(st, "w2", R(1000, 1000));
  JobId a = SubmitJob(st, Spec(100, 100));
  Scheduler s(MakePolicy("first-fit"));
  s.RunPass(st, 1);
  JobId b = SubmitJob(st, Spec(100, 100));
  ASSERT_TRUE(st.MarkWorkerDead(w1, 2).ok());
  ASSERT_EQ(st.PendingHead(), a);  // ahead of b
  auto placed = s.RunPass(st, 3);
  EXPECT_EQ(placed, (std::vector<JobId>{a, b}));
  EXPECT_EQ(st.FindJob(a)->assigned_worker, st.FindWorkerByName("w2")->id);
}

size_t PendingAfter(const char* policy, const std::vector<int>& sizes) {
  ClusterState st;
  AddWorker(st, "w1", R(1000, 1000));
  AddWorker(st, "w2", R(1000, 1000));
  for (int s : sizes) SubmitJob(st, Spec(s, s));
  Scheduler sched(MakePolicy(policy));
  sched.RunPass(st, 0);
  return st.Pending().size();
}

// Two 1000/1000 bins, jobs 500, 700, 300, 500 (all fit in aggregate: 2000 total).
//   first-fit / round-robin put the 300 next to the 500, leaving 200 and 300 free on two
//   bins; best-fit puts the 300 into the 700 bin (tightest), keeping 500 free for the last job.
TEST(Scheduler, BestFitBeatsFirstFitAndRoundRobinOnThisInput) {
  EXPECT_EQ(PendingAfter("best-fit", {500, 700, 300, 500}), 0u);
  EXPECT_EQ(PendingAfter("first-fit", {500, 700, 300, 500}), 1u);
  EXPECT_EQ(PendingAfter("round-robin", {500, 700, 300, 500}), 1u);
}

// The failure mode (interview question 1): online best-fit is only a heuristic. With small
// jobs first it packs them together and strands the large ones, while round-robin's spreading
// happens to leave 700 free on each bin.
TEST(Scheduler, BestFitIsNotOptimalOnline) {
  EXPECT_EQ(PendingAfter("best-fit", {300, 300, 700, 700}), 1u);
  EXPECT_EQ(PendingAfter("first-fit", {300, 300, 700, 700}), 1u);
  EXPECT_EQ(PendingAfter("round-robin", {300, 300, 700, 700}), 0u);
}

// ---- backfill ----------------------------------------------------------------------------

SchedulerOptions Backfilling(Backfill b, size_t depth = 0) {
  SchedulerOptions o;
  o.backfill = b;
  o.backfill_depth = depth;
  return o;
}

TEST(Backfill, NamesRoundTrip) {
  for (Backfill b : {Backfill::NONE, Backfill::GREEDY, Backfill::RESERVE})
    EXPECT_EQ(ParseBackfill(BackfillName(b)), b);
  EXPECT_EQ(ParseBackfill("easy"), std::nullopt);
}

TEST(Backfill, GreedyPlacesJobsBehindABlockedHead) {
  ClusterState st;
  AddWorker(st, "w", R(1000, 1000));
  JobId fill = SubmitJob(st, Spec(700, 700));
  JobId big = SubmitJob(st, Spec(800, 800));
  JobId small = SubmitJob(st, Spec(100, 100));
  JobId too_big = SubmitJob(st, Spec(400, 400));  // does not fit next to fill + small
  Scheduler s(MakePolicy("first-fit"), Backfilling(Backfill::GREEDY));
  EXPECT_EQ(s.RunPass(st, 1), (std::vector<JobId>{fill, small}));
  EXPECT_EQ(st.PendingHead(), big);  // the head keeps its place in the queue
  EXPECT_EQ(st.FindJob(too_big)->state, JobState::PENDING);
  EXPECT_EQ(st.CheckInvariants(), "");
}

// Two empty 1000/1000 workers. fill1 (600) goes to w1, fill2 (500) to w2. The head (800) fits
// neither; w2 is closer (shortfall 0.3 vs 0.4), so w2 is reserved. a (300) is placed on w1;
// b (300) would fit only on the reserved w2, so it waits under RESERVE but not under GREEDY.
struct ReserveCase {
  ClusterState st;
  WorkerId w1 = 0, w2 = 0;
  JobId fill1 = 0, fill2 = 0, head = 0, a = 0, b = 0;
  ReserveCase() {
    w1 = AddWorker(st, "w1", R(1000, 1000));
    w2 = AddWorker(st, "w2", R(1000, 1000));
    fill1 = SubmitJob(st, Spec(600, 600));
    fill2 = SubmitJob(st, Spec(500, 500));
    head = SubmitJob(st, Spec(800, 800));
    a = SubmitJob(st, Spec(300, 300));
    b = SubmitJob(st, Spec(300, 300));
  }
};

TEST(Backfill, ReserveKeepsTheClosestMachineForTheHead) {
  ReserveCase c;
  Scheduler s(MakePolicy("first-fit"), Backfilling(Backfill::RESERVE));
  EXPECT_EQ(s.RunPass(c.st, 1), (std::vector<JobId>{c.fill1, c.fill2, c.a}));
  EXPECT_EQ(s.last_reservation(), c.w2);
  EXPECT_EQ(c.st.FindJob(c.a)->assigned_worker, c.w1);
  EXPECT_EQ(c.st.FindJob(c.b)->state, JobState::PENDING);
  // fill2 finishes: the reserved machine is empty and the head runs there.
  ASSERT_TRUE(c.st.ReportFinished(c.fill2, 1, c.w2, 0, 2).ok());
  EXPECT_EQ(s.RunPass(c.st, 2), std::vector<JobId>{c.head});
  EXPECT_EQ(c.st.FindJob(c.head)->assigned_worker, c.w2);
  EXPECT_EQ(c.st.CheckInvariants(), "");
}

TEST(Backfill, GreedyTakesTheCapacityTheHeadIsWaitingFor) {
  ReserveCase c;
  Scheduler s(MakePolicy("first-fit"), Backfilling(Backfill::GREEDY));
  EXPECT_EQ(s.RunPass(c.st, 1), (std::vector<JobId>{c.fill1, c.fill2, c.a, c.b}));
  EXPECT_EQ(c.st.FindJob(c.b)->assigned_worker, c.w2);
  // fill2 finishes, but b holds 300 of w2: 700 free, the head (800) still does not fit.
  ASSERT_TRUE(c.st.ReportFinished(c.fill2, 1, c.w2, 0, 2).ok());
  EXPECT_TRUE(s.RunPass(c.st, 2).empty());
  EXPECT_EQ(c.st.PendingHead(), c.head);
}

TEST(Backfill, DepthLimitsHowFarBehindTheHeadItLooks) {
  ClusterState st;
  AddWorker(st, "w", R(1000, 1000));
  SubmitJob(st, Spec(700, 700));
  SubmitJob(st, Spec(800, 800));         // blocked head
  JobId wide = SubmitJob(st, Spec(400, 400));  // does not fit
  JobId small = SubmitJob(st, Spec(100, 100));
  Scheduler s(MakePolicy("first-fit"), Backfilling(Backfill::GREEDY, 1));
  s.RunPass(st, 1);
  EXPECT_EQ(st.FindJob(wide)->state, JobState::PENDING);
  EXPECT_EQ(st.FindJob(small)->state, JobState::PENDING);  // beyond depth 1
}

// The starvation case for GREEDY: small jobs keep landing on the capacity the head waits for.
// With escalate_after, once the head is old enough backfill stops, and the head is placed as
// soon as the machine drains.
TEST(Backfill, EscalationStopsBackfillOnceTheHeadWaitedTooLong) {
  ClusterState st;
  WorkerId w = AddWorker(st, "w", R(1000, 1000));
  JobId fill = SubmitJob(st, Spec(500, 500), 10);
  JobId head = SubmitJob(st, Spec(800, 800), 10);  // escalates at 110
  JobId s1 = SubmitJob(st, Spec(300, 300), 10);
  SchedulerOptions o = Backfilling(Backfill::GREEDY);
  o.escalate_after = 100;
  Scheduler s(MakePolicy("first-fit"), o);
  EXPECT_EQ(s.RunPass(st, 10), (std::vector<JobId>{fill, s1}));
  EXPECT_FALSE(s.escalated());
  // fill finishes, but before the limit a new small job backfills again.
  ASSERT_TRUE(st.ReportFinished(fill, 1, w, 0, 50).ok());
  JobId s2 = SubmitJob(st, Spec(300, 300), 50);
  EXPECT_EQ(s.RunPass(st, 50), std::vector<JobId>{s2});  // 600 used: head still blocked
  // Past the limit: s3 would fit, but is held back so the machine drains for the head.
  JobId s3 = SubmitJob(st, Spec(300, 300), 110);
  EXPECT_TRUE(s.RunPass(st, 110).empty());
  EXPECT_TRUE(s.escalated());
  EXPECT_EQ(st.FindJob(s3)->state, JobState::PENDING);
  ASSERT_TRUE(st.ReportFinished(s1, 1, w, 0, 120).ok());
  ASSERT_TRUE(st.ReportFinished(s2, 1, w, 0, 130).ok());
  // The head runs first; s3 (submitted at 110) is now the head and is young, so no escalation.
  EXPECT_EQ(s.RunPass(st, 130), std::vector<JobId>{head});
  EXPECT_FALSE(s.escalated());
  EXPECT_EQ(s.escalated_passes(), 1u);
  EXPECT_EQ(st.CheckInvariants(), "");
}

// The tail on the real trace: a big job waits BEHIND another big head, so by the time it is the
// head it is already old. Age since submission, not time blocked at the head, triggers.
TEST(Backfill, EscalationCountsWaitBehindTheHead) {
  ClusterState st;
  WorkerId w1 = AddWorker(st, "w1", R(1000, 1000));
  AddWorker(st, "w2", R(1000, 1000));
  JobId fill = SubmitJob(st, Spec(700, 700));
  SubmitJob(st, Spec(400, 400));  // on w2
  JobId big1 = SubmitJob(st, Spec(800, 800));
  JobId big2 = SubmitJob(st, Spec(900, 900));
  SchedulerOptions o = Backfilling(Backfill::RESERVE);
  o.escalate_after = 100;
  Scheduler s(MakePolicy("first-fit"), o);
  EXPECT_EQ(s.RunPass(st, 0).size(), 2u);  // fill on w1, the 400 on w2; big1 blocked
  EXPECT_FALSE(s.escalated());
  ASSERT_TRUE(st.ReportFinished(fill, 1, w1, 0, 100).ok());
  JobId small = SubmitJob(st, Spec(100, 100), 100);
  // big1 runs on w1. big2 has only just become the head, but was submitted at 0: it escalates
  // at once, and small (which would fit on w2) is held back.
  EXPECT_EQ(s.RunPass(st, 100), std::vector<JobId>{big1});
  EXPECT_EQ(st.PendingHead(), big2);
  EXPECT_TRUE(s.escalated());
  EXPECT_EQ(st.FindJob(small)->state, JobState::PENDING);
}

TEST(Backfill, NoReservationWhenNoMachineCanEverFitTheHead) {
  ClusterState st;
  AddWorker(st, "w", R(1000, 1000));
  SubmitJob(st, Spec(2000, 100));  // larger than any machine
  JobId small = SubmitJob(st, Spec(100, 100));
  Scheduler s(MakePolicy("first-fit"), Backfilling(Backfill::RESERVE));
  EXPECT_EQ(s.RunPass(st, 1), std::vector<JobId>{small});
  EXPECT_EQ(s.last_reservation(), 0u);
}

TEST(Backfill, JournalFailureStopsThePass) {
  RecordingJournal j;
  ClusterState st(&j);
  AddWorker(st, "w", R(1000, 1000));
  SubmitJob(st, Spec(700, 700));
  SubmitJob(st, Spec(800, 800));
  SubmitJob(st, Spec(100, 100));
  j.fail = true;
  Scheduler s(MakePolicy("first-fit"), Backfilling(Backfill::GREEDY));
  EXPECT_TRUE(s.RunPass(st, 1).empty());
  EXPECT_EQ(st.Pending().size(), 3u);
}

// ---- heartbeat freshness -----------------------------------------------------------------

TEST(FreshHeartbeat, SkipsWorkersThatHaveGoneQuiet) {
  ClusterState st;
  WorkerId quiet = AddWorker(st, "quiet", R(1000, 1000), 0);
  WorkerId live = AddWorker(st, "live", R(1000, 1000), 0);
  st.Heartbeat(live, st.FindWorker(live)->epoch, {}, {}, 2 * kSecond);
  SchedulerOptions o;
  o.fresh_heartbeat = 1500 * kMillisecond;
  Scheduler s(MakePolicy("first-fit"), o);  // first-fit alone would pick `quiet`
  JobId a = SubmitJob(st, Spec(600, 600));
  JobId b = SubmitJob(st, Spec(600, 600));  // fits only on `quiet`: waits instead
  EXPECT_EQ(s.RunPass(st, 2 * kSecond), std::vector<JobId>{a});
  EXPECT_EQ(st.FindJob(a)->assigned_worker, live);
  EXPECT_EQ(st.FindJob(b)->state, JobState::PENDING);
  // `quiet` heartbeats again: it is eligible at once.
  st.Heartbeat(quiet, st.FindWorker(quiet)->epoch, {}, {}, 3 * kSecond);
  EXPECT_EQ(s.RunPass(st, 3 * kSecond), std::vector<JobId>{b});
}

}  // namespace
