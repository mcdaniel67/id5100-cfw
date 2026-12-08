import tempfile
import unittest
from unittest.mock import patch
from tools import dbg


class DebugTransportTests(unittest.TestCase):
    def port(self, data=b""):
        p = dbg.Port.__new__(dbg.Port)
        p.fd, p.buf = 123, data
        return p

    def test_new_prefix_recovers_from_truncated_reply(self):
        p = self.port(dbg.PREFIX + b"r0001B700DEAD" + dbg.PREFIX + b"pNI7O3\xfd")
        self.assertEqual(p._take(), "pNI7O3")

    def test_two_complete_replies_are_not_collapsed(self):
        p = self.port(dbg.PREFIX + b"pNI7O3\xfd" + dbg.PREFIX + b"w0001C3F801\xfd")
        self.assertEqual(p._take(), "pNI7O3")
        self.assertEqual(p._take(), "w0001C3F801")

    def test_partial_nonblocking_write_is_completed(self):
        output = bytearray()

        def write(_fd, data):
            n = min(2, len(data))
            output.extend(data[:n])
            return n

        with patch.object(dbg.os, "write", side_effect=write), \
             patch.object(dbg.os, "read", return_value=dbg.PREFIX+b"pNI7O3\xfd"), \
             patch.object(dbg.select, "select", return_value=([123], [], [])):
            self.assertEqual(self.port().request("P"), "pNI7O3")
        self.assertEqual(bytes(output), dbg.PREFIX+b"P\xfd")

    def test_mutations_with_lost_ack_are_not_repeated(self):
        for payload in ("W0001C3F841", "C0001D040"):
            tick = [0.0]

            def now():
                tick[0] += 0.1
                return tick[0]

            with self.subTest(payload=payload), \
                 patch.object(dbg.time, "monotonic", side_effect=now), \
                 patch.object(dbg.os, "write", return_value=len(dbg.PREFIX+payload.encode()+b"\xfd")) as write, \
                 patch.object(dbg.select, "select", return_value=([], [], [])):
                self.assertIsNone(self.port().request(payload, timeout=0.5, tries=3))
                self.assertEqual(write.call_count, 1)

    def test_port_lock_excludes_another_client_and_releases(self):
        attrs = lambda _fd: [0, 0, 0, 0, 0, 0, [0]*32]
        with tempfile.NamedTemporaryFile() as f, \
             patch.object(dbg.termios, "tcgetattr", side_effect=attrs), \
             patch.object(dbg.termios, "tcsetattr"), patch.object(dbg.termios, "tcflush"), \
             patch.object(dbg.fcntl, "ioctl"):
            first = dbg.Port(f.name, 9600)
            try:
                with self.assertRaisesRegex(SystemExit, "already in use"):
                    dbg.Port(f.name, 9600)
            finally:
                first.close()
            dbg.Port(f.name, 9600).close()
