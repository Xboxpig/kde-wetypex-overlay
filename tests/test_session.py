# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the helper with fake speech and clipboard endpoints."""
import unittest
from unittest.mock import Mock, patch

from voice import Session


class SessionTests(unittest.TestCase):
    def test_focus_loss_does_not_consume_release(self):
        session = Session()
        payload = b"detach\nstop\ncopy\n"
        with patch("voice.select.select", return_value=([0], [], [])), \
                patch("voice.os.read", return_value=payload) as read:
            self.assertEqual(session.command(.1), b"stop")
            self.assertTrue(session.detached)
            self.assertEqual(session.command(.1), b"copy")
            read.assert_called_once()

    def test_cancel_wins(self):
        session = Session()
        session.buffer = b"detach\ncancel\n"
        with self.assertRaises(InterruptedError):
            session.command(.1)

    @patch("voice.subprocess.Popen")
    def test_publish_final_only(self, popen):
        session = Session()
        popen.return_value.poll.return_value = None
        session.request = Mock(side_effect=[
            {"state": "recording", "text": "前半"},
            {"state": "recognizing"},
            {"state": "final", "text": "前半和后半"},
        ])
        session.command = Mock(side_effect=[b"stop", None, b"copy"])
        session.publish = Mock()
        with patch("builtins.print"):
            session.run()
        session.publish.assert_called_once_with("前半和后半".encode(), False)

    @patch("voice.subprocess.Popen")
    def test_replaced_clipboard(self, popen):
        session = Session()
        popen.return_value.poll.return_value = 0
        session.command = Mock()
        with patch("builtins.print") as output:
            session.publish(b"mock", True)
        output.assert_called_once_with("changed", flush=True)


if __name__ == "__main__":
    unittest.main()
