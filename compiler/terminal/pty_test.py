"""Compare PTY transcripts. Run with the test binary and a frozen Rodeo binary."""
import fcntl
import os
import pty
import resource
import select
import signal
import struct
import subprocess
import sys
import termios
import time

CANDIDATE = [sys.argv[1]]
REFERENCE = [sys.argv[2], "saddle"]
ENABLE = b"\033[?2004h"
DISABLE = b"\033[?2004l"
EOF = b"\004"
CANCEL = b"\003"
UP = b"\033[A"
DOWN = b"\033[B"


def own_terminal():
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    os.setsid()
    fcntl.ioctl(0, termios.TIOCSCTTY, 0)


def session(cmd, keys, code=0, term="xterm", columns=80):
    master, slave = pty.openpty()
    proc = None
    transcript = bytearray()
    deadline = time.monotonic() + 10

    def receive():
        assert time.monotonic() < deadline, (cmd, keys, transcript[-200:])
        if select.select([master], [], [], 0.05)[0]:
            transcript.extend(os.read(master, 8192))

    try:
        size = struct.pack("HHHH", 24, columns, 0, 0)
        fcntl.ioctl(slave, termios.TIOCSWINSZ, size)
        before = termios.tcgetattr(slave)
        proc = subprocess.Popen(cmd, stdin=slave, stdout=slave, stderr=slave,
                                preexec_fn=own_terminal, env=dict(os.environ, TERM=term))
        for part in keys:
            # Wait for a fresh prompt before each physical line. Sending the
            # next line during dispatch would let the kernel echo it in cooked mode.
            start = len(transcript)
            while True:
                chunk = transcript[start:]
                if term == "dumb":
                    if chunk.endswith((b"saddle> ", b"...... ")):
                        break
                elif ENABLE in chunk and chunk.endswith((b"\033[8C", b"\033[7C")):
                    break
                assert proc.poll() is None, (cmd, keys, transcript[-200:])
                receive()
            if isinstance(part, int):
                proc.send_signal(part)
            else:
                assert os.write(master, part) == len(part)
        while proc.poll() is None or select.select([master], [], [], 0)[0]:
            receive()
        assert termios.tcgetattr(slave) == before, ("terminal changed", cmd, keys)
        assert proc.returncode == code, (cmd, keys, proc.returncode, transcript[-500:])
        if term != "dumb":
            assert transcript.count(ENABLE) == transcript.count(DISABLE)
        return bytes(transcript)
    finally:
        if proc is not None and proc.poll() is None:
            proc.kill()
            proc.wait()
        os.close(master)
        os.close(slave)


def compare(keys, term="xterm"):
    expected = session(REFERENCE, keys, term=term)
    actual = session(CANDIDATE, keys, term=term)
    assert expected == actual, (keys, expected[-500:], actual[-500:])


def redirected():
    for args in ([], ["--json"]):
        for cmd in (REFERENCE, CANDIDATE):
            result = subprocess.run(cmd + args, input=b":quit\n", capture_output=True, timeout=5)
            assert result.returncode == 0 and not result.stdout and not result.stderr
    for terminal_input in (False, True):
        master, slave = pty.openpty()
        try:
            before = termios.tcgetattr(slave)
            if terminal_input:
                os.write(master, b":quit\n")
                result = subprocess.run(CANDIDATE, stdin=slave, capture_output=True, timeout=5)
                assert not result.stdout
            else:
                result = subprocess.run(CANDIDATE, input=b":quit\n", stdout=slave,
                                        stderr=subprocess.PIPE, timeout=5)
                assert not select.select([master], [], [], 0)[0]
            assert result.returncode == 0 and not result.stderr
            assert termios.tcgetattr(slave) == before
        finally:
            os.close(master)
            os.close(slave)


def main():
    cases = [
        [EOF], [b":quit\r"], [b":exit\n"],
        [b":helo\177p\r", EOF],
        [b":fo\033[Do\r", EOF],
        [b":foo\001\006\004\005\r", EOF],
        [b":abc\033[H\006\033[3~\033[F\r", EOF],
        [b":xx\004\r", EOF],
        [b":abc\001\006\013xyz\r", EOF],
        [b":abc\025:hi there\027you\r", EOF],
        [b":first\r", UP + b"\r", EOF],
        [b":first\r", b":draft\001" + UP + DOWN + b"\r", EOF],
        [b":a\r", b":b\r", b":b\r", b"\020\020\r", EOF],
        [b":one\r", b":two\r", b"\020x\020\016\r", EOF],
        [b":help (\r", b")\r", EOF],
        [b":help (\r", b"unfinished" + CANCEL, b":history\r", EOF],
        [b":foo\r", b":cancel" + CANCEL, UP + b"\r", EOF],
        [b":foo (\r", EOF],
        [":🐎x\177\002\004z\r".encode(), EOF],
        [":hé🐎a\u0301\177\r".encode(), EOF],
        [b":x\033[200~abc\033[201~\r", EOF],
        [b":first\r", b":second\r", UP + UP + DOWN + b"\r", EOF],
    ]
    # Ctrl-T uses character boundaries, advances past the pair and is
    # a no-op when the cursor has no character to its left.
    cases.extend([
        [b"\024:help\r", EOF],
        [b":\024\r", EOF],
        [b":abc\001\024\r", EOF],
        [b":hepl\024\r", UP + b"\r", EOF],
        [b":xyab\002\002\024!\r", EOF],
        [b":ab\024\024\r", EOF],
        [":🐴a\024\r".encode(), EOF],
        [":a\u0301b\024\r".encode(), EOF],
        [":🐴a\u0301\024\r".encode(), EOF],
        [":ab🐴\002\024\r".encode(), EOF],
        [b":help (\r", b"ab\024" + CANCEL, EOF],
    ])
    cases.extend([
        [b":foo\r", b":test (\r", CANCEL, UP + CANCEL, EOF],
        [b":hi\r", b"\r", UP + b"\r", EOF],
        [b":first\r", b":help (\r", b"foo\r", CANCEL, UP + CANCEL, EOF],
        [b":n%d\r" % i for i in range(105)] + [UP * 105 + b"\r", EOF],
    ])
    for keys in cases:
        compare(keys)
    compare([b":help (\r", b")\r", b":quit\r"], term="dumb")
    print(len(cases) + 1, "matching PTY transcripts")

    # Candidate-only cases exercise explicit failures and unsupported keys.
    for sig in (signal.SIGTERM, signal.SIGHUP, signal.SIGINT, signal.SIGQUIT, signal.SIGUSR1):
        session(CANDIDATE, [sig], code=-sig)
    session(CANDIDATE, [b"x\r"], code=1)
    session(CANDIDATE, [b"\xff"], code=3)
    for sequence in (b"\033[999~", b"\033[1;5C", b"\033[200~:quit\r:help\033[201~"):
        out = session(CANDIDATE, [b":ab" + sequence + b"c\r", EOF])
        assert b"\a" in out and b"unknown command `:abc`" in out
    out = session(CANDIDATE, [b":" + b"x" * 500 + b"\177\r", EOF], columns=24)
    assert b"unknown command `:" + b"x" * 499 + b"`" in out
    redirected()
    print("signal, error, unsupported input, clipping and redirection checks passed")


if __name__ == "__main__":
    main()
