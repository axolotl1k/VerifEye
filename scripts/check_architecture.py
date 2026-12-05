#!/usr/bin/env python3
"""Check literal includes and direct HAL access in App and Devices."""
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
FIRMWARE = ROOT / "firmware"
INCLUDE = re.compile(r'^\s*#\s*include\s*[<"]([^">]+)[">]', re.MULTILINE)
COMMENTS = re.compile(r'/\*.*?\*/|//[^\n]*', re.DOTALL)
HAL_ACCESS = re.compile(r'\b(?:HAL_\w+|__HAL_\w+)\b')
QP_BLOCKING = re.compile(
    r'\b(?:[vxu]x?Task\w*|ulTask\w*|xQueue\w*|xSemaphore\w*|'
    r'xEventGroup\w*|vPort\w*|HAL_Delay|HAL_\w+_PollFor\w*)\s*\('
)
HEADERS = {}
FB_INCLUDE = FIRMWARE / "AI/vendor/flatbuffers/include"
QPC = FIRMWARE / "Middlewares/qpc"
QPC_INCLUDE_DIRS = (QPC / "include", QPC / "ports/freertos")
for header in FIRMWARE.rglob("*.h"):
    HEADERS.setdefault(header.relative_to(FIRMWARE).as_posix(), [header.resolve()])
    # QP/C example projects contain their own app.h; only the selected port and
    # public include directory are on the firmware's compiler search path.
    if header.is_relative_to(QPC) and not any(header.is_relative_to(root) for root in QPC_INCLUDE_DIRS):
        continue
    # FlatBuffers exports names such as <flatbuffers/string.h>, alongside libc's <string.h>.
    name = header.relative_to(FB_INCLUDE).as_posix() if header.is_relative_to(FB_INCLUDE) else header.name
    HEADERS.setdefault(name, []).append(header.resolve())


def source(path):
    text = path.read_text(encoding="utf-8-sig")
    return COMMENTS.sub(lambda m: "\n" * m.group(0).count("\n"), text)


def forbidden(path, layer):
    parts = path.relative_to(FIRMWARE).parts
    allowed = {"App", "Devices", "Platform"} if layer == "App" else {"Devices"}
    return not parts or parts[0] not in allowed


def check_includes(path, layer, visited, chain):
    path = path.resolve()
    if path in visited:
        return []
    visited.add(path)
    errors = []
    for match in INCLUDE.finditer(source(path)):
        name = match.group(1)
        local = (path.parent / name).resolve()
        candidates = [local] if local.is_file() else HEADERS.get(name, HEADERS.get(Path(name).name, []))
        for target in candidates:
            if not target.is_relative_to(FIRMWARE):
                errors.append(f"{chain} -> {name}: include outside firmware")
            elif forbidden(target, layer):
                errors.append(f"{chain} -> {target.relative_to(ROOT)}: forbidden {layer} dependency")
            else:
                errors.extend(check_includes(target, layer, visited,
                              f"{chain} -> {target.relative_to(ROOT)}"))
        if not candidates and (Path(name).name.startswith("stm32") or "hal" in name.lower()):
            errors.append(f"{chain} -> {name}: HAL/vendor include")
    return errors


def main():
    errors = []
    count = 0
    for layer in ("App", "Devices"):
        files = sorted(p for p in (FIRMWARE / layer).rglob("*")
                       if p.suffix in {".c", ".h"})
        if not files:
            errors.append(f"No source files found for {layer}")
        for path in files:
            count += 1
            text = source(path)
            for match in HAL_ACCESS.finditer(text):
                line = text.count("\n", 0, match.start()) + 1
                errors.append(f"{path.relative_to(ROOT)}:{line}: direct HAL access {match.group(0)}")
            errors.extend(check_includes(path, layer, set(), str(path.relative_to(ROOT))))
    qp_files = sorted((FIRMWARE / "QP" / "Src").glob("*.c"))
    for path in qp_files:
        if path.name == "qp_board.c" or path.name.endswith("_bsp.c"):
            continue
        code = source(path)
        for match in QP_BLOCKING.finditer(code):
            line = code.count("\n", 0, match.start()) + 1
            errors.append(f"{path.relative_to(ROOT)}:{line}: direct RTOS or blocking HAL call")
    if errors:
        print("Architecture check FAILED:")
        print("\n".join(sorted(set(errors))))
        return 1
    print(f"Architecture check PASS: {count} App/Devices files; no forbidden dependencies")
    if qp_files:
        print("QP active-object source check PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
