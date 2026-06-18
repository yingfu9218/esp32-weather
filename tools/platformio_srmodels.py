"""Build ESP-SR model partition artifacts for PlatformIO builds."""

import csv
from pathlib import Path
import subprocess

Import("env")  # noqa: F821


def parse_size(value):
    text = value.strip().lower()
    if text.startswith("0x"):
        return int(text, 16)
    if text.endswith("k"):
        return int(text[:-1]) * 1024
    if text.endswith("m"):
        return int(text[:-1]) * 1024 * 1024
    return int(text)


def model_partition_offset():
    current = 0
    with Path("partitions.csv").open(newline="") as f:
        for row in csv.reader(line for line in f if not line.lstrip().startswith("#")):
            if len(row) < 5:
                continue
            name = row[0].strip()
            offset = row[3].strip()
            size = row[4].strip()
            if offset:
                current = int(offset, 16)
            if name == "model":
                return hex(current)
            current += parse_size(size)
    return "0xe10000"


def build_srmodels(source, target, env):
    build_dir = Path(env.subst("$BUILD_DIR"))
    if not (build_dir / "CMakeCache.txt").exists():
        return
    subprocess.check_call(["cmake", "--build", str(build_dir), "--target", "srmodels_bin"])


model_bin = Path(env.subst("$BUILD_DIR")) / "srmodels" / "srmodels.bin"
env.Append(UPLOADERFLAGS=[model_partition_offset(), str(model_bin)])
env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", build_srmodels)
env.AddPreAction("upload", build_srmodels)
