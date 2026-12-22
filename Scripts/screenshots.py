#!/usr/bin/env python3
"""Take a screenshot of every app with a UI that supports a platform, on a device or the simulator.

Usage:
    python Scripts/screenshots.py [--host HOST] [--port PORT] [--platform PLATFORM] [--output DIR] [--install] [app ...]

One app at a time: the app is started and, when its project has a screenshot.auto next to manifest.properties,
that Automatron script runs (e.g. to start a game). Then the screenshot is taken and the app is closed.
A screenshot-close.auto closes apps that don't stop on request (e.g. by quitting through the game menu).
All steps of an app run in one automatron script, as a device may lack the memory to load automatron
again while a big app (Doom) runs.
When an app doesn't stop, the run stops with an error, as the next screenshots would show the wrong app.
Apps are given by folder name or app id (default: all of the platform).

The screenshot comes from the remote display stream of "tt remote", which carries everything that is drawn to
the display, also by apps that draw without LVGL (Doom, Voidskim). Close "tt remote" windows first.

--host is the device (default: 127.0.0.1, the simulator). --platform selects the apps (default: linux-x86_64).
--install builds and installs every app for the platform first. Automatron is installed when it's missing.
"""

import argparse
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
APPS_DIR = ROOT / "Apps"
AUTOMATRON_DIR = APPS_DIR / "Automatron"
SCREENSHOT_SCRIPT = "screenshot.auto"
CLOSE_SCRIPT = "screenshot-close.auto"
DEFAULT_PLATFORM = "linux-x86_64"
DEFAULT_HOST = "127.0.0.1"

# The remote stream sends a full redraw when it starts, the capture ends once every pixel was drawn and it's quiet
CAPTURE_QUIET_SECONDS = 0.3
# The app stays open this much longer than the capture may take
CLOSE_MARGIN_SECONDS = 3

sys.path.insert(0, str(AUTOMATRON_DIR))
import automatron  # noqa: E402


def import_remote():
    """Imports the remote display client of the SDK tools that tt uses. @return (shell, _remote_viewer)"""
    sys.path.insert(0, automatron.sdk_tools_directory())
    import shell
    import _remote_viewer
    return shell, _remote_viewer


def capture(args, path: Path) -> str | None:
    """Saves the display as a PNG. @return None, or what went wrong"""
    # Connecting counts as well, so nothing is captured after the app closes
    deadline = time.monotonic() + args.capture
    shell, remote = import_remote()
    try:
        connection = shell.open_session(args.host, args.port, "remote")
        if time.monotonic() >= deadline:
            connection.close()
            return f"the remote display didn't open within {args.capture} s"
        frame_type, payload = connection.read_frame(deadline - time.monotonic())
    except SystemExit:
        # The SDK client reports its errors and exits
        return "can't open the remote display"
    if frame_type == shell.FRAME_FAIL:
        connection.close()
        return payload.decode("utf-8", errors="replace")
    state = remote.parse_state(payload) if frame_type == shell.FRAME_REMOTE_INFO else None
    if state is None:
        connection.close()
        return "the device did not describe its display"

    # No FRAME_INPUT_ENABLE is sent, so the device adds no remote input devices that would change how apps behave
    width, height, color_format, _, _, _, invert, on, orientation = state
    frame = remote.Frame(width, height)
    drawn = bytearray(width * height)
    complete = False
    last_rect = time.monotonic()
    connection.socket.settimeout(0.05)
    try:
        while time.monotonic() < deadline and not (complete and time.monotonic() - last_rect >= CAPTURE_QUIET_SECONDS):
            # Frames that came with the display info are already buffered
            while (frame_data := connection.pop_frame()) is not None:
                frame_type, payload = frame_data
                if frame_type == shell.FRAME_REMOTE_RECT:
                    rect = remote.parse_rect(color_format, payload)
                    if rect is None:
                        continue
                    x, y, rect_width, rect_height, pixels = rect
                    frame.paste(x, y, rect_width, rect_height, pixels)
                    visible = min(rect_width, width - x)
                    for row in range(y, min(y + rect_height, height)):
                        drawn[row * width + x:row * width + x + visible] = b"\x01" * visible
                    last_rect = time.monotonic()
                    complete = drawn.count(0) == 0
                elif frame_type == shell.FRAME_REMOTE_STATE:
                    new_state = remote.parse_state(payload)
                    if new_state is not None:
                        new_width, new_height, _, _, _, _, invert, on, orientation = new_state
                        if (new_width, new_height) != (width, height):
                            width, height = new_width, new_height
                            frame = remote.Frame(width, height)
                            drawn = bytearray(width * height)
                            complete = False
                elif frame_type == shell.FRAME_FAIL:
                    return payload.decode("utf-8", errors="replace")
            try:
                if not connection.receive():
                    return "the device closed the remote display"
            except socket.timeout:
                pass
    finally:
        connection.close()
    if not complete:
        drawn_part = 100 * (len(drawn) - drawn.count(0)) // max(len(drawn), 1)
        return f"the display was not drawn completely within {args.capture} s ({drawn_part}%)"

    # The same image as the window of "tt remote" shows
    pixels = frame.pixels
    if not on:
        pixels = bytes(len(pixels))
    elif invert:
        pixels = bytes(pixels).translate(bytes(255 - value for value in range(256)))
    turns = orientation & remote.ORIENTATION_ROTATION_MASK if orientation & remote.ORIENTATION_SOFTWARE else 0
    pixels, png_width, png_height = remote.rotate_pixels(pixels, width, height, turns)
    path.write_bytes(remote.encode_png(pixels, png_width, png_height, level=9))
    return None


def read_properties(path: Path) -> dict[str, str]:
    properties = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if line and not line.startswith("#") and "=" in line:
            key, value = line.split("=", 1)
            properties[key.strip()] = value.strip()
    return properties


def ui_apps(manifest: dict[str, str]) -> list[str]:
    """@return the ids of the apps of a package that have a UI"""
    ids = []
    index = 0
    while f"app.{index}.id" in manifest:
        if manifest.get(f"app.{index}.headless", "false") != "true":
            ids.append(manifest[f"app.{index}.id"])
        index += 1
    return ids


def find_apps(platform: str, selections: list[str]) -> list[tuple[Path, str]]:
    """@return (project folder, app id) of the apps with a UI that support the platform"""
    apps = []
    for folder in sorted(APPS_DIR.iterdir(), key=lambda path: path.name.lower()):
        manifest_path = folder / "manifest.properties"
        if not manifest_path.is_file():
            continue
        manifest = read_properties(manifest_path)
        platforms = [name.strip() for name in manifest.get("target.platforms", "").split(",")]
        if "all" not in platforms and platform not in platforms:
            continue
        for app_id in ui_apps(manifest):
            if not selections or folder.name.lower() in selections or app_id.lower() in selections:
                apps.append((folder, app_id))
    return apps


CAPTURE_MARKER = "automatron-screenshot-capture"


def build_script(args, folder: Path, app_id: str) -> tuple[str, list[tuple[str, int]]]:
    """Joins the steps of one app into a single script, as a device may lack the memory to load automatron
    again while a big app runs. @return the script, and for every line its source file and line number"""
    lines: list[tuple[str, str, int]] = []

    def add(text: str, source: str = "screenshots.py", number: int = 0):
        for offset, line in enumerate(text.splitlines()):
            lines.append((line, source, number + offset))

    # The keyboard is created first, as some apps only look for keyboards when they start
    add(f'timeout {args.timeout_ms}\ntype ""\nstart {app_id}\nwait app {app_id}\nsleep {args.delay_ms}')
    for name, fallback in ((SCREENSHOT_SCRIPT, None), (CLOSE_SCRIPT, f"stop {app_id}\nwait stopped {app_id}")):
        if name == CLOSE_SCRIPT:
            # The screenshot is taken during this pause
            add(f"print {CAPTURE_MARKER}\nsleep {int((args.capture + CLOSE_MARGIN_SECONDS) * 1000)}")
        script = folder / name
        if script.is_file():
            add(script.read_text(encoding="utf-8"), os.path.relpath(script), 1)
        elif fallback is not None:
            add(fallback)
    return "\n".join(line for line, _, _ in lines) + "\n", [(source, number) for _, source, number in lines]


def screenshot(args, folder: Path, app_id: str, directory: str) -> str | None:
    """Starts the app, runs its screenshot.auto, takes the screenshot and closes the app. @return None, or what went wrong"""
    script, sources = build_script(args, folder, app_id)
    local = Path(args.work) / f"{folder.name}.auto"
    local.write_text(script, encoding="utf-8")
    remote = f"{directory}/screenshot-{folder.name}.auto"
    code, output = automatron.tt(args, ["push", str(local), remote], timeout=30)
    if code != 0:
        return output.strip() or "can't push the script"

    connection = ["-p", str(args.port)] + (["-h", args.host] if args.host else [])
    process = subprocess.Popen([sys.executable, automatron.TT, "shell"] + connection + [f"automatron run '{remote}'"],
                               stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    # The timeouts of the script don't help when the connection stalls
    timed_out = threading.Event()

    def stop():
        timed_out.set()
        process.kill()

    timer = threading.Timer(args.timeout, stop)
    timer.start()
    output_lines = []
    problem = None
    captured = False
    try:
        for line in process.stdout:
            line = line.replace("\r", "").rstrip("\n")
            if line.startswith(("tt: a newer build", "tt: version ")):
                continue
            if line == CAPTURE_MARKER:
                problem = capture(args, Path(args.output) / f"{app_id}.png")
                captured = True
                continue
            output_lines.append(line)
    except BaseException:
        process.kill()
        raise
    finally:
        timer.cancel()
        code = process.wait()
    if timed_out.is_set():
        output_lines.append(f"error: no result after {args.timeout} s")

    def located(match):
        source, number = sources[int(match.group(1)) - 1] if 0 < int(match.group(1)) <= len(sources) else (remote, 0)
        return f"{source}:{number}" if number else source

    output = re.sub(re.escape(remote) + r":(\d+)", located, "\n".join(output_lines)).strip()
    if not automatron.succeeded(code, output):
        return output or f"automatron run failed with exit code {code}"
    if not captured:
        return output or "the script ended before the screenshot"
    return problem


def close_apps(args) -> str | None:
    """@return None, or what went wrong"""
    code, output = automatron.tt(args, ["shell", "automatron close"], timeout=60)
    return None if automatron.succeeded(code, output) else (output.strip() or "can't close the running apps")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("apps", nargs="*", help="app folders or app ids (default: all apps of the platform)")
    parser.add_argument("--host", default=DEFAULT_HOST, help=f"device host (default: {DEFAULT_HOST}, the simulator)")
    parser.add_argument("--port", type=int, default=6667)
    parser.add_argument("--platform", default=DEFAULT_PLATFORM, help=f"platform of the apps (default: {DEFAULT_PLATFORM})")
    parser.add_argument("--output", default="screenshots", help="folder for the PNG files (default: screenshots)")
    parser.add_argument("--install", action="store_true", help="build and install the apps first")
    parser.add_argument("--delay", type=float, default=1.5, help="seconds to wait after the app is shown (default: 1.5)")
    parser.add_argument("--capture", type=float, default=5, help="seconds the display stream may take to open and draw the whole screen (default: 5)")
    parser.add_argument("--timeout", type=float, default=120, help="seconds the steps of one app may take (default: 120)")
    args = parser.parse_args()
    args.delay_ms = int(args.delay * 1000)
    args.timeout_ms = 10000

    apps = find_apps(args.platform, [name.lower() for name in args.apps])
    if not apps:
        automatron.fail(f"no apps with a UI for {args.platform}")

    directory = automatron.remote_directory(args)
    automatron.ensure_automatron(args, installed=False)
    if args.install:
        for folder in dict.fromkeys(folder for folder, _ in apps):
            automatron.install(args, folder)

    os.makedirs(args.output, exist_ok=True)
    args.work = tempfile.mkdtemp(prefix="screenshots-")
    problem = close_apps(args)
    if problem is not None:
        automatron.fail(problem)
    failed = []
    for index, (folder, app_id) in enumerate(apps, 1):
        print(f"[{index}/{len(apps)}] {app_id} ...", end=" ", flush=True)
        problem = screenshot(args, folder, app_id, directory)
        if problem is None:
            print(os.path.join(args.output, f"{app_id}.png"), flush=True)
        else:
            print("FAILED", flush=True)
            print("\n".join(f"  {line}" for line in problem.splitlines()), flush=True)
            failed.append(app_id)
        problem = close_apps(args)
        if problem is not None:
            automatron.fail(f"{app_id} didn't stop, so the run stops: {problem}")

    shutil.rmtree(args.work, ignore_errors=True)
    print(f"{len(apps) - len(failed)}/{len(apps)} screenshots in {args.output}")
    if failed:
        print("failed: " + ", ".join(failed), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
