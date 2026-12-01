# Simulates the Phase 2 loader + next-item rule on the sample DB (mirrors mainwindow.cpp logic).
import subprocess, datetime as dt
def q(sql):
    out = subprocess.run(["sudo","-u","postgres","psql","-d","raven","-At","-F","|","-c",sql],capture_output=True,text=True,check=True).stdout
    return [l.split("|") for l in out.splitlines() if l]
def win(dc,hc,f,t): return f"({dc},{hc}) >= (DATE '{f:%Y-%m-%d}',{f.hour}) AND ({dc},{hc}) < (DATE '{t:%Y-%m-%d}',{t.hour})"
items=[]; head=None; ref=[0]
def load(f,t):
    global head
    comm={}
    for sid,dur in q(f"SELECT a.schedule_id, d.duration FROM rave_orderbooking a left join rave_spot b on b.id=a.spot_id left join rave_audio d on d.id=b.audio_id left join rave_schedule e on a.schedule_id=e.id WHERE {win('e.schedule_date','e.schedule_hour',f,t)} AND b.audio_id IS NOT NULL AND COALESCE(a.booking_status,'READY') NOT IN ('CANCELLED','PLAYED') AND a.void_reason_id IS NULL"):
        comm[int(sid)]=comm.get(int(sid),0)+int(float(dur or 0))
    rows=q(f"SELECT a.id,a.schedule_date,a.schedule_hour,a.schedule_time,a.schedule_item_type FROM rave_schedule a WHERE {win('a.schedule_date','a.schedule_hour',f,t)} ORDER BY a.schedule_date,a.schedule_hour,a.schedule_time,a.id")
    new=[]; key=None
    for i,d,h,tm,ty in rows:
        if ty=="COMM-BREAK" and comm.get(int(i),0)<=0: continue
        k=(d,int(h))
        if k!=key: ref[0]+=1; new.append(dict(ref=ref[0],id=None,hdr=True,start=f"{d} {int(h):02d}:00:00",played=False)); key=k
        ref[0]+=1; new.append(dict(ref=ref[0],id=int(i),hdr=False,start=f"{d} {tm}",played=False))
    hi=next((x for x,it in enumerate(items) if it["ref"]==head),None)
    pos=len(items) if hi is None else hi
    items[pos:pos]=new
    if hi is None and new: head=new[0]["ref"]
    return len(new)
def idx(r): return next((x for x,it in enumerate(items) if it["ref"]==r),-1)
def find_next(cur):
    n=len(items); h=idx(head); c=idx(cur["ref"])
    for k in range(1,n):
        i=(c+k)%n
        if i==h: return None
        it=items[i]
        if not it["hdr"] and not it["played"]: return it
    return None
start=dt.datetime(2026,11,30,13); until=start+dt.timedelta(hours=12)
print("initial load", load(start,until))
# rotate like the grid does (operator scrolled 37 rows)
items[:]=items[37:]+items[:37]
cur=next(it for it in items if it["id"]==8860)   # last item of 30 Nov, 23:59:56
cur["played"]=True
nxt=find_next(cur)
print("next after 8860:", nxt and (nxt["id"],nxt["start"]))
# play through to the end of loaded window, refilling like ensure_horizon
played=0; c=cur; last=None
while played<2000:
    nx=find_next(c)
    if nx is None:
        if until>=dt.datetime(2026,12,2): break
        f,until=until,until+dt.timedelta(hours=6); print("refill",f,"->",until,load(f,until)); continue
    assert last is None or nx["start"]>=last, (last,nx)
    nx["played"]=True; last=nx["start"]; c=nx; played+=1
print("played in order:",played,"last:",c["id"],c["start"])
