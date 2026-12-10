"""Write a Standard MIDI File with one conductor track and one track per part."""

import struct

import score


PPQ = 960
# Families whose MIDI tracks carry no bow-style expression controllers.
PLUCKED_OR_STRUCK = ("harpsichord", "timpani")


def variable_length(value):
    data = [value & 0x7f]
    value >>= 7
    while value:
        data.append((value & 0x7f) | 0x80)
        value >>= 7
    return bytes(reversed(data))


def meta(kind, data):
    return bytes((0xff, kind)) + variable_length(len(data)) + data


def track(events, end):
    data = bytearray()
    previous = 0
    for tick, _, message in sorted(events):
        data.extend(variable_length(tick - previous))
        data.extend(message)
        previous = tick
    data.extend(variable_length(max(0, end - previous)))
    data.extend(meta(0x2f, b""))
    return b"MTrk" + struct.pack(">I", len(data)) + data


def bounds(note):
    return round(note.start * PPQ), round((note.start + note.length) * PPQ)


def expression_at(expression, progress):
    first, peak, last = expression
    if progress < 0.4:
        return first + (peak - first) * (progress / 0.4)
    return peak + (last - peak) * ((progress - 0.4) / 0.6)


def write_midi(path, notes, piece=score):
    tempo_map = piece.tempos()
    bar_ticks = piece.BEATS_PER_BAR * PPQ
    end = len(tempo_map) * bar_ticks
    conductor = [
        (0, 0, meta(0x03, piece.TITLE.encode("ascii"))),
        (0, 0, meta(0x58, bytes((4, 2, 24, 8)))),
        (0, 0, meta(0x59, bytes((piece.KEY_SIGNATURE[0] & 0xff, piece.KEY_SIGNATURE[1])))),
    ]
    for bar, tempo in enumerate(tempo_map):
        conductor.append((bar * bar_ticks, 0, meta(0x51, tempo.to_bytes(3, "big"))))
    for bar, name in piece.SECTIONS:
        conductor.append((bar * bar_ticks, 0, meta(0x06, name.encode("ascii"))))
    tracks = [track(conductor, end)]
    for channel, part in enumerate(piece.PARTS):
        control = 0xb0 | channel
        events = [
            (0, 0, meta(0x03, part.name.encode("ascii"))),
            (0, 0, bytes((0xc0 | channel, part.program))),
            (0, 0, bytes((control, 10, part.pan))),
        ]
        for note in notes:
            if note.part != channel:
                continue
            start, stop = bounds(note)
            events.append((start, 3, bytes((0x90 | channel, note.pitch, note.velocity))))
            events.append((stop, 1, bytes((0x80 | channel, note.pitch, 0))))
            if part.family in PLUCKED_OR_STRUCK:
                continue
            steps = max(2, round(note.length * 5))
            for step in range(steps):
                position = step / steps
                tick = start + round((stop - start) * position)
                expression = round(expression_at(note.expression, position))
                events.append((tick, 2, bytes((control, 11, expression))))
                modulation = min(127, expression - 50 + note.velocity // 2)
                events.append((tick, 2, bytes((control, 1, modulation))))
        tracks.append(track(events, end))
    header = b"MThd" + struct.pack(">IHHH", 6, 1, len(tracks), PPQ)
    path.write_bytes(header + b"".join(tracks))
