"""Replays OATS MainWindow::fetch_data_from_db / fetch_commercials_bydate logic
(mainwindow.cpp:788-1056) against CSV exports of the exact SQL OATS issues,
and simulates sequential playout across midnight."""
import csv, sys
from collections import Counter, defaultdict

DAY = 24 * 3600 * 1000

def tms(t):  # "HH:MM:SS" -> ms
    h, m, s = t.split(':'); return (int(h) * 3600 + int(m) * 60 + int(float(s))) * 1000

def fmt(ms):
    ms %= DAY; s = ms // 1000
    return f"{s//3600:02d}:{s%3600//60:02d}:{s%60:02d}"

def load_comm(path):
    comm = defaultdict(list); hours = []; hour_count = 1; rows = 0; dropped = []
    rs = list(csv.DictReader(open(path)))
    for i, r in enumerate(rs):
        dur = int(float(r['duration'])) if r['duration'] else 0
        comm[int(r['schedule_id'])].append(dur); rows += 1
        if hour_count > 24:
            dropped = rs[i + 1:]; break
        if r['book_hour'] not in hours:
            hours.append(r['book_hour']); hour_count += 1
    cancelled = [r for r in rs if r['booking_status'] == 'CANCELLED' or r['void_reason_id']]
    return comm, rows, dropped, cancelled

def replay(sched_csv, comm_csv, start_hr, now_hr):
    comm, crow, cdropped, ccancel = load_comm(comm_csv)
    rows = list(csv.DictReader(open(sched_csv)))
    items = []
    # build_hour_headers(date, hr): hour = 1..23  -> 23 headers
    d0 = rows[0]['schedule_date']
    from datetime import date, timedelta, datetime
    base = datetime.fromisoformat(d0)
    dt = base.replace(hour=start_hr)
    for _ in range(1, 24):
        items.append(dict(kind='HDR', date=dt.date().isoformat(), hour=dt.hour, disp=None, id=None))
        dt += timedelta(hours=1)
    item_duration = 0; hours = []; hour_count = 1; consumed = 0
    dropped_breaks = []; current = None
    for i, r in enumerate(rows):
        consumed = i + 1
        hour = int(r['schedule_hour']); st = tms(r['schedule_time'])
        dur = int(float(r['duration'])) if r['duration'] else 0
        it = dict(kind=r['schedule_item_type'], date=r['schedule_date'], hour=hour, id=int(r['id']),
                  sched=st, dur=dur, disp=None, status=r['play_status'])
        if hour == now_hr and current is None:
            current = it
        if r['schedule_item_type'] == 'COMM-BREAK':
            cd = sum(comm.get(int(r['id']), []))
            if cd > 0:
                it['disp'] = st; item_duration += cd; items.append(it)
            else:
                dropped_breaks.append(it)
        else:
            item_duration += dur
            total = 0 if item_duration == 0 else 0 + item_duration
            it['disp'] = st + total
            items.append(it)
        if hour_count > 24:
            break
        if str(hour) not in hours:
            hours.append(str(hour)); hour_count += 1
    items.sort(key=lambda x: x['hour'])  # python sort is stable == std::stable_sort
    return dict(items=items, rows=len(rows), consumed=consumed, dropped_breaks=dropped_breaks,
                comm_rows=crow, comm_dropped=cdropped, comm_cancel=ccancel, current=current, comm=comm)

def report(name, res, now_hr):
    it = res['items']
    print(f"\n===== {name}  (now hour {now_hr}) =====")
    print(f"SQL rows returned: {res['rows']}, rows consumed before cut-off: {res['consumed']}")
    per = Counter((x['date'], x['hour']) for x in it if x['kind'] != 'HDR')
    src = Counter()
    for r in csv.DictReader(open(SCHED[name])):
        src[(r['schedule_date'], int(r['schedule_hour']))] += 0 if (r['schedule_item_type'] == 'COMM-BREAK') else 1
    short = [(k, per.get(k, 0), v) for k, v in sorted(src.items()) if per.get(k, 0) < v and k[0] == min(d for d, _ in src)]
    print("hours of the start date loaded short (loaded songs / songs in DB):", short[:5])
    from datetime import date, timedelta
    nxt = (date.fromisoformat(min(d for d, _ in src)) + timedelta(days=1)).isoformat()
    print("songs loaded from the next day (" + nxt + "):", sum(v for (d, h), v in per.items() if d == nxt), "of", sum(v for (d, h), v in src.items() if d == nxt), "in DB")
    hdr = [x for x in it if x['kind'] == 'HDR']
    hh = Counter(x['hour'] for x in hdr)
    print(f"headers built: {len(hdr)}; hours with no header: {[h for h in range(24) if h not in hh]}")
    print("header dates:", sorted(Counter(x['date'] for x in hdr).items()))
    print(f"empty breaks dropped silently: {len(res['dropped_breaks'])}")
    print(f"booking rows: {res['comm_rows']}, booking rows cut off by 24-hour limit: {len(res['comm_dropped'])}")
    # displayed time drift
    drift = [(x['disp'] - x['sched']) for x in it if x['kind'] == 'SONG']
    if drift:
        print(f"displayed-time error vs DB schedule_time: first={drift[0]//1000}s, max={max(drift)//3600000}h{max(drift)%3600000//60000}m")
        wrap = sum(1 for x in it if x['kind'] == 'SONG' and x['disp'] >= DAY)
        print(f"items whose displayed time wraps past midnight (QTime::addMSecs): {wrap}")
    cur = res['current']
    print("m_current_playing_item picked:", cur and (cur['date'], cur['kind'], cur['id']))
    # order around the sort seam
    seq = [(x['date'][5:], x['hour'], x['kind'][:4]) for x in it[:6]]
    print("first 6 entries after stable_sort by hour:", seq)

def find_next_oats(items, idx):
    """MainWindow::find_next_schedule_item (MW:2547) using sched time only (QTime)."""
    cur = items[idx]
    for j in range(idx + 1 if idx > 0 else idx, len(items) - 1):
        n = items[j]
        if n['kind'] == 'HDR':
            continue
        if n['sched'] % DAY > cur['sched'] % DAY:
            return j
    return idx

SCHED = {}
if __name__ == '__main__':
    SCHED['start 2026-11-30'] = 'sched_1130.csv'
    SCHED['start 2026-12-01'] = 'sched_1201.csv'
    for name, sc, cc, hr, now in [('start 2026-11-30', 'sched_1130.csv', 'comm_1130.csv', 13, 14),
                                  ('start 2026-12-01', 'sched_1201.csv', 'comm_1201.csv', 13, 14)]:
        res = replay(sc, cc, hr, now)
        report(name, res, now)

    # --- midnight: proper two-day list in broadcast order, OATS next-item rule
    rows = list(csv.DictReader(open('sched_1130.csv')))
    lst = [dict(kind=r['schedule_item_type'], date=r['schedule_date'], hour=int(r['schedule_hour']),
                id=int(r['id']), sched=tms(r['schedule_time']), dur=int(float(r['duration'])) if r['duration'] else 0)
           for r in rows if r['schedule_item_type'] != 'COMM-BREAK']
    last = max(i for i, x in enumerate(lst) if x['date'] == '2026-11-30')
    j = find_next_oats(lst, last)
    print("\n===== midnight, even with a correctly ordered two-day list =====")
    print(f"current: {lst[last]['date']} {fmt(lst[last]['sched'])} id={lst[last]['id']}")
    print("find_next_schedule_item returns:", 'SAME ITEM (nothing cued -> silence)' if j == last else (lst[j]['date'], fmt(lst[j]['sched'])))

    # --- sequential playout of 2026-12-01 with booked breaks: when does the day really end?
    rows = list(csv.DictReader(open('sched_1201.csv')))
    comm, *_ = load_comm('comm_1201.csv')
    t = 0; late = []; d1 = [r for r in rows if r['schedule_date'] == '2026-12-01']
    for r in d1:
        st = tms(r['schedule_time'])
        if r['schedule_item_type'] == 'COMM-BREAK':
            d = sum(comm.get(int(r['id']), []))
            if d == 0: continue
        else:
            d = int(float(r['duration'])) if r['duration'] else 0
        t = max(t, st) if False else t  # OATS plays back-to-back (no waiting for planned time)
        late.append((r['schedule_hour'], (t - st)))
        t += d
    print("\n===== back-to-back playout of 2026-12-01 (songs + booked spots) =====")
    print(f"sum of durations = {fmt(t)} (would end at that wall-clock time if started 00:00:00)")
    byh = {}
    for h, l in late: byh[int(h)] = l
    print("lateness vs planned at last item of hours 6,12,18,23 (s):", {h: byh[h] // 1000 for h in (6, 12, 18, 23)})
    nul = sum(1 for r in d1 if r['schedule_item_type'] != 'COMM-BREAK' and not r['duration'])
    print(f"items with NULL duration on 2026-12-01: {nul}")
