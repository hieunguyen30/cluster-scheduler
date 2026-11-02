### Window A: 13891 jobs, M = 96, 82, 98, 103, 100 machines (seeds 1, 2, 3, 4, 5)

| policy | queue wait p50 (s) | queue wait p95 (s) | CPU util (window) | memory util (window) | HOL-blocked by fragmentation (frac of busy time) |
|---|---|---|---|---|---|
| best-fit | 1818 (1591..2623) | 15681 (14234..19940) | 0.695 (0.688..0.712) | 0.553 (0.516..0.598) | 1.000 (1.000..1.000) |
| first-fit | 1837 (1589..2803) | 15614 (14152..19994) | 0.702 (0.701..0.703) | 0.555 (0.521..0.589) | 1.000 (1.000..1.000) |
| least-loaded | 1823 (1579..2776) | 15638 (14167..20097) | 0.710 (0.707..0.713) | 0.560 (0.526..0.593) | 1.000 (1.000..1.000) |
| round-robin | 1802 (1575..2670) | 15568 (14119..19926) | 0.714 (0.710..0.721) | 0.563 (0.527..0.606) | 1.000 (1.000..1.000) |

Seeds where each baseline beat best-fit (strictly better), out of 5 :

| baseline | queue wait p50 (s) | queue wait p95 (s) | CPU util (window) | memory util (window) | HOL-blocked by fragmentation (frac of busy time) |
|---|---|---|---|---|---|
| first-fit | 4 | 4 | 4 | 4 | 0 |
| least-loaded | 4 | 4 | 4 | 4 | 0 |
| round-robin | 4 | 5 | 5 | 5 | 0 |

### Window B: 21305 jobs, M = 114, 107, 110, 106, 101 machines (seeds 1, 2, 3, 4, 5)

| policy | queue wait p50 (s) | queue wait p95 (s) | CPU util (window) | memory util (window) | HOL-blocked by fragmentation (frac of busy time) |
|---|---|---|---|---|---|
| best-fit | 815 (738..1035) | 1409 (1343..1600) | 0.670 (0.659..0.685) | 0.679 (0.666..0.689) | 1.000 (1.000..1.000) |
| first-fit | 701 (633..876) | 1318 (1246..1503) | 0.690 (0.673..0.703) | 0.698 (0.688..0.703) | 1.000 (1.000..1.000) |
| least-loaded | 690 (627..840) | 1307 (1244..1468) | 0.693 (0.675..0.709) | 0.701 (0.691..0.705) | 1.000 (1.000..1.000) |
| round-robin | 680 (624..806) | 1301 (1240..1448) | 0.694 (0.676..0.711) | 0.702 (0.691..0.708) | 1.000 (1.000..1.000) |

Seeds where each baseline beat best-fit (strictly better), out of 5 :

| baseline | queue wait p50 (s) | queue wait p95 (s) | CPU util (window) | memory util (window) | HOL-blocked by fragmentation (frac of busy time) |
|---|---|---|---|---|---|
| first-fit | 5 | 5 | 5 | 5 | 0 |
| least-loaded | 5 | 5 | 5 | 5 | 0 |
| round-robin | 5 | 5 | 5 | 5 | 0 |

### Window C: 12570 jobs, M = 185, 185, 181, 176, 179 machines (seeds 1, 2, 3, 4, 5)

| policy | queue wait p50 (s) | queue wait p95 (s) | CPU util (window) | memory util (window) | HOL-blocked by fragmentation (frac of busy time) |
|---|---|---|---|---|---|
| best-fit | 0 (0..0) | 615 (599..636) | 0.702 (0.701..0.702) | 0.428 (0.417..0.452) | 1.000 (1.000..1.000) |
| first-fit | 0 (0..0) | 660 (649..690) | 0.702 (0.701..0.702) | 0.428 (0.417..0.452) | 1.000 (1.000..1.000) |
| least-loaded | 0 (0..0) | 635 (614..646) | 0.702 (0.701..0.702) | 0.428 (0.417..0.452) | 1.000 (1.000..1.000) |
| round-robin | 0 (0..0) | 675 (656..687) | 0.702 (0.701..0.702) | 0.428 (0.417..0.452) | 1.000 (1.000..1.000) |

Seeds where each baseline beat best-fit (strictly better), out of 5 :

| baseline | queue wait p50 (s) | queue wait p95 (s) | CPU util (window) | memory util (window) | HOL-blocked by fragmentation (frac of busy time) |
|---|---|---|---|---|---|
| first-fit | 0 | 0 | 0 | 0 | 0 |
| least-loaded | 0 | 0 | 0 | 0 | 0 |
| round-robin | 0 | 0 | 0 | 0 | 0 |

