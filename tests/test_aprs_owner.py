import unittest

from tools.combined import channel_status


class ChannelStatus(unittest.TestCase):
    def test_confirmed_owner(self):
        self.assertEqual(channel_status(bytes([1,1,1,0,0,0,1,2])),
                         dict(state="ready", side="B", owner="B", channel=1,
                              baud=1200, tx_allowed=True))
        fast = channel_status(bytes([1,1,0,2,0,0,0,1]))
        self.assertEqual((fast["owner"], fast["baud"], fast["channel"]), ("A", 9600, 3))
        self.assertFalse(fast["tx_allowed"])

    def test_dmr(self):
        dmr = channel_status(bytes([1,1,0,5,0,0,0,4]))
        self.assertEqual((dmr["mode"], dmr["baud"], dmr["tx_allowed"]), ("DMR RX", None, False))

    def test_unconfirmed(self):
        for raw in ([], [2]*8, [1,0,0,0,0,0,0,2], [1,1,0,0,1,0,0,2],
                    [1,1,1,0,0,2,1,2], [1,1,1,0,0,0,2,2]):
            state = channel_status(bytes(raw))
            self.assertIsNone(state["owner"])
            self.assertFalse(state["tx_allowed"])
