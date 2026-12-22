"""Native MAIN transfer checks without a radio or vendor firmware."""
import contextlib
import hashlib
import io
from pathlib import Path
import sys
import unittest
from unittest.mock import Mock, patch
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import patcher
import update_main as update
import wirecodec as wire


class MainTransferTests(unittest.TestCase):
    def setUp(self):
        self.image = bytearray(b"\xff" * wire.MAIN_APP_SIZE)
        self.image[:256] = bytes(range(256))
        self.image[update.PROTECTED + 16] = 0
        self.image[-3] = 0
        self.loader = bytes(range(19))
        self.version = b"1.55-E00"
        self.seed = 0x41
        self.handshake = [
            (b"\x34\x84\x00", b"\xaa"),
            (b"ICOM3484M", b"\x55"),
            (b"\0", b"\0"),
            (b"A", b"\xbe"),
            (b"\x1e", b"\xaa"),
            (self.version, b"\xaa"),
            (b"\0\x13", b"\0\x13"),
        ]

    def run_session(self, fail_after=None):
        sent, pending = [], bytearray()
        chain = wire.Session.from_handshake(0x1e, self.seed)
        loader = chain.encode(self.loader)
        loader_index = len(self.handshake)
        received_frames = []

        def send(data, wait):
            index = len(sent)
            sent.append(data)
            self.assertGreater(wait, 0)
            if index < len(self.handshake):
                expected, reply = self.handshake[index]
                self.assertEqual(data, expected)
            elif index == loader_index:
                self.assertEqual(data, loader)
                reply = b"\xff" if index == fail_after else b"\xaa"
            else:
                frame = chain.decode(data)
                received_frames.append(frame)
                reply = b"\xfa" if index == fail_after else b"\xfb"
                if frame == wire.END_FRAME:
                    reply = b""
            pending.extend(reply)

        def receive(length, wait):
            reply = bytes(pending[:length])
            del pending[:length]
            return reply

        with contextlib.redirect_stderr(io.StringIO()):
            if fail_after is None:
                result = update.transfer(self.image, self.loader, self.version, self.seed,
                                         send, receive)
                return result, received_frames
            with self.assertRaisesRegex(ValueError, "received (fa|ff)"):
                update.transfer(self.image, self.loader, self.version, self.seed, send, receive)
            self.assertEqual(len(sent), fail_after + 1)
            self.assertNotIn(wire.END_FRAME, received_frames)

    def test_transfer_order_checksum_and_payload(self):
        count, packets = self.run_session()
        frames, tail = wire.deframe_stream(b"".join(packets))
        self.assertEqual(count, 2)
        self.assertEqual(len(frames), count)
        self.assertEqual([f.offset for f in frames], [0, 0xfbf00])
        self.assertEqual(wire.reconstruct_image(frames)[:update.BOOT], self.image[:update.BOOT])
        captured = b"".join(update.main_frames(self.image, stock_replay=True))
        stock_frames, _ = wire.deframe_stream(captured)
        self.assertEqual([f.offset for f in stock_frames[:64]], list(range(0xfc000, 0x100000, 256)))
        self.assertEqual(wire.reconstruct_image(stock_frames), bytes(self.image))
        self.assertEqual(wire.parse_closing(b"".join(packets), tail)[0], sum(self.image) & 0xffff)

    def test_rejection_stops_before_finish(self):
        self.run_session(fail_after=7)  # loader preprocessing refused
        self.run_session(fail_after=8)  # first data frame rejected
        self.run_session(fail_after=10)  # checksum rejected

    def test_wrong_release_hash_fails_before_serial_io(self):
        with (patch.object(patcher, "load_artifact", return_value=(b"candidate", None, False)),
              patch.object(update.update_probe, "open_port") as quick_port,
              patch.object(update.dbg, "Port") as debug_port,
              contextlib.redirect_stderr(io.StringIO()) as stderr):
            for command, flags in (("dry-run", []), ("write", []),
                                   ("write", ["--enter-with", "entry.bin"])):
                args = ["update_main.py", command, "candidate.exe", "--expect-sha256", "0" * 64]
                with self.subTest(command=command, flags=flags):
                    with patch.object(sys, "argv", args + flags), self.assertRaises(SystemExit) as result:
                        update.main()
                    self.assertEqual(result.exception.code, 1)
        self.assertIn("candidate artifact SHA-256 does not match", stderr.getvalue())
        quick_port.assert_not_called()
        debug_port.assert_not_called()


    def test_wake_off_only_for_expected_candidate(self):
        versions = {**patcher.STOCK_IDENTITY, "MAIN": self.version}
        sent = []

        def send(data, wait):
            sent.append(data)

        def receive(length, wait):
            return b"\xaa"

        self.assertFalse(update.close_update(None, versions, send, receive))
        with self.assertRaisesRegex(ValueError, "unexpected versions"):
            update.close_update(b"".join(patcher.STOCK_IDENTITY.values()), versions, send, receive)
        self.assertFalse(sent)
        self.assertTrue(update.close_update(b"".join(versions.values()), versions, send, receive))
        self.assertEqual(sent, [wire.WAKE_MODE_OFF])


class RemoteEntryTests(unittest.TestCase):
    def test_guard_does_not_upload_or_reset(self):
        port = Mock()
        port.request.return_value = "pNI7O3"
        with patch.object(update.dbg, "peek", side_effect=[b"1.54-E00", b"\0\x01\xd0\0"]), \
             patch.object(update.dbg, "upload") as upload:
            with self.assertRaisesRegex(ValueError, "active RAM module"):
                update.enter_listener(port, Path("unused.bin"))
            upload.assert_not_called()
            port.request.assert_called_once_with("P")

    def test_success_reads_expected_identity_after_reset(self):
        port = Mock()
        port.request.side_effect = ["pNI7O3", None]
        utility = Mock()
        utility.read_bytes.return_value = bytes(16)
        identity = b"1.54-E001.01-E001.21-0001.14-000"
        with patch.object(update.dbg, "peek", side_effect=[b"1.54-E00", bytes(4)]), \
             patch.object(update.dbg, "upload") as upload, \
             patch.object(update.update_probe, "configure_port") as configure, \
             patch.object(update.update_probe, "probe", return_value=identity):
            self.assertEqual(update.enter_listener(port, utility), identity)
            upload.assert_called_once_with(port, bytes(16), update.ENTRY_AT)
            port.request.assert_called_with(f"C{update.ENTRY_AT:08X}", timeout=1)
            configure.assert_called_once_with(port.fd)

    def test_173_remote_entry_uses_short_frames_and_checks_the_head(self):
        port = Mock(layout={"read": 120, "write": 56})
        port.request.side_effect = ["pNI7O4", None]
        utility = Mock()
        utility.read_bytes.return_value = bytes(276)
        identity = b"1.73-E001.01-E001.27-0001.14-000"
        with patch.object(update.dbg, "peek", side_effect=[b"1.73-E00", bytes(4)]), \
             patch.object(update.dbg, "upload") as upload, \
             patch.object(update.update_probe, "configure_port"), \
             patch.object(update.update_probe, "probe", return_value=identity):
            self.assertEqual(update.enter_listener(port, utility,
                                                   controller_version=b"1.27-000"), identity)
            upload.assert_called_once_with(port, bytes(276), update.ENTRY_AT)
            self.assertEqual(port.layout, {"read": 32, "write": 32})

    def test_182_remote_entry_uses_short_frames_and_checks_the_head(self):
        port = Mock(layout={"read": 120, "write": 56})
        port.request.side_effect = ["pNI7O4", None]
        utility = Mock()
        utility.read_bytes.return_value = bytes(276)
        identity = b"1.82-E001.01-E001.27-0001.14-000"
        with patch.object(update.dbg, "peek", side_effect=[b"1.82-E00", bytes(4)]), \
             patch.object(update.dbg, "upload") as upload, \
             patch.object(update.update_probe, "configure_port"), \
             patch.object(update.update_probe, "probe", return_value=identity):
            self.assertEqual(update.enter_listener(port, utility,
                                                   controller_version=b"1.27-000"), identity)
            upload.assert_called_once_with(port, bytes(276), update.ENTRY_AT)
            self.assertEqual(port.layout, {"read": 32, "write": 32})

    PLATFORM = bytes(range(256)) * 9 + bytes(range(200))   # stands in for the installed 2,504 B

    def entry_port(self):
        port = Mock(layout={"read": 120, "write": 56})
        port.request.side_effect = ["pNI7O4", None]
        return port

    def qualified(self):
        return patch.object(update, "QUALIFIED_PLATFORMS",
                            {hashlib.sha256(self.PLATFORM).hexdigest()})

    def test_184_refuses_legacy_utility_before_upload(self):
        utility = Mock()
        utility.read_bytes.return_value = bytes(276)
        port = self.entry_port()
        with self.qualified(), \
             patch.object(update.dbg, "peek", side_effect=[b"1.84-E00", bytes(4), self.PLATFORM]), \
             patch.object(update.dbg, "upload") as upload:
            with self.assertRaisesRegex(ValueError, "message-aware"):
                update.enter_listener(port, utility)
            upload.assert_not_called()

    def test_later_versions_enter_on_a_qualified_platform(self):
        """1.85, 1.86 and later need no version list: the installed platform is checked."""
        for installed, candidate in ((b"1.85-E00", b"1.86-E00"), (b"1.86-E00", b"1.87-E00")):
            with self.subTest(installed=installed):
                utility = Mock()
                utility.read_bytes.return_value = bytes(276)
                identity = installed + b"1.01-E001.27-0001.14-000"
                port = self.entry_port()
                with self.qualified(), \
                     patch.object(update.dbg, "peek", side_effect=[installed, bytes(4), self.PLATFORM]), \
                     patch.object(update.dbg, "upload") as upload, \
                     patch.object(update.update_probe, "configure_port"), \
                     patch.object(update.update_probe, "probe", return_value=identity), \
                     patch.object(update, "MESSAGE_AWARE_ENTRY", hashlib.sha256(bytes(276)).hexdigest()):
                    self.assertEqual(update.enter_listener(port, utility,
                                                           controller_version=b"1.27-000"), identity)
                    upload.assert_called_once_with(port, bytes(276), update.ENTRY_AT)
                    self.assertEqual(port.layout["read"], 32)

    def test_unknown_platform_refuses_before_upload(self):
        utility = Mock()
        utility.read_bytes.return_value = bytes(276)
        port = self.entry_port()
        with self.qualified(), \
             patch.object(update.dbg, "peek", side_effect=[b"1.86-E00", bytes(4), b"\xff" * 2504]), \
             patch.object(update.dbg, "upload") as upload:
            with self.assertRaisesRegex(ValueError, "use QUICK"):
                update.enter_listener(port, utility)
            upload.assert_not_called()

    def test_qualify_admits_only_the_entry_not_the_utility(self):
        # An unlisted platform passes the platform gate; the utility gate stays.
        utility = Mock()
        utility.read_bytes.return_value = b"wrong utility"
        port = self.entry_port()
        with self.qualified(), \
             patch.object(update.dbg, "peek", side_effect=[b"1.95-E00", bytes(4), b"\xff" * 2504]), \
             patch.object(update.dbg, "upload") as upload:
            with self.assertRaisesRegex(ValueError, "message-aware"):
                update.enter_listener(port, utility, qualify=True)
            upload.assert_not_called()

    def test_platform_check_waits_for_unload(self):
        port = self.entry_port()
        with patch.object(update.dbg, "peek", side_effect=[b"1.86-E00", b"\0\x01\xd0\0"]) as peek, \
             patch.object(update.dbg, "upload") as upload:
            with self.assertRaisesRegex(ValueError, "active RAM module"):
                update.enter_listener(port, Mock())
            upload.assert_not_called()
            self.assertEqual(peek.call_count, 2)

    def test_183_remote_entry_uses_short_frames(self):
        port = Mock(layout={"read": 120, "write": 56})
        port.request.side_effect = ["pNI7O4", None]
        utility = Mock()
        utility.read_bytes.return_value = bytes(276)
        identity = b"1.83-E001.01-E001.27-0001.14-000"
        with patch.object(update.dbg, "peek", side_effect=[b"1.83-E00", bytes(4)]), \
             patch.object(update.dbg, "upload") as upload, \
             patch.object(update.update_probe, "configure_port"), \
             patch.object(update.update_probe, "probe", return_value=identity):
            self.assertEqual(update.enter_listener(port, utility,
                                                   controller_version=b"1.27-000"), identity)
            upload.assert_called_once_with(port, bytes(276), update.ENTRY_AT)
            self.assertEqual(port.layout, {"read": 32, "write": 32})

    def test_main_entry_keeps_the_explicitly_selected_head_version(self):
        port = Mock()
        port.request.side_effect = ["pNI7O4", None]
        utility = Mock()
        utility.read_bytes.return_value = bytes(16)
        identity = b"1.57-E001.01-E001.24-0001.14-000"
        with patch.object(update.dbg, "peek", side_effect=[b"1.57-E00", bytes(4)]), \
             patch.object(update.dbg, "upload"), \
             patch.object(update.update_probe, "configure_port"), \
             patch.object(update.update_probe, "probe", return_value=identity):
            self.assertEqual(update.enter_listener(port, utility,
                                                   controller_version=b"1.24-000"), identity)


class DryRunTests(unittest.TestCase):
    def test_recovery_and_companion_guard(self):
        versions = {**patcher.STOCK_IDENTITY, "MAIN": b"1.55-E00"}
        main = bytearray(b"\xff" * wire.MAIN_APP_SIZE)
        main[0x480:0x488] = b"1.55-E00"
        main = bytes(main)
        prepared = b"exe", SimpleNamespace(plaintext={"M_app": main}), main, versions

        def block(versions):
            return b"".join(versions[cpu] for cpu in patcher.IDENTITY_WIRE_ORDER)

        self.assertEqual(update.plan(prepared, block(patcher.STOCK_IDENTITY))["selected"], "MAIN")
        # The same version again is an ordinary update: builds share one name.
        self.assertEqual(update.plan(prepared, block(versions))["selected"], "MAIN")
        self.assertEqual(update.plan(prepared, block(patcher.PLACEHOLDER_MASKS))["source"],
                         "resident boot server")
        with self.assertRaisesRegex(ValueError, "companion versions"):
            update.plan(prepared, block({**versions, "DSP": b"1.15-000"}))
