"""Original teaser theme 'The Weight of the Crown' and its deterministic performance.

A separate piece from 'Before the Council': own score, MIDI and output. It reuses the
toolkit's data types, pitch parser and tempo-map builder from score.py.
G minor, 4/4, 16 bars, about 56 seconds of music plus a short room tail.
"""

import random
from bisect import bisect_right
from math import sin

import score
from score import BEATS_PER_BAR, Note, Part, pitch


TITLE = "The Weight of the Crown"
SLUG = "weight-of-the-crown"
KEY_SIGNATURE = (-2, 1)  # two flats, minor
TAIL_SECONDS = 2.2
# The final chord rings over the last bar and fades to exact silence between these
# times (seconds), so the piece can sit under an end card.
FADE_OUT = (52.8, 57.2)
# Beats the final bar may overhang so that the last chord can ring out.
RING_BEATS = 1.5

# Bar numbers are zero-based. Tempo is interpolated between these points.
TEMPO_POINTS = (
    (0, 54), (2, 56), (3, 60), (5, 66), (6, 72), (9, 84), (10, 88),
    (12, 92), (13, 90), (14, 66), (15, 52),
)
SECTIONS = (
    (0, "Solo cello"), (3, "Violins enter"), (6, "Ostinato"),
    (10, "Climax"), (14, "Fade"),
)

# Part order matters: render.py detunes index 2 (the second violins) by two cents.
PARTS = (
    Part("Solo Cello", "cello", 42, 66, 0.94, 43, 67),
    Part("Violin I", "violin", 40, 40, 1.10, 55, 83),
    Part("Violin II", "violin", 40, 86, 0.50, 55, 79),
    Part("Cello Ostinato", "cellospic", 42, 74, 0.70, 43, 60),
    Part("Contrabass", "bass", 43, 58, 1.05, 28, 48),
    Part("Timpani", "timpani", 47, 64, 0.85, 41, 55),
)
SOLO_CELLO, VIOLIN_I, VIOLIN_II, OSTINATO, BASS, TIMPANI = range(len(PARTS))

# Dynamic curve as (bar position, base velocity), interpolated linearly. The apex
# is the start of bar 12 (D7 with a flat ninth), about 42.3 seconds in.
INTENSITY = (
    (0, 50), (1, 54), (2.5, 54), (3, 56), (4, 60), (5, 62), (6, 56), (7, 60),
    (8, 64), (9, 66), (10, 76), (11, 90), (12, 106), (12.6, 100), (13, 84),
    (13.6, 68), (14, 52), (14.9, 40), (15, 34), (16, 26),
)
# Velocity offset per part, and onset offset in beats (the solo cello leans back).
VELOCITY_OFFSET = (6, 0, -8, -4, -10, -2)
TIMING_OFFSET = (0.010, 0.004, 0.012, 0.0, 0.006, 0.0)

# One row per bar: chord, bass, solo cello, violin I, violin II, timpani, then the
# eight eighth notes of the cello ostinato (empty means silent). A token is
# name:beats, r is a rest, and a trailing ! marks an accent.
ROWS = (
    # Solo cello alone: a fifth leap, a sigh, a fall to the leading tone.
    ("Gm", "", "G2:2 D3:1 Eb3:0.75 D3:0.25", "", "", "", ""),
    ("Gm", "", "Bb3:1.5 A3:0.5 G3:1 F#3:1", "", "", "", ""),
    ("D7", "D2:4", "D3:1.5 F#3:0.5 A3:1 C4:1", "", "", "", ""),
    # Violins enter on suspended notes; the Neapolitan chord darkens bar 4.
    ("Gm", "G1:4", "D4:1.5 C4:0.5 Bb3:1 A3:1", "r:1 D5:3", "Bb3:4", "", ""),
    ("Ab", "Ab1:4", "C4:1.5 Bb3:0.5 Ab3:1 G3:1", "Eb5:3 C5:1", "C4:4", "", ""),
    ("D7", "D2:4", "A3:1.5 F#3:0.5 D3:1 F#3:1", "Bb4:1 A4:1 C5:0.5 Bb4:0.5 A4:1",
     "F#4:4", "r:2 D3:1.8", ""),
    # Ostinato: the violins state the opening motif; the cellos begin to march.
    ("Gm", "G1:4", "Bb3:2 A3:1 G3:1", "G4:2 D5:1 Eb5:0.75 D5:0.25", "D4:4", "G2:3.5",
     "G2 D3 G2 Bb2 G2 D3 G2 Bb2"),
    ("Cm", "C2:4", "G3:2 Eb3:1 F3:1", "C5:1.5 Eb5:0.5 G5:1.5 F5:0.5", "Eb4:2 G4:2", "",
     "C3 G3 C3 Eb3 C3 G3 C3 Eb3"),
    ("D7", "D2:4", "F#3:1.5 A3:0.5 C4:2", "F#5:1 A5:1 G5:1 F#5:0.5 E5:0.5", "A4:2 C5:2",
     "D3:3.5", "D3 A3 D3 F#3 D3 A3 D3 F#3"),
    ("Eb", "Eb2:4", "Bb3:1.5 G3:0.5 Eb3:2", "G5:1.5 F5:0.5 Eb5:1 Bb4:1", "Bb4:4",
     "G2:3.5", "Eb3 Bb3 Eb3 G3 Eb3 Bb3 Eb3 G3"),
    # Climax: Cm builds to the Neapolitan Ab, then D7 with a flat ninth in bar 12.
    ("Cm", "C2:2 G1:2", "C4:1 Eb4:1 G4:2", "G4:1 C5:1 Eb5:1 G5:1", "Eb4:2 G4:2",
     "G2:1.8 G2:1.8", "C3 G3 C3 Eb3 C3 G3 C3 Eb3"),
    ("Ab", "Ab1:2 Ab1:2", "Ab3:1.5 C4:0.5 Eb4:2", "Eb5:1 Ab5:1.5 G5:0.5 Ab5:1", "C5:4",
     "r:2 D3:1.8", "Ab2 Eb3 Ab2 C3 Ab2 Eb3 Ab2 C3"),
    ("D7", "D2:2 D2:2", "D4:2 F#4:1 G4:1", "Bb5:1.5 A5:0.5 F#5:1 A5:1", "D5:4",
     "D3:2! G2:1 D3:1", "D3 A3 D3 F#3 D3 A3 D3 C4"),
    # The break: a deceptive Eb, the ostinato stops mid-bar and the sound thins.
    ("Eb", "Eb2:2 Eb2:1", "G4:1 Eb4:1 Bb3:2", "G5:2 Eb5:1 D5:1", "Bb4:4", "G2:2!",
     "Eb3 Bb3 Eb3 G3"),
    ("CmD", "C2:2 D2:2", "G3:1.5 Eb3:0.5 F#3:1 D3:1", "Bb4:3 A4:1", "Eb4:2 D4:2",
     "r:2 D3:1.8", ""),
    # An open fifth without a third: the key is left unresolved.
    ("G5", "G1:5.2", "G2:5.2", "D5:5.0", "D4:5.2", "G2:5.0", ""),
)


def tempos():
    return score.tempos(TEMPO_POINTS)


def intensity_at(position):
    """Base velocity at a position given in bars."""
    bars = [bar for bar, _ in INTENSITY]
    index = max(1, min(len(INTENSITY) - 1, bisect_right(bars, position)))
    (first, low), (last, high) = INTENSITY[index - 1], INTENSITY[index]
    return low + (high - low) * min(1.0, max(0.0, (position - first) / (last - first)))


def parse_voice(text, bar):
    """Yield (beat, name, beats, accent) for the notes of one voice in one bar."""
    beat = 0.0
    for token in text.split():
        name, duration = token.split(":")
        accent = duration.endswith("!")
        length = float(duration.rstrip("!"))
        if name != "r":
            yield beat, name, length, accent
        beat += length
    limit = BEATS_PER_BAR + (RING_BEATS if bar == len(ROWS) - 1 else 0)
    if beat > limit + 1e-8:
        raise ValueError(f"Voice exceeds bar {bar + 1}: {text}")


# Bars (zero-based) where the strings swell into the climax and the second violins
# switch to tremolo in the live performance.
SWELL_BARS = range(9, 13)


def string_voices():
    """Flat note lists (bar, beat, name, length) of the four bowed voices."""
    voices = {part: [] for part in (SOLO_CELLO, VIOLIN_I, VIOLIN_II, BASS)}
    for bar, (_, bass, cello, violin_one, violin_two, _, _) in enumerate(ROWS):
        for part, text in ((SOLO_CELLO, cello), (VIOLIN_I, violin_one),
                           (VIOLIN_II, violin_two), (BASS, bass)):
            for beat, name, length, _ in parse_voice(text, bar):
                voices[part].append((bar, beat, name, length))
    return voices


def live_shape(voice, index, last_bar):
    """Expression curve, curve peak and gate for one bowed note of the live version."""
    bar, beat, name, length = voice[index]
    following = voice[index + 1] if index + 1 < len(voice) else None
    joined = following is not None and abs(
        (following[0] * BEATS_PER_BAR + following[1]) - (bar * BEATS_PER_BAR + beat + length)) < 0.01
    if bar == last_bar:
        return (96, 84, 38), 0.2, 0.985  # the last chord only decays
    if length <= 0.55:
        return (91, 108, 91), 0.4, 0.91
    if joined and following[2] == name:
        gate = (length - 0.08) / length  # a repeated pitch needs a gap larger than the timing jitter
    else:
        gate = 1.04 if joined else 0.985  # legato overlap into the next note
    if bar in SWELL_BARS and length >= 2:
        return (56, 107, 104), 0.88, gate  # crescendo inside the note
    if length >= 3:
        return (66, 107, 60), 0.45, gate
    if joined and pitch(following[2]) > pitch(name):
        return (72, 107, 96), 0.72, gate  # rising: lean towards the next note
    if joined and pitch(following[2]) < pitch(name):
        return (96, 107, 62), 0.30, gate  # falling: lean on the first beat
    return (84, 107, 44), 0.35, gate  # phrase end: let it relax


def perform(seed=1703, live=False):
    generator = random.Random(seed)
    notes = []
    counts = [0] * len(PARTS)

    def add(part, name, bar, beat, length, velocity, articulation, expression, peak=0.4):
        part_spec = PARTS[part]
        key = pitch(name)
        if not part_spec.low <= key <= part_spec.high:
            raise ValueError(f"{name} outside {part_spec.name} range in bar {bar + 1}")
        if live:
            # Fixed-seed humanising: a few milliseconds of timing, velocity spread,
            # per-note detune (section spread), alternating round-robin takes and a
            # slower fade-in for quiet notes.
            solo = part == SOLO_CELLO
            drift = 0.02 * sin(0.9 * bar + 0.35 * beat) if solo else 0.0
            start = max(0.0, bar * BEATS_PER_BAR + beat + TIMING_OFFSET[part] + drift
                        + generator.uniform(-0.03 if solo else -0.012, 0.03 if solo else 0.012))
            attack = max(1, min(127, round(velocity + generator.uniform(-4, 4))))
            spread = 4.0 if part in (VIOLIN_I, VIOLIN_II) else 2.0
            detune = round(generator.uniform(-spread, spread), 2)
            softness = 0.75 + max(0.0, 90 - attack) / 90 * 0.9
            notes.append(Note(part, key, start, length, attack, expression, articulation,
                              peak, detune, counts[part] % 2, round(softness, 3)))
            counts[part] += 1
            return
        spread = 0.016 if part == SOLO_CELLO else 0.006
        start = max(0.0, bar * BEATS_PER_BAR + beat + TIMING_OFFSET[part]
                    + generator.uniform(-spread, spread))
        attack = max(1, min(127, round(velocity + generator.uniform(-2, 2))))
        notes.append(Note(part, key, start, length, attack, expression, articulation))

    voices = string_voices() if live else {}
    position = dict.fromkeys(voices, 0)
    for bar, (_, bass, cello, violin_one, violin_two, timpani, ostinato) in enumerate(ROWS):
        for part, text in ((SOLO_CELLO, cello), (VIOLIN_I, violin_one),
                           (VIOLIN_II, violin_two), (BASS, bass)):
            for beat, name, length, _ in parse_voice(text, bar):
                level = intensity_at(bar + beat / BEATS_PER_BAR) + VELOCITY_OFFSET[part]
                if beat == 0 and length >= 1.5:
                    level += 3
                short = length <= 0.55
                if live:
                    expression, peak, gate = live_shape(voices[part], position[part], len(ROWS) - 1)
                    position[part] += 1
                    articulation = "short" if short else "bowed"
                    if part == VIOLIN_II and bar in SWELL_BARS and length >= 2:
                        articulation = "tremolo"
                    add(part, name, bar, beat, length * gate, level, articulation, expression, peak)
                    continue
                if bar == len(ROWS) - 1:
                    expression = (96, 84, 38)  # the last chord only decays
                elif length >= 3:
                    expression = (66, 107, 60)
                elif short:
                    expression = (91, 108, 91)
                else:
                    expression = (80, 107, 77)
                add(part, name, bar, beat, length * (0.91 if short else 0.985),
                    level, "short" if short else "bowed", expression)
        for beat, name, length, accent in parse_voice(timpani, bar):
            level = intensity_at(bar + beat / BEATS_PER_BAR) + VELOCITY_OFFSET[TIMPANI]
            add(TIMPANI, name, bar, beat, length * 0.97, level + (9 if accent else 0),
                "bowed", (107, 107, 107))
        for step, name in enumerate(ostinato.split()):
            beat = step * 0.5
            level = intensity_at(bar + beat / BEATS_PER_BAR) + VELOCITY_OFFSET[OSTINATO]
            level += 6 if step == 0 else 3 if step == 4 else 0
            add(OSTINATO, name, bar, beat, 0.46, level, "short", (104, 107, 100))
    return tuple(sorted(notes, key=lambda note: (note.start, note.part, note.pitch)))
