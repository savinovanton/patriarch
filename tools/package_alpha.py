#!/usr/bin/env python3
"""Stage and zip a Windows portable build of Patriarch."""

from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path


RESOURCE_TREES = {
    "apps/spike/event-demo-data": "event-demo-data",
    "apps/spike/teaser-data": "teaser-data",
    "apps/spike/ui": "ui",
    "assets": "assets",
    "data": "data",
    "src/engine/shaders": "shaders",
}
NOTICE_FILES = ("LICENSE", "data-sources/geodata.manifest.json")
# Runtime dependencies of the x64-windows-static-md build, including RmlUi's SVG backend.
VCPKG_NOTICES = (
    "fmt", "freetype", "itlib", "libogg", "lunasvg", "opus", "opusfile", "plutovg",
    "rmlui", "robin-hood-hashing", "sdl3", "xxhash", "zstd",
)


def require_signature(path: Path, signature: bytes) -> None:
    with path.open("rb") as source:
        if source.read(len(signature)) != signature:
            raise ValueError(f"Invalid file signature: {path}")


def runtime_files(exe: Path) -> dict[Path, Path]:
    manifest = exe.with_name("patriarch-portable-runtime.txt")
    if not manifest.is_file():
        raise ValueError(f"Missing portable build manifest: {manifest}. Build with PATRIARCH_PORTABLE=ON.")
    lines = manifest.read_text(encoding="utf-8").splitlines()
    if len(lines) < 3 or lines[0] not in {"Release", "RelWithDebInfo"}:
        raise ValueError(f"Expected a Release or RelWithDebInfo portable build: {manifest}")
    dlls = [Path(line) for line in lines[2:] if line]
    dll_names = {dll.name.lower() for dll in dlls}
    if not {"msvcp140.dll", "vcruntime140.dll"}.issubset(dll_names):
        raise ValueError(f"Missing MSVC redistributable DLLs in {manifest}")
    if len(dll_names) != len(dlls) or any(not dll.is_absolute() or dll.suffix.lower() != ".dll" for dll in dlls):
        raise ValueError(f"Invalid MSVC redistributable DLL paths in {manifest}")
    share = Path(lines[1])
    if not share.is_absolute():
        raise ValueError(f"Missing vcpkg share directory in {manifest}")
    files = {Path(dll.name): dll for dll in dlls}
    for port in VCPKG_NOTICES:
        files[Path("licenses", "vcpkg", f"{port}.txt")] = share / port / "copyright"
    return files


def tracked_resources(repo: Path) -> dict[Path, Path]:
    result = subprocess.run(
        ["git", "ls-files", "-z", "--", *RESOURCE_TREES, *NOTICE_FILES],
        cwd=repo, check=True, stdout=subprocess.PIPE,
    )
    tracked = {Path(name) for name in result.stdout.decode("utf-8").split("\0") if name}
    files = {}
    for name in NOTICE_FILES:
        notice = Path(name)
        if notice not in tracked:
            raise ValueError(f"Missing tracked license or attribution file: {notice}")
        files[notice] = repo / notice
    for source_dir, target_dir in RESOURCE_TREES.items():
        source = Path(source_dir)
        found = [path for path in tracked if path.is_relative_to(source) and path != source]
        if not found:
            raise ValueError(f"No tracked runtime resources under {source}")
        for path in found:
            original = repo / path
            if original.is_symlink() or not original.resolve().is_relative_to(repo):
                raise ValueError(f"Runtime resource must be a regular file in the checkout: {path}")
            files[Path(target_dir) / path.relative_to(source)] = original
    return files


def write_zip(stage: Path, archive: Path, names: list[Path]) -> None:
    output = archive.open("xb")
    try:
        with output, zipfile.ZipFile(output, "w", compression=zipfile.ZIP_DEFLATED) as zipped:
            for name in names:
                zipped.write(stage / name, name.as_posix())
    except BaseException:
        archive.unlink()
        raise


def package(exe: Path, map_dir: Path, stage: Path, archive: Path, repo: Path) -> None:
    for output in (stage, archive):
        if output.exists() or output.is_symlink():
            raise FileExistsError(f"Output already exists: {output}")
    repo = repo.resolve()
    stage = stage.resolve()
    archive = archive.resolve()
    if archive.suffix.lower() != ".zip" or archive.is_relative_to(stage):
        raise ValueError("The ZIP output must be a .zip file outside the staging directory")

    require_signature(exe, b"MZ")
    files = tracked_resources(repo)
    files.update(runtime_files(exe))
    files[Path("PATRIARCH.exe")] = exe
    for name in ("physical.pmd", "provinces.pmd"):
        pmd = map_dir / name
        require_signature(pmd, b"PMD2")
        files[Path("map", name)] = pmd
    for source in files.values():
        if not source.is_file():
            raise FileNotFoundError(f"Required package file is missing: {source}")

    names = sorted(files, key=Path.as_posix)
    stage.mkdir(parents=True, exist_ok=False)
    try:
        for name in names:
            target = stage / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(files[name], target)
        archive.parent.mkdir(parents=True, exist_ok=True)
        write_zip(stage, archive, names)
    except BaseException:
        shutil.rmtree(stage)
        raise


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True, help="Release or RelWithDebInfo patriarch_spike.exe")
    parser.add_argument("--map-dir", type=Path, required=True, help="Directory with physical.pmd and provinces.pmd")
    parser.add_argument("--stage", type=Path, required=True, help="New staging directory")
    parser.add_argument("--zip", type=Path, required=True, help="New ZIP path outside the staging directory")
    args = parser.parse_args(argv)
    repo = Path(__file__).resolve().parents[1]
    try:
        package(args.exe, args.map_dir, args.stage, args.zip, repo)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"package_alpha: {error}", file=sys.stderr)
        return 1
    print(f"Portable package staged at {args.stage} and archived at {args.zip}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
