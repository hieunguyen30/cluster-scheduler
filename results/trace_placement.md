### Window A: 13891 jobs, M = 94, 80, 101, 102, 98 machines (seeds 1, 2, 3, 4, 5)

| policy | queue wait p50 (s) | queue wait p95 (s) | CPU util (window) | memory util (window) | HOL-blocked by fragmentation (frac of busy time) |
|---|---|---|---|---|---|
| best-fit | 1987 (1590..3340) | 15939 (13947..20363) | 0.697 (0.689..0.707) | 0.554 (0.510..0.593) | 1.000 (1.000..1.000) |
| first-fit | 1867 (1574..2901) | 15904 (13870..20403) | 0.705 (0.702..0.707) | 0.559 (0.516..0.589) | 1.000 (1.000..1.000) |
| least-loaded | 1885 (1567..3040) | 15890 (13878..20331) | 0.710 (0.708..0.714) | 0.562 (0.519..0.595) | 1.000 (1.000..1.000) |
| round-robin | 1872 (1567..2986) | 15855 (13844..20379) | 0.713 (0.710..0.716) | 0.563 (0.520..0.595) | 1.000 (1.000..1.000) |

Seeds where each baseline beat best-fit (strictly better), out of 5 :

| baseline | queue wait p50 (s) | queue wait p95 (s) | CPU util (window) | memory util (window) | HOL-blocked by fragmentation (frac of busy time) |
|---|---|---|---|---|---|
| first-fit | 5 | 4 | 4 | 4 | 0 |
| least-loaded | 5 | 5 | 5 | 5 | 0 |
| round-robin | 5 | 4 | 5 | 5 | 0 |

### Window B: 21305 jobs, M = 79, 108, 109, 106, 107 machines (seeds 1, 2, 3, 4, 5)

| policy | queue wait p50 (s) | queue wait p95 (s) | CPU util (window) | memory util (window) | HOL-blocked by fragmentation (frac of busy time) |
|---|---|---|---|---|---|
| best-fit | 1098 (763..2362) | 1668 (1358..2824) | 0.672 (0.664..0.685) | 0.680 (0.671..0.687) | 1.000 (1.000..1.000) |
| first-fit | 972 (660..2172) | 1552 (1268..2612) | 0.694 (0.685..0.702) | 0.699 (0.684..0.708) | 1.000 (1.000..1.000) |
| least-loaded | 949 (656..2083) | 1531 (1267..2540) | 0.698 (0.689..0.706) | 0.704 (0.687..0.724) | 1.000 (1.000..1.000) |
| round-robin | 943 (644..2076) | 1525 (1260..2534) | 0.698 (0.689..0.707) | 0.704 (0.686..0.725) | 1.000 (1.000..1.000) |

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
| first-fit | 0 (0..0) | 657 (640..678) | 0.702 (0.701..0.702) | 0.428 (0.417..0.452) | 1.000 (1.000..1.000) |
| least-loaded | 0 (0..0) | 637 (613..650) | 0.702 (0.701..0.702) | 0.428 (0.417..0.452) | 1.000 (1.000..1.000) |
| round-robin | 0 (0..0) | 698 (663..774) | 0.702 (0.701..0.702) | 0.428 (0.417..0.452) | 1.000 (1.000..1.000) |

Seeds where each baseline beat best-fit (strictly better), out of 5 :

| baseline | queue wait p50 (s) | queue wait p95 (s) | CPU util (window) | memory util (window) | HOL-blocked by fragmentation (frac of busy time) |
|---|---|---|---|---|---|
| first-fit | 0 | 0 | 0 | 0 | 0 |
| least-loaded | 0 | 1 | 0 | 0 | 0 |
| round-robin | 0 | 0 | 0 | 0 | 0 |

