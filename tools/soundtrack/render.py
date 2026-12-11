"""Offline stereo renderer for recorded acoustic instrument multisamples."""

from array import array
from bisect import bisect_right
from dataclasses import dataclass
from math import cos, log10, pi, sin, sqrt
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
import wave

from midi import PPQ, bounds
import score


SAMPLE_RATE = 44_100
PEAK = 10 ** (-1.5 / 20)
RELEASE = {"cello": 0.18, "violin": 0.15, "bass": 0.24, "harpsichord": 0.10,
           "cellospic": 0.12, "timpani": 0.70, "violinsection": 0.19, "violintrem": 0.22}
ATTACK = {"cello": 0.055, "violin": 0.065, "bass": 0.10, "harpsichord": 0.004,
          "cellospic": 0.003, "timpani": 0.002, "violinsection": 0.08, "violintrem": 0.06}


@dataclass(frozen=True)
class Sample:
    root: int
    rate: int
    tune: float
    left: array
    right: array
    gain: float


def read_sample(path, entry):
    # The source files are stereo PCM in both 16-bit and 24-bit containers.
    with wave.open(str(path), "rb") as source:
        rate = source.getframerate()
        width = source.getsampwidth()
        channels = source.getnchannels()
        if width not in (2, 3) or channels not in (1, 2):
            raise ValueError(f"Unsupported PCM format in {path}")
        source.setpos(round(entry.get("trim", 0.0) * rate))
        raw = source.readframes(round(6.7 * rate))
    if width == 2:
        values = array("h")
        values.frombytes(raw)
    else:
        # Sign-extend 24-bit little-endian samples.
        values = [int.from_bytes(raw[i:i + 3], "little", signed=True)
                  for i in range(0, len(raw), width)]
    scale = 1 << (width * 8 - 1)
    left = array("f", (value / scale for value in values[::channels]))
    right = array("f", (value / scale for value in values[1::2])) if channels == 2 else left
    if not left:
        raise ValueError(f"Empty sample {path}")
    reference = left[int(rate * 0.09):int(rate * 0.72)]
    if not reference:
        raise ValueError(f"Sample too short: {path}")
    rms = sqrt(sum(value * value for value in reference) / len(reference))
    peak = max(abs(min(left)), abs(max(left)), abs(min(right)), abs(max(right)))
    if rms < 1e-6 or peak < 1e-5:
        raise ValueError(f"Silent sample {path}")
    gain = min(0.115 / rms, 0.85 / peak)
    return Sample(entry["root"], rate, entry.get("tune_cents", 0.0), left, right, gain)


def timeline(piece=score):
    bar_ticks = piece.BEATS_PER_BAR * PPQ
    tempo_map = piece.tempos()
    anchors = [0]
    for tempo in tempo_map:
        anchors.append(anchors[-1] + tempo * piece.BEATS_PER_BAR)
    starts = list(range(0, len(anchors) * bar_ticks, bar_ticks))

    def seconds_at(tick):
        bar = bisect_right(starts, tick) - 1
        if bar >= len(tempo_map):
            return (anchors[-1] + (tick - starts[-1]) * tempo_map[-1] / PPQ) / 1e6
        return (anchors[bar] + (tick - starts[bar]) * tempo_map[bar] / PPQ) / 1e6

    return seconds_at, anchors[-1] / 1e6


def mix_note(note, sample, seconds_at, output_left, output_right, parts=score.PARTS, vibrato=None):
    part = parts[note.part]
    start_tick, stop_tick = bounds(note)
    start = round(seconds_at(start_tick) * SAMPLE_RATE)
    held = round(seconds_at(stop_tick) * SAMPLE_RATE) - start
    short = note.articulation == "short"
    attack = round(ATTACK[part.family] * SAMPLE_RATE * (0.55 if short else 1) * note.attack)
    release = round(RELEASE[part.family] * SAMPLE_RATE * (0.66 if short else 1))
    pan = part.pan / 127
    left_pan, right_pan = cos(pan * pi / 2), sin(pan * pi / 2)
    gain = sample.gain * part.gain * (note.velocity / 79) ** 1.65
    cents = sample.tune + (-2.0 if note.part == 2 else 0.0) + note.detune
    speed = sample.rate / SAMPLE_RATE * 2 ** ((note.pitch - sample.root + cents / 100) / 12)
    source_left, source_right = sample.left, sample.right
    vibrato = vibrato if vibrato and note.articulation == "bowed" and held > 0.6 * SAMPLE_RATE else None
    length = min(held + release, int((len(source_left) - (10 if vibrato else 2)) / speed))
    fade_at = min(held, max(0, length - release))
    peak_at = max(1, round(held * note.peak))
    first, peak, last = (level / 107 for level in note.expression)
    rising = (peak - first) / peak_at
    falling = (peak - last) / max(1, held - peak_at)
    phase = 0.0
    width = 0.24 if part.family == "bass" else 0.48
    if vibrato:
        # Gentle delayed vibrato; the rate varies a little from note to note.
        depth, rate, delay = vibrato
        depth *= 2 ** (1 / 1200) - 1
        omega = 2 * pi * rate * (0.94 + 0.12 * ((note.pitch * 7 + start) % 13) / 12) / SAMPLE_RATE
        onset = round(delay * SAMPLE_RATE)
        ramp = round(0.45 * SAMPLE_RATE)
    for i in range(length):
        index = int(phase)
        fraction = phase - index
        left = source_left[index] + fraction * (source_left[index + 1] - source_left[index])
        right = source_right[index] + fraction * (source_right[index + 1] - source_right[index])
        center = (left + right) * 0.5
        side = (left - right) * width * 0.5
        expression = first + i * rising if i < peak_at else max(last, peak - (i - peak_at) * falling)
        if i < attack:
            expression *= i / attack
        if i >= fade_at:
            expression *= ((length - i) / (length - fade_at)) ** 1.45
        level = gain * expression
        frame = start + i
        output_left[frame] += (center + side) * level * left_pan
        output_right[frame] += (center - side) * level * right_pan
        if vibrato:
            phase += speed * (1 + depth * min(1.0, max(0.0, (i - onset) / ramp)) * sin(omega * i))
        else:
            phase += speed


def chamber(left, right):
    # Two cross-fed delay lines and quieter stereo early reflections.
    delay_a, delay_b = round(0.0471 * SAMPLE_RATE), round(0.0653 * SAMPLE_RATE)
    early_a, early_b = round(0.017 * SAMPLE_RATE), round(0.026 * SAMPLE_RATE)
    room_a, room_b = [0.0] * delay_a, [0.0] * delay_b
    input_a, input_b = [0.0] * early_a, [0.0] * early_b
    low_a = low_b = 0.0
    for i in range(len(left)):
        la, rb = i % delay_a, i % delay_b
        ea, eb = i % early_a, i % early_b
        dry_l, dry_r = left[i], right[i]
        low_a += 0.24 * (room_a[la] - low_a)
        low_b += 0.22 * (room_b[rb] - low_b)
        room_a[la] = dry_l * 0.77 + dry_r * 0.31 + 0.49 * low_b - 0.21 * low_a
        room_b[rb] = dry_r * 0.77 + dry_l * 0.31 + 0.49 * low_a - 0.21 * low_b
        left[i] = dry_l + 0.12 * input_b[eb] + 0.23 * low_a
        right[i] = dry_r + 0.12 * input_a[ea] + 0.23 * low_b
        input_a[ea], input_b[eb] = dry_l, dry_r


def fade_out(left, right, start, end):
    # Cosine fade between two times in seconds; everything after it is silent.
    first, last = round(start * SAMPLE_RATE), round(end * SAMPLE_RATE)
    for i in range(first, len(left)):
        gain = 0.5 + 0.5 * cos(pi * min(1.0, (i - first) / (last - first)))
        left[i] *= gain
        right[i] *= gain


def write_wave(path, left, right):
    peak = max(-min(left), max(left), -min(right), max(right))
    if peak == 0:
        raise ValueError("The render is silent")
    gain = PEAK / peak
    rms_sum = 0.0
    scale = gain * ((1 << 23) - 1)
    with wave.open(str(path), "wb") as target:
        target.setparams((2, 3, SAMPLE_RATE, 0, "NONE", "not compressed"))
        for start in range(0, len(left), 8192):
            packed = bytearray()
            append = packed.extend
            for l_value, r_value in zip(left[start:start + 8192], right[start:start + 8192]):
                rms_sum += l_value * l_value + r_value * r_value
                append(round(l_value * scale).to_bytes(3, "little", signed=True))
                append(round(r_value * scale).to_bytes(3, "little", signed=True))
            target.writeframesraw(packed)
    rms = sqrt(rms_sum / (2 * len(left))) * gain
    return 20 * log10(rms)


def convolve_room(left, right, impulse, sample_dir, ffmpeg):
    """Add a recorded room: FFmpeg convolves the dry mix, then it is mixed back in.

    The wet signal is scaled so that its RMS is a fixed fraction of the dry RMS,
    which keeps the result independent of the impulse response's own level.
    """
    if sys.byteorder != "little":
        raise ValueError("Raw float exchange with FFmpeg needs a little-endian host")
    frames = len(left)
    with TemporaryDirectory(dir=sample_dir) as work:
        dry_file, wet_file = Path(work) / "dry.f32", Path(work) / "wet.f32"
        mixed = array("f", [0.0]) * (2 * frames)
        mixed[0::2], mixed[1::2] = left, right
        dry_file.write_bytes(mixed.tobytes())
        graph = (f"[1:a]aresample={SAMPLE_RATE}[ir];[0:a][ir]afir=gtype=none:length=1:dry=1:wet=1,"
                 f"lowpass=f={impulse['cutoff']}")
        subprocess.run([
            ffmpeg, "-hide_banner", "-nostdin", "-y", "-f", "f32le", "-ar", str(SAMPLE_RATE),
            "-ac", "2", "-i", str(dry_file), "-i", str(Path(sample_dir) / impulse["file"]),
            "-filter_complex", graph, "-f", "f32le", "-ar", str(SAMPLE_RATE), "-ac", "2",
            str(wet_file),
        ], check=True, capture_output=True)
        wet = array("f")
        wet.frombytes(wet_file.read_bytes())
    wet_left, wet_right = wet[0::2], wet[1::2]
    dry_power = sum(x * x for x in left) + sum(x * x for x in right)
    wet_power = sum(x * x for x in wet_left) + sum(x * x for x in wet_right)
    if wet_power == 0:
        raise ValueError("The convolved room is silent")
    scale = impulse["wet"] * sqrt(dry_power / wet_power)
    shift = round(impulse["predelay"] * SAMPLE_RATE)
    for i in range(min(frames, len(wet_left) + shift) - shift):
        left[i + shift] += wet_left[i] * scale
        right[i + shift] += wet_right[i] * scale


def render(path, notes, entries, sample_dir, piece=score, ffmpeg="ffmpeg"):
    bank = {}
    for entry in entries:
        sample_path = Path(sample_dir) / entry["file"]
        if not sample_path.is_file():
            raise ValueError(f"Missing sample: {sample_path}. Run 'fetch' first.")
        bank.setdefault(entry["family"], []).append(read_sample(sample_path, entry))
    seconds_at, duration = timeline(piece)
    frames = round((duration + piece.TAIL_SECONDS) * SAMPLE_RATE)
    left, right = array("f", [0.0]) * frames, array("f", [0.0]) * frames
    vibrato = getattr(piece, "VIBRATO", {})
    for note in notes:
        family = piece.PARTS[note.part].family
        if note.articulation == "tremolo":
            family = piece.TREMOLO_FAMILY
        nearest = min(abs(source.root - note.pitch) for source in bank[family])
        choices = [source for source in bank[family] if abs(source.root - note.pitch) == nearest]
        sample = choices[note.layer % len(choices)]
        mix_note(note, sample, seconds_at, left, right, piece.PARTS, vibrato.get(note.part))
    impulse = getattr(piece, "IMPULSE", None)
    if impulse:
        convolve_room(left, right, impulse, sample_dir, ffmpeg)
    else:
        chamber(left, right)
    fade = getattr(piece, "FADE_OUT", None)
    if fade:
        fade_out(left, right, *fade)
    return frames / SAMPLE_RATE, write_wave(path, left, right)
