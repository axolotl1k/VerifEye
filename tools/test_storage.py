#!/usr/bin/env python3
import argparse
from pathlib import Path
import os
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description="Build and run LittleFS/Flash tests with no board, Unity or POSIX shell.")
    parser.add_argument("--cc", default=os.environ.get("HOST_CC", "gcc"))
    args = parser.parse_args()
    build = ROOT / "tests" / "build" / "storage"
    build.mkdir(parents=True, exist_ok=True)
    for path in build.glob("*.gcda"):
        path.unlink()
    exe = build / ("test_storage.exe" if os.name == "nt" else "test_storage")
    sources = ["firmware/Devices/Src/w25q64.c", "firmware/Devices/Src/flash_block.c",
               "firmware/App/Src/storage.c",
               "firmware/Platform/Src/platform_storage.c", "tests/test_storage.c",
               "tests/support/lab3/fake_nor.c", "firmware/ThirdParty/littlefs/lfs.c",
               "firmware/ThirdParty/littlefs/lfs_util.c"]
    subprocess.run([args.cc, "-std=c11", "-O0", "-g", "-Wall", "-Wextra", "-Werror", "--coverage",
                    "-DLFS_NO_MALLOC", "-DLFS_NO_DEBUG", "-DLFS_NO_WARN", "-DLFS_NO_ERROR",
                    "-Ifirmware/Devices/Inc", "-Ifirmware/App/Inc", "-Ifirmware/Platform/Inc", "-Itests/support/lab3",
                    "-Ifirmware/ThirdParty/littlefs", *sources, "-o", str(exe)],
                   cwd=ROOT, check=True)
    subprocess.run([str(exe)], cwd=ROOT, check=True)


if __name__ == "__main__":
    main()
