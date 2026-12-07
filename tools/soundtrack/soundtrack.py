"""Generate and render Patriarch's experimental soundtrack outside the engine."""

import argparse
from hashlib import sha1, sha256
import json
from pathlib import Path
import subprocess
from tempfile import NamedTemporaryFile
from urllib.parse import quote
from urllib.request import urlopen

from midi import write_midi
from render import render, timeline
from score import SLUG, TITLE, perform


MANIFEST = Path(__file__).with_name("sample-bank.json")
DEFAULT_OUT = Path("out/soundtrack")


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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT)
    parser.add_argument("--sample-dir", type=Path, default=None)
    parser.add_argument("--seed", type=int, default=1703, help="Performance timing and velocity only")
    parser.add_argument("--ffmpeg", default="ffmpeg", help="FFmpeg executable for encode")
    parser.add_argument("command", choices=("midi", "fetch", "render", "encode"))
    args = parser.parse_args()
    sample_dir = args.sample_dir if args.sample_dir is not None else args.out / "samples"
    try:
        if args.command == "encode":
            source = str(args.out / f"{SLUG}.wav")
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
                "-metadata", f"title={TITLE}",
                str(args.out / f"{SLUG}.opus"),
            ], check=True)
            return
        entries = json.loads(MANIFEST.read_text(encoding="utf-8"))
        if args.command == "fetch":
            fetch(entries, sample_dir)
            return
        if args.command == "render":
            verify_bank(entries, sample_dir)
        notes = perform(args.seed)
        args.out.mkdir(parents=True, exist_ok=True)
        midi_file = args.out / f"{SLUG}.mid"
        write_midi(midi_file, notes)
        print(f"{TITLE}: {midi_file} ({len(notes)} notes, {timeline()[1]:.2f} seconds)", flush=True)
        if args.command == "render":
            wave_file = args.out / f"{SLUG}.wav"
            with NamedTemporaryFile(dir=args.out, suffix=".wav", delete=False) as pending:
                temporary = Path(pending.name)
            try:
                duration, rms = render(temporary, notes, entries, sample_dir)
                temporary.replace(wave_file)
            finally:
                temporary.unlink(missing_ok=True)
            print(f"{wave_file} ({duration:.2f} seconds, RMS {rms:.2f} dBFS)", flush=True)
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
