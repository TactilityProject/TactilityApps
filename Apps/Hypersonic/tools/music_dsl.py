"""Shared pattern helpers for Hypersonic's .bleep song generators.

The `.bleep` format has four monophonic channels, so these helpers keep patterns readable:
melodies are lists of MIDI notes (None = hold, REST = silence), arpeggios are chord tones, bass
lines are semitone offsets, and drums are 16-step strings. Everything is expanded to the 16-token
text form that Bleep expects.
"""

from __future__ import annotations

from pathlib import Path

REST = "..."
HOLD = "---"

NOTE_NAMES = ("C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-")

# Chord intervals from the root, in semitones. The fourth note is the octave.
CHORDS = {
    "min": (0, 3, 7, 12),
    "maj": (0, 4, 7, 12),
    "min7": (0, 3, 7, 10),
    "maj7": (0, 4, 7, 11),
    "dom7": (0, 4, 7, 10),
}

ARP_UP = (0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3)
ARP_ROLL = (0, 1, 2, 3, 2, 1, 0, 1, 0, 1, 2, 3, 2, 1, 0, 1)
ARP_SPARSE = (0, None, 1, None, 2, None, 3, None, 2, None, 1, None, 0, None, 1, None)

BASS_OCT8 = (0, None, 12, None, 0, None, 12, None, 0, None, 12, None, 0, None, 12, None)
BASS_DRIVE = (0, None, 0, 12, None, 0, 12, None, 0, None, 0, 12, None, 0, 12, None)
BASS_SYNC = (0, 0, None, 12, 0, None, 0, 12, None, 0, 0, 12, None, 0, 12, None)
BASS_PEDAL = (0, None, None, None, 12, None, None, None, 0, None, None, None, 12, None, None, None)

KICK = "K.."
SNARE = "S.."
HAT = "H.."
DRUM_REST = "..."


def note_name(midi: int) -> str:
    if not 0 <= midi <= 127:
        raise ValueError(f"MIDI note out of range: {midi}")
    return f"{NOTE_NAMES[midi % 12]}{midi // 12 - 1}"


_NOTE_INDEX = {name: index for index, name in enumerate(NOTE_NAMES)}


def parse_note(text: str) -> int:
    """The inverse of note_name(), for transposing existing .bleep tokens."""
    if len(text) != 3 or text[:2] not in _NOTE_INDEX or not text[2].isdigit():
        raise ValueError(f"not a Bleep note: {text}")
    return (int(text[2]) + 1) * 12 + _NOTE_INDEX[text[:2]]


def melody(events) -> list[str]:
    """16 events: int = note, None = hold, REST = silence."""
    if len(events) != 16:
        raise ValueError(f"melody needs 16 events, got {len(events)}")
    out = []
    for event in events:
        if event is None:
            out.append(HOLD)
        elif event == REST:
            out.append(REST)
        elif isinstance(event, str):
            out.append(event)
        else:
            out.append(note_name(int(event)))
    return out


def arp(root: int, quality: str, pattern=ARP_ROLL) -> list[str]:
    """A 16-step arpeggio. None entries become rests."""
    intervals = CHORDS[quality]
    out = []
    for step in pattern:
        if step is None:
            out.append(REST)
        else:
            out.append(note_name(root + intervals[step % len(intervals)]))
    return out


def bass(root: int, pattern=BASS_OCT8) -> list[str]:
    """A 16-step bass line from semitone offsets. None entries become rests."""
    out = []
    for step in pattern:
        if step is None:
            out.append(REST)
        elif step == HOLD:
            out.append(HOLD)
        else:
            out.append(note_name(root + int(step)))
    return out


def drums(pattern) -> list[str]:
    if isinstance(pattern, str):
        pattern = pattern.split()
    if len(pattern) != 16:
        raise ValueError(f"drum bar needs 16 steps, got {len(pattern)}")
    return list(pattern)


def bar(lead, harmony, bassline, drumline) -> tuple[list[str], ...]:
    return (lead, harmony, bassline, drumline)


def write_song(path: Path, bpm: int, comment: str, bars) -> Path:
    lines = []
    for comment_line in comment.splitlines():
        lines.append(f"# {comment_line}")
    lines.append(f"bpm {bpm}")
    for index, (lead, harmony, bassline, drumline) in enumerate(bars):
        lines.append("bar")
        for channel, tokens in zip(("lead", "harmony", "bass", "drums"),
                                   (lead, harmony, bassline, drumline)):
            if len(tokens) != 16:
                raise ValueError(f"{path.name} bar {index}: {channel} has {len(tokens)} tokens")
            lines.append(f"{channel:<8}" + " ".join(tokens))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("\n".join(lines) + "\n", newline="\n")
    return path
