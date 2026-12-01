# OATS loader fixtures (from oats_sample.sql, HOT96, 30 Nov and 1 Dec 2026)

| File | Contents |
|---|---|
| `sched_1130.csv` | Result of the **exact** SQL that `MainWindow::fetch_data_from_db(2026-11-30, hr)` sends (`mainwindow.cpp:802-822`), so `BETWEEN 2026/11/30 AND 2026/12/01`. Two days, 1,250 rows. A `play_status` column is appended at the end. |
| `sched_1201.csv` | The same query for a start on 2026-12-01 (623 rows; 2 Dec is not in the sample). |
| `comm_1130.csv`, `comm_1201.csv` | Result of the SQL from `fetch_commercials_bydate` (`mainwindow.cpp:958-978`) for the same two windows, plus `void_reason_id`. |
| `replay.py` | A Python re-implementation of the loader (the 23 headers, the 24-distinct-hours cut-off, the cumulative time arithmetic, `stable_sort` by hour), of `find_next_schedule_item`, and of a back-to-back playout of 1 Dec. Run it with `python3 replay.py` from this folder. |
| `replay_output.txt` | The output of that run, which the review quotes. |

These CSVs are also the intended input for the accelerated-time C++ tests (review §3.2). A fake `IScheduleSource` can read them directly, so the tests run against real scheduler output instead of hand-made rows. The expected results for the *fixed* loader:
- Every row with `schedule_date = D` is loaded, in `(date, hour, time, id)` order. That is 531 songs and 96 breaks on 30 Nov, and 527 songs and 96 breaks on 1 Dec.
- Exactly one header per loaded `(date, hour)`.
- Displayed planned time equals `schedule_time` from the database (no cumulative offset).
- From item 8860 (30 Nov, 23:59:56), the next item is the first item of 1 Dec at 00:00:00.
