"""Isolated trials: fresh wineserver each time, timestamped app writes."""
import os, pty, select, subprocess, time, tty
PREFIX="/home/kyle/.cache/id5100-wine"
APP="/home/kyle/Projects/Radio/id5100-cfw/extracted/5100_fu_release_e8.exe"

def trial(name, policy, seconds=25):
    subprocess.run(["wineserver","-k"],env=dict(os.environ,WINEPREFIX=PREFIX),
                   stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    time.sleep(2)
    m,s=pty.openpty(); tty.setraw(s); tty.setraw(m); path=os.ttyname(s)
    link=os.path.join(PREFIX,"dosdevices","com1")
    if os.path.islink(link): os.unlink(link)
    os.symlink(path,link)
    env=dict(os.environ, WINEPREFIX=PREFIX)
    p=subprocess.Popen(["wine",APP],env=env,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    t0=time.time(); got=bytearray(); events=[]
    while time.time()-t0 < seconds:
        r,_,_=select.select([m],[],[],0.1)
        if m in r:
            try: d=os.read(m,8192)
            except OSError: break
            if not d: break
            got += d
            events.append((round(time.time()-t0,2), d.hex(" ")))
            reply = policy(bytes(got))
            if reply:
                time.sleep(0.12); os.write(m, reply)
    p.terminate()
    try: p.wait(timeout=4)
    except subprocess.TimeoutExpired: p.kill()
    os.close(m); os.close(s)
    print(f"=== {name}: {len(got)} bytes, {len(events)} writes", flush=True)
    for ts, h in events[:12]:
        print(f"   {ts:6.2f}  {h}", flush=True)
    if len(events) > 12: print(f"   ... last at {events[-1][0]:.2f}: {events[-1][1]}", flush=True)

trial("none",  lambda g: b"")
trial("aa",    lambda g: b"\xaa")
