#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Runs Automatron test scripts on a device or the simulator, one at a time, and reports the results.

Tests are the tests/*.auto files of the app folders in Apps/. They are selected by app folder (every test of the app),
by test name, as paths or as patterns (default: every test of every app).
The device is the one of 'tt host' unless --host is given. The Automatron app must be installed (see --install).

Exit code: 0 when every check passed, 1 when a check failed, 2 when a test stopped on an error.
"""

import argparse
import glob
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
APPS = os.path.dirname(HERE)
TT = os.path.join(os.path.dirname(APPS), "tt.py")
REMOTE_FOLDER = "automatron-tests"

EXIT_PASSED = 0
EXIT_CHECKS_FAILED = 1
EXIT_ERROR = 2
# The exit code of the shell for an unknown command
SHELL_NOT_FOUND = 127

SUMMARY_LINE = re.compile(r"^(\d+) passed, (\d+) failed$")
RESULT_LINE = re.compile(r"^automatron result (PASS|FAIL|ERROR)$")
PROBLEM_LINE = re.compile(r"^(FAIL|ERROR|error:) ")
OUTPUT_TAIL_LINES = 20


class Test:
    def __init__(self, path):
        self.path = path
        tests_folder = os.path.dirname(path)
        # The app folder holds the tests folder, for tests of the app projects
        app = os.path.dirname(tests_folder)
        self.app_folder = app if os.path.basename(tests_folder) == "tests" and os.path.isfile(os.path.join(app, "manifest.properties")) else None
        stem = os.path.splitext(os.path.basename(path))[0]
        prefix = os.path.basename(app) if self.app_folder else os.path.basename(tests_folder)
        self.name = prefix if stem == prefix.lower() else f"{prefix}/{stem}"
        self.remote_name = self.name.replace("/", "-") + ".auto"
        self.status = None
        self.passed = 0
        self.failed = 0
        self.seconds = 0.0
        self.output = ""

    def problems(self):
        """@return the FAIL and ERROR lines of the output"""
        return [line for line in self.output.splitlines() if PROBLEM_LINE.match(line)]


def sdk_tools_directory():
    """@return the tools folder of the SDK that tt uses for this repository: its SDK version, in TACTILITY_SDK_PATH when set"""
    result = subprocess.run([sys.executable, TT, "sdk"], capture_output=True, text=True, cwd=os.path.dirname(TT))
    words = result.stdout.split()
    if result.returncode != 0 or not words or words[0] == "none":
        fail(f"can't find the SDK version: {(result.stdout + result.stderr).strip()}")
    root = os.environ.get("TACTILITY_SDK_PATH") or os.path.join(os.path.expanduser("~"), ".tactility")
    tools = os.path.join(os.path.abspath(root), "sdk", words[0], "tools")
    if not os.path.isdir(tools):
        fail(f"SDK tools not found in {tools}. Run any tt command first.")
    return tools


def tt(args, arguments, timeout=None):
    """Runs a device command of tt (shell, push). @return (exit code or None on a timeout, output)"""
    connection = ["-p", str(args.port)] + (["-h", args.host] if args.host else [])
    command = [sys.executable, TT, arguments[0]] + connection + arguments[1:]
    try:
        result = subprocess.run(command, capture_output=True, text=True, timeout=timeout)
    except subprocess.TimeoutExpired as expired:
        output = expired.stdout or ""
        if isinstance(output, bytes):
            output = output.decode("utf-8", errors="replace")
        return None, output
    output = (result.stdout + result.stderr).replace("\r", "")
    # Notices of tt itself are not part of the output of the device
    output = "\n".join(line for line in output.splitlines() if not line.startswith(("tt: a newer build", "tt: version ")))
    return result.returncode, output


def fail(message):
    print(f"automatron: {message}", file=sys.stderr)
    sys.exit(EXIT_ERROR)


def app_tests():
    """@return the paths of the tests of all app folders, sorted by app"""
    return sorted(glob.glob(os.path.join(APPS, "*", "tests", "*.auto")), key=lambda path: path.lower())


def find_tests(selections):
    """@return the paths of the selected tests, in the given order without duplicates"""
    if not selections:
        return app_tests()
    paths = []
    for selection in selections:
        if os.sep in selection or "/" in selection or selection.endswith(".auto"):
            matches = sorted(glob.glob(selection)) if glob.has_magic(selection) else [selection]
            for match in matches:
                if not os.path.isfile(match):
                    fail(f"no test {match}")
        else:
            # An app folder or a test name, case ignored
            name = selection.lower()
            matches = [path for path in app_tests() if
                       os.path.basename(os.path.dirname(os.path.dirname(path))).lower() == name or
                       os.path.splitext(os.path.basename(path))[0].lower() == name]
        if not matches:
            fail(f"no tests match {selection}")
        for match in matches:
            if os.path.abspath(match) not in paths:
                paths.append(os.path.abspath(match))
    return paths


def install(args, folder):
    print(f"install {os.path.basename(folder)}", flush=True)
    for arguments in (["app", "build", "-a", args.platform], ["app", "install"]):
        result = subprocess.run([sys.executable, TT] + arguments + (["-h", args.host] if args.host and arguments[1] == "install" else []),
                                cwd=folder, capture_output=True, text=True)
        if result.returncode != 0:
            print(result.stdout + result.stderr, file=sys.stderr)
            fail(f"{' '.join(arguments)} failed for {os.path.basename(folder)}")


def connect(args):
    """Connects once with the terminal of this process, so tt can ask to trust a device it doesn't know yet"""
    connection = ["-p", str(args.port)] + (["-h", args.host] if args.host else [])
    if subprocess.run([sys.executable, TT, "shell"] + connection + ["true"]).returncode != 0:
        fail("can't reach the device")


def api_version():
    """@return the API version of the Automatron source next to this script"""
    with open(os.path.join(HERE, "common", "automatron.h"), encoding="utf-8") as file:
        match = re.search(r"#define AUTOMATRON_API_VERSION (\d+)", file.read())
    return int(match.group(1))


def ensure_automatron(args, installed):
    """Installs Automatron when the device doesn't have it, or has another version"""
    expected = f"automatron api {api_version()}"
    code, output = tt(args, ["shell", "automatron --version"], timeout=30)
    if code == 0 and expected in output:
        return
    if installed:
        # A simulator keeps running the binary it loaded before the install
        fail(f"the device still runs another version of Automatron after the install: restart it. Expected '{expected}', got: {output.strip()[:200]}")
    print("Automatron is missing or outdated on the device" if code != SHELL_NOT_FOUND else "Automatron is not installed on the device", flush=True)
    install(args, HERE)
    ensure_automatron(args, installed=True)


def remote_directory(args):
    connect(args)
    code, output = tt(args, ["shell", "pwd"], timeout=30)
    lines = output.strip().splitlines()
    if code != 0 or not lines or not lines[-1].startswith("/"):
        fail(f"can't reach the device: {output.strip()}")
    # The shell starts in the data directory of the device
    directory = lines[-1].rstrip("/") + "/" + REMOTE_FOLDER
    code, output = tt(args, ["shell", f"mkdir -p {directory}"], timeout=30)
    if code != 0:
        fail(f"can't create {directory}: {output.strip()}")
    return directory


def result_status(code, output):
    """
    @return "PASS", "FAIL" or "ERROR" from the result line that automatron prints last.
    Devices don't always pass on the exit code, so it only counts when it reports a problem.
    Without a result line automatron didn't run to the end.
    """
    status = "ERROR"
    for line in output.splitlines():
        match = RESULT_LINE.match(line.strip())
        if match:
            status = match.group(1)
    if code not in (EXIT_PASSED, EXIT_CHECKS_FAILED):
        return "ERROR"
    return "FAIL" if code == EXIT_CHECKS_FAILED and status == "PASS" else status


def succeeded(code, output):
    """@return whether an automatron command succeeded"""
    return result_status(code, output) == "PASS"


def run_test(args, test, directory):
    remote = f"{directory}/{test.remote_name}"
    start = time.monotonic()
    code, output = tt(args, ["push", test.path, remote], timeout=30)
    if code == 0:
        code, output = tt(args, ["shell", f"automatron run '{remote}'"], timeout=args.timeout)
        if code is None:
            output += f"\nerror: no result after {args.timeout} s"
    test.seconds = time.monotonic() - start
    # Messages name the file as it is on this computer
    test.output = output.strip().replace(remote, os.path.relpath(test.path))

    for line in test.output.splitlines():
        match = SUMMARY_LINE.match(line)
        if match:
            test.passed, test.failed = int(match.group(1)), int(match.group(2))
    test.status = result_status(code, test.output)


def script_line(test, problem):
    """@return the line of the test script that a FAIL or ERROR line names, or None"""
    match = re.match(r"^\S+ [^:]+:(\d+): ", problem)
    if match is None:
        return None
    with open(test.path, encoding="utf-8", errors="replace") as file:
        script = file.read().splitlines()
    number = int(match.group(1))
    return script[number - 1].strip() if 0 < number <= len(script) else None


def report(tests, seconds):
    """@return the report text"""
    lines = []
    width = max([len("Test")] + [len(test.name) for test in tests])
    lines.append(f"{'Test':<{width}}  Result  Checks     Time")
    for test in tests:
        checks = f"{test.passed}/{test.passed + test.failed}"
        lines.append(f"{test.name:<{width}}  {test.status:<6}  {checks:<9} {test.seconds:5.1f}s")

    failures = [test for test in tests if test.status != "PASS"]
    if failures:
        lines.append("")
        lines.append("Failures")
        for test in failures:
            lines.append("")
            lines.append(f"{test.name} ({os.path.relpath(test.path)}): {test.status}")
            problems = test.problems()
            # Without FAIL or ERROR lines the output itself tells what went wrong
            details = problems if problems else test.output.splitlines()[-OUTPUT_TAIL_LINES:]
            if not details:
                lines.append("  (no output)")
            for line in details:
                lines.append(f"  {line}")
                source = script_line(test, line)
                if source is not None:
                    lines.append(f"    > {source}")

    counts = {status: sum(1 for test in tests if test.status == status) for status in ("PASS", "FAIL", "ERROR")}
    passed = sum(test.passed for test in tests)
    failed = sum(test.failed for test in tests)
    lines.append("")
    lines.append(f"{len(tests)} tests: {counts['PASS']} passed, {counts['FAIL']} failed, {counts['ERROR']} errors "
                 f"({passed} checks passed, {failed} failed) in {seconds:.1f}s")
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("tests", nargs="*", help="test names, paths or patterns (default: tests/*.auto)")
    parser.add_argument("--list", action="store_true", help="list the selected tests and exit")
    parser.add_argument("--install", action="store_true", help="build and install Automatron and the apps of the tests first")
    parser.add_argument("--platform", default="linux-x86_64", help="platform to build for with --install (default: linux-x86_64)")
    parser.add_argument("--host", help="device host (default: the host of 'tt host')")
    parser.add_argument("--port", type=int, default=6667)
    parser.add_argument("--timeout", type=float, default=120, help="seconds a test may take (default: 120)")
    parser.add_argument("--verbose", "-v", action="store_true", help="print the output of every test")
    parser.add_argument("--report", metavar="FILE", help="also write the report to FILE")
    args = parser.parse_args()

    tests = [Test(path) for path in find_tests(args.tests)]
    if args.list:
        for test in tests:
            print(f"{test.name:<20} {os.path.relpath(test.path)}")
        return EXIT_PASSED

    if args.install:
        installed = [HERE]
        install(args, HERE)
        for test in tests:
            if test.app_folder is None:
                fail(f"test {os.path.relpath(test.path)} is not in the tests folder of an app")
            if test.app_folder not in installed:
                installed.append(test.app_folder)
                install(args, test.app_folder)

    directory = remote_directory(args)
    ensure_automatron(args, installed=args.install)
    start = time.monotonic()
    for index, test in enumerate(tests, 1):
        print(f"[{index}/{len(tests)}] {test.name} ...", end=" ", flush=True)
        run_test(args, test, directory)
        print(f"{test.status} ({test.passed}/{test.passed + test.failed} checks, {test.seconds:.1f}s)", flush=True)
        if args.verbose and test.output:
            print("\n".join(f"  {line}" for line in test.output.splitlines()), flush=True)

    text = report(tests, time.monotonic() - start)
    print()
    print(text, end="")
    if args.report:
        with open(args.report, "w", encoding="utf-8") as file:
            file.write(text)

    if any(test.status == "ERROR" for test in tests):
        return EXIT_ERROR
    return EXIT_CHECKS_FAILED if any(test.status == "FAIL" for test in tests) else EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
