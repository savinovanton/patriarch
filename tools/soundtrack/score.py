"""Original Patriarch menu composition and deterministic performance."""

from dataclasses import dataclass
from math import sin, pi
import random
import re


TITLE = "Before the Council"
SLUG = "before-the-council"
BEATS_PER_BAR = 4
KEY_SIGNATURE = (-1, 1)  # one flat, minor
TAIL_SECONDS = 3.2

# Bar numbers are zero-based. Tempo is interpolated between these points.
TEMPO_POINTS = (
    (0, 68), (4, 70), (8, 74), (13, 76), (15, 70), (16, 75),
    (21, 77), (23, 71), (24, 76), (28, 79), (32, 81), (37, 83),
    (39, 72), (40, 74), (44, 77), (48, 79), (52, 80), (55, 69),
    (56, 70), (60, 67), (62, 63), (63, 54),
)
SECTIONS = (
    (0, "Prelude"), (8, "Sarabande"), (24, "Dialogue"),
    (40, "Return"), (56, "Coda"),
)


@dataclass(frozen=True)
class Part:
    name: str
    family: str
    program: int
    pan: int
    gain: float
    low: int
    high: int


PARTS = (
    Part("Cello", "cello", 42, 68, 0.94, 36, 67),
    Part("Violin I", "violin", 40, 42, 0.78, 55, 83),
    Part("Violin II", "violin", 40, 82, 0.54, 55, 79),
    Part("Contrabass", "bass", 43, 61, 0.63, 28, 48),
    Part("Harpsichord", "harpsichord", 6, 55, 0.53, 42, 84),
)


@dataclass(frozen=True)
class Note:
    part: int
    pitch: int
    start: float
    length: float
    velocity: int
    expression: tuple[int, int, int]
    articulation: str
    # Optional performance details; the defaults reproduce the original rendering.
    peak: float = 0.4  # where the expression curve peaks, as a fraction of the note
    detune: float = 0.0  # cents, for ensemble spread
    layer: int = 0  # round-robin pick among equally near recordings
    attack: float = 1.0  # multiplier for the fade-in


def pitch(value):
    match = re.fullmatch(r"([A-G])([#b]?)(-?\d+)", value)
    if not match:
        raise ValueError(f"Invalid pitch: {value}")
    letter, accidental, octave = match.groups()
    offset = {"": 0, "#": 1, "b": -1}[accidental]
    return 12 * (int(octave) + 1) + (0, 2, 4, 5, 7, 9, 11)["CDEFGAB".index(letter)] + offset


# Harmony voices are ordered from low to high. The bass line is independent.
CHORDS = {
    "Dm": ("D3", "A3", "D4", "F4"), "Bb": ("Bb2", "F3", "D4", "F4"),
    "Gm": ("G3", "Bb3", "D4", "G4"), "A7": ("A2", "G3", "C#4", "E4"),
    "F": ("F3", "A3", "C4", "F4"), "C": ("C3", "G3", "C4", "E4"),
    "DmF": ("F3", "A3", "D4", "F4"), "DmA": ("A2", "F3", "D4", "A4"),
    "Eb": ("Eb3", "Bb3", "Eb4", "G4"), "Ehd": ("E3", "G3", "Bb3", "D4"),
    "D7": ("D3", "A3", "C4", "F#4"), "Asus": ("A2", "G3", "D4", "E4"),
    "Am": ("A2", "E3", "C4", "E4"), "GmB": ("Bb2", "G3", "D4", "G4"),
}

# Each row is chord, sounding bass, cello, first violin, second violin.
# A colon is followed by the duration in quarter-note beats, r is a rest.
ROWS = (
    # Prelude. The harpsichord sets out the descending bass.
    ("Dm", "D2", "", "", ""),
    ("C", "C2", "", "", ""),
    ("Bb", "Bb1", "r:2 A3:1 F3:1", "", ""),
    ("A7", "A1", "E3:2 G3:1 C#4:0.75 r:0.25", "", ""),
    ("Dm", "D2", "D4:1.5 A3:0.5 Bb3:0.75 A3:0.25 F3:1", "", "A3:3.5"),
    ("GmB", "Bb1", "G3:2.5 D4:0.5 C4:0.75 r:0.25", "", "Bb3:3.5"),
    ("Ehd", "E2", "Bb3:1.5 G3:0.5 F3:1 E3:1", "", "D4:2.5"),
    ("Asus", "A1", "D3:1.5 E3:0.5 C#3:1.5 r:0.5", "r:2.5 E4:1.25", "G3:2 E4:1.5"),
    # Sarabande. The two halves end on dominant and tonic respectively.
    ("Dm", "D2", "D3:1 A3:1.5 Bb3:0.5 A3:1", "", "F4:3.5"),
    ("Bb", "Bb1", "F3:1 D4:1.5 E4:0.5 D4:1", "r:2 A4:1 Bb4:0.75", "A3:1.5 Bb3:2.25"),
    ("Gm", "G1", "C4:0.5 Bb3:1.5 G3:1 D4:1", "G4:1.5 F4:0.5 D4:1.75", "Bb3:3.5"),
    ("A7", "A1", "C#4:2 Bb3:0.5 A3:1 r:0.5", "E4:1.5 G4:1 C#5:1.25", "G3:3.5"),
    ("DmF", "F2", "A3:0.5 D4:1.5 E4:0.5 F4:1.5", "D5:2 A4:1.75", "A3:3.5"),
    ("Eb", "Eb2", "G4:1.5 F4:0.5 Eb4:1 Bb3:1", "Bb4:2 G4:1.75", "Eb4:2 D4:0.5 Eb4:1.25"),
    ("Gm", "G1", "D4:1 C4:0.5 Bb3:1 G3:1.25 r:0.25", "D5:1.5 C5:0.5 Bb4:1.75", "G3:1.5 Bb3:2.25"),
    ("A7", "A1", "E3:1 G3:0.5 A3:0.5 C#4:1.5 r:0.5", "A4:2 G4:1 E4:0.75", "C#4:3.5"),
    ("Dm", "D2", "D4:1.5 A3:0.5 Bb3:0.5 A3:0.5 F3:1", "r:1 D5:1.5 C5:0.5 A4:0.75", "F4:3.5"),
    ("C", "C2", "E3:1 G3:1 C4:1.5 D4:0.5", "G4:2 E4:1.75", "C4:3.5"),
    ("Bb", "Bb1", "D4:1 F4:1.5 Eb4:0.5 D4:1", "F4:1 Bb4:1.5 A4:0.5 Bb4:0.75", "Bb3:3.5"),
    ("D7", "D2", "C4:1 A3:1.5 Eb4:0.5 F#4:1", "A4:2 C5:1.75", "D4:2 C4:1.75"),
    ("Gm", "G1", "G4:1.5 D4:0.5 C4:0.5 Bb3:1.5", "Bb4:2 G4:1.75", "D4:2 Bb3:1.75"),
    ("Ehd", "E2", "G3:1 Bb3:1.5 D4:1.25 r:0.25", "Bb4:1.5 A4:0.5 G4:1.75", "D4:3.5"),
    ("A7", "A1", "C#4:1 Bb3:0.5 A3:0.5 G3:1 E3:1", "G4:1.5 E4:0.5 G4:0.5 Bb4:1.25", "G3:2 C#4:1.75"),
    ("Dm", "D2", "D3:3.25 r:0.75", "A4:0.5 F4:0.5 D4:2.75", "A3:3.5"),
    # Dialogue. Relative major opens up briefly before the G-minor sequence.
    ("F", "F2", "r:1 C4:0.5 A3:0.5 F3:1.75", "A4:1 C5:0.5 D5:0.5 C5:1.5 A4:0.5", "F4:3.5"),
    ("C", "E2", "G3:2 C4:1.75", "G4:1 E5:1.5 D5:0.5 C5:1", "E4:2 G4:1.75"),
    ("Dm", "D2", "F3:1 A3:0.5 Bb3:0.5 A3:1 F3:1", "D5:1.5 A4:0.5 Bb4:0.5 A4:1.5", "F4:2 A3:1.75"),
    ("Am", "C2", "E3:1 A3:1 C4:1.5 r:0.5", "C5:1.5 B4:0.5 A4:1 E4:1", "C4:3.5"),
    ("Bb", "Bb1", "F3:1 Bb3:1.5 A3:0.5 Bb3:1", "F4:1 D5:1.5 C5:0.5 D5:1", "A3:1 Bb3:2.75"),
    ("F", "A1", "C4:1.5 F3:0.5 A3:1 C4:1", "F5:1.5 E5:0.5 C5:1 A4:1", "C4:1.5 F4:2.25"),
    ("Gm", "G1", "D4:1 Bb3:1 G3:1 D3:1", "Bb4:0.5 C5:0.5 D5:1 F5:0.5 Eb5:0.5 D5:1", "G4:2 Bb3:1.75"),
    ("A7", "A1", "E3:1 A3:0.5 Bb3:0.5 A3:1 C#4:1", "E5:1 D5:0.5 C#5:0.5 Bb4:1 A4:1", "C#4:2 E4:1.75"),
    ("Gm", "G1", "D4:0.75 C4:0.25 Bb3:1 G3:1 D4:1", "Bb4:0.5 D5:0.5 G5:1 F5:1 D5:1", "G4:1 D4:2.75"),
    ("Eb", "Eb2", "Eb4:1 Bb3:1 G3:1 Bb3:1", "Eb5:0.5 G5:0.5 F5:1 Eb5:1 Bb4:1", "G4:1.5 Bb4:2.25"),
    ("C", "C2", "E4:1 C4:1 G3:1 C4:1", "C5:0.5 E5:0.5 G5:1 G5:0.5 F5:0.5 E5:1", "G4:1 E4:2.75"),
    ("DmF", "F2", "D4:1 F4:1 E4:0.5 D4:0.5 A3:1", "F5:1 E5:0.5 D5:1.5 A4:1", "A4:2 F4:1.75"),
    ("Gm", "G1", "Bb3:0.5 D4:0.5 G4:1 F4:0.5 Eb4:0.5 D4:1", "Bb4:0.5 D5:0.5 G5:1 A5:0.5 G5:0.5 F5:1", "D4:1 G4:1 Bb4:1 A4:0.75"),
    ("Ehd", "E2", "G3:1 Bb3:1 D4:1 C4:1", "E5:1 G5:1 Bb5:1 A5:0.5 G5:0.5", "Bb4:2 D5:1.75"),
    ("Asus", "A1", "D4:1.5 E4:0.5 G4:1 E4:1", "F5:1 E5:1 D5:1 G5:1", "A4:1 G4:2.75"),
    ("A7", "A1", "C#4:1.5 Bb3:0.5 A3:1 r:1", "E5:1 Bb4:0.5 A4:0.5 C#5:1.5 r:0.5", "E4:1 G4:1 C#4:1.5"),
    # Return. Cello begins alone again; this time the violin inherits its motif.
    ("Dm", "D2", "D3:1 A3:1.5 Bb3:0.5 A3:0.75", "", "r:2 F4:1.75"),
    ("Bb", "Bb1", "F3:1 D4:1.5 E4:0.5 D4:1", "r:1.5 D5:1 C5:0.5 Bb4:0.75", "F4:1 D4:2.75"),
    ("Gm", "G1", "C4:0.5 Bb3:1.5 G3:1 D4:1", "G4:1 D5:1.5 Eb5:0.5 D5:1", "Bb3:3.5"),
    ("A7", "A1", "C#4:1.5 E4:0.5 G4:0.75 E4:0.25 C#4:1", "C#5:1 E5:1.5 F5:0.5 E5:1", "A4:2 G4:1.75"),
    ("DmF", "F2", "D4:1 A3:1.5 Bb3:0.5 C4:1", "D5:0.5 A4:0.5 F5:1.5 E5:0.5 D5:1", "F4:2 A4:1.75"),
    ("Eb", "Eb2", "Bb3:1 Eb4:1.5 D4:0.5 Eb4:1", "G5:1.5 F5:0.5 Eb5:1 Bb4:1", "G4:3.5"),
    ("Gm", "G1", "D4:1 Bb3:1 G3:1 D4:1", "D5:1.5 C5:0.5 Bb4:1 G4:1", "G4:2 D4:1.75"),
    ("A7", "A1", "E4:1 G4:1.5 E4:0.5 C#4:1", "A4:1 E5:1.5 D5:0.5 C#5:1", "C#4:2 G4:1.75"),
    ("Dm", "D2", "D4:1.5 A3:0.5 Bb3:0.5 A3:0.5 F3:1", "D5:1 A5:1.5 Bb5:0.5 A5:1", "F4:1 A4:2.75"),
    ("C", "C2", "G3:1 E4:1.5 D4:0.5 C4:1", "G5:1.5 E5:0.5 D5:0.5 C5:1.5", "E4:2 G4:1.75"),
    ("Bb", "Bb1", "D4:1 F4:1.5 Eb4:0.5 D4:1", "F5:1 A5:0.5 G5:0.5 F5:1.5 D5:0.5", "Bb4:2 F4:1.75"),
    ("Gm", "G1", "Bb3:1 D4:1.5 C4:0.5 Bb3:1", "G5:1.5 D5:0.5 Eb5:0.5 D5:1.5", "G4:2 Bb4:1.75"),
    ("DmA", "A1", "A3:1 D4:1.5 E4:0.5 F4:1", "A5:1 F5:1 E5:0.5 D5:1.5", "F4:1.5 A4:2.25"),
    ("A7", "A1", "E4:1 Bb3:0.5 C#4:1.75 r:0.75", "E5:1 G5:0.5 F5:0.5 E5:1 C#5:1", "G4:2 E4:1.75"),
    ("Dm", "D2", "D4:1 A3:0.5 Bb3:0.5 A3:1 F3:1", "D5:2.5 A4:1 F4:0.5", "F4:2 D4:1.75"),
    ("Dm", "D2", "D3:3.25 r:0.75", "D4:3.25 r:0.75", "A3:3.25"),
    # Coda. The upper parts fall away before the final cello response.
    ("Bb", "Bb1", "r:1 F3:1 D4:1.5 r:0.5", "r:2 F4:1.5", ""),
    ("GmB", "Bb1", "Bb3:1.5 A3:0.5 G3:1 D4:1", "G4:2 D4:1.75", "Bb3:3.75"),
    ("Eb", "Eb2", "Eb4:1 D4:0.5 Bb3:0.5 G3:1 Bb3:1", "Bb4:2 G4:1.75", "Eb4:3.5"),
    ("DmF", "F2", "A3:1 D4:1.5 Bb3:0.5 A3:1", "A4:2 F4:1.75", "D4:3.5"),
    ("Ehd", "E2", "G3:1 Bb3:1.5 D4:1.25 r:0.25", "F4:1 E4:1 D4:1.75", "Bb3:3.5"),
    ("Asus", "A1", "E3:1 A3:1.5 G3:0.5 E3:1", "E4:2 D4:1.75", "G3:3.5"),
    ("A7", "A1", "C#3:1.5 E3:0.5 G3:1 E3:0.75 r:0.25", "C#4:2 E4:1.25", ""),
    ("Dm", "D2", "D3:3.3", "F4:2.5", "A3:2.8"),
)


def tempos(points=TEMPO_POINTS):
    result = []
    for (start, first), (end, last) in zip(points, points[1:]):
        for bar in range(start, end):
            bpm = first + (last - first) * (bar - start) / (end - start)
            result.append(round(60_000_000 / bpm))
    result.append(round(60_000_000 / points[-1][1]))
    return tuple(result)


def perform(seed=1703):
    generator = random.Random(seed)
    notes = []

    def add(part, name, bar, beat, length, velocity, articulation):
        part_spec = PARTS[part]
        key = pitch(name)
        if not part_spec.low <= key <= part_spec.high:
            raise ValueError(f"{name} outside {part_spec.name} range in bar {bar + 1}")
        position = bar * BEATS_PER_BAR + beat
        timing = (0.008, 0.004, 0.014, 0.012, -0.003)[part]
        start = max(0.0, position + timing + generator.uniform(-0.006, 0.006))
        attack = max(1, min(127, round(velocity + generator.uniform(-2, 2))))
        expression = (80, 107, 77) if part < 4 else (103, 105, 99)
        if articulation == "short":
            expression = (91, 108, 91)
        notes.append(Note(part, key, start, length, attack, expression, articulation))

    for bar, (chord, bass, *voices) in enumerate(ROWS):
        phrase = (bar % 8) / 7
        intensity = 60 + 10 * sin(pi * phrase)
        intensity += -13 if bar < 8 else 7 if 24 <= bar < 40 else 10 if 44 <= bar < 55 else 0
        if bar >= 56:
            intensity -= 5 + (bar - 56) * 1.65
        for part, voice in enumerate(voices):
            beat = 0.0
            for token in voice.split():
                name, duration = token.split(":")
                length = float(duration)
                if name != "r":
                    articulation = "short" if length <= 0.55 else "bowed"
                    accent = (5 if 0.95 <= beat <= 1.15 else 0) + (2 if length >= 1.5 else -2)
                    gate = 0.91 if articulation == "short" else 0.985
                    add(part, name, bar, beat, length * gate, intensity + accent - (0, 2, 10)[part], articulation)
                beat += length
            if beat > BEATS_PER_BAR + 1e-8:
                raise ValueError(f"Voice exceeds bar {bar + 1}: {voice}")

        anchors = (0, 2.45) if 24 <= bar < 39 or 44 <= bar < 54 else (0,)
        if bar >= 2:
            for beat in anchors:
                if beat == 0:
                    add(3, bass, bar, 0, 2.9 if len(anchors) == 1 else 2.1, intensity - 16, "bowed")
                else:
                    add(3, bass, bar, beat, 1.15, intensity - 21, "bowed")

        low, middle, high, top = CHORDS[chord]
        if bar == 63:
            figure = ((0, low), (0.04, middle), (0.08, high), (0.12, top))
        elif bar in (7, 15, 23, 39, 55, 61, 62):
            figure = ((0, low), (1, middle), (1.07, high), (2.5, top))
        elif 24 <= bar < 39 or 44 <= bar < 54:
            figure = ((0, low), (0.5, middle), (1, high), (1.5, top), (2, middle), (2.5, high), (3.25, top))
        else:
            figure = ((0, low), (0.76, middle), (1.02, high), (1.10, top), (2.40, middle), (3.10, high))
        for beat, name in figure:
            length = min(1.7 if bar == 63 else 0.77 if beat == 0 else 0.56, 4 - beat)
            add(4, name, bar, beat, length, intensity - 10 + (4 if beat == 0 else 0), "pluck")
    return tuple(sorted(notes, key=lambda note: (note.start, note.part, note.pitch)))
