# SPDX-License-Identifier: GPL-3.0-or-later
"""One WeTypeX recording. Only the parent compositor may request delivery."""
import base64
import json
import os
from pathlib import Path
import select
import shutil
import subprocess
import sys
import time
import uuid
from contextlib import suppress

VOICE = "/usr/bin/fcitx5-wetypex-voice"
PREVIEW = Path(__file__).with_name("preview")
LOCAL_COPY = Path.home() / ".local/bin/wl-copy"


class Session:
    def __init__(self):
        self.token = uuid.uuid4().hex
        self.preview = None
        self.detached = False
        self.buffer = b""
        self.last = None

    def request(self, *args):
        result = subprocess.run(
            [VOICE, *args], capture_output=True, timeout=13,
            env=dict(os.environ, WETYPE_VOICE_SOURCE="pad"),
        )
        r = json.loads(result.stdout)
        if not r.get("ok"):
            raise RuntimeError("voice operation failed")
        if args[0] != "cancel" and r.get("token") != self.token:
            raise InterruptedError
        return r

    def command(self, timeout):
        until = time.monotonic() + timeout
        while True:
            if b"\n" not in self.buffer:
                delay = max(0, until - time.monotonic())
                if not select.select([0], [], [], delay)[0]:
                    return None
                data = os.read(0, 4096)
                if not data:
                    raise InterruptedError
                self.buffer += data
                continue
            line, self.buffer = self.buffer.split(b"\n", 1)
            if line == b"detach":
                self.detached = True
            elif line in (b"stop", b"copy", b"slow"):
                return line
            else:
                raise InterruptedError

    def show(self, result, phase):
        if not self.preview or self.preview.poll() is not None:
            return
        data = dict(text=(result.get("text") or "")[-1024:], phase=phase, detached=self.detached)
        if data == self.last:
            return
        with suppress(OSError):
            self.preview.stdin.write((json.dumps(data, ensure_ascii=False) + "\n").encode())
            self.preview.stdin.flush()
            self.last = data

    def run(self):
        result = self.request("start", "0", "0", self.token)
        self.preview = subprocess.Popen(
            [PREVIEW], stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        end = time.monotonic() + 600
        while True:
            self.show(result, "正在听写")
            if self.command(.10) == b"stop":
                break
            if time.monotonic() > end or result.get("state") in ("error", "cancelled"):
                raise RuntimeError("recording ended")
            result = self.request("status")
        result = self.request("stop", self.token)
        until = time.monotonic() + 30
        while result.get("state") != "final":
            if result.get("state") in ("error", "cancelled") or time.monotonic() > until:
                raise RuntimeError("recognition failed")
            self.show(result, "正在识别…")
            self.command(.10)
            result = self.request("status")
        self.show(result, "识别完成")
        text = result["text"].encode()
        if not text.strip():
            raise RuntimeError("empty transcription")
        print("final", flush=True)
        mode = self.command(3)
        if mode not in (b"copy", b"slow"):
            return
        self.publish(text, mode == b"slow")

    def publish(self, text, remote):
        # wl-copy exits when another application takes clipboard ownership.
        # Its stdin is a pipe so the transcript never appears in argv.
        program = LOCAL_COPY if LOCAL_COPY.is_file() else shutil.which("wl-copy")
        owner = subprocess.Popen(
            [program, "--foreground", "--type", "text/plain;charset=utf-8"],
            stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            start_new_session=True,
        )
        owner.stdin.write(text)
        owner.stdin.close()
        self.command(.65 if remote else .45)
        if owner.poll() is not None:
            print("changed", flush=True)
            return
        print("paste", base64.b64encode(text).decode("ascii"), flush=True)

    def close(self):
        if self.preview:
            with suppress(OSError):
                self.preview.stdin.close()
        with suppress(Exception):
            self.request("cancel", self.token)


if __name__ == "__main__":
    session = Session()
    try:
        session.run()
    except InterruptedError:
        pass
    except Exception:
        print("error", flush=True)
    finally:
        session.close()
