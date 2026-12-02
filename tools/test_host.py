#!/usr/bin/env python3
import argparse
from pathlib import Path
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description="Compile and run the existing Unity suites on Windows or Unix without a shell.")
    parser.add_argument("--cc", default=os.environ.get("HOST_CC", "gcc"))
    parser.add_argument("--unity", type=Path, default=Path("tests/vendor/Unity"))
    args = parser.parse_args()
    unity = args.unity.resolve()
    if not (unity / "src/unity.c").is_file():
        parser.error("Unity is absent. In the actual checkout run git submodule update --init --recursive, "
                     "or supply --unity pointing to an official Unity source directory.")
    build = ROOT / "tests/build/legacy"
    build.mkdir(parents=True, exist_ok=True)
    for path in (ROOT / "tests/build").rglob("*.gcda"):
        path.unlink()
    includes = [f"-I{unity / 'src'}", "-Ifirmware/Devices/Inc", "-Ifirmware/App/Inc",
                "-Ifirmware/Platform/Inc", "-Itests/support"]
    flags = ["-std=c11", "-O0", "-g", "-Wall", "-Wextra", "-Werror", "--coverage"]
    groups = {
        "devices": sorted(str(p.relative_to(ROOT)).replace("\\", "/")
                          for p in (ROOT / "firmware/Devices/Src").glob("*.c")) + [
            "tests/test_main.c", "tests/test_servo.c", "tests/test_backlight.c",
            "tests/test_photoresistor.c", "tests/test_button.c", "tests/test_camera.c",
            "tests/test_flash.c", "tests/support/fake_flash.c"],
        "app": ["firmware/Devices/Src/button.c", "firmware/App/Src/app.c",
                "firmware/App/Src/console.c", "firmware/App/Src/inspection.c",
                "firmware/App/Src/measurements.c",
                "firmware/App/Src/storage_work.c",
                "firmware/App/Src/inspection_services.c",
                "tests/test_app.c", "tests/support/app_fakes.c"],
        "inspection": ["firmware/App/Src/inspection.c", "tests/test_inspection.c"],
        "platform_uart": ["firmware/Platform/Src/platform_uart.c", "tests/test_platform_uart.c"],
        "button_exti": ["firmware/Devices/Src/button.c",
                        "firmware/Platform/Src/platform_buttons.c",
                        "firmware/Platform/Src/platform_motor.c", "tests/test_button_exti.c"],
    }
    groups["app_bars"] = groups["app"]
    groups["app_sim"] = [
        source for source in groups["app"]
        if source not in ("firmware/App/Src/inspection_services.c", "tests/test_app.c")
    ] + ["firmware/TestSupport/inspection_simulation.c", "tests/test_inspection_modes.c"]
    groups["camera_service"] = [
        "firmware/App/Src/camera_service.c", "firmware/App/Src/camera_work.c", "firmware/Devices/Src/ov5640.c",
        "tests/test_camera_service.c", "tests/support/camera_platform_fake.c",
        "tests/support/camera_sensor_fake.c",
    ]
    groups["ov5640_config"] = [
        "firmware/Devices/Src/ov5640.c", "tests/test_ov5640_config.c",
        "tests/support/camera_sensor_fake.c",
    ]
    groups["platform_camera"] = [
        "firmware/Platform/Src/platform_camera.c", "tests/test_platform_camera.c",
    ]
    unity_object = build / "unity.o"
    subprocess.run([args.cc, f"-I{unity / 'src'}", "-std=c11", "-O0", "-g", "-c",
                    str(unity / "src/unity.c"), "-o", str(unity_object)], cwd=ROOT, check=True)
    executables = []
    for group, sources in groups.items():
        objects = []
        for source in sources:
            obj = build / group / Path(source).with_suffix(".o")
            obj.parent.mkdir(parents=True, exist_ok=True)
            extra = []
            if source in ("firmware/App/Src/app.c", "firmware/App/Src/console.c",
                          "firmware/App/Src/measurements.c"):
                extra += ["-include", "tests/support/app_stdio.h"]
            if group in ("app", "app_bars"):
                extra += [f"-DCAMERA_DIAGNOSTIC_COLOR_BARS={int(group == 'app_bars')}"]
            if group == "app_sim":
                extra += ["-DINSPECTION_SIMULATION=1"]
            if group == "platform_camera":
                extra += ["-Itests/support/camera_hal"]
            if group == "camera_service":
                extra += ["-DINFERENCE_LIVE=1"]
            if group == "platform_uart":
                extra += ["-Itests/support/uart_hal"]
            if group == "button_exti":
                extra += ["-Itests/support/buttons_hal"]
            subprocess.run([args.cc, *includes, *flags, *extra, "-c", source, "-o", str(obj)],
                           cwd=ROOT, check=True)
            objects.append(str(obj))
        exe = build / (f"test_{group}" + (".exe" if os.name == "nt" else ""))
        subprocess.run([args.cc, *objects, str(unity_object), "--coverage", "-o", str(exe)],
                       cwd=ROOT, check=True)
        executables.append(exe)
    for exe in executables:
        subprocess.run([str(exe)], cwd=ROOT, check=True)
    subprocess.run([sys.executable, str(ROOT / "tools/test_storage.py"), "--cc", args.cc],
                   cwd=ROOT, check=True)
    for pattern in ("test_capture_frame.py", "test_camera_capture.py"):
        subprocess.run([sys.executable, "-B", "-m", "unittest", "discover",
                        "-s", "tests", "-p", pattern, "-v"], cwd=ROOT, check=True)


if __name__ == "__main__":
    main()
