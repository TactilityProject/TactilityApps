#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds ssh for the host and runs it against OpenSSH's sshd in a Docker container."""
import base64, os, pty, select, signal, struct, subprocess, sys, tempfile, time, tty, fcntl, termios
from hostbuild import build

IMAGE = "tactility-ssh-interop"
DOCKERFILE = r"""
FROM debian:stable-slim
RUN apt-get update && apt-get install -y --no-install-recommends openssh-server && rm -rf /var/lib/apt/lists/* \
 && mkdir -p /run/sshd && useradd -m -s /bin/sh tester && echo 'tester:correct horse' | chpasswd \
 && ssh-keygen -A && printf 'Welcome \033[2Jaboard\n' > /etc/ssh/banner \
 && base='UsePAM yes\nRekeyLimit 64K\nMaxAuthTries 20\nPerSourcePenalties no\nMaxStartups 100\n' \
 && ed='HostKey /etc/ssh/ssh_host_ed25519_key\n' \
 && printf "Port 2201\n${base}${ed}PasswordAuthentication yes\nKbdInteractiveAuthentication no\nBanner /etc/ssh/banner\nPidFile /run/sshd1.pid\n" > /etc/ssh/c1 \
 && printf "Port 2202\n${base}${ed}PasswordAuthentication no\nKbdInteractiveAuthentication yes\nPidFile /run/sshd2.pid\n" > /etc/ssh/c2 \
 && printf "Port 2203\n${base}HostKey /etc/ssh/ssh_host_rsa_key\nPidFile /run/sshd3.pid\n" > /etc/ssh/c3 \
 && printf "Port 2204\nUsePAM no\nMaxAuthTries 20\nPerSourcePenalties no\n${ed}PasswordAuthentication yes\nKbdInteractiveAuthentication yes\nPidFile /run/sshd4.pid\n" > /etc/ssh/c4
CMD /usr/sbin/sshd -f /etc/ssh/c1 && /usr/sbin/sshd -f /etc/ssh/c2 && /usr/sbin/sshd -f /etc/ssh/c4 && exec /usr/sbin/sshd -D -e -f /etc/ssh/c3
"""
PASSWORD = b"correct horse\r"
failures = 0

def check(name, ok, detail=""):
    global failures
    failures += not ok
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else f"  {detail}"), flush=True)

class Run:
    """One run of the client on a raw pty, like the Tactility Terminal gives it."""
    def __init__(self, args, size=(31, 97)):
        master, slave = pty.openpty()
        tty.setraw(slave)
        # Ctrl+C raises SIGINT unless the client turns that off, as in the Tactility shell
        attributes = termios.tcgetattr(slave)
        attributes[3] |= termios.ISIG
        termios.tcsetattr(slave, termios.TCSANOW, attributes)
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", size[0], size[1], 0, 0))
        self.process = subprocess.Popen([binary, *args], stdin=slave, stdout=slave, stderr=slave, env=env, start_new_session=True, preexec_fn=lambda: fcntl.ioctl(0, termios.TIOCSCTTY, 0))
        os.close(slave)
        self.fd, self.output = master, b""

    def pump(self, timeout):
        ready, _, _ = select.select([self.fd], [], [], timeout)
        if not ready:
            return True
        try:
            chunk = os.read(self.fd, 4096)
        except OSError:
            return False
        self.output += chunk
        return chunk != b""

    def expect(self, text, timeout=15):
        end = time.time() + timeout
        while text not in self.output:
            if time.time() > end or (not self.pump(0.1) and text not in self.output):
                return False
        return True

    def type(self, data):
        time.sleep(0.2)
        os.write(self.fd, data)

    def wait(self, timeout=20):
        end = time.time() + timeout
        while time.time() < end:
            alive = self.pump(0.1)
            if self.process.poll() is not None:
                while alive and select.select([self.fd], [], [], 0.1)[0]:
                    alive = self.pump(0)
                os.close(self.fd)
                return self.process.returncode
        self.process.kill()
        self.process.wait()
        os.close(self.fd)
        return None

def docker(*args, **kwargs):
    return subprocess.run(["docker", *args], check=True, capture_output=True, **kwargs).stdout.decode().strip()

tmp = tempfile.mkdtemp()
binary = build("ssh", tmp)
home = os.path.join(tmp, "home")
os.makedirs(home)
env = {**os.environ, "SSH_TEST_HOME": home, "ASAN_OPTIONS": "detect_leaks=1"}
known = os.path.join(home, "known_hosts")

docker("build", "-q", "-t", IMAGE, "-", input=DOCKERFILE.encode())
container = docker("run", "-d", "--rm", "-p", "127.0.0.1::2201", "-p", "127.0.0.1::2202", "-p", "127.0.0.1::2203", "-p", "127.0.0.1::2204", IMAGE)
try:
    ports = {p: docker("port", container, str(p)).splitlines()[0].rsplit(":", 1)[1] for p in (2201, 2202, 2203, 2204)}
    time.sleep(2)
    def args(*command, port=2201, extra=()):
        return ["-p", ports[port], *extra, "tester@127.0.0.1", *command]

    r = Run(args("echo hi"))
    check("asks about an unknown host", r.expect(b"(yes/no)? "), r.output)
    r.type(b"no\r")
    check("declining the host key ends without saving it", r.wait() == 255 and not os.path.exists(known), r.output)

    r = Run(args("echo hi"))
    r.expect(b"(yes/no)? ")
    r.type(b"n\r")
    check("n declines the host key", r.wait(10) == 255 and not os.path.exists(known), r.output)

    r = Run(args("echo hi; exit 7"))
    check("shows the fingerprint", r.expect(b"ED25519 key fingerprint is SHA256:"), r.output)
    r.type(b"yes\r")
    check("asks for the password", r.expect(b"password: "), r.output)
    check("shows the banner without control characters", b"Welcome [2Jaboard" in r.output and b"\x1b" not in r.output, r.output)
    r.type(PASSWORD)
    check("password login runs the command and returns its status", r.wait() == 7 and b"hi" in r.output, r.output)
    check("the password is not echoed", b"correct horse" not in r.output, r.output)
    check("the accepted host key is saved", os.path.exists(known) and "ssh-ed25519" in open(known).read())

    r = Run(args("true"))
    check("a known host is not asked about again", r.expect(b"password: ") and b"yes/no" not in r.output, r.output)
    r.type(b"wrong\r")
    r.output = b""
    check("a wrong password can be retried", r.expect(b"password: "), r.output)
    r.type(PASSWORD)
    check("the retry logs in", r.wait() == 0, r.output)

    r = Run(args("true"))
    r.expect(b"password: ")
    r.type(b"\x03")
    check("Ctrl+C at the password prompt aborts", r.wait() == 255, r.output)

    r = Run(args("echo kbd-ok", port=2202))
    check("keyboard-interactive: host prompt", r.expect(b"(yes/no)? "), r.output)
    r.type(b"y\r")
    check("y accepts the host key, then keyboard-interactive asks for the password", r.expect(b"assword: "), r.output)
    r.type(PASSWORD)
    check("keyboard-interactive login", r.wait() == 0 and b"kbd-ok" in r.output, r.output)

    r = Run(args("echo fallback-ok", port=2204))
    r.expect(b"(yes/no)? ")
    r.type(b"y\r")
    check("the password is asked for when keyboard-interactive keeps failing", r.expect(b"password: "), r.output)
    denied, asked = r.output.find(b"Permission denied"), r.output.find(b"password: ")
    check("keyboard-interactive is tried and refused before that", 0 <= denied < asked, r.output)
    if asked >= 0:
        r.type(PASSWORD)
    check("password login after failed keyboard-interactive", r.wait() == 0 and b"fallback-ok" in r.output, r.output)

    wrong = os.path.join(tmp, "wrong_key")
    subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-f", wrong], check=True)
    r = Run(args("true", extra=("-i", wrong)))
    check("a key the server refuses falls back to the password", r.expect(b"password: "), r.output)
    r.type(PASSWORD)
    check("login after the refused key", r.wait() == 0, r.output)

    default = os.path.join(home, "id_ed25519")
    subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-f", default], check=True)
    docker("exec", "-i", container, "sh", "-c", "mkdir -p /home/tester/.ssh && cat > /home/tester/.ssh/authorized_keys && chown -R tester /home/tester/.ssh", input=open(default + ".pub", "rb").read())
    r = Run(args("echo key-ok"))
    check("the default key logs in without a password", r.wait() == 0 and b"key-ok" in r.output and b"password" not in r.output, r.output)

    r = Run(args("echo key-ok", extra=("-i", os.path.join(tmp, "missing"))))
    check("a missing -i file is an error", r.wait() == 255 and b"cannot read" in r.output, r.output)

    r = Run(["-p", ports[2201], "/sdcard/tester@127.0.0.1", "echo rewritten-ok"])
    check("a destination that the shell turned into a path still works", r.wait() == 0 and b"rewritten-ok" in r.output, r.output)

    r = Run(args("echo out; echo err >&2"))
    check("stdout and stderr both arrive", r.wait() == 0 and b"out" in r.output and b"err" in r.output, r.output)

    r = Run(args("head -c 3000000 /dev/zero | tr '\\0' x"))
    code = r.wait(120)
    check("3 MB of output across many rekeys", code == 0 and r.output.count(b"x") == 3000000, (code, len(r.output), r.output[-300:]))

    r = Run(args("head -c 300000 | wc -c"))
    time.sleep(3)
    sent, data = 0, b"y" * 1000
    end = time.time() + 90
    while sent < 300000 and time.time() < end:
        _, writable, _ = select.select([], [r.fd], [], 0.1)
        if writable:
            sent += os.write(r.fd, data[: 300000 - sent])
        r.pump(0)
    check("300 kB of input across rekeys", r.wait(60) == 0 and b"300000" in r.output, r.output[-300:])

    r = Run(args("echo started; sleep 60"))
    r.expect(b"started")
    r.type(b"\x03")
    check("Ctrl+C ends a one-shot command", r.wait(10) == 255, r.output)

    r = Run(args())
    check("interactive shell starts", r.expect(b"$ "), r.output)
    r.type(b"echo $((6*7))-$TERM; stty size\r")
    check("interactive shell has a pty of the terminal's size", r.expect(b"42-xterm-256color") and r.expect(b"31 97"), r.output)
    r.output = b""
    r.type(b"sleep 30\r")
    time.sleep(1)
    r.type(b"\x03")
    r.type(b"echo back-$((1+1))\r")
    check("Ctrl+C interrupts the remote command", r.expect(b"back-2", timeout=8), r.output)
    r.output = b""
    r.type(b"stty -onlcr; printf 'a\\nb\\n'; stty onlcr\r")
    check("a bare LF from the remote side becomes IND", r.expect(b"a\x1bDb\x1bD"), r.output)
    r.type(b"exit 3\r")
    check("the remote shell's exit status is returned", r.wait() == 3, r.output)

    r = Run(args())
    r.expect(b"$ ")
    r.type(b"\r")
    r.type(b"~.")
    check("~. disconnects", r.wait(10) == 255 and b"closed" in r.output, r.output)

    r = Run(args())
    r.expect(b"$ ")
    time.sleep(0.5)
    os.kill(r.process.pid, signal.SIGHUP)
    check("SIGHUP disconnects and exits by itself", r.wait(10) == 255, (r.process.returncode, r.output))

    r = Run(args())
    r.expect(b"$ ")
    time.sleep(0.5)
    os.kill(r.process.pid, signal.SIGTERM)
    check("SIGTERM disconnects and exits by itself", r.wait(10) == 255, (r.process.returncode, r.output))

    r = Run(args("true", port=2203))
    check("a server without an ed25519 host key is explained", r.wait() == 255 and b"ed25519" in r.output, r.output)

    with open(known, "w") as f:
        blob = struct.pack(">I", 11) + b"ssh-ed25519" + struct.pack(">I", 32) + bytes(32)
        f.write(f"[127.0.0.1]:{ports[2201]} ssh-ed25519 {base64.b64encode(blob).decode()}\n")
    r = Run(args("true"))
    check("a changed host key is refused", r.wait() == 255 and b"HAS CHANGED" in r.output and b"password" not in r.output, r.output)

    r = Run(["-p", "1", "tester@127.0.0.1"])
    check("a refused connection is reported", r.wait() == 255 and b"connect" in r.output, r.output)
    r = Run(["tester@host.invalid"])
    check("an unknown host name is reported", r.wait() == 255 and b"resolve" in r.output, r.output)
    r = Run(["nouser"])
    check("usage is printed without user@", r.wait() == 255 and b"usage" in r.output, r.output)
finally:
    subprocess.run(["docker", "kill", container], capture_output=True)
sys.exit(bool(failures))
