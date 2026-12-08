"""'The Weight of the Crown', second pass (variant "live", file suffix -v2).

The notes, tempo map and form are the classic version's. What changes is the
performance and the sound: ensemble violin samples with tremolo before the climax,
phrase-shaped expression curves, legato overlaps, gentle vibrato, fixed-seed
humanising with round-robin takes, and a recorded church instead of the synthetic
room. Selected with `--piece weight-of-the-crown --variant live`.
"""

import score_weight_of_the_crown as base
from score import Part


TITLE = base.TITLE
SLUG = base.SLUG + "-v2"
BEATS_PER_BAR = base.BEATS_PER_BAR
KEY_SIGNATURE = base.KEY_SIGNATURE
TAIL_SECONDS = base.TAIL_SECONDS
FADE_OUT = base.FADE_OUT
RING_BEATS = base.RING_BEATS
SECTIONS = base.SECTIONS
ROWS = base.ROWS
INTENSITY = base.INTENSITY
SOLO_CELLO, VIOLIN_I, VIOLIN_II, OSTINATO, BASS, TIMPANI = (
    base.SOLO_CELLO, base.VIOLIN_I, base.VIOLIN_II, base.OSTINATO, base.BASS, base.TIMPANI)
tempos = base.tempos

# Same seats and pan as the classic version; the violins are ensemble recordings.
PARTS = tuple(
    Part(part.name, "violinsection", part.program, part.pan, part.gain, part.low, part.high)
    if part.family == "violin" else part
    for part in base.PARTS
)
TREMOLO_FAMILY = "violintrem"
EXTRA_FAMILIES = (TREMOLO_FAMILY,)

# Extra vibrato in cents, rate in hertz and delay in seconds, on long bowed notes.
VIBRATO = {SOLO_CELLO: (6.0, 5.2, 0.35), VIOLIN_I: (5.0, 5.7, 0.30)}

# A real church (see impulse-responses.json) replaces the synthetic room.
# `wet` is the wet RMS as a fraction of the dry RMS.
IMPULSE = {"file": "church_kalvtrask.wav", "wet": 0.40, "predelay": 0.012, "cutoff": 7500}


def perform(seed=1703):
    return base.perform(seed, live=True)
