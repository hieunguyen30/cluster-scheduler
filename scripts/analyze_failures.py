#!/usr/bin/env python3
"""Summarise results/trace_failures.txt (+ the compression file) into markdown tables.

Units: wasted work and extra wait are TRACE time; detection / recovery are REPLAY time (what a
deployment replaying at the given compression would see; multiply by the compression factor for
trace time).
"""
import re
import statistics as st
import sys
from collections import defaultdict

POLICIES = ["best-fit", "first-fit", "least-loaded", "round-robin"]


def load(path, key_prefix):
    rows = []
    for line in open(path):
        m = re.match(rf"{key_prefix}=(\S+) (RESULT .*)", line.strip())
        if m:
            kv = dict(re.findall(r"(\w+)=(\S+)", m.group(2)))
            kv["_tag"] = m.group(1)
            rows.append(kv)
    return rows


def rng(vals, d=1):
    vals = [float(v) for v in vals]
    if len(vals) == 1:
        return f"{vals[0]:.{d}f}"
    return f"{st.mean(vals):.{d}f} ({min(vals):.{d}f}..{max(vals):.{d}f})"


def main(path, comp_path):
    rows = load(path, "seed")
    on = defaultdict(dict)   # (window, policy) -> seed -> kv
    off = defaultdict(dict)
    for r in rows:
        (on if r["failures"] == "on" else off)[(r["window"], r["policy"])][r["_tag"]] = r
    windows = sorted({w for w, _ in on})
    print("### Best-fit, real removals (mean, min..max over seeds)\n")
    hdr = ["window", "removals applied", "re-adds", "declared DEAD", "running attempts killed",
           "attempts placed on a dead machine", "jobs rerun", "wasted work (task-hours)",
           "wasted work (normalized CPU-hours)", "extra queue wait (task-hours)",
           "detection (replay s)", "recovery mean / max (replay s)", "jobs with exactly 1 FINISH",
           "jobs with >1 FINISH"]
    print("| " + " | ".join(hdr) + " |\n|" + "---|" * len(hdr))
    for w in windows:
        d = on[(w, "best-fit")]
        seeds = sorted(d, key=int)
        g = lambda k: [d[s][k] for s in seeds]
        once = sum(int(d[s]["jobs_one_finish"]) for s in seeds)
        total = sum(int(d[s]["jobs"]) for s in seeds)
        multi = sum(int(d[s]["jobs_multi_finish"]) for s in seeds)
        print(f"| {w} | {rng(g('removals'), 0)} | {rng(g('readds'), 0)} | {rng(g('declared_dead'), 0)} | "
              f"{rng(g('killed_attempts'), 0)} | {rng(g('on_dead_machine'), 0)} | {rng(g('jobs_rerun'), 0)} | "
              f"{rng([float(x) / 3600 for x in g('wasted_task_s')])} | "
              f"{rng([float(x) / 3600 for x in g('wasted_cpu_s')], 2)} | "
              f"{rng([float(x) / 3600 for x in g('extra_wait_s')])} | "
              f"{rng(g('detect_mean_real_s'), 2)} (max {max(float(x) for x in g('detect_max_real_s')):.2f}) | "
              f"{rng(g('recover_mean_real_s'), 2)} / {max(float(x) for x in g('recover_max_real_s')):.2f} | "
              f"{once} of {total} | {multi} |")
    print()
    print("### Effect on queue wait, all policies (wait p95 in trace seconds, failures off -> on; mean over seeds)\n")
    print("| window | " + " | ".join(POLICIES) + " |\n|---|" + "---|" * len(POLICIES))
    for w in windows:
        cells = []
        for p in POLICIES:
            a = [float(off[(w, p)][s]["wait_p95_s"]) for s in off[(w, p)]]
            b = [float(on[(w, p)][s]["wait_p95_s"]) for s in on[(w, p)]]
            cells.append(f"{st.mean(a):.0f} -> {st.mean(b):.0f} ({(st.mean(b) / st.mean(a) - 1) * 100:+.0f}%)"
                         if st.mean(a) > 0 else f"{st.mean(a):.0f} -> {st.mean(b):.0f}")
        print(f"| {w} | " + " | ".join(cells) + " |")
    print()
    print("### Jobs rerun and wasted work by policy (mean over seeds)\n")
    print("| window | " + " | ".join(f"{p}: rerun / wasted task-h" for p in POLICIES) +
          " |\n|---|" + "---|" * len(POLICIES))
    for w in windows:
        cells = []
        for p in POLICIES:
            d = on[(w, p)]
            cells.append(f"{st.mean(float(d[s]['jobs_rerun']) for s in d):.0f} / "
                         f"{st.mean(float(d[s]['wasted_task_s']) / 3600 for s in d):.1f}")
        print(f"| {w} | " + " | ".join(cells) + " |")
    all_once = all(int(r["jobs_multi_finish"]) == 0 for r in rows if r["failures"] == "on")
    print(f"\nExactly-once check over every failures-on run ({sum(1 for r in rows if r['failures'] == 'on')} runs): "
          f"{'no job ever committed more than one FINISH' if all_once else 'VIOLATION: some job committed >1 FINISH'}; "
          f"false DEAD declarations: {sum(int(r['false_dead']) for r in rows if r['failures'] == 'on')}.")

    comp = load(comp_path, "compression")
    print("\n### Recovery time is set by the heartbeat settings (best-fit, seed 1)\n")
    print("| window | compression F | detection mean (replay s) | detection mean (trace s) | "
          "recovery mean (trace s) | jobs rerun | wasted task-hours |\n|---|---|---|---|---|---|---|")
    for r in comp:
        f = float(r["_tag"])
        print(f"| {r['window']} | {r['_tag']} | {float(r['detect_mean_real_s']):.2f} | "
              f"{float(r['detect_mean_real_s']) * f:.0f} | {float(r['recover_mean_real_s']) * f:.0f} | "
              f"{r['jobs_rerun']} | {float(r['wasted_task_s']) / 3600:.1f} |")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
