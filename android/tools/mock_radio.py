"""The radio behind mock_bridge.py: the Radio API of radio_api.h, simplified. Nothing here reaches a real radio."""
import json
import zlib
from pathlib import Path

SETTINGS = Path(__file__).parent.parent / "app/src/main/assets/radio_settings.json"
DIAL = [144390000, 144350000, 440800000, 161975000, 162025000]
NAMES = ["N AMERICA", "PUGET VHF", "PUGET UHF", "SHIPS A", "SHIPS B"]
FIELDS = ("hz", "mode", "duplex", "offset_hz", "tone", "value", "memory", "skip", "name")


def memory(hz, name, place="", mode="fm", duplex="off", offset=0, tone="off", value="", skip="off"):
    return dict(zip(FIELDS, (hz, mode, duplex, offset, tone, value, place, skip, name)))


class Radio:
    def __init__(self, remote):
        self.remote, self.main, self.id, self.last = remote, "a", 0, (0, "none")
        self.wait, self.edit, self.asked = None, None, set()
        extra = {"power": "high", "duplex": "off", "offset_hz": 600000, "tone": "off", "skip": "off", "step": "25",
                 "monitor": 0, "oper": "fm", "volume": 12, "squelch": 4, "busy": 0, "signal_raw": 300}
        self.sides = {"a": {"hz": 146520000, "mode": "vfo", "n": None, **extra},
                      "b": {"hz": DIAL[0], "mode": "aprs", "n": None, **extra, "signal_raw": 700, "busy": 1}}
        self.memories = {0: memory(146520000, "CALLING", "A00"),
                         1: memory(146960000, "HILL", "A01", "fm", "minus", 600000, "tone", "103.5"),
                         2: memory(442625000, "LAKE", "B00", "fm", "plus", 5000000, "tsql", "141.3"),
                         7: memory(145670000, "DSTAR", "", "dv"), 8: memory(446000000, "SIMPLEX", "", "fm-n")}
        groups = json.loads(SETTINGS.read_text())
        ids = [s[0] for _, group in groups for s in group]
        self.settings = [0] * max(286, max(ids) + 1)

    def etag(self, n):
        return "%04x" % (zlib.crc32(repr(self.memories.get(n)).encode()) & 0xffff)

    def ask(self, text):
        words = text.split(" ")
        if text == "status":
            return self.status()
        if not self.remote:
            return {"v": 1, "ok": 0, "error": "remote_off"}
        try:
            return {"v": 1, "ok": 1, **getattr(self, "do_" + words[0], self.act)(*self.args(words, text))}
        except KeyError:
            return {"v": 1, "ok": 0, "error": "refused"}
        except (ValueError, IndexError, TypeError) as why:
            return {"v": 1, "ok": 0, "error": str(why) if str(why) in ("changed", "busy") else "bad_request"}

    def args(self, words, text):
        if words[0] == "write":
            return text.split(" ", 11)[1:]
        return words[1:] if hasattr(self, "do_" + words[0]) else (words,)

    def status(self):
        if self.wait:
            self.last, self.wait = (self.id, self.apply(self.wait)), None
        out = {"v": 1, "ok": 1, "remote": int(self.remote), "last": dict(zip(("id", "result"), self.last))}
        if self.remote:
            out.update(age_ms=90, main=self.main, tx=0, scan=0, aprs={"on": 1, "side": "b", "beacon": 0})
            for key, side in self.sides.items():
                m = self.memories.get(side["n"]) if side["mode"] == "memory" else None
                out[key] = {**{k: v for k, v in side.items() if k != "n"}, "channel": side["n"] if m else None,
                            "name": m["name"] if m else NAMES[DIAL.index(side["hz"])] if side["mode"] == "aprs" else "",
                            "memory": m["memory"] if m else "", "tone_hz": side.get("tone_hz", 100.0),
                            "dtcs": side.get("dtcs", "023")}
        if self.edit is not None:
            out["edit"] = {"channel": self.edit, "state": "applied"}
        return out

    def act(self, words):
        if self.wait:
            raise ValueError("busy")
        if words[:2] == ["main", self.main]:
            return {"id": 0}
        self.id, self.wait = self.id + 1, words
        return {"id": self.id}

    def apply(self, words):
        verb, *rest = words
        try:
            if verb == "main":
                self.main = rest[0]
            elif verb == "set":
                self.settings[int(rest[0])] = int(rest[1])
            elif verb not in ("press", "back"):
                self.change(verb, self.sides[rest[0]], *rest[1:])
            return "applied"
        except (KeyError, ValueError, IndexError):
            return "refused"

    def change(self, verb, side, value, extra=None):
        if verb == "dial" and side["mode"] == "aprs":
            side["hz"] = DIAL[(DIAL.index(side["hz"]) + int(value)) % len(DIAL)]
        elif verb == "dial" and side["mode"] == "memory":
            order = sorted(self.memories)
            self.change("memory", side, str(order[(order.index(side["n"]) + int(value)) % len(order)]))
        elif verb == "dial":
            side["hz"] += 25000 * int(value)
        elif verb == "tune":
            side.update(hz=int(value), mode="vfo")
        elif verb == "memory" or (verb, value) == ("mode", "memory"):
            place = [n for n, m in self.memories.items() if m["memory"] == value]
            n = place[0] if place else 0 if verb == "mode" else int(value)
            side.update(n=n, hz=self.memories[n]["hz"], mode="memory")
        elif verb == "tonevalue":
            side.update({"tone": value, "dtcs" if value == "dtcs" else "tone_hz": extra})
        else:
            number = {"on": 1, "off": 0}.get(value) if verb == "monitor" else None
            side[verb] = int(value) if verb in ("volume", "squelch") else value if number is None else number

    def do_keys(self):
        return {"page": "F-1", "keys": [{"label": "SCAN", "slot": 2, "press": 1}, {"label": "SKIP", "slot": 3, "press": 1},
                                        {"label": "MW", "slot": 4, "press": 0, "why": "writes_memory"}]}

    def do_memories(self, start):
        numbers = [n for n in sorted(self.memories) if n >= (0 if start == "reload" else int(start))]
        rows = [{"channel": n, **{k: self.memories[n][k] for k in ("memory", "hz", "name")}} for n in numbers[:3]]
        return {"memories": rows, "next": numbers[3] if len(numbers) > 3 else None}

    def do_settings(self, start):
        at = 0 if start == "reload" else int(start)
        return {"from": at, "settings": self.settings[at:at + 200],
                "next": at + 200 if at + 200 < len(self.settings) else None}

    def do_channel(self, number):
        n = int(number)
        if n not in self.asked:
            self.asked.add(n)
            return {"channel": n, "pending": 1}
        self.asked.clear()
        head = {"channel": n, "etag": self.etag(n), "empty": int(n not in self.memories), "memory": ""}
        m = dict(self.memories.get(n, {}))
        value = m.pop("value", "")
        return {**head, **m, **({"dtcs" if m["tone"] == "dtcs" else "tone_hz": value} if value else {})}

    def do_write(self, number, etag, hz, mode, duplex, offset, tone, value, place, skip, name):
        n, place = int(number), place.strip("-")
        if etag != self.etag(n):
            raise ValueError("changed")
        if place and any(m["memory"] == place for k, m in self.memories.items() if k != n):
            raise KeyError(place)
        self.memories[n] = memory(int(hz), name, place, mode, duplex, int(offset), tone, value.strip("-"), skip)
        self.edit = n
        return {"id": 0, "edit": n}

    def do_clear(self, number, etag):
        if etag != self.etag(int(number)):
            raise ValueError("changed")
        del self.memories[int(number)]
        self.edit = int(number)
        return {"id": 0, "edit": int(number)}
