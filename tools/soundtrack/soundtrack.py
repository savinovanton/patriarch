"""Generate and render Patriarch's experimental soundtrack outside the engine."""

import argparse
from hashlib import sha1, sha256
import json
from pathlib import Path
import subprocess
from tempfile import NamedTemporaryFile, TemporaryDirectory
import time
from urllib.parse import quote
from urllib.request import urlopen

import score
import score_weight_of_the_crown
import score_weight_of_the_crown_live
from midi import write_midi
from render import render, timeline


MANIFEST = Path(__file__).with_name("sample-bank.json")
DEFAULT_OUT = Path("out/soundtrack")
IMPULSES = Path(__file__).with_name("impulse-responses.json")
DEFAULT_PIECE = score.SLUG
PIECES = {piece.SLUG: piece for piece in (score, score_weight_of_the_crown)}
# Optional second passes of a piece: (piece slug, variant) -> module with its own SLUG.
VARIANTS = {(score_weight_of_the_crown.SLUG, "live"): score_weight_of_the_crown_live}


def piece_entries(manifest, piece):
    # Only the sample families a piece plays are fetched, verified and loaded.
    families = {part.family for part in piece.PARTS} | set(getattr(piece, "EXTRA_FAMILIES", ()))
    return [entry for entry in manifest if entry["family"] in families]


def verify_sample(data, entry):
    header = f"blob {len(data)}\0".encode("ascii")
    if sha1(header + data).hexdigest() != entry["git_blob"]:
        raise ValueError(f"Git blob checksum mismatch for {entry['file']}")
    if sha256(data).hexdigest() != entry["sha256"]:
        raise ValueError(f"SHA-256 mismatch for {entry['file']}")


def verify_bank(entries, sample_dir):
    for entry in entries:
        path = sample_dir / entry["file"]
        if not path.is_file():
            raise ValueError(f"Missing sample: {path}. Run 'fetch' first.")
        verify_sample(path.read_bytes(), entry)


def fetch(entries, sample_dir):
    sample_dir.mkdir(parents=True, exist_ok=True)
    for entry in entries:
        target = sample_dir / entry["file"]
        if target.is_file():
            verify_sample(target.read_bytes(), entry)
            print(f"Verified cached {target.name}", flush=True)
            continue
        url = f"https://raw.githubusercontent.com/{entry['repo']}/{entry['ref']}/{quote(entry['source'])}"
        with urlopen(url, timeout=30) as response:
            data = response.read()
        verify_sample(data, entry)
        with NamedTemporaryFile(dir=sample_dir, suffix=".part", delete=False) as pending:
            temporary = Path(pending.name)
            pending.write(data)
        try:
            temporary.replace(target)
        finally:
            temporary.unlink(missing_ok=True)
        print(f"Downloaded {target.name}", flush=True)


def piece_impulses(piece):
    """Impulse-response records the piece needs (a recorded room, if it uses one)."""
    impulse = getattr(piece, "IMPULSE", None)
    if not impulse:
        return []
    records = json.loads(IMPULSES.read_text(encoding="utf-8"))
    return [record for record in records if record["file"] == impulse["file"]]


def verify_impulses(records, sample_dir):
    for record in records:
        path = sample_dir / record["file"]
        if not path.is_file():
            raise ValueError(f"Missing impulse response: {path}. Run 'fetch' first.")
        if sha256(path.read_bytes()).hexdigest() != record["sha256"]:
            raise ValueError(f"SHA-256 mismatch for {record['file']}")


def download(url, attempts=4):
    for attempt in range(attempts):
        try:
            with urlopen(url, timeout=60) as response:
                return response.read()
        except OSError:
            if attempt == attempts - 1:
                raise
            time.sleep(2)


def fetch_impulses(records, sample_dir, tar="tar"):
    """Download the pinned archive, check it, extract one member and check that too.

    Extraction uses bsdtar (`tar` on Windows 10 and later), which reads RAR archives.
    """
    sample_dir.mkdir(parents=True, exist_ok=True)
    for record in records:
        target = sample_dir / record["file"]
        if target.is_file():
            verify_impulses([record], sample_dir)
            print(f"Verified cached {target.name}", flush=True)
            continue
        data = download(record["archive_url"])
        if sha256(data).hexdigest() != record["archive_sha256"]:
            raise ValueError(f"Archive SHA-256 mismatch for {record['archive_url']}")
        with TemporaryDirectory(dir=sample_dir) as work:
            archive = Path(work) / "archive.rar"
            archive.write_bytes(data)
            subprocess.run([tar, "-xf", str(archive), "-C", work, record["member"]],
                           check=True, capture_output=True)
            member = Path(work) / record["member"]
            if sha256(member.read_bytes()).hexdigest() != record["sha256"]:
                raise ValueError(f"SHA-256 mismatch for {record['member']}")
            member.replace(target)
        print(f"Downloaded {target.name}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--piece", choices=sorted(PIECES), default=DEFAULT_PIECE)
    parser.add_argument("--variant", choices=("classic", "live"), default="classic",
                        help="live: second pass of a piece, written next to the first with the suffix -v2")
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT)
    parser.add_argument("--sample-dir", type=Path, default=None)
    parser.add_argument("--seed", type=int, default=1703, help="Performance timing and velocity only")
    parser.add_argument("--ffmpeg", default="ffmpeg", help="FFmpeg executable for encode and the recorded room")
    parser.add_argument("command", choices=("midi", "fetch", "render", "encode"))
    args = parser.parse_args()
    piece = PIECES[args.piece]
    if args.variant != "classic":
        if (args.piece, args.variant) not in VARIANTS:
            parser.error(f"{args.piece} has no variant {args.variant}")
        piece = VARIANTS[(args.piece, args.variant)]
    sample_dir = args.sample_dir if args.sample_dir is not None else args.out / "samples"
    try:
        if args.command == "encode":
            source = str(args.out / f"{piece.SLUG}.wav")
            measured = subprocess.run([
                args.ffmpeg, "-hide_banner", "-nostdin", "-i", source,
                "-af", "loudnorm=I=-18:TP=-1.5:LRA=20:print_format=json",
                "-f", "null", "-",
            ], check=True, capture_output=True, text=True)
            levels, _ = json.JSONDecoder().raw_decode(measured.stderr[measured.stderr.rfind("{"):])
            normalize = (
                "loudnorm=I=-18:TP=-1.5:LRA=20:linear=true:print_format=summary"
                f":measured_I={levels['input_i']}:measured_TP={levels['input_tp']}"
                f":measured_LRA={levels['input_lra']}:measured_thresh={levels['input_thresh']}"
                f":offset={levels['target_offset']}"
            )
            subprocess.run([
                args.ffmpeg, "-hide_banner", "-nostdin", "-y",
                "-i", source, "-map_metadata", "-1",
                "-af", normalize,
                "-ar", "48000", "-c:a", "libopus", "-b:a", "96k",
                "-metadata", f"title={piece.TITLE}",
                str(args.out / f"{piece.SLUG}.opus"),
            ], check=True)
            return
        entries = piece_entries(json.loads(MANIFEST.read_text(encoding="utf-8")), piece)
        impulses = piece_impulses(piece)
        if args.command == "fetch":
            fetch(entries, sample_dir)
            fetch_impulses(impulses, sample_dir)
            return
        if args.command == "render":
            verify_bank(entries, sample_dir)
            verify_impulses(impulses, sample_dir)
        notes = piece.perform(args.seed)
        args.out.mkdir(parents=True, exist_ok=True)
        midi_file = args.out / f"{piece.SLUG}.mid"
        write_midi(midi_file, notes, piece)
        print(f"{piece.TITLE}: {midi_file} ({len(notes)} notes, {timeline(piece)[1]:.2f} seconds)", flush=True)
        if args.command == "render":
            wave_file = args.out / f"{piece.SLUG}.wav"
            with NamedTemporaryFile(dir=args.out, suffix=".wav", delete=False) as pending:
                temporary = Path(pending.name)
            try:
                duration, rms = render(temporary, notes, entries, sample_dir, piece, args.ffmpeg)
                temporary.replace(wave_file)
            finally:
                temporary.unlink(missing_ok=True)
            print(f"{wave_file} ({duration:.2f} seconds, RMS {rms:.2f} dBFS)", flush=True)
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
