"""Seed the pty with ACKs before the app opens it, then log everything."""
import os, pty, select, subprocess, time, tty
PREFIX="/home/kyle/.cache/id5100-wine"
APP="/home/kyle/Projects/Radio/id5100-cfw/extracted/5100_fu_release_e8.exe"
subprocess.run(["wineserver","-k"],env=dict(os.environ,WINEPREFIX=PREFIX),
               stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
time.sleep(2)
m,s=pty.openpty(); tty.setraw(s); tty.setraw(m); path=os.ttyname(s)
link=os.path.join(PREFIX,"dosdevices","com1")
if os.path.islink(link): os.unlink(link)
os.symlink(path,link)
# preload: 64 ACKs waiting in the buffer
os.write(m, b"\xaa"*64)
p=subprocess.Popen(["wine",APP],env=dict(os.environ,WINEPREFIX=PREFIX),
                   stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
t0=time.time(); total=0; log=open("echo_first.log","w")
while time.time()-t0 < 75:
    r,_,_=select.select([m],[],[],0.05)
    if m in r:
        try: d=os.read(m,65536)
        except OSError: break
        if not d: break
        total += len(d)
        log.write(f"{time.time()-t0:7.2f} {d.hex(' ')}\n"); log.flush()
        os.write(m, b"\xaa")
p.terminate()
print("bytes from updater:", total)
log.close()
