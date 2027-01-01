#!/usr/bin/env python3
"""Package and verify the explicitly inventoried optimized MSVC logic inputs."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import tempfile


CONFIGURATION = "RelWithDebInfo"
INVENTORY = f"logic-inputs-{CONFIGURATION}.txt"
RECEIPT = "logic-inputs-receipt.json"
MANIFEST = "manifest.json"
SHA256 = re.compile(r"[0-9a-f]{64}")
REVISION = re.compile(r"[0-9a-f]{40,64}")
IDENTITY = re.compile(r"[A-Za-z0-9][A-Za-z0-9_.-]{0,127}")


def digest(path: Path) -> str:
    result = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            result.update(block)
    return result.hexdigest()


def no_links(path: Path, *, allow_missing: bool = False) -> None:
    """Reject symlinks and Windows junctions, including parent directories."""
    for candidate in (path, *path.parents):
        try:
            info = candidate.lstat()
        except FileNotFoundError:
            if allow_missing:
                continue
            raise
        if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & 0x400:
            raise ValueError(f"links/reparse points are not allowed: {candidate}")


def regular(path: Path) -> None:
    no_links(path)
    if not path.is_file():
        raise ValueError(f"not a regular input file: {path}")


def read_json(path: Path) -> dict:
    def unique(pairs):
        result = {}
        for key, value in pairs:
            if key in result:
                raise ValueError(f"duplicate JSON key: {key}")
            result[key] = value
        return result

    regular(path)
    if path.stat().st_size > 8 * 1024 * 1024:
        raise ValueError("input manifest is too large")
    value = json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=unique)
    if not isinstance(value, dict):
        raise ValueError("input manifest must be an object")
    return value


def write_json(path: Path, value: dict) -> None:
    no_links(path, allow_missing=True)
    with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=path.parent, delete=False) as stream:
        temporary = Path(stream.name)
        stream.write(json.dumps(value, indent=2, sort_keys=True) + "\n")
    try:
        os.replace(temporary, path)
    finally:
        temporary.unlink(missing_ok=True)


def revision(source_dir: Path) -> str:
    return subprocess.check_output(
        ["git", "rev-parse", "--verify", "HEAD"], cwd=source_dir, text=True).strip()


def inventory(build_dir: Path) -> dict:
    build_dir = build_dir.absolute()
    path = build_dir / INVENTORY
    regular(path)
    fields = {}
    settings = {}
    file_rows = []
    for line in path.read_text(encoding="utf-8").splitlines():
        key, separator, value = line.partition("=")
        if not separator:
            raise ValueError(f"invalid inventory line: {line!r}")
        if key == "setting":
            name, separator, value = value.partition("|")
            if not separator or name in settings:
                raise ValueError(f"invalid/duplicate setting: {name}")
            settings[name] = value
        elif key == "file":
            row = value.split("|", 2)
            if len(row) != 3 or not all(row):
                raise ValueError("invalid inventory file row")
            file_rows.append(row)
        elif key in {"schema", "configuration", "source_dir", "build_dir", "package_dir", "compiler_path"}:
            if key in fields:
                raise ValueError(f"duplicate inventory field: {key}")
            fields[key] = value
        else:
            raise ValueError(f"unknown inventory field: {key}")
    if set(fields) != {"schema", "configuration", "source_dir", "build_dir", "package_dir", "compiler_path"}:
        raise ValueError("incomplete inventory identity")
    if fields["schema"] != "1" or fields["configuration"] != CONFIGURATION:
        raise ValueError("only RelWithDebInfo shared inputs are supported")
    if Path(fields["build_dir"]).resolve() != build_dir.resolve():
        raise ValueError("inventory belongs to a different build directory")
    if settings.get("CMAKE_CXX_COMPILER_ID") != "MSVC":
        raise ValueError("shared inputs require MSVC")
    if not settings.get("CMAKE_CXX_COMPILER_VERSION"):
        raise ValueError("missing actual compiler version")
    if (settings.get("CMAKE_GENERATOR") != "Visual Studio 17 2022"
            or settings.get("CMAKE_GENERATOR_PLATFORM") != "x64"):
        raise ValueError("shared inputs require MSVC 2022 x64")
    flags = settings.get("CMAKE_CXX_FLAGS", "") + " " + settings.get("CMAKE_CXX_FLAGS_RELWITHDEBINFO", "")
    if "/O2" not in flags.split():
        raise ValueError("shared inputs require the ordinary /O2 optimization")
    if ("/Zi" not in flags.split()
            and settings.get("patriarch_tests.MSVC_DEBUG_INFORMATION_FORMAT") != "ProgramDatabase"):
        raise ValueError("shared inputs require /Zi compiler debug information")

    roots = [(str(build_dir).replace("\\", "/").rstrip("/"), "@BUILD@"),
             (fields["source_dir"].replace("\\", "/").rstrip("/"), "@SOURCE@")]
    if fields["package_dir"]:
        roots.insert(0, (fields["package_dir"].replace("\\", "/").rstrip("/"), "@PACKAGES@"))
    roots.sort(key=lambda root: len(root[0]), reverse=True)

    def normalize(value: str) -> str:
        value = value.replace("\\", "/")
        for root, token in roots:
            value = re.sub(re.escape(root) + r"(?=/|[;\"|]|$)", lambda match: token,
                           value, flags=re.IGNORECASE if os.name == "nt" else 0)
        # CMake's private directory-scope IDs are regenerated for each checkout.
        return re.sub(r"::@(?:\([0-9a-f]+\))?", "", value)

    files = {}
    for kind, target, filename in file_rows:
        if kind not in {"library", "object", "pdb"}:
            raise ValueError(f"unsupported input kind: {kind}")
        filename = Path(filename)
        if not filename.is_absolute() or ".." in filename.parts:
            raise ValueError(f"invalid local input path: {filename}")
        normalized = normalize(str(filename))
        if not normalized.startswith(("@BUILD@/", "@PACKAGES@/", "@SOURCE@/")):
            # Imported libraries outside the build are checked in place on restore.
            if kind != "library":
                raise ValueError(f"non-library input outside known roots: {filename}")
            normalized = "@EXTERNAL@/" + filename.name
        name = f"{kind}|{target}|{normalized}"
        if name in files:
            raise ValueError(f"duplicate inventory file: {name}")
        files[name] = filename
    if (not files or not any(name.startswith("object|") for name in files)
            or not any(name.startswith("pdb|") for name in files)):
        raise ValueError("incomplete common library/object/debug inventory")
    compiler = Path(fields["compiler_path"])
    regular(compiler)
    return {"build_dir": build_dir, "source_dir": Path(fields["source_dir"]),
            "settings": {key: normalize(value) for key, value in sorted(settings.items())},
            "compiler_sha256": digest(compiler), "files": files}


def metadata(local: dict, expected_revision: str, identity: str) -> dict:
    if (not isinstance(expected_revision, str) or not isinstance(identity, str)
            or not REVISION.fullmatch(expected_revision) or not IDENTITY.fullmatch(identity)):
        raise ValueError("invalid revision or producer identity")
    if revision(local["source_dir"]) != expected_revision:
        raise ValueError("checkout revision differs from the requested inputs revision")
    return {"schema": 1, "configuration": CONFIGURATION, "revision": expected_revision,
            "identity": identity, "compiler_sha256": local["compiler_sha256"],
            "settings": local["settings"]}


def validate(manifest: dict, local: dict, expected_revision: str, identity: str) -> None:
    expected = metadata(local, expected_revision, identity)
    if set(manifest) != set(expected) | {"files"}:
        raise ValueError("invalid shared-input manifest fields")
    for key, value in expected.items():
        if manifest.get(key) != value:
            raise ValueError(f"shared-input identity/settings mismatch: {key}")
    files = manifest["files"]
    if not isinstance(files, dict) or set(files) != set(local["files"]):
        raise ValueError("shared-input file inventory is incomplete or from a different build")
    for name, info in files.items():
        if not isinstance(info, dict) or set(info) != {"size", "sha256"}:
            raise ValueError(f"invalid input metadata: {name}")
        if (type(info["size"]) is not int or info["size"] <= 0
                or not isinstance(info["sha256"], str) or not SHA256.fullmatch(info["sha256"])):
            raise ValueError(f"invalid input size/digest: {name}")


def check_file(path: Path, info: dict) -> None:
    regular(path)
    if path.stat().st_size != info["size"] or digest(path) != info["sha256"]:
        raise ValueError(f"shared input missing/corrupt/mixed: {path}")


def payload(artifact_dir: Path, index: int) -> Path:
    # Artifact metadata never chooses a source or destination filesystem path.
    return artifact_dir / "files" / f"{index:05d}.bin"


def stage_input(name: str, source: Path, destination: Path) -> None:
    # Each runner only reads these completed build outputs after staging.
    # Never alias the checkout or a package installation into a writable payload.
    if name.split("|", 2)[2].startswith("@BUILD@/"):
        try:
            os.link(source, destination)
            return
        except FileExistsError:
            raise
        except OSError:
            pass  # Separate volumes and filesystems without hard links.
    with source.open("rb") as reader, destination.open("xb") as writer:
        shutil.copyfileobj(reader, writer)


def pack(build_dir: Path, artifact_dir: Path, expected_revision: str, identity: str) -> None:
    local = inventory(build_dir)
    manifest = metadata(local, expected_revision, identity)
    manifest["files"] = {}
    no_links(artifact_dir, allow_missing=True)
    if artifact_dir.exists() and any(artifact_dir.iterdir()):
        raise ValueError("artifact directory must be empty")
    artifact_dir.mkdir(parents=True, exist_ok=True)
    (artifact_dir / "files").mkdir()
    for index, (name, path) in enumerate(sorted(local["files"].items())):
        regular(path)
        info = {"size": path.stat().st_size, "sha256": digest(path)}
        if info["size"] <= 0:
            raise ValueError(f"empty shared input: {path}")
        stage_input(name, path, payload(artifact_dir, index))
        check_file(payload(artifact_dir, index), info)
        manifest["files"][name] = info
    write_json(artifact_dir / MANIFEST, manifest)
    print(f"Packed {len(manifest['files'])} verified {CONFIGURATION} inputs.")


def restore(build_dir: Path, artifact_dir: Path, expected_revision: str, identity: str) -> None:
    local = inventory(build_dir)
    manifest = read_json(artifact_dir / MANIFEST)
    validate(manifest, local, expected_revision, identity)
    expected_payloads = {f"{index:05d}.bin" for index in range(len(local["files"]))}
    if ({path.name for path in artifact_dir.iterdir()} != {MANIFEST, "files"}
            or {path.name for path in (artifact_dir / "files").iterdir()} != expected_payloads):
        raise ValueError("unexpected/missing artifact payload files")
    ordered = sorted(local["files"].items())
    # Validate the entire artifact before writing any consumer outputs.
    for index, (name, _) in enumerate(ordered):
        check_file(payload(artifact_dir, index), manifest["files"][name])
    for index, (name, destination) in enumerate(ordered):
        info = manifest["files"][name]
        try:
            destination.relative_to(local["build_dir"])
        except ValueError:
            # Never overwrite a shared external package installation.
            check_file(destination, info)
            continue
        no_links(destination, allow_missing=True)
        destination.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=destination.parent) as scratch:
            temporary = Path(scratch) / "input.bin"
            stage_input(name, payload(artifact_dir, index), temporary)
            check_file(temporary, info)
            os.replace(temporary, destination)
    write_json(local["build_dir"] / RECEIPT, manifest)
    print(f"Restored {len(ordered)} verified {CONFIGURATION} inputs.")


def verify(build_dir: Path) -> None:
    local = inventory(build_dir)
    manifest = read_json(local["build_dir"] / RECEIPT)
    validate(manifest, local, manifest.get("revision", ""), manifest.get("identity", ""))
    for name, path in local["files"].items():
        check_file(path, manifest["files"][name])
    print(f"Verified {len(local['files'])} shared logic inputs before compiling tests.")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("pack", "restore", "verify"))
    parser.add_argument("--build-dir", type=Path, required=True)
    parser.add_argument("--artifact-dir", type=Path)
    parser.add_argument("--revision")
    parser.add_argument("--identity")
    args = parser.parse_args()
    try:
        if args.command == "verify":
            verify(args.build_dir)
        else:
            if args.artifact_dir is None or args.revision is None or args.identity is None:
                raise ValueError("pack/restore require --artifact-dir, --revision and --identity")
            function = pack if args.command == "pack" else restore
            function(args.build_dir, args.artifact_dir, args.revision, args.identity)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"logic_inputs: {error}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
