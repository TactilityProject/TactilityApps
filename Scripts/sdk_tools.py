"""Access to tt and the tools of the SDK that it uses, for the scripts in this folder."""

import os
import subprocess
import sys
from pathlib import Path

TT = Path(__file__).resolve().parent.parent / "tt.py"
PROGRAM_NAME = Path(sys.argv[0]).stem


def fail(message: str) -> None:
    print(f"{PROGRAM_NAME}: {message}", file=sys.stderr)
    sys.exit(2)


def tools_directory() -> str:
    """@return the tools folder of the SDK that tt uses for this repository: its SDK version, in TACTILITY_SDK_PATH when set"""
    result = subprocess.run([sys.executable, str(TT), "sdk"], capture_output=True, text=True, cwd=TT.parent)
    words = result.stdout.split()
    if result.returncode != 0 or not words or words[0] == "none":
        fail(f"can't find the SDK version: {(result.stdout + result.stderr).strip()}")
    root = os.environ.get("TACTILITY_SDK_PATH") or os.path.join(os.path.expanduser("~"), ".tactility")
    tools = os.path.join(os.path.abspath(root), "sdk", words[0], "tools")
    if not os.path.isdir(tools):
        fail(f"SDK tools not found in {tools}. Run any tt command first.")
    if not os.path.isfile(os.path.join(tools, "automatron.py")):
        fail(f"SDK {words[0]} has no 'tt automatron'. Run 'tt update-sdk'.")
    return tools


def install(folder: Path, platform: str, host: str) -> None:
    """Builds an app and installs it on the device"""
    print(f"install {folder.name}", flush=True)
    for arguments in (["app", "build", "-a", platform], ["app", "install", "-h", host]):
        result = subprocess.run([sys.executable, str(TT)] + arguments, cwd=folder, capture_output=True, text=True)
        if result.returncode != 0:
            print(result.stdout + result.stderr, file=sys.stderr)
            fail(f"{' '.join(arguments[:2])} failed for {folder.name}")
