import time
from Xlib import X, XK, display
from Xlib.ext import xtest
d=display.Display(); root=d.screen().root
def wins():
    out=[]
    for w in root.query_tree().children:
        try:
            cls=w.get_wm_class() or ("","")
            if "ID-5100" in (w.get_wm_name() or "") and w.get_attributes().map_state==X.IsViewable:
                g=w.get_geometry()
                if g.width>100: out.append((w,g.width,g.height))
        except Exception: pass
    return out
def send(k):
    c=d.keysym_to_keycode(XK.string_to_keysym(k))
    xtest.fake_input(d,X.KeyPress,c); xtest.fake_input(d,X.KeyRelease,c); d.sync(); time.sleep(0.1)
import time as _t
end=_t.time()+25
while _t.time()<end:
    ws=wins()
    if ws:
        w,wd,h=ws[-1]
        try:
            w.set_input_focus(X.RevertToParent, X.CurrentTime); d.sync(); _t.sleep(0.15)
            if (wd,h)==(411,441): send("Return"); print("Return", wd, h, flush=True)
            else: send("Tab"); send("Return"); print("Tab+Return", wd, h, flush=True)
        except Exception: pass
    _t.sleep(1.5)
