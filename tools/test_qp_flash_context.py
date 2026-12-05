"""Exercise the compiled Cortex-M7 continuation with optional Unicorn 2."""

import argparse
import struct
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory

from unicorn import UC_ARCH_ARM, UC_MODE_MCLASS, UC_MODE_THUMB, Uc, UcError
from unicorn.arm_const import (
    UC_ARM_REG_C1_C0_2,
    UC_ARM_REG_CONTROL,
    UC_ARM_REG_D8,
    UC_ARM_REG_LR,
    UC_ARM_REG_PC,
    UC_ARM_REG_PSP,
    UC_ARM_REG_R0,
    UC_ARM_REG_R1,
    UC_ARM_REG_R4,
    UC_ARM_REG_SP,
    UC_CPU_ARM_CORTEX_M7,
)


def extract(objcopy, source, function, output_dir):
    output = output_dir / f"{function}.bin"
    subprocess.run([objcopy, "-O", "binary", "-j", f".text.{function}", source, output], check=True)
    return output.read_bytes()


def check(init, switch):
    code, ram = 0x08000000, 0x20000000
    initialize, exchange = code, code + 0x100
    dispatch_return, worker_return = code + 0x800, code + 0x900
    dispatch_top, worker_top = ram + 0x3000, ram + 0x1800
    dispatch_save, worker_save = ram + 0x20, ram + 0x24

    cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M7)
    cpu.mem_map(code, 0x1000)
    cpu.mem_map(ram, 0x4000)
    cpu.mem_write(initialize, init)
    cpu.mem_write(exchange, switch)
    cpu.reg_write(UC_ARM_REG_C1_C0_2, 0x00F00000)
    cpu.reg_write(UC_ARM_REG_PSP, dispatch_top)
    cpu.reg_write(UC_ARM_REG_CONTROL, 2)
    def set_regs(core, fpu):
        for register, value in zip(range(UC_ARM_REG_R4, UC_ARM_REG_R4 + 8), core):
            cpu.reg_write(register, value)
        for register, value in zip(range(UC_ARM_REG_D8, UC_ARM_REG_D8 + 8), fpu):
            cpu.reg_write(register, value)

    def assert_regs(core, fpu):
        assert tuple(cpu.reg_read(UC_ARM_REG_R4 + i) for i in range(8)) == core
        assert tuple(cpu.reg_read(UC_ARM_REG_D8 + i) for i in range(8)) == fpu

    def run(address, arg0, arg1, link, expected_pc):
        cpu.reg_write(UC_ARM_REG_R0, arg0)
        cpu.reg_write(UC_ARM_REG_R1, arg1)
        cpu.reg_write(UC_ARM_REG_LR, link | 1)
        try:
            cpu.emu_start(address | 1, expected_pc, count=512)
        except UcError as error:
            raise RuntimeError(
                f"PC=0x{cpu.reg_read(UC_ARM_REG_PC):08x}, SP=0x{cpu.reg_read(UC_ARM_REG_SP):08x}"
            ) from error
        assert cpu.reg_read(UC_ARM_REG_PC) == expected_pc

    def saved(address):
        return struct.unpack("<I", cpu.mem_read(address, 4))[0]

    run(initialize, worker_top, worker_return | 1, dispatch_return, dispatch_return)
    worker_sp = cpu.reg_read(UC_ARM_REG_R0)
    assert worker_sp == worker_top - 100
    assert saved(worker_sp + 32) == (worker_return | 1)
    worker_core = worker_vfp = (0,) * 8
    for iteration in range(32):
        dispatch_core = tuple(0x12300000 + iteration * 8 + i for i in range(8))
        dispatch_vfp = tuple(0x4120000010000000 + iteration * 8 + i for i in range(8))
        set_regs(dispatch_core, dispatch_vfp)
        run(exchange, dispatch_save, worker_sp, dispatch_return, worker_return)
        assert cpu.reg_read(UC_ARM_REG_SP) == worker_top
        assert cpu.reg_read(UC_ARM_REG_PSP) == worker_top
        assert_regs(worker_core, worker_vfp)
        worker_core = tuple(0xABC00000 + iteration * 8 + i for i in range(8))
        worker_vfp = tuple(0x4040000010000000 + iteration * 8 + i for i in range(8))
        set_regs(worker_core, worker_vfp)
        run(exchange, worker_save, saved(dispatch_save), worker_return, dispatch_return)
        assert cpu.reg_read(UC_ARM_REG_SP) == dispatch_top
        assert cpu.reg_read(UC_ARM_REG_PSP) == dispatch_top
        assert_regs(dispatch_core, dispatch_vfp)
        worker_sp = saved(worker_save)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("object", type=Path, help="qp_io_bsp.o from either Lab 5 QP/C image")
    parser.add_argument("--objcopy", default="arm-none-eabi-objcopy")
    args = parser.parse_args()
    with TemporaryDirectory() as temp:
        output_dir = Path(temp)
        check(extract(args.objcopy, args.object, "qp_io_flash_context", output_dir),
              extract(args.objcopy, args.object, "qp_io_flash_switch", output_dir))
    print("PASS: 32 Cortex-M7 PSP round trips preserve r4-r11 and d8-d15")


if __name__ == "__main__":
    main()
