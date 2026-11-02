### Best-fit, real removals (mean, min..max over seeds)

| window | removals applied | re-adds | declared DEAD | running attempts killed | attempts placed on a dead machine | jobs rerun | wasted work (task-hours) | wasted work (normalized CPU-hours) | extra queue wait (task-hours) | detection (replay s) | recovery mean / max (replay s) | jobs with exactly 1 FINISH | jobs with >1 FINISH |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| A | 14 (14..14) | 9 (9..9) | 13 (13..13) | 130 (105..170) | 20 (6..31) | 141 (118..194) | 15.5 (14.4..17.0) | 0.73 (0.64..0.92) | 1.3 (0.3..2.1) | 4.64 (4.58..4.73) (max 5.17) | 5.07 (4.55..5.43) / 10.14 | 69455 of 69455 | 0 |
| B | 13 (13..13) | 9 (9..9) | 12 (12..13) | 219 (200..240) | 17 (0..24) | 229 (216..259) | 21.8 (18.4..24.8) | 0.59 (0.45..0.72) | 0.8 (0.1..2.2) | 4.71 (4.65..4.76) (max 5.16) | 4.87 (4.63..5.34) / 8.05 | 106525 of 106525 | 0 |
| C | 19 (19..19) | 16 (16..16) | 17 (16..17) | 238 (214..262) | 41 (32..46) | 272 (246..290) | 42.5 (31.0..54.7) | 1.14 (0.93..1.42) | 0.0 (0.0..0.1) | 4.63 (4.57..4.74) (max 5.17) | 4.36 (4.32..4.40) / 6.47 | 62850 of 62850 | 0 |

### Effect on queue wait, all policies (wait p95 in trace seconds, failures off -> on; mean over seeds)

| window | best-fit | first-fit | least-loaded | round-robin |
|---|---|---|---|---|
| A | 15939 -> 17590 (+10%) | 15904 -> 17522 (+10%) | 15890 -> 17550 (+10%) | 15855 -> 17545 (+11%) |
| B | 1668 -> 1854 (+11%) | 1552 -> 1738 (+12%) | 1531 -> 1705 (+11%) | 1525 -> 1700 (+12%) |
| C | 615 -> 645 (+5%) | 657 -> 667 (+2%) | 637 -> 682 (+7%) | 698 -> 800 (+15%) |

### Jobs rerun and wasted work by policy (mean over seeds)

| window | best-fit: rerun / wasted task-h | first-fit: rerun / wasted task-h | least-loaded: rerun / wasted task-h | round-robin: rerun / wasted task-h |
|---|---|---|---|---|
| A | 141 / 15.5 | 136 / 23.9 | 131 / 17.8 | 131 / 17.2 |
| B | 229 / 21.8 | 239 / 24.7 | 234 / 29.0 | 234 / 28.3 |
| C | 272 / 42.5 | 236 / 43.6 | 231 / 45.5 | 250 / 48.5 |

Exactly-once check over every failures-on run (60 runs): no job ever committed more than one FINISH; false DEAD declarations: 0.

### Recovery time is set by the heartbeat settings (best-fit, seed 1)

| window | compression F | detection mean (replay s) | detection mean (trace s) | recovery mean (trace s) | jobs rerun | wasted task-hours |
|---|---|---|---|---|---|---|
| A | 1 | 4.67 | 5 | 26 | 137 | 16.2 |
| A | 10 | 4.70 | 47 | 62 | 153 | 12.7 |
| A | 60 | 4.69 | 281 | 294 | 194 | 14.5 |
| B | 1 | 4.61 | 5 | 24 | 202 | 25.4 |
| B | 10 | 4.66 | 47 | 87 | 188 | 23.7 |
| B | 60 | 4.65 | 279 | 320 | 216 | 24.8 |
| C | 1 | 4.65 | 5 | 5 | 246 | 56.5 |
| C | 10 | 4.51 | 45 | 47 | 256 | 49.3 |
| C | 60 | 4.64 | 278 | 262 | 284 | 51.6 |
