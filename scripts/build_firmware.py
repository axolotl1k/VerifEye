import argparse
import filecmp
import hashlib
import os
from pathlib import Path, PurePosixPath
import shutil
import subprocess
import tempfile

PROFILE = "lab5-qpc-integrated"
TARGET = "firmware-qpc-integrated"
ROOT = Path(__file__).resolve().parents[1]
CACHE = Path("/cache")
OUTPUT = Path("/artifacts")
SKIP = {
    PurePosixPath("firmware/build"),
    PurePosixPath("firmware/Middlewares/qpc/examples"),
    PurePosixPath("firmware/Middlewares/qpc/3rd_party"),
}


def source_entry(entry):
    name = PurePosixPath(entry.name)
    return None if name in SKIP or name.name == ".git" else entry


def source_files(directory):
    return {path.relative_to(directory) for path in directory.rglob("*") if path.is_file()}


def sync_sources(incoming, working, generated):
    files = source_files(incoming)
    previous = source_files(working)
    if previous - files:
        shutil.rmtree(working)
        if generated.exists():
            shutil.rmtree(generated)
    invalidate = False
    for path in sorted(files):
        source = incoming / path
        target = working / path
        if target.is_file() and filecmp.cmp(source, target, shallow=False):
            continue
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)
        invalidate |= path.name == "Makefile" or path.suffix == ".mk"
    if invalidate and generated.exists():
        shutil.rmtree(generated)


def export_artifacts(generated):
    artifacts = [generated / (TARGET + suffix) for suffix in (".hex", ".elf", ".map", ".bin")]
    artifacts.extend(generated.glob("*.su"))
    artifacts.append(generated / "qp_io_bsp.o")
    for source in artifacts:
        target = OUTPUT / source.name
        if target.is_file() and filecmp.cmp(source, target, shallow=False):
            continue
        with tempfile.NamedTemporaryFile(dir=OUTPUT, delete=False) as temp:
            temporary = Path(temp.name)
        try:
            shutil.copy2(source, temporary)
            temporary.replace(target)
        finally:
            temporary.unlink(missing_ok=True)


def run_in_container(action, jobs):
    import fcntl

    working = CACHE / "firmware"
    generated = CACHE / "objects" / PROFILE
    with (CACHE / "build.lock").open("w") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        if action == "clean":
            if generated.exists():
                shutil.rmtree(generated)
            for child in OUTPUT.iterdir():
                if child.is_dir() and not child.is_symlink():
                    shutil.rmtree(child)
                else:
                    child.unlink()
            return

        with tempfile.TemporaryDirectory(prefix="verifeye-source-") as staging:
            subprocess.run(["tar", "-xf", "-", "-C", staging], check=True)
            sync_sources(Path(staging) / "firmware", working, generated)
        generated.parent.mkdir(parents=True, exist_ok=True)
        build = working / "build"
        if not build.is_symlink():
            build.symlink_to(generated.parent, target_is_directory=True)
        subprocess.run(
            ["make", "-C", str(working), f"-j{jobs}", "all",
             "LAB5_QPC_INTEGRATED=1", "INFERENCE_LIVE=1"],
            check=True,
        )
        export_artifacts(generated)


def run_on_windows(action, image, jobs):
    output = ROOT / "firmware" / "build" / PROFILE
    if output.resolve() != output:
        raise SystemExit(f"Expected a regular build directory inside the checkout: {output}")
    output.mkdir(parents=True, exist_ok=True)

    inspection = subprocess.run(
        ["docker", "image", "inspect", "--format", "{{.Id}}", image],
        capture_output=True, text=True,
    )
    identity = inspection.stdout.strip() if inspection.returncode == 0 else image
    checkout = os.path.normcase(str(ROOT))
    cache_key = hashlib.sha256(f"{checkout}\n{identity}".encode()).hexdigest()[:16]
    docker = [
        "docker", "run", "--rm", "-i",
        "-v", f"verifeye-stm32-{cache_key}:/cache",
        "-v", f"{Path(__file__).resolve()}:/opt/verifeye/build_firmware.py:ro",
        "-v", f"{output}:/artifacts",
        image, "python3", "/opt/verifeye/build_firmware.py", action, image, str(jobs), "--container",
    ]
    if action == "clean":
        subprocess.run(docker, check=True)
        return

    import tarfile

    print(f"Building VerifEye in Docker with {jobs} jobs", flush=True)
    with tempfile.TemporaryFile() as sources:
        with tarfile.open(fileobj=sources, mode="w", format=tarfile.PAX_FORMAT) as archive:
            archive.add(ROOT / "firmware", arcname="firmware", filter=source_entry)
        sources.seek(0)
        subprocess.run(docker, stdin=sources, check=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("action", choices=("build", "clean"))
    parser.add_argument("image")
    parser.add_argument("jobs", type=int)
    parser.add_argument("--container", action="store_true")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("BUILD_JOBS must be a positive integer")
    try:
        if args.container:
            run_in_container(args.action, args.jobs)
        else:
            run_on_windows(args.action, args.image, args.jobs)
    except subprocess.CalledProcessError as error:
        raise SystemExit(error.returncode) from error


if __name__ == "__main__":
    main()
