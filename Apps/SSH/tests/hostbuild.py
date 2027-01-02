# SPDX-License-Identifier: GPL-3.0-or-later
"""Compiles one of the app's binaries for the host, with the stand-in headers in tests/host/."""
import glob, os, subprocess

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

def build(name, out_dir):
    tp = f"{ROOT}/shared/third_party"
    inc = [f"-I{ROOT}/tests/host", f"-I{ROOT}/shared", f"-I{tp}/monocypher"]
    flags = ["-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"]
    objects = []
    for source in glob.glob(f"{tp}/*/*.c"):
        obj = os.path.join(out_dir, os.path.basename(source) + ".o")
        subprocess.run(["gcc", *flags, *inc, "-c", source, "-o", obj], check=True)
        objects.append(obj)
    sources = glob.glob(f"{ROOT}/shared/*.cpp") + glob.glob(f"{ROOT}/{name}/main/Source/*.cpp")
    binary = os.path.join(out_dir, name)
    subprocess.run(["g++", "-std=c++20", "-Wall", "-Wextra", "-Wno-unused-parameter", *flags, *inc, *sources, *objects, "-lcrypto", "-o", binary], check=True)
    return binary
