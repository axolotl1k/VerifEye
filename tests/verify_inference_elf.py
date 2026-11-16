"""Run the linked diagnostic entry point in a Thumb emulator (pip install unicorn pyelftools)."""
import argparse
import hashlib
import json
from pathlib import Path
import struct

from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_PROT_READ, UC_PROT_EXEC, UC_HOOK_CODE, UC_HOOK_MEM_WRITE
from unicorn.arm_const import (UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC, UC_ARM_REG_LR,
                               UC_ARM_REG_PC, UC_ARM_REG_SP, UC_CPU_ARM_MAX)

ROOT = Path(__file__).resolve().parents[1] / "firmware/AI/model"
FLASH, SRAM = 0x08000000, 0x20000000


def verify(elf, dcache):
    manifest = json.loads((ROOT / "manifest.json").read_text())
    symbols = {s.name: s for s in elf.get_section_by_name(".symtab").iter_symbols()}
    assert elf.header["e_flags"] & 0x400, "expected an ARM hard-float ELF"
    cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    # The generic core supports the M7 binary's DSP and double-precision FPv5 instructions.
    cpu.ctl_set_cpu_model(UC_CPU_ARM_MAX)
    cpu.mem_map(FLASH, 2 << 20)
    cpu.mem_map(SRAM, 512 << 10)
    cpu.mem_map(0xe0000000, 1 << 20)  # DWT registers, without physical timing
    for segment in elf.iter_segments():
        if segment["p_type"] == "PT_LOAD" and segment["p_filesz"]:
            cpu.mem_write(segment["p_vaddr"], segment.data())

    def address(name):
        return symbols[name]["st_value"]

    def blob(name, path):
        sym = symbols[name]
        addr, size = sym["st_value"], sym["st_size"]
        assert FLASH <= addr < addr + size <= FLASH + (2 << 20) and addr % 16 == 0
        value = bytes(cpu.mem_read(addr, size))
        assert elf.get_section(sym["st_shndx"]).name == ".rodata"
        assert hashlib.sha256(value).hexdigest() == manifest["artifacts"][path]["sha256"]
        return value

    blob("ai_model", "model_int8.tflite")
    # Bypass serial output only. Interpreter, kernels, comparisons and App run from the ELF.
    for name in ("printf", "fflush"):
        cpu.mem_write(address(name) & ~1, b"\x70\x47")  # bx lr
    cpu.mem_write(0xe000ed14, struct.pack("<I", (1 << 17) | (dcache << 16)))
    cleaned_lines = []

    def record_clean(cpu, access, addr, size, value, data):
        cleaned_lines.append(value)

    cpu.hook_add(UC_HOOK_MEM_WRITE, record_clean, begin=0xe000ef68, end=0xe000ef68)  # DCCMVAC
    # Synthetic cycle increments exercise the summary arithmetic, including counter wrap.
    durations = (900, 500, 200, 600, 100, 300)
    calls = 0
    cycles = 0xffffff00
    counter = 0xe0001004
    cpu.mem_write(counter, struct.pack("<I", cycles))

    def advance_counter(cpu, pc, size, data):
        nonlocal calls, cycles
        cycles = (cycles + durations[calls % len(durations)]) & 0xffffffff
        calls += 1
        cpu.mem_write(counter, struct.pack("<I", cycles))

    invoke = address("ai_invoke") & ~1
    cpu.hook_add(UC_HOOK_CODE, advance_counter, begin=invoke, end=invoke)
    cpu.mem_protect(FLASH, 2 << 20, UC_PROT_READ | UC_PROT_EXEC)
    cpu.reg_write(UC_ARM_REG_C1_C0_2, 0xf << 20)
    cpu.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
    cpu.reg_write(UC_ARM_REG_SP, address("_estack"))
    end = FLASH + (2 << 20) - 16
    cpu.reg_write(UC_ARM_REG_LR, end | 1)
    cpu.emu_start(address("inference_diagnostic_run") | 1, end, timeout=120_000_000)
    assert cpu.reg_read(UC_ARM_REG_PC) == end, "diagnostic did not return"

    # Resolve the compiler's struct layout, including enum widths, from the debug information.
    dwarf = elf.get_dwarf_info()
    variable = next(d for cu in dwarf.iter_CUs() for d in cu.iter_DIEs()
                    if d.tag == "DW_TAG_variable" and "DW_AT_name" in d.attributes
                    and d.attributes["DW_AT_name"].value == b"g_inference_debug")
    def type_of(d):
        d = d.get_DIE_from_attribute("DW_AT_type")
        while d.tag in ("DW_TAG_typedef", "DW_TAG_const_type", "DW_TAG_volatile_type"):
            d = d.get_DIE_from_attribute("DW_AT_type")
        return d

    def fields(d):
        return {f.attributes["DW_AT_name"].value.decode(): f for f in d.iter_children()
                if f.tag == "DW_TAG_member"}

    def field(base, f):
        offset = f.attributes["DW_AT_data_member_location"].value
        if isinstance(offset, list):  # DWARF2 DW_OP_plus_uconst
            from elftools.dwarf.dwarf_expr import DWARFExprParser
            op, = DWARFExprParser(dwarf.structs).parse_expr(offset)
            assert op.op_name == "DW_OP_plus_uconst"
            offset = op.args[0]
        return base + offset

    def integer(base, f):
        return int.from_bytes(cpu.mem_read(field(base, f), type_of(f).attributes["DW_AT_byte_size"].value),
                              "little")

    assert calls == 24
    debug = address("g_inference_debug")
    assert debug % 32 == 0
    lines = range(debug, debug + symbols["g_inference_debug"]["st_size"], 32)
    assert cleaned_lines == (list(lines) if dcache else [])
    report = fields(type_of(variable))
    setup = fields(type_of(report["setup"]))
    base = field(debug, report["setup"])
    assert integer(base, setup["init"]) == integer(base, setup["allocation"]) == 1
    print("arena_used_bytes", integer(base, setup["arena_used"]))
    assert integer(base, setup["icache"]) == 1 and integer(base, setup["dcache"]) == dcache
    timing_type = type_of(type_of(report["timing"]))
    case_type = type_of(type_of(report["cases"]))
    members = fields(case_type)
    for i, case in enumerate(manifest["reference_suite"]):
        timing = field(debug, report["timing"]) + i * timing_type.attributes["DW_AT_byte_size"].value
        assert integer(timing, fields(timing_type)["attempts"]) == 6
        for key, value in (("initial_cycles", 900), ("min_cycles", 100),
                           ("avg_cycles", 340), ("max_cycles", 600)):
            assert integer(timing, fields(timing_type)[key]) == value
        blob(f"ai_input_{i}", case["input"])
        expected = struct.unpack("16b", blob(f"ai_expected_{i}", case["output"]))
        base = field(debug, report["cases"]) + i * case_type.attributes["DW_AT_byte_size"].value
        scores = struct.unpack("16b", cpu.mem_read(field(base, members["scores"]), 16))
        top = integer(base, members["predicted_id"])
        name_pointer = int.from_bytes(cpu.mem_read(field(base, members["predicted_name"]), 4), "little")
        name = bytes(cpu.mem_read(name_pointer, 32)).split(b"\0", 1)[0].decode()
        diff = max(abs(a - b) for a, b in zip(scores, expected))
        print(case["class_name"], top, list(scores), "max_abs_diff", diff)
        assert integer(base, members["invoke"]) == 1
        assert top == integer(base, members["expected_id"]) == case["class_id"]
        assert name == case["class_name"]
        assert diff == integer(base, members["max_abs_difference"]) == 0
    assert all(integer(debug, report[key]) == 4 for key in ("completed", "matching_classes", "exact_outputs"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--dcache", type=int, choices=(0, 1), default=0, help="synthetic CCR.DC bit")
    args = parser.parse_args()
    with args.elf.open("rb") as stream:
        verify(ELFFile(stream), args.dcache)
