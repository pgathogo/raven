# OATS – Robustness Review for Unattended Multi-Day Playout

**Scope:** `rave/OATS` (all sources), plus the parts of `rave/framework` (DB access, `QuerySet`, `Logger`) and `rave/audio` (`AudioPlayer`, `AudioThread`, `AudioTool`) that the playout path depends on.
**Method:** Static code review only. Nothing was compiled or run, and no source file was changed.
**Date:** 1 Dec 2026

Line numbers refer to the files as they were on 1 Dec 2026. `mainwindow.cpp` is abbreviated **MW**.

---

## 1. Executive summary

OATS cannot currently run unattended past the end of the day it was started on. The four main reasons are:

1. **Nothing loads the next day's schedule automatically.** The schedule is loaded once, in the constructor. When the loaded items run out, the station goes silent and stays silent.
2. **All schedule times are `QTime`, with no date.** At 23:59 → 00:00 every "is the next item later than this one?" comparison fails, so even items that were loaded never get cued after midnight.
3. **The schedule loader mixes and truncates days.** It sorts two days' rows by hour only, cuts the last hour short, and builds hour headers for the wrong date. The playlist on screen is therefore not the playlist in the database.
4. **The application crashes instead of degrading.** Any database error inside a timer slot terminates the process, there is no reconnect, and there are several out-of-bounds and null dereferences on paths that run every few seconds.

There is also one probable audio bug that matters even within a single day: **MIX transitions can silence the incoming track**, because outputs A and B share one BASS channel (§2, P0-4).

Section 2 lists every required change, prioritised. Section 3 is the testing strategy, section 4 the logging design you asked for, and section 5 what I need from you to finish the analysis.

**Priority key**
- **P0:** stops audio or kills the process during unattended operation. Fix before any multi-day run.
- **P1:** memory, ownership or correctness defects that build up over days, or that hit operator actions.
- **P2:** structural hardening that makes P0 and P1 bugs unlikely to come back.

---

## 2. Required changes

### P0-1 No automatic day rollover: playout stops when the loaded schedule runs out

| Where | What |
|---|---|
| MW:127-129 | `load_schedule()` is called once, from the constructor. |
| MW:751-777 | `load_schedule()` → `fetch_data_from_db()` is the only loader. |
| MW:3684-3694 | `reload_schedule()` is the only other caller, and only runs from a manual grid action. |

No timer or hour-change handler ever fetches more schedule. `status_timer()` (MW:2321-2324) detects the hour change, but only uses it to repaint headers.

**Required change**
- Add a *schedule horizon* rule: at all times, hold at least **N hours ahead** (suggest 6 to 24) of fully loaded items, including commercials.
- Check the horizon on every hour change, and also when the remaining loaded duration drops below a threshold. If it is short, fetch the missing hours (`schedule_date`, `schedule_hour`) and **append** them. Never clear and rebuild the list while something is playing.
- Prune items that are older than X hours and already PLAYED/persisted, so memory stays flat (see P1-9).
- If the database cannot be reached when more schedule is needed, raise a WARN and keep retrying. Separately, define a **fallback**: a local emergency playlist or a rotation of a "sustainer" category, so the station never goes silent.

### P0-2 Midnight: time-of-day comparisons without a date

| Where | What |
|---|---|
| MW:2568 | `find_next_schedule_item()` picks the next item only if `next_item->schedule_time() > current_item->schedule_time()`. At 23:58, an item at 00:02 is *earlier*, so it is never found. The function then returns the current item, and nothing is cued. |
| MW:3901-3905 | `cue_item()` refuses to cue if `schedule_time() < QTime::currentTime()`. This fails across midnight. It also fails whenever playout is running **late**: once an item's planned time has passed, it is never cued. |
| MW:874, 898, 1640, 3574, 3767 | `QTime::addMSecs()` wraps at 24 h: 23:58 + 5 min = 00:03, which is "earlier". Every recomputed time after midnight is therefore wrong. |
| MW:2826 | `calculate_time_stats()` only counts to the top of the hour. That is acceptable, but it also walks indices (see P0-6). |

**Required change**
- Store a **`QDateTime` (local, with date)** in every `ScheduleItem`: `planned_start` and `actual_start`. Keep `QTime` only for display.
- Choose "next item" by **list order** among items not yet played, not by comparing times. Times are for display and for planned-versus-actual drift, never for sequencing.
- Remove the `schedule_time() < currentTime()` guard in `cue_item()`. A late item should still be cued; if a "skip when more than X minutes late" rule is wanted, implement it explicitly and log it.

### P0-3 Schedule loading is wrong for two-day windows

`fetch_data_from_db()` (MW:788-937):

| Line | Problem |
|---|---|
| 818 / 822 | `time_filter` (`schedule_hour >= hr`) is built but **never appended** to the SQL. Every hour of today *and* tomorrow is read. |
| 923-930 | The `hour_count > HOURS_IN_A_DAY` cut-off counts *distinct hour numbers*. Once 24 distinct hours have been seen, the loop stops **two items into the last hour**, so hour 23 is truncated to two items. Tomorrow is never loaded unless today has empty hours. |
| 934-936 | `std::stable_sort` by `hour()` **only**. If any rows from tomorrow are loaded, tomorrow's 00:00-hour items are sorted to the top, and tomorrow's hour-14 items are merged into today's hour 14. |
| 856-865 | The first item whose `hour()` equals the current hour (on any date) becomes `m_current_playing_item.item`. If that item is a commercial with no spots (867-889), the `unique_ptr` is destroyed at the end of the iteration, leaving a **dangling pointer**. (It is overwritten in `set_current_play_item()` straight afterwards, so this is currently masked; see P1-1.) |
| 891-900 | `item_duration` is cumulative over the *whole* result set, and is added to each row's own `schedule_time`. Unless every row's `schedule_time` is the hour start, displayed times drift by hours across the day. I need sample data to confirm (§5). |
| 902-913 | `m_schedule_items.size()-1 <= 0` uses unsigned arithmetic, and is only safe because headers were pushed first. The prev/next links are made before the sort and are stale after it. |

`build_hour_headers()` (MW:656-675) creates only **23** headers (`hour = 1 … 23`), starting at `hr`. One hour has no header. Hours that come before `hr` get headers dated *tomorrow*, while their items are dated today.

In the constructor (MW:127-129), "previous hour" comes from `now − 1h`, but the date passed is always `QDate::currentDate()`. Started at 00:30, it asks for **today 23:00**, not yesterday 23:00.

`fetch_commercials_bydate()` (MW:952-1056) has the same 24-distinct-hours cut-off (1042-1050). It can drop commercials for later hours, and then `remove_empty_commercial_breaks()` or the `comm_duration > 0` check silently removes those breaks. **That is lost revenue, and nothing logs it.**

**Required change:** rewrite the loader around `(schedule_date, schedule_hour)` keys:
```sql
WHERE (a.schedule_date, a.schedule_hour) >= (:d1, :h1)
  AND (a.schedule_date, a.schedule_hour) <  (:d2, :h2)
ORDER BY a.schedule_date, a.schedule_hour, a.schedule_time, a.id
```
Do not use a client-side cut-off or a re-sort. Build exactly one header per `(date, hour)` that is actually loaded. Load commercials with the same window, and **log every break that ends up with 0 spots**.

> I checked `QuerySet::isLast()` (framework/queryset.h:97). It returns `index >= size`, so the `do { … next(); } while(!isLast())` loops do **not** skip the last row. That pattern is fine.

### P0-4 MIX transitions can silence the incoming track (shared audio channel)

- `MainWindow` uses **one** `AUDIO::AudioPlayer` (`m_audio_player`, MW:244) for both output A and output B.
- `AudioThread` holds **one** `m_channel`. `start_channel()` calls `free_channel()` first (audio/editor/audiothread.cpp:101-103), so starting B **cuts A dead**. A real crossfade cannot happen.
- Worse, with a MIX transition where `fade_delay_marker > 0`:
  1. B's trigger fires (MW:2400-2408), and B starts on the shared channel.
  2. A is still PLAYING in OATS's own countdown. When its `remaining` reaches 0, `stop_audio(A)` (MW:2383-2385) calls `m_audio_player->stop_play()` (MW:3051).
  3. `stop_play()` → `AudioThread::stop()` → `BASS_ChannelStop(m_channel)`, and **`m_channel` is now B's stream** (audiothread.cpp:294-298).
  4. Result: B is silenced a few seconds after it starts, while the UI still shows it PLAYING. That is dead air for the length of the track.

  The comment at MW:2500 ("This stop, stops everything!!") is consistent with this.
- The two directions also behave differently. On A's trigger, B is stopped first (MW:2340-2341). On B's trigger, the check tests `m_outputB` instead of `m_outputA` (MW:2404), so A is never stopped.

**Required change:** use one `AudioPlayer`/`AudioThread` (one BASS stream) **per output** (A, B, and C for jingles). `stop_audio(op)` must stop only that output's stream. Then fix MW:2404 to test `m_outputA`. Please confirm this bug on a test machine with a two-item playlist where item 1 is MIX with fade-delay around 3 s (§3.4, test T-AUD-1).

### P0-5 Database errors terminate the process, and there is no reconnect

- framework `PostgresConnector` (databaseconnector.cpp:29-69) is a singleton connection that throws `PostgresException` on failure. There is no `PQreset`/reconnect anywhere. `dataprovider.cpp` throws on every failed BEGIN/EXECUTE/COMMIT/FETCH.
- These calls run **inside Qt timer slots** with no `try/catch`:
  - `update_item_status()` every 6 s (MW:3215-3233 → `update_item`/`create_schedule_item` → `updateEntity`/`createEntity`, `update_audio_play_count` MW:3298-3310)
  - `db_update_comm_break_play_status()` every 5 s (MW:3313-3379)
  - the fetch functions (MW:697, 824, 980, 4174)

  An exception escaping a Qt slot ends in `std::terminate`. **One network blip, a Postgres restart, or a lock timeout kills playout.**
- The status flags are set *before* the SQL runs: `comm.db_persisted = true` (MW:3350), and `set_db_update_status(Done)` (MW:3223, 3230). Even when the app survives, failed writes are never retried. For commercials, that is your proof of broadcast.
- All database I/O is synchronous on the GUI thread. A slow query stalls the 25 ms `status_timer`, so triggers fire late and you get gaps or overlaps.

**Required change**
- Wrap every DB call made from a slot in `try { … } catch (const std::exception&) { log; schedule retry; }`. Add a reconnect with back-off (`PQstatus != CONNECTION_OK` → `PQreset`) in the framework.
- Mark a record persisted **only after** a successful commit. Keep a durable local retry queue (SQLite is already linked) for as-run and commercial-played records, so nothing is lost while Postgres is down.
- Move DB writes to a worker thread (a `QObject` moved to a `QThread`, with its own connection), and send results back with queued signals.
- Install a last-resort handler (`std::set_terminate`, `SetUnhandledExceptionFilter`) that writes a minidump and a FATAL log line. See §4.

### P0-6 Out-of-bounds and null dereferences on the live playout path

| Where | Bug | When it fires |
|---|---|---|
| MW:2870-2874 | `for (i = schedule_index+1; i <= m_schedule_items.size(); …) m_schedule_items[i]`: reads one past the end if no HOUR_HEADER follows. `schedule_index` is usually −1 (see P1-6), so the loop starts at 0. **This is the most likely cause of the "FIXME: Check why application crashes" at MW:2833.** | Every 3 s (`m_time_stats_timer`) |
| MW:4258-4267 | `play_item_index()`: `grid_index` is the item's index in `m_schedule_items` (it comes from `index_of`, MW:2933 → `append_playlist`), but it is used as an index into `m_schedule_grid`, which only has **10** entries. In addition, `break_items.at(index)` throws `std::out_of_range` if the playlist counter is out of step. | Every commercial spot |
| MW:3912 | `cue_item()` dereferences `m_current_playing_item.output_panel`, which is `nullptr` until the first item has played. Clicking **Go Current** or **Keep Current** before anything has played crashes. | Operator action, or after a restart with Keep Current on |
| MW:3072, 3092 | `fade_audio`/`pause_audio` dereference `op->schedule_item()` without checking the panel state. Panels start with an **uninitialised** `m_schedule_item` (outputpanel.h:170), and `delete_cued_item()` sets it to `nullptr` (outputpanel.cpp:433). | Fade or Pause pressed on an idle panel |
| MW:635 | `i < m_schedule_items.size()-1`: unsigned wrap when empty. `si->audio()` is not null-checked. | Start-up with an empty schedule |
| MW:1190-1194 | `make_playlist_grid()` assumes at least 10 items: `schedule_item(i)` can be `nullptr`. | Empty or short schedule day |
| MW:1572-1585 | `display_schedule()`: `schedule_item(from_item_index)` is null past the end. The `continue` on an empty title does not advance `from_item_index`, so the same item is re-read and grid slots keep stale pointers. | Near the end of the loaded list (exactly the end-of-day case) |
| MW:1255-1262 | `schedule_item()` compares `int` with `size()-1` (unsigned). With an empty vector, `size()-1` wraps, so `index <= SIZE_MAX` is true and `m_schedule_items[index]` is read on an empty vector. | Empty schedule |
| MW:1713-1719 | `go_current()`: `m_schedule_items[current_index+1]` without bounds checks. `index_of` may return −1. | Keep Current (runs every 25 ms, see P1-8) |
| MW:2984-2991 | `play_audio()`: `schedule_item(next_index)` is dereferenced *before* the null check at 2993. | When nothing is left to cue |
| MW:3671-3679 | `delete_schedule_item()`: `m_schedule_items[index+1]` when the last item is deleted. The links are also rebuilt even when nothing was erased. | Operator delete |
| MW:3686, 3692 | `reload_schedule()` passes `schedule_ref` as a vector **index**. `erase_if(hour >= si->hour())` across both days can erase the **currently playing** item, while output panels and grid items still point to it. | Operator reload |
| MW:3017 | `broadcast_player_mode()` skips the last grid row (`size()-1`). | Cosmetic |

**Required change:** fix each of these. Also add a single `at_or_null(idx)` helper with signed bounds checking, and use it everywhere instead of raw `[]`.

### P0-7 Leftover commercial playlist plays after a stopped or short break

`AudioPlayer::stop_play()` (audio/editor/audioplayer.cpp:126-138) stops the stream but **does not clear `m_playlist`**. If a break is stopped early (manual stop, or OATS's duration countdown reaching 0, MW:2383), the remaining spots stay queued. They then start at the next `end_of_playback()` (audioplayer.cpp:193), which happens after the *next song*, and `audio_played` marks them against whatever `m_current_playing_item` is at that moment (MW:4238-4250).

**Required change:** clear the playlist on stop and on cue. Tie each spot to its break with the `schedule_id` already carried in `PlayList`, not with `m_current_playing_item`.

### P0-8 Playout timing ignores the real audio, and missing files are not checked

- End-of-item is decided by OATS's tick countdown against the **database duration** (MW:2375, 2435). The BASS end-sync (`end_of_play`, MW:4227) only calls `stop_play()`.
  - If the file is shorter than the database says, you get silence.
  - If it is longer, the end is cut off, and with P0-4, the next track can be killed.
- A missing or unreadable file is only checked on manual load (MW:3775-3779). A scheduled item with a missing file "plays" in silence for its whole duration. `AudioThread::start_channel` returns false, but `play()` ignores the result (audiothread.cpp:191-194), and `AudioPlayer::play_audio` emits started anyway.

**Required change**
- At **cue time**, check that the file exists and that a BASS stream opens. On failure, mark the item ERROR, log it, and cue the next one.
- Have `play()` return success, and propagate failure to an immediate skip.
- Use the BASS end-sync (per output) as the authoritative "finished" event. Keep the tick countdown as the display, and as a watchdog: if it reaches 0 and BASS has not signalled the end within 2 s, log a WARN and force the next item.
- Add a **silence detector** (BASS level below threshold for more than N seconds while state is PLAYING), which raises an alarm and advances.

---

### P1-1 Leaks and lost state: `m_current_playing_item`
- `set_current_play_item()` (MW:1826) does `item = new OATS::ScheduleItem()`. This **discards** the item picked at MW:861 and is never freed. It runs on every `load_schedule`.
- `load_item()` (MW:3799-3802) does the same thing.
- `CurrentPlayItem::item` is a raw owning pointer in some cases and a non-owning pointer in others (mainwindow.h:87 has a TODO about this). Make it **non-owning only**, and point it at an item inside the schedule. Use `nullptr` to mean "nothing playing".

### P1-2 Dangling pointers after erase
`delete_schedule_item()` (MW:3660) and `reload_schedule()` (MW:3688) erase `unique_ptr`s, while these may still hold the raw pointer:
- `m_current_cued_item.item`
- `OutputPanel::m_schedule_item`
- `ScheduleGridItem::m_schedule_item`
- neighbours' `m_prev_item`/`m_next_item`

**Required change:** before erasing, clear every reference: un-cue the panel and re-bind the grid. Better, drop `m_prev_item`/`m_next_item` completely (they are stale after every rotate, sort or insert, and nothing needs them once P0-2 is fixed), and refer to items by `schedule_ref` with lookups.

### P1-3 Observer pattern is broken
- `Subject::detach()` is empty (OATS/subjectobserver.cpp:24-27).
- Each `ScheduleGridItem` attaches only to the item it was **constructed** with, which is one of the first 10 (schedulegriditem.cpp:19). `set_subject()` never attaches or detaches (75-78).
- Result: `notify()` on items 11 and later never refreshes the grid. `notify()` on the original first 10 items repaints whichever grid row was first bound to them, so a later row shows the wrong item.
- If one of those first 10 items is deleted, nothing breaks, because the subject owns the observer list. But this is a trap waiting to happen.

**Required change:** in `set_subject()`, detach from the old item and attach to the new one. Implement `detach()` (erase/remove). Also detach in `~ScheduleGridItem`. Or replace the pattern with a Qt model/view (`QAbstractListModel` + delegate).

### P1-4 Uninitialised members
- `ScheduleItem` constructor (OATS/scheduleitem.cpp:31-42): `m_item_status`, `m_schedule_type`, `m_hour`, `m_booked_spots`, `m_player_mode` are uninitialised. `operator=` (47-83) does not copy `m_break_time`, `m_db_update_status` or `m_player_mode`.
- `OutputPanel::m_schedule_item` (outputpanel.h:170, with a TODO already).
- `CommBreak::duration` (mainwindow.h, `int duration;`).
- `MainWindow`: `m_control_page` (read in `grid_clicked`, MW:3601), `m_outputC`, `m_now_play_widget`, `m_schedule_top_index`. The constructor init list (MW:89-92) is also out of declaration order.

**Required change:** use default member initialisers (`{}`) everywhere.

### P1-5 Mutex misuse
`m_updatedb_mutex->try_lock()` ignores the result and then always `unlock()`s (MW:3192/3211, 3315/3377). Unlocking a mutex you do not own is undefined behaviour. Both functions run on the GUI thread anyway, so either remove the mutex, or use `QMutexLocker` once the DB work moves to a worker (P0-5).

### P1-6 The schedule vector is rotated for scrolling
`scroll_down/up` (MW:1544-1564), `go_to_current_hour` (1749), `go_current` (1705) and `move_top_current_hour` (1817) call `std::rotate` on **the playlist itself**. That makes indices meaningless:
- `ScheduleItem::index()` is never maintained (it stays −1 except at MW:3910), but is used as `schedule_index` (MW:862, 2976, 2870).
- `grid_index` is the vector index.
- Played items wrap round to the *end* of the list, where `find_next_schedule_item()` can see them again.

**Required change:** keep the playlist in broadcast order and never rotate it. Use a separate `m_view_offset` for the 10-row grid.

### P1-7 Tick and timer notes (checked, mostly fine)
- `AudioTool::get_tick_count()` uses `std::chrono::steady_clock` in ms (audio/audiotool.cpp:330-335). It does not wrap and is immune to wall-clock changes. Good. Keep using it for all durations, and use wall-clock only for the "planned vs actual" log fields.
- `AudioThread::m_end_of_music` is `std::atomic<bool>` (audiothread.h:104). Good.
- `QTimer` defaults to `Qt::CoarseTimer` (±5 %). For `m_main_player_timer` (25 ms), set `Qt::PreciseTimer`. Also measure loop lag (§4) so you can *see* stalls.

### P1-8 "Keep Current" does heavy work every 25 ms
`status_timer()` calls `go_current()` every tick when Keep Current is on (MW:2507-2511). That means a rotate, `display_schedule()`, `cue_item()` → `cue_schedule_item()` → `calculate_trigger_times()` + `display_schedule()`, and many `setStyleSheet()` calls (trackgridpanel.cpp:213-276, statusgridpanel.cpp) about **40 times a second**. Style-sheet re-polishing is expensive, and the constant re-cueing resets panel state.

**Required change:** act only when the playing item changes, or at most once per second.

### P1-9 Unbounded growth over days
Once P0-1 is in place, `m_schedule_items`, `m_comm_breaks` and the audio cache maps will grow every day. Prune played and persisted items older than a retention window. The heartbeat (§4) should log their sizes so you can watch for growth.

### P1-10 Small leaks
- `StatusGridPanel::contextMenuEvent` creates 3 parentless `QAction`s on every right-click (statusgridpanel.cpp:133-146).
- `TimeGridPanel::contextMenuEvent` (timegridpanel.cpp:57) does the same. Fix by passing `&menu` as the parent.
- `GridButton` allocates `new Jingle()` and never deletes it. `set_jingle()` overwrites without freeing (jinglegrid.cpp:183, 241-245).
- `main.cpp:113`: `station_auth` is never freed. That is harmless, but use a `unique_ptr`.

### P1-11 Ownership pattern: `unique_ptr` plus Qt parent
Many widgets are held in `std::unique_ptr` **and** added to layouts, which makes Qt reparent them. Examples: MW:235-239, 1220, 1286-1288, 1524, 1538, and `OutputPanel`'s buttons and labels.
- This is safe only while every `unique_ptr` is destroyed before its Qt parent.
- It **double-deletes** if a parent widget goes first: for example, a `unique_ptr` member declared *before* a `unique_ptr` to its own parent, or a container widget deleted early.
- `OutputPanel::~OutputPanel` deletes sub-layouts that `m_main_panel` (itself a `unique_ptr`, and also the widget's installed layout) owns (outputpanel.cpp:146-152).

This mainly shows up as crashes on exit. But a crash on exit can lose the last unsaved as-run records.

**Required change:** pick one rule. For Qt widgets, use raw pointers with a parent, or `QPointer` for observers. Keep `unique_ptr` for non-QObject data.

### P1-12 Logger is not fit for 24/7 use
Details and the replacement are in §4.
- File logging is compiled out (`// #define LOG_TO_FILE`, main.cpp:19).
- Not thread-safe: BASS's sync thread calls `qDebug` (audiothread.cpp:55), which writes the same `QFile` concurrently.
- Debug messages are labelled "ERROR" (Logger.cpp:12-18).
- Messages are split on `;`, so text after a second `;` is lost (Logger.cpp:114-121).
- Timestamps have only second resolution.
- The header uses `HH:MM`, which is month instead of minutes (Logger.cpp:28, 46).
- No rotation or retention.

### P1-13 Environment robustness
- Relative paths depend on the working directory: `stylesheet.qss` (main.cpp:87-89; the result of `open` is ignored) and `audiocache.db`. The cache path is hard-coded to `d:/music/cache/` (mainwindow.h).
  - Fix: resolve against `QCoreApplication::applicationDirPath()` or a config value.
- `main.cpp` exits with code 0 on auth or DB failure at start-up (main.cpp:96-108), so a supervisor cannot tell this from a clean exit.
  - Fix: return non-zero, and retry for a while before giving up.
- The credentials and station code come from HKLM. If they are missing, the app exits silently. Log a clear error.
- `connect(m_dtw.get(), …)` at MW:151 connects a **null** sender (`m_dtw` is never created), so `time_updated` never fires. Remove it, or wire it to `ClockPanel`.
- The current-hour highlight is computed once, in the `ScheduleGridItem` constructor (schedulegriditem.cpp:31-35), so after the first hour change it highlights the wrong hour.

### P1-14 Build settings hide bugs
- `CMakeLists.txt` sets `/W0` and `/wd4716`. 4716 is "function must return a value": with it disabled, a missing `return` is silent undefined behaviour.
- It links the audio library from `lib_debug` in a Release build.
- `CMAKE_EXE_LINKER_FLAGS "-static"` has no meaning for MSVC.

**Required change**
- Use `/W4`, and remove `/wd4716`.
- Build **RelWithDebInfo** (`/Zi` + PDB) for the station, so crash dumps can be symbolised.
- Run `/analyze` (or clang-tidy) once, and work through the findings.

---

### P2: Structural hardening (recommended)
1. **Extract a `PlayoutEngine`** (a `QObject` with no widgets) that owns the schedule, the cue/trigger logic and the output state machines. `MainWindow` only renders it and sends operator commands. This is what makes the tests in §3 possible.
2. **Clock injection.** Add an `IClock` with `now()` (`QDateTime`) and `steadyMs()`. Replace every `QTime::currentTime()`, `QDate::currentDate()`, `QDateTime::currentDateTime()` and `get_tick_count()` in the engine with it.
3. **Output state machine.** Model WAITING → CUED → PLAYING ↔ PAUSED → PLAYED/ERROR explicitly, per output, with one `transition(event)` function that logs every change. The current status checks are duplicated three times (A, B and C copies in `slow_flash`, `fast_flash`, `count_down` and `status_timer`). Collapse them into a loop over the outputs.
4. **Supervisor.**
   - Run OATS under a watchdog: a small service or Task Scheduler "restart on failure", or a separate watchdog exe.
   - OATS writes a heartbeat file or named pipe every 5 s. The watchdog restarts it if the heartbeat stops for 30 s.
   - On restart, OATS resumes at the **current wall-clock position** of today's schedule, which needs P0-1/P0-3.
5. **Single instance guard** (named mutex), so two OATS processes never fight over the sound card.
6. **Station PC hygiene** (document in the install guide):
   - Disable sleep, hibernate and USB selective suspend.
   - Pin Windows Update active hours, or defer updates.
   - Use a fixed audio device ID, and re-initialise BASS on device loss (`BASS_ERROR_DEVICE`).
7. **Source control.** The OATS folder is not a git repository. Put it, and the sibling modules, under git before making these changes, so each fix can be reviewed and reverted.

---

## 3. Testing strategy

### 3.1 Make time controllable (prerequisite)
- Introduce `IClock` (P2-2) with `SystemClock` and `FakeClock`. `FakeClock::advance(ms)` moves both wall time and steady time, and fires the engine's tick.
- Drive the engine's 25 ms tick from the test, not from a `QTimer`, so a simulated day runs in seconds.
- Put the DB behind an interface (`IScheduleSource`, `IAsRunSink`) with an in-memory fake, plus a "flaky" fake that throws on command.
- Put audio behind `IAudioOutput` (open, play, stop, fade, plus `finished`/`error` signals) with a fake that "plays" for N ms of fake-clock time, and that can be set to fail to open, or to end early or late.

### 3.2 Unit / accelerated-time tests (QtTest)
| ID | Scenario | Pass criteria |
|---|---|---|
| T-DAY-1 | Start 23:50 day D. Schedule D 23:00 and D+1 00:00-02:00. Run to 02:00. | Every item plays in order. No gap over 100 ms at 00:00. Header D+1 00 appears. As-run dates are correct. |
| T-DAY-2 | Start at 00:30 (cold start after midnight). | Resumes at D 00:30, not D 23:00 (constructor bug, MW:127-129). |
| T-DAY-3 | Run 7 simulated days with a horizon of 6 h. | Continuous playout. Schedule size and memory flat (bounded). |
| T-DAY-4 | Item that straddles midnight (starts 23:58, 5 min long). | Next item cued and played at about 00:03. |
| T-HR-1 | Every hour boundary over 24 h, with commercial breaks at :00, :30 and :59. | Breaks play in full. Hour header highlighting moves. |
| T-HR-2 | Hour with no items; hour with only a commercial; empty commercial break. | Playout continues. Empty break logged and skipped. |
| T-LATE-1 | Run 10 min late (long track). | Late items are still cued (cue_item guard). Drift is logged. |
| T-AUD-1 | MIX with fade-delay 3 s, A→B and B→A. | Both outputs audible through the overlap. Neither is cut (P0-4). |
| T-AUD-2 | File missing, corrupt, or 0 ms long. | Item marked ERROR within 1 s. Next item plays. ERROR logged. |
| T-AUD-3 | File shorter or longer than the DB duration. | Next item starts at the real end (±100 ms). |
| T-AUD-4 | Break stopped mid-way. Next song ends. | No leftover spots play (P0-7). |
| T-DB-1 | DB throws on every write for 10 min, then recovers. | No crash. All as-run and commercial records written after recovery, once each. |
| T-DB-2 | DB down when the horizon refill is due. | Fallback playlist plays. Refill succeeds after recovery. |
| T-UI-1 | Go Current, Keep Current, Fade, Pause, Delete, Reload on idle, cued, playing and last items. | No crash (the P0-6 list). |
| T-DST-1 | (If any station is in a DST zone.) Fake clock through the spring-forward and fall-back nights. | No duplicate or skipped hour in playout. Decide whether the 02:00 hour plays twice or is skipped, and test that rule. |
| T-CLK-1 | Wall clock jumps ±5 min (NTP correction). | Durations unaffected (steady clock). Schedule position re-syncs. Jump logged. |

### 3.3 Sanitizers and analysis
- MSVC `/fsanitize=address` build, running the accelerated suite (catches the out-of-bounds and use-after-free cases in P0-6 and P1-2).
- Debug CRT leak report (`_CrtSetDbgFlag(_CRTDBG_LEAK_CHECK_DF)`) at exit.
- Application Verifier (Heaps, Handles, Locks) on a 24 h soak.
- clang-tidy: `bugprone-*`, `cppcoreguidelines-pro-bounds-*`, `clang-analyzer-*`.

### 3.4 Soak tests on real hardware
1. **Compressed-schedule soak (72 h).**
   - A test database with a generator script that fills 7 days of schedule using **short tracks (20-40 s)** and frequent breaks. One real day then contains hundreds of transitions and the same 24 hour changes.
   - Run the real build on a station-like PC.
2. **Midnight drill.** Set the Windows clock to 23:55 on the test PC (NTP off) and watch 3 rollovers in a row (re-set the clock each time).
3. **Fault injection while soaking:**
   - Restart Postgres.
   - Pull the network cable for 5 min.
   - Delete a scheduled file.
   - Disconnect a USB sound device.
   - Kill the OATS process, and check that the watchdog restarts it and playout resumes at the right point.
4. **Metrics** (from the heartbeat log, §4): working set, private bytes, handle count, GDI and USER objects, thread count, max timer lag. **Pass:** all flat (±5 %) after the first 2 h, max lag under 200 ms, no ERROR without a matching recovery.
5. **As-run reconciliation.** Compare the as-run log against the database after each soak. Every scheduled item and spot should be accounted for exactly once.

---

## 4. Logging design for playout

### 4.1 Mechanism
- Replace `Logger` with **`QLoggingCategory`** categories, plus one **`qInstallMessageHandler`** that pushes formatted lines into a **thread-safe queue**. A dedicated writer thread drains it.
- **Always on in production.** Remove the `#ifdef LOG_TO_FILE`. Control verbosity with `QLoggingCategory::setFilterRules` from an ini file, so DEBUG can be switched on remotely without a rebuild.
- Flush after every WARN and above, and at least every 1 s otherwise. On `QtFatalMsg`, `std::terminate` and unhandled SEH exceptions: flush synchronously and write a **minidump** (`MiniDumpWriteDump`) next to the log.
- Never call `qDebug` from the BASS callback thread. Set an atomic flag, or post a queued event, and log from the receiving thread.

Categories:
```
oats.playout   – cue/start/stop/skip/fade/pause, transitions, triggers
oats.schedule  – loads, horizon refill, day/hour rollover, edits by operator
oats.comm      – commercial breaks and spots (proof-of-play)
oats.audio     – BASS init/device/open/end-sync/errors, silence detector
oats.db        – connect/reconnect/query failures/retry queue
oats.timer     – loop lag, clock jumps
oats.health    – heartbeat, resources
oats.ui        – operator actions (who pressed what)
```

### 4.2 Line format
One line per event. Use key=value pairs (easy to grep and to parse later), always in the same order for the fixed part:

```
<ISO-8601 local time with ms and offset> <LEVEL> <category> [<thread>] <EVENT> key=value key="quoted value" …
```
Example:
```
2026-12-01T23:59:57.512+03:00 INFO  oats.playout  [main] ITEM_START out=B sched_id=48211 ref=1532 audio_id=8873 type=SONG date=2026-12-01 hour=23 planned=23:59:56.000 actual=23:59:57.512 drift_ms=1512 dur_ms=214300 trans=MIX title="Night Night" file="D:/music/008873.ogg"
2026-12-02T00:00:00.004+03:00 INFO  oats.schedule [main] HOUR_ROLLOVER from=2026-12-01T23 to=2026-12-02T00 items_loaded_ahead=142 horizon_h=11.6
2026-12-02T00:00:00.004+03:00 INFO  oats.schedule [main] DAY_ROLLOVER from=2026-12-01 to=2026-12-02
2026-12-02T00:03:31.900+03:00 WARN  oats.audio    [main] OPEN_FAILED out=A sched_id=48219 audio_id=9001 bass_err=2 file="D:/music/009001.ogg" action=SKIP
2026-12-02T00:05:00.000+03:00 INFO  oats.health   [main] HEARTBEAT uptime_s=388211 ws_mb=212 priv_mb=188 handles=611 gdi=402 threads=19 sched_items=318 comm_breaks=96 lag_max_ms=31 db=OK out_A=PLAYING out_B=CUED
```
Rules:
- Use **local time with offset** (`Qt::ISODateWithMs` on a `QDateTime` carrying an offset). Rollover and DST problems are then obvious in the log.
- Always include **`sched_id` and `ref`** on item events, and **`booking_id`/`spot_id`** on commercial events, so the log joins to the DB.
- Always include **planned versus actual** time and `drift_ms` on starts.
- Quote anything that can contain spaces. Escape `"` and newlines.
- Optional: a JSON-lines sink (same fields) for machine ingestion, alongside the text file.

### 4.3 Levels
- **ERROR**: audio stopped or skipped unexpectedly, DB write lost, exception caught, silence over 5 s.
- **WARN**: retry, late more than 2 s, item skipped, empty break, loop lag over 200 ms, clock jump, horizon below threshold.
- **INFO**: every state transition and operator action, rollovers, loads, heartbeat.
- **DEBUG**: trigger calculations, cue strings, per-spot playlist detail. Off by default.
- **Never** log per-tick (25/50 ms) events.

### 4.4 What to log, and where in the code

| Event | Level | Place (current code) |
|---|---|---|
| APP_START (version, build, Qt/BASS version, station, DB host, timezone, log config) / APP_STOP (reason) | INFO | `main.cpp` start / after `a.exec()`; `MainWindow::close_window` |
| AUTH_FAILED / DB_CONNECT_FAILED | ERROR | `main.cpp:96-108` |
| SCHEDULE_LOAD start/end (window, rows, items, breaks, empty_breaks, ms) | INFO | `fetch_data_from_db`, `fetch_commercials_bydate` |
| BREAK_EMPTY (sched_id, hour, time) | WARN | MW:872 `else` branch and `remove_empty_commercial_breaks` |
| HOUR_ROLLOVER / DAY_ROLLOVER (plus horizon) | INFO | `status_timer` hour check (MW:2321) → new rollover handler |
| HORIZON_LOW / HORIZON_REFILL | WARN/INFO | new horizon check (P0-1) |
| ITEM_CUED (out, sched_id, planned) | INFO | `cue_schedule_item`, `cue_commercial_item` |
| ITEM_START (fields above) | INFO | `play_audio` (MW:2921), `play_outputC` |
| ITEM_END (out, sched_id, reason=natural/countdown/manual/fade/forced, played_ms, dur_ms) | INFO | `stop_audio` (MW:3024), BASS end-sync handler |
| ITEM_SKIP / OPEN_FAILED (reason) | WARN | cue-time file check (P0-8), `load_item` MW:3776 |
| NO_NEXT_ITEM (current sched_id, time) | ERROR | `find_next_schedule_item` returning current item; `play_audio` MW:3001 |
| TRANSITION (from_out, to_out, type, trigger_ms, overlap_ms) | DEBUG/INFO | `calculate_trigger_times`, `status_timer` trigger branches |
| SPOT_START / SPOT_END (booking_id, spot_id, audio_id, break sched_id, idx/total) | INFO | `play_item_index` (MW:4258), `audio_played` (MW:4238) |
| PROOF_OF_PLAY_WRITE ok/fail (booking_ids, retry_count) | INFO/ERROR | `db_update_comm_break_play_status` |
| ASRUN_WRITE ok/fail (sched_id) | INFO/ERROR | `update_item_status`, `update_item`, `create_schedule_item` |
| DB_ERROR / DB_RECONNECT (op, sql_kind, pg_error) | ERROR/INFO | every `catch` added in P0-5 |
| OPERATOR action (action, sched_id/ref, grid_pos, panel) | INFO | `play_button`, `stop_button`, `fade_button`, `pause_button`, `make_item_current`, `item_move_up/down`, `delete_schedule_item`, `load_item`, `reload_schedule`, `on_go_current`, `keep_current`, `play_jingle` |
| AUDIO_DEVICE init/lost/restored | ERROR/INFO | `AudioThread` constructor `BASS_Init`, and on `BASS_ERROR_DEVICE` |
| SILENCE_DETECTED / SILENCE_RECOVERED | ERROR/INFO | new level monitor (P0-8) |
| TIMER_LAG (expected_ms, actual_ms) | WARN | `status_timer` start: compare `steadyMs()` with the previous call; warn over 200 ms |
| CLOCK_JUMP (wall_delta_ms − steady_delta_ms) | WARN | same place: compare wall-clock delta with steady delta; warn if they differ by over 2 s |
| HEARTBEAT (fields above) | INFO | new 60 s timer (`GetProcessMemoryInfo`, `GetProcessHandleCount`, `GetGuiResources`) |
| UNHANDLED_EXCEPTION / TERMINATE (+ minidump path) | FATAL | `std::set_terminate`, `SetUnhandledExceptionFilter` in `main.cpp` |

### 4.5 Files, rotation, retention
- Path: `<app dir>/log/oats_<station>_YYYY-MM-DD.log`. **Roll at local midnight**, and also at 50 MB (`…_2.log`), so a day's file always matches a broadcast day.
- Keep **30 to 90 days**, depending on your proof-of-play obligations. Delete older files at start-up and at each roll.
- Keep a separate **as-run file** (CSV, one row per item and per spot: date, planned, actual, sched_id, booking_id, audio_id, title, played_ms, result). It is the commercial evidence and should not depend on log verbosity.
- Optionally forward WARN and above to the Windows Event Log, so a monitoring tool can alert someone.

---

## 5. What I need from you to complete the analysis

1. **Database schema (DDL)** for `rave_schedule`, `rave_orderbooking`, `rave_spot`, `rave_spotaudio`, `rave_audio`, `rave_artist`, `rave_client`. Include indexes and triggers.
2. **Sample data covering a midnight:** two consecutive days of `rave_schedule` plus their `rave_orderbooking` rows, for example 30 Nov and 1 Dec. A CSV or `pg_dump --data-only` of those rows is enough. I need this to confirm P0-3, especially what `schedule_time` holds and whether tomorrow's schedule exists at 23:00.
3. **How the schedule is produced:** which tool writes `rave_schedule` (the comment mentions "Sedric"; is that the PGAutoScheduler?), and Traffik for breaks, plus how far ahead they generate. Read access to that code would help confirm the data assumptions.
4. **Logs from real runs**, especially from any time OATS stopped, went silent or crashed. Tell me what was observed and when. Windows Event Viewer "Application Error" entries for OATS.exe are useful too.
5. **The rest of the audio module** if you want it covered: `audio.cpp` (`playable_duration`, the markers), `audiocachemanager.h`, `audiocachequeuethread.h`, `cacheupdaterthread.h`. I read the player and tool, but not these in depth.
6. **Deployment details:** Windows version, timezone of each station and whether any observes DST, how OATS is started (autostart, shortcut, service), sound card or driver, and whether the PC is on a domain with forced updates.
7. **Build access**, if you want me to go further: the exact Qt version and kit, and confirmation that the tree builds as is. With that, I can implement the fixes (starting with P0) and the accelerated-time test harness (§3.1-3.2) as reviewable changes, ideally after the code is put under git (P2-7).

---

## Appendix: suggested fix order
1. P0-5 (catch DB exceptions) and P0-6 (bounds and null checks). These are small and stop the crashes.
2. P0-4 (one audio stream per output) and P0-7 (clear the commercial playlist).
3. P2-1/P2-2 (extract the engine, inject the clock) together with P0-2/P0-3 (`QDateTime`, rewritten loader). These belong together.
4. P0-1 (horizon refill) and P1-9 (pruning). Then run the T-DAY tests.
5. §4 logging and the heartbeat. Then start the 72 h soak (§3.4).
6. The remaining P1 items, and the P2 supervisor.
