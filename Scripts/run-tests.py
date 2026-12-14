#!/usr/bin/env python3
"""Run the UI tests of every app that supports a platform (default: linux-x86_64, the simulator) on a device or the simulator.

Usage:
    python Scripts/run-tests.py [--simulator DIR] [--host HOST] [--port PORT] [--platform PLATFORM] [automatron.py options]

--host (or --hostname) is the address of the device (default: 127.0.0.1, the simulator). --platform selects the
apps that support it and is the platform that --install builds for (default: linux-x86_64), e.g. linux-aarch64
for a simulator on an ARM computer, or esp32s3 for tests on a device.

The simulator must be running. With --simulator, the folder of the simulator (or its data folder), the
simulator and this computer trust each other through their files, so nothing asks to confirm a fingerprint.
This is for continuous integration: the script waits until the simulator is up.

The tests are the Apps/<App>/tests/*.auto files, run by
Apps/Automatron/automatron.py, which takes the other options (e.g. --install, --verbose, --report FILE).
Apps without tests get a warning, which doesn't fail the run.
"""

import glob
import hashlib
import os
import socket
import subprocess
import sys
import time
from pathlib import Path

APPS_DIR = Path(__file__).resolve().parent.parent / "Apps"
AUTOMATRON = APPS_DIR / "Automatron" / "automatron.py"
MANIFEST = "manifest.properties"
DEFAULT_PLATFORM = "linux-x86_64"
SIMULATOR_HOST = "127.0.0.1"
DEFAULT_PORT = 6667
SIMULATOR_WAIT_SECONDS = 120
DEVELOPMENT_SERVER = Path("tactility") / "service" / "development-server"

WARNING_START = "\033[33m"
WARNING_END = "\033[0m"


def read_properties(path: Path) -> dict[str, str]:
    properties = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if line and not line.startswith("#") and "=" in line:
            key, value = line.split("=", 1)
            properties[key.strip()] = value.strip()
    return properties


def supports_platform(manifest: dict[str, str], platform: str) -> bool:
    platforms = [name.strip() for name in manifest.get("target.platforms", "").split(",")]
    return "all" in platforms or platform in platforms


def warn(message: str) -> None:
    colored = sys.stderr.isatty() and "NO_COLOR" not in os.environ
    text = f"warning: {message}"
    print(f"{WARNING_START}{text}{WARNING_END}" if colored else text, file=sys.stderr)


def fail(message: str) -> None:
    print(f"run-tests: {message}", file=sys.stderr)
    sys.exit(2)


def import_shell():
    """Imports the device client of the SDK tools that tt uses"""
    roots = [os.environ.get("TACTILITY_SDK_PATH"), os.path.expanduser("~/.tactility")]
    candidates = []
    for root in filter(None, roots):
        candidates += glob.glob(os.path.join(root, "sdk", "*", "tools", "shell.py"))
    if not candidates:
        fail("SDK tools not found. Run any tt command first, or set TACTILITY_SDK_PATH.")
    sys.path.insert(0, os.path.dirname(max(candidates, key=os.path.getmtime)))
    import shell
    return shell


def option(arguments: list[str], name: str) -> str | None:
    """@return the value of an option, which is removed from the arguments"""
    if name not in arguments:
        return None
    index = arguments.index(name)
    if index + 1 >= len(arguments):
        fail(f"{name} needs a value")
    value = arguments[index + 1]
    del arguments[index:index + 2]
    return value


def wait_for_simulator(folder: Path, host: str, port: int) -> Path:
    """@return the folder of the development server, once the simulator created it and accepts connections"""
    deadline = time.monotonic() + SIMULATOR_WAIT_SECONDS
    while True:
        for root in (folder, folder / "data"):
            server = root / DEVELOPMENT_SERVER
            if (server / "server.crt").is_file():
                try:
                    socket.create_connection((host, port), timeout=2).close()
                    return server
                except OSError:
                    pass
        if time.monotonic() > deadline:
            fail(f"the simulator in {folder} didn't start within {SIMULATOR_WAIT_SECONDS} s")
        time.sleep(1)


def trust_simulator(folder: Path, host: str, port: int) -> None:
    """Makes the simulator and this computer trust each other through their files"""
    server = wait_for_simulator(folder, host, port)
    shell = import_shell()
    # The fingerprint of a device is the SHA-256 of its certificate
    shell.write_known_host(f"{host}:{port}", hashlib.sha256((server / "server.crt").read_bytes()).hexdigest())

    shell.ensure_client_identity()
    fingerprint = shell.client_fingerprint()
    trusted = server / "trusted_clients.txt"
    lines = trusted.read_text(encoding="utf-8").splitlines() if trusted.is_file() else []
    if not any(line.split(" ", 1)[0] == fingerprint for line in lines):
        with open(trusted, "a", encoding="utf-8") as file:
            file.write(f"{fingerprint} {shell.client_name()}\n")


def main() -> int:
    arguments = sys.argv[1:]
    if "-h" in arguments or "--help" in arguments:
        print(__doc__)
        return 0
    simulator = option(arguments, "--simulator")
    host = option(arguments, "--host") or option(arguments, "--hostname") or SIMULATOR_HOST
    port = option(arguments, "--port") or str(DEFAULT_PORT)
    platform = option(arguments, "--platform") or DEFAULT_PLATFORM
    arguments = ["--host", host, "--port", port, "--platform", platform] + arguments

    tests = []
    for app in sorted(APPS_DIR.iterdir(), key=lambda path: path.name.lower()):
        manifest_path = app / MANIFEST
        # Automatron runs the tests, it has none of its own
        if not manifest_path.is_file() or app == AUTOMATRON.parent:
            continue
        if not supports_platform(read_properties(manifest_path), platform):
            continue
        app_tests = sorted((app / "tests").glob("*.auto"))
        if not app_tests:
            warn(f"{app.name} has no tests (Apps/{app.name}/tests/*.auto)")
        tests += [str(test) for test in app_tests]

    if not tests:
        warn("no tests found")
        return 0
    if simulator is not None:
        trust_simulator(Path(simulator).resolve(), host, int(port))
    return subprocess.run([sys.executable, str(AUTOMATRON)] + arguments + tests).returncode


if __name__ == "__main__":
    sys.exit(main())
