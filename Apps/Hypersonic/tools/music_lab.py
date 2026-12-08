#!/usr/bin/env python3
"""Music lab for Hypersonic: title-theme candidates and fast host renders.

The shared pattern DSL lives in `music_dsl.py`. This script is a development scratchpad, not the
shipping generator. It writes candidate `.bleep` files and WAV previews under `build/music-lab/`,
using the host `bleep_render` tool so you can listen without flashing a device.

Build the renderer first (from the repository root):

    mkdir -p Apps/Hypersonic/build/music-lab
    g++ -std=c++17 -O2 -I Libraries/Bleep/Include \
        Apps/Hypersonic/tools/bleep_render.cpp \
        Libraries/Bleep/Source/Song.cpp \
        Libraries/Bleep/Source/Synth.cpp \
        Libraries/Bleep/Source/Sequencer.cpp \
        -o Apps/Hypersonic/build/music-lab/bleep_render

Then run:

    python3 Apps/Hypersonic/tools/music_lab.py
"""

from __future__ import annotations

import subprocess
from pathlib import Path

from music_dsl import (
    ARP_ROLL,
    ARP_SPARSE,
    BASS_DRIVE,
    BASS_OCT8,
    BASS_PEDAL,
    BASS_SYNC,
    DRUM_REST,
    HAT,
    HOLD,
    KICK,
    REST,
    SNARE,
    arp,
    bar,
    bass,
    drums,
    melody,
    note_name,
    parse_note,
    write_song,
)

ROOT = Path(__file__).resolve().parent.parent
OUT_DIR = ROOT / "build" / "music-lab"
RENDERER = OUT_DIR / "bleep_render"


def write_lab_song(name: str, bpm: int, comment: str, bars) -> Path:
    return write_song(OUT_DIR / f"{name}.bleep", bpm, comment, bars)


def render(path: Path, loops: int = 2) -> None:
    if not RENDERER.is_file():
        raise SystemExit(f"missing {RENDERER}; build it first (see the script docstring)")
    wav = path.with_suffix(".wav")
    subprocess.run(
        [str(RENDERER), str(path), str(wav), "--loops", str(loops), "--stems"],
        check=True,
    )


# ---------------------------------------------------------------------------
# Title A: "Cold Orbit" - A minor, atmospheric but moving
# ---------------------------------------------------------------------------

def title_a() -> Path:
    # Am | F | C | G in the A sections; Dm | Am | F | E in the break.
    am, f, c, g, dm, e = 45, 41, 48, 43, 50, 52

    bars = []
    # Intro: arpeggio and octave bass, no drums; a high lead note enters in bar 3.
    bars.append(bar(
        melody([REST] * 16),
        arp(69, "min", ARP_SPARSE),
        bass(am, BASS_OCT8),
        drums([DRUM_REST] * 16),
    ))
    bars.append(bar(
        melody([REST] * 16),
        arp(65, "maj", ARP_SPARSE),
        bass(f, BASS_OCT8),
        drums([DRUM_REST] * 16),
    ))
    bars.append(bar(
        melody([76, None, None, None, None, None, None, None,
                74, None, None, None, None, None, None, None]),
        arp(72, "maj", ARP_SPARSE),
        bass(c, BASS_OCT8),
        drums([DRUM_REST] * 16),
    ))
    bars.append(bar(
        melody([74, None, None, None, 71, None, None, None,
                67, None, None, None, 69, None, None, None]),
        arp(67, "maj", ARP_SPARSE),
        bass(g, BASS_OCT8),
        drums([DRUM_REST, DRUM_REST, HAT, DRUM_REST,
               DRUM_REST, DRUM_REST, HAT, DRUM_REST,
               DRUM_REST, DRUM_REST, HAT, DRUM_REST,
               SNARE, SNARE, SNARE, SNARE]),
    ))

    # A: the main motif, arpeggios under it.
    a_leads = [
        [69, None, 72, None, 76, None, 74, None, 72, None, 69, None, 67, None, 69, None],
        [65, None, 69, None, 72, None, 69, None, 67, None, 65, None, 64, None, 60, None],
        [64, None, 67, None, 72, None, 71, None, 67, None, 64, None, 62, None, 60, None],
        [62, None, 67, None, 71, None, 69, None, 67, None, 62, None, 59, None, 55, None],
    ]
    a_chords = [(69, "min"), (65, "maj"), (72, "maj"), (67, "maj")]
    a_roots = [am, f, c, g]
    a_drums = [
        KICK, DRUM_REST, HAT, DRUM_REST, SNARE, DRUM_REST, HAT, DRUM_REST,
        KICK, DRUM_REST, HAT, DRUM_REST, SNARE, DRUM_REST, HAT, DRUM_REST,
    ]
    for lead, (arp_root, quality), root in zip(a_leads, a_chords, a_roots):
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            bass(root, BASS_SYNC),
            drums(a_drums),
        ))

    # A': higher lead, busier drums.
    a2_leads = [
        [81, None, 84, None, 88, None, 86, None, 84, None, 81, None, 79, None, 81, None],
        [77, None, 81, None, 84, None, 81, None, 79, None, 77, None, 76, None, 72, None],
        [76, None, 79, None, 84, None, 83, None, 79, None, 76, None, 74, None, 72, None],
        [74, None, 79, None, 83, None, 81, None, 79, None, 74, None, 71, None, 67, None],
    ]
    a2_drums = [
        KICK, DRUM_REST, HAT, KICK, SNARE, DRUM_REST, HAT, DRUM_REST,
        KICK, KICK, HAT, DRUM_REST, SNARE, DRUM_REST, HAT, HAT,
    ]
    for lead, (arp_root, quality), root in zip(a2_leads, a_chords, a_roots):
        bars.append(bar(
            melody(lead),
            arp(arp_root + 12, quality, ARP_ROLL),
            bass(root, BASS_DRIVE),
            drums(a2_drums),
        ))

    # Break: long lead notes over Dm | Am | F | E; drums return in the last two bars.
    break_specs = [
        (74, [74, None, None, None, 77, None, None, None,
              81, None, None, None, 86, None, None, None],
         (62, "min"), dm, [DRUM_REST] * 16),
        (84, [84, None, None, None, 81, None, None, None,
              76, None, None, None, 81, None, None, None],
         (69, "min"), am, [DRUM_REST] * 16),
        (77, [77, None, None, None, 81, None, None, None,
              84, None, None, None, 89, None, None, None],
         (65, "maj"), f, [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                          HAT, DRUM_REST, DRUM_REST, DRUM_REST,
                          KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                          HAT, DRUM_REST, DRUM_REST, DRUM_REST]),
        (88, [88, None, None, None, 86, None, None, None,
              83, None, None, None, 80, None, None, None],
         (64, "maj"), e, [SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, SNARE, SNARE, SNARE]),
    ]
    for _, lead, (arp_root, quality), root, drumline in break_specs:
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL if quality in ("maj",) else ARP_SPARSE),
            bass(root, BASS_OCT8 if quality == "min" else BASS_DRIVE),
            drums(drumline),
        ))

    return write_lab_song(
        "title-a-cold-orbit", 116,
        "Cold Orbit / title A - A minor, atmospheric Am-F-C-G with a Dm-Am-F-E break",
        bars,
    )


# ---------------------------------------------------------------------------
# Title B: "Ignition" - E minor, faster and more aggressive
# ---------------------------------------------------------------------------

def title_b() -> Path:
    em, c, g, d, am, b = 40, 36, 43, 38, 45, 47

    bars = []
    # Two-bar build: arpeggio + hats, then a snare fill.
    bars.append(bar(
        melody([REST] * 16),
        arp(64, "min", ARP_SPARSE),
        bass(em, BASS_OCT8),
        drums([DRUM_REST] * 16),
    ))
    bars.append(bar(
        melody([REST] * 16),
        arp(64, "min", ARP_ROLL),
        bass(em, BASS_DRIVE),
        drums([DRUM_REST, DRUM_REST, HAT, DRUM_REST,
               DRUM_REST, DRUM_REST, HAT, DRUM_REST,
               DRUM_REST, DRUM_REST, HAT, DRUM_REST,
               SNARE, SNARE, SNARE, SNARE]),
    ))

    # A: driving 16th bass and a rhythmic lead riff.
    a_leads = [
        [76, 76, 79, 76, 83, None, 81, 79, 76, None, 74, None, 71, None, 76, None],
        [72, 72, 76, 72, 79, None, 77, 76, 72, None, 71, None, 67, None, 72, None],
        [74, 74, 79, 74, 83, None, 81, 79, 74, None, 71, None, 67, None, 74, None],
        [74, 74, 78, 74, 81, None, 79, 78, 74, None, 73, None, 69, None, 74, None],
    ]
    a_chords = [(64, "min"), (72, "maj"), (67, "maj"), (62, "maj")]
    a_roots = [em, c, g, d]
    a_drums = [
        KICK, DRUM_REST, HAT, DRUM_REST, SNARE, DRUM_REST, HAT, DRUM_REST,
        KICK, KICK, HAT, DRUM_REST, SNARE, DRUM_REST, HAT, HAT,
    ]
    for lead, (arp_root, quality), root in zip(a_leads, a_chords, a_roots):
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            bass(root, BASS_DRIVE),
            drums(a_drums),
        ))

    # A': same chords, busier lead and 16th hats.
    a2_leads = [
        [76, 79, 83, 79, 88, None, 86, 83, 79, None, 76, None, 74, None, 76, None],
        [72, 76, 79, 76, 84, None, 83, 79, 76, None, 72, None, 71, None, 72, None],
        [74, 79, 83, 79, 86, None, 83, 81, 79, None, 74, None, 71, None, 74, None],
        [74, 78, 81, 78, 86, None, 84, 81, 78, None, 74, None, 73, None, 74, None],
    ]
    a2_drums = [
        KICK, HAT, HAT, KICK, SNARE, HAT, HAT, HAT,
        KICK, KICK, HAT, HAT, SNARE, HAT, HAT, HAT,
    ]
    for lead, (arp_root, quality), root in zip(a2_leads, a_chords, a_roots):
        bars.append(bar(
            melody(lead),
            arp(arp_root + 12, quality, ARP_ROLL),
            bass(root, BASS_SYNC),
            drums(a2_drums),
        ))

    # Break: Am | B | Em | C, long lead notes, then a snare build.
    break_specs = [
        ([81, None, None, None, 84, None, None, None,
          88, None, None, None, 84, None, None, None],
         (69, "min"), am, [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                           DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                           SNARE, DRUM_REST, DRUM_REST, DRUM_REST,
                           DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST]),
        ([83, None, None, None, 87, None, None, None,
          90, None, None, None, 87, None, None, None],
         (71, "maj"), b, [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                          DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                          SNARE, DRUM_REST, DRUM_REST, DRUM_REST,
                          DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST]),
        ([88, None, None, None, 86, None, None, None,
          83, None, None, None, 79, None, None, None],
         (64, "min"), em, [KICK, HAT, HAT, HAT, SNARE, HAT, HAT, HAT,
                           KICK, HAT, HAT, HAT, SNARE, HAT, HAT, HAT]),
        ([84, None, None, None, 83, None, None, None,
          79, None, None, None, 76, None, None, None],
         (72, "maj"), c, [SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, SNARE, SNARE, SNARE]),
    ]
    for lead, (arp_root, quality), root, drumline in break_specs:
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            bass(root, BASS_PEDAL if quality == "min" else BASS_DRIVE),
            drums(drumline),
        ))

    return write_lab_song(
        "title-b-ignition", 126,
        "Ignition / title B - E minor, Em-C-G-D drive with an Am-B-Em-C break",
        bars,
    )


# ---------------------------------------------------------------------------
# Title C: "Night Run" - D minor, half-time swagger
# ---------------------------------------------------------------------------

def title_c() -> Path:
    dm, bb, f, c, gm, a = 38, 34, 41, 36, 43, 45

    bars = []
    # Intro: half-time hats and a syncopated bass.
    bars.append(bar(
        melody([REST] * 16),
        arp(62, "min", ARP_SPARSE),
        bass(dm, BASS_PEDAL),
        drums([KICK, DRUM_REST, DRUM_REST, DRUM_REST,
               DRUM_REST, DRUM_REST, HAT, DRUM_REST,
               SNARE, DRUM_REST, DRUM_REST, DRUM_REST,
               DRUM_REST, DRUM_REST, HAT, DRUM_REST]),
    ))
    bars.append(bar(
        melody([REST] * 16),
        arp(58, "maj", ARP_SPARSE),
        bass(bb, BASS_PEDAL),
        drums([KICK, DRUM_REST, DRUM_REST, DRUM_REST,
               DRUM_REST, DRUM_REST, HAT, DRUM_REST,
               SNARE, DRUM_REST, DRUM_REST, DRUM_REST,
               DRUM_REST, DRUM_REST, HAT, DRUM_REST]),
    ))
    bars.append(bar(
        melody([REST] * 16),
        arp(65, "maj", ARP_SPARSE),
        bass(f, BASS_PEDAL),
        drums([KICK, DRUM_REST, DRUM_REST, DRUM_REST,
               DRUM_REST, DRUM_REST, HAT, DRUM_REST,
               SNARE, DRUM_REST, DRUM_REST, DRUM_REST,
               DRUM_REST, DRUM_REST, HAT, DRUM_REST]),
    ))
    bars.append(bar(
        melody([REST] * 16),
        arp(60, "maj", ARP_SPARSE),
        bass(c, BASS_PEDAL),
        drums([KICK, DRUM_REST, DRUM_REST, DRUM_REST,
               DRUM_REST, DRUM_REST, HAT, DRUM_REST,
               SNARE, DRUM_REST, DRUM_REST, DRUM_REST,
               SNARE, SNARE, SNARE, SNARE]),
    ))

    # A: sparse lead over half-time drums.
    a_leads = [
        [74, None, None, None, 77, None, None, None, 81, None, 79, None, 77, None, 74, None],
        [70, None, None, None, 74, None, None, None, 77, None, 76, None, 74, None, 70, None],
        [72, None, None, None, 77, None, None, None, 81, None, 79, None, 77, None, 72, None],
        [76, None, None, None, 79, None, None, None, 84, None, 83, None, 79, None, 76, None],
    ]
    a_chords = [(62, "min"), (58, "maj"), (65, "maj"), (60, "maj")]
    a_roots = [dm, bb, f, c]
    a_drums = [
        KICK, DRUM_REST, HAT, DRUM_REST, DRUM_REST, DRUM_REST, HAT, DRUM_REST,
        SNARE, DRUM_REST, HAT, DRUM_REST, DRUM_REST, DRUM_REST, HAT, HAT,
    ]
    for lead, (arp_root, quality), root in zip(a_leads, a_chords, a_roots):
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            bass(root, BASS_SYNC),
            drums(a_drums),
        ))

    # A': busier lead, extra kick.
    a2_leads = [
        [86, None, 84, None, 81, None, 79, None, 77, None, 74, None, 77, None, 81, None],
        [82, None, 81, None, 77, None, 76, None, 74, None, 70, None, 74, None, 77, None],
        [84, None, 81, None, 77, None, 76, None, 72, None, 69, None, 72, None, 77, None],
        [83, None, 79, None, 76, None, 74, None, 72, None, 67, None, 72, None, 76, None],
    ]
    a2_drums = [
        KICK, DRUM_REST, HAT, KICK, DRUM_REST, DRUM_REST, HAT, DRUM_REST,
        SNARE, DRUM_REST, HAT, DRUM_REST, KICK, DRUM_REST, HAT, HAT,
    ]
    for lead, (arp_root, quality), root in zip(a2_leads, a_chords, a_roots):
        bars.append(bar(
            melody(lead),
            arp(arp_root + 12, quality, ARP_ROLL),
            bass(root, BASS_DRIVE),
            drums(a2_drums),
        ))

    # Break: Gm | Bb | A | A, with a snare build back to Dm.
    break_specs = [
        ([82, None, None, None, 86, None, None, None,
          89, None, None, None, 86, None, None, None],
         (67, "min"), gm, [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                           DRUM_REST, DRUM_REST, HAT, DRUM_REST,
                           SNARE, DRUM_REST, DRUM_REST, DRUM_REST,
                           DRUM_REST, DRUM_REST, HAT, DRUM_REST]),
        ([82, None, None, None, 86, None, None, None,
          89, None, None, None, 86, None, None, None],
         (70, "maj"), bb, [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                           DRUM_REST, DRUM_REST, HAT, DRUM_REST,
                           SNARE, DRUM_REST, DRUM_REST, DRUM_REST,
                           DRUM_REST, DRUM_REST, HAT, DRUM_REST]),
        ([81, None, None, None, 85, None, None, None,
          88, None, None, None, 85, None, None, None],
         (69, "maj"), a, [KICK, DRUM_REST, HAT, DRUM_REST,
                          SNARE, DRUM_REST, HAT, DRUM_REST,
                          KICK, DRUM_REST, HAT, DRUM_REST,
                          SNARE, DRUM_REST, HAT, HAT]),
        ([81, None, None, None, 85, None, None, None,
          88, None, None, None, 81, None, None, None],
         (69, "maj"), a, [SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, SNARE, SNARE, SNARE]),
    ]
    for lead, (arp_root, quality), root, drumline in break_specs:
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            bass(root, BASS_PEDAL),
            drums(drumline),
        ))

    return write_lab_song(
        "title-c-night-run", 112,
        "Night Run / title C - D minor half-time, Dm-Bb-F-C with a Gm-Bb-A break",
        bars,
    )


def title_b2() -> Path:
    """Ignition v2: a four-bar intro with a lead pickup, then the same A/A'/break form."""
    em, c, g, d, am, b = 40, 36, 43, 38, 45, 47

    bars = []
    # Four-bar intro: sparse, then arpeggio, then a pickup figure.
    bars.append(bar(
        melody([REST] * 16),
        arp(64, "min", ARP_SPARSE),
        bass(em, BASS_PEDAL),
        drums([DRUM_REST] * 16),
    ))
    bars.append(bar(
        melody([REST] * 16),
        arp(64, "min", ARP_ROLL),
        bass(em, BASS_OCT8),
        drums([KICK, DRUM_REST, HAT, DRUM_REST,
               DRUM_REST, DRUM_REST, HAT, DRUM_REST,
               KICK, DRUM_REST, HAT, DRUM_REST,
               DRUM_REST, DRUM_REST, HAT, DRUM_REST]),
    ))
    bars.append(bar(
        melody([76, None, None, None, 79, None, None, None,
                83, None, None, None, 88, None, None, None]),
        arp(64, "min", ARP_ROLL),
        bass(em, BASS_DRIVE),
        drums([KICK, DRUM_REST, HAT, DRUM_REST,
               SNARE, DRUM_REST, HAT, DRUM_REST,
               KICK, KICK, HAT, DRUM_REST,
               SNARE, DRUM_REST, HAT, HAT]),
    ))
    bars.append(bar(
        melody([86, None, None, None, 83, None, None, None,
                79, None, None, None, 75, None, None, None]),
        arp(64, "min", ARP_ROLL),
        bass(em, BASS_DRIVE),
        drums([KICK, DRUM_REST, HAT, DRUM_REST,
               SNARE, DRUM_REST, HAT, DRUM_REST,
               SNARE, SNARE, SNARE, SNARE,
               SNARE, SNARE, SNARE, SNARE]),
    ))

    # A section, with a small fill at the end.
    a_leads = [
        [76, 76, 79, 76, 83, None, 81, 79, 76, None, 74, None, 71, None, 76, None],
        [72, 72, 76, 72, 79, None, 77, 76, 72, None, 71, None, 67, None, 72, None],
        [74, 74, 79, 74, 83, None, 81, 79, 74, None, 71, None, 67, None, 74, None],
        [74, 74, 78, 74, 81, None, 79, 78, 74, None, 73, None, 69, None, 74, None],
    ]
    a_chords = [(64, "min"), (72, "maj"), (67, "maj"), (62, "maj")]
    a_roots = [em, c, g, d]
    a_drums = [
        KICK, DRUM_REST, HAT, DRUM_REST, SNARE, DRUM_REST, HAT, DRUM_REST,
        KICK, KICK, HAT, DRUM_REST, SNARE, DRUM_REST, HAT, HAT,
    ]
    for index, (lead, (arp_root, quality), root) in enumerate(zip(a_leads, a_chords, a_roots)):
        drumline = list(a_drums)
        if index == len(a_leads) - 1:
            drumline[-4:] = [SNARE, HAT, SNARE, SNARE]
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            bass(root, BASS_DRIVE),
            drums(drumline),
        ))

    # A' section, with a bigger fill into the break.
    a2_leads = [
        [76, 79, 83, 79, 88, None, 86, 83, 79, None, 76, None, 74, None, 76, None],
        [72, 76, 79, 76, 84, None, 83, 79, 76, None, 72, None, 71, None, 72, None],
        [74, 79, 83, 79, 86, None, 83, 81, 79, None, 74, None, 71, None, 74, None],
        [74, 78, 81, 78, 86, None, 84, 81, 78, None, 74, None, 73, None, 74, None],
    ]
    a2_drums = [
        KICK, HAT, HAT, KICK, SNARE, HAT, HAT, HAT,
        KICK, KICK, HAT, HAT, SNARE, HAT, HAT, HAT,
    ]
    for index, (lead, (arp_root, quality), root) in enumerate(zip(a2_leads, a_chords, a_roots)):
        drumline = list(a2_drums)
        if index == len(a2_leads) - 1:
            drumline[-4:] = [SNARE, SNARE, SNARE, SNARE]
        bars.append(bar(
            melody(lead),
            arp(arp_root + 12, quality, ARP_ROLL),
            bass(root, BASS_SYNC),
            drums(drumline),
        ))

    # Break: Am | B | Em | C, long lead notes and a final snare build.
    break_specs = [
        ([81, None, None, None, 84, None, None, None,
          88, None, None, None, 84, None, None, None],
         (69, "min"), am, [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                           DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                           SNARE, DRUM_REST, DRUM_REST, DRUM_REST,
                           DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST]),
        ([83, None, None, None, 87, None, None, None,
          90, None, None, None, 87, None, None, None],
         (71, "maj"), b, [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                          DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                          SNARE, DRUM_REST, DRUM_REST, DRUM_REST,
                          DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST]),
        ([88, None, None, None, 86, None, None, None,
          83, None, None, None, 79, None, None, None],
         (64, "min"), em, [KICK, HAT, HAT, HAT, SNARE, HAT, HAT, HAT,
                           KICK, HAT, HAT, HAT, SNARE, HAT, HAT, HAT]),
        ([84, None, None, None, 83, None, None, None,
          79, None, None, None, 76, None, None, None],
         (72, "maj"), c, [SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, SNARE, SNARE, SNARE]),
    ]
    for lead, (arp_root, quality), root, drumline in break_specs:
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            bass(root, BASS_PEDAL if quality == "min" else BASS_DRIVE),
            drums(drumline),
        ))

    return write_lab_song(
        "title-b-ignition-v2", 126,
        "Ignition v2 - E minor, 16 bars with a four-bar build and a lead pickup",
        bars,
    )


def title_b3() -> Path:
    """Ignition v3: v1's quick two-bar jump-in, with the v2 fills and a short pickup."""
    em, c, g, d, am, b = 40, 36, 43, 38, 45, 47

    bars = []
    # Two-bar intro: sparse, then the arpeggio and a two-note pickup into the riff.
    bars.append(bar(
        melody([REST] * 16),
        arp(64, "min", ARP_SPARSE),
        bass(em, BASS_OCT8),
        drums([DRUM_REST] * 16),
    ))
    bars.append(bar(
        melody([REST] * 14 + [71, 75]),
        arp(64, "min", ARP_ROLL),
        bass(em, BASS_DRIVE),
        drums([KICK, DRUM_REST, HAT, DRUM_REST,
               DRUM_REST, DRUM_REST, HAT, DRUM_REST,
               KICK, DRUM_REST, HAT, DRUM_REST,
               SNARE, SNARE, SNARE, SNARE]),
    ))

    # A section, with a fill at the end.
    a_leads = [
        [76, 76, 79, 76, 83, None, 81, 79, 76, None, 74, None, 71, None, 76, None],
        [72, 72, 76, 72, 79, None, 77, 76, 72, None, 71, None, 67, None, 72, None],
        [74, 74, 79, 74, 83, None, 81, 79, 74, None, 71, None, 67, None, 74, None],
        [74, 74, 78, 74, 81, None, 79, 78, 74, None, 73, None, 69, None, 74, None],
    ]
    a_chords = [(64, "min"), (72, "maj"), (67, "maj"), (62, "maj")]
    a_roots = [em, c, g, d]
    a_drums = [
        KICK, DRUM_REST, HAT, DRUM_REST, SNARE, DRUM_REST, HAT, DRUM_REST,
        KICK, KICK, HAT, DRUM_REST, SNARE, DRUM_REST, HAT, HAT,
    ]
    for index, (lead, (arp_root, quality), root) in enumerate(zip(a_leads, a_chords, a_roots)):
        drumline = list(a_drums)
        if index == len(a_leads) - 1:
            drumline[-4:] = [SNARE, HAT, SNARE, SNARE]
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            bass(root, BASS_DRIVE),
            drums(drumline),
        ))

    # A' section, with a bigger fill into the break.
    a2_leads = [
        [76, 79, 83, 79, 88, None, 86, 83, 79, None, 76, None, 74, None, 76, None],
        [72, 76, 79, 76, 84, None, 83, 79, 76, None, 72, None, 71, None, 72, None],
        [74, 79, 83, 79, 86, None, 83, 81, 79, None, 74, None, 71, None, 74, None],
        [74, 78, 81, 78, 86, None, 84, 81, 78, None, 74, None, 73, None, 74, None],
    ]
    a2_drums = [
        KICK, HAT, HAT, KICK, SNARE, HAT, HAT, HAT,
        KICK, KICK, HAT, HAT, SNARE, HAT, HAT, HAT,
    ]
    for index, (lead, (arp_root, quality), root) in enumerate(zip(a2_leads, a_chords, a_roots)):
        drumline = list(a2_drums)
        if index == len(a2_leads) - 1:
            drumline[-4:] = [SNARE, SNARE, SNARE, SNARE]
        bars.append(bar(
            melody(lead),
            arp(arp_root + 12, quality, ARP_ROLL),
            bass(root, BASS_SYNC),
            drums(drumline),
        ))

    # Break: Am | B | Em | C, long lead notes and a final snare build.
    break_specs = [
        ([81, None, None, None, 84, None, None, None,
          88, None, None, None, 84, None, None, None],
         (69, "min"), am, [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                           DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                           SNARE, DRUM_REST, DRUM_REST, DRUM_REST,
                           DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST]),
        ([83, None, None, None, 87, None, None, None,
          90, None, None, None, 87, None, None, None],
         (71, "maj"), b, [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                          DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                          SNARE, DRUM_REST, DRUM_REST, DRUM_REST,
                          DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST]),
        ([88, None, None, None, 86, None, None, None,
          83, None, None, None, 79, None, None, None],
         (64, "min"), em, [KICK, HAT, HAT, HAT, SNARE, HAT, HAT, HAT,
                           KICK, HAT, HAT, HAT, SNARE, HAT, HAT, HAT]),
        ([84, None, None, None, 83, None, None, None,
          79, None, None, None, 76, None, None, None],
         (72, "maj"), c, [SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, SNARE, SNARE, SNARE]),
    ]
    for lead, (arp_root, quality), root, drumline in break_specs:
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            bass(root, BASS_PEDAL if quality == "min" else BASS_DRIVE),
            drums(drumline),
        ))

    return write_lab_song(
        "title-b-ignition-v3", 126,
        "Ignition v3 - E minor, 14 bars: v1's two-bar jump-in plus the v2 fills",
        bars,
    )


# ---------------------------------------------------------------------------
# Sector 1 candidates - immediate energy, 14-bar loop with a break and reprise
# ---------------------------------------------------------------------------

def sector1_a() -> Path:
    """Neon Assault - A minor, Am-F-G-E, 144 BPM."""
    am, f, g, e, dm = 45, 41, 43, 40, 38

    bars = []

    # A: the hook starts immediately.
    a_leads = [
        [69, None, 72, None, 76, 76, 74, 72, 69, None, 72, None, 76, None, 81, None],
        [77, None, 76, None, 72, 72, 69, 67, 65, None, 69, None, 72, None, 77, None],
        [79, None, 77, None, 74, 74, 71, 69, 67, None, 71, None, 74, None, 79, None],
        [76, None, 80, None, 83, 83, 81, 80, 76, None, 75, None, 71, None, 68, None],
    ]
    a_chords = [(57, "min"), (53, "maj"), (55, "maj"), (64, "maj")]
    a_roots = [am, f, g, e]
    a_drums = [
        KICK, DRUM_REST, HAT, DRUM_REST, SNARE, DRUM_REST, HAT, DRUM_REST,
        KICK, KICK, HAT, DRUM_REST, SNARE, DRUM_REST, HAT, HAT,
    ]
    for lead, (arp_root, quality), root in zip(a_leads, a_chords, a_roots):
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            bass(root, BASS_DRIVE),
            drums(a_drums),
        ))

    # A': same chords, 16th hats and an E-major climb at the end.
    a2_leads = [
        a_leads[0], a_leads[1], a_leads[2],
        [76, None, 80, None, 83, 83, 81, 80, 76, None, 88, None, 87, None, 83, None],
    ]
    a2_drums = [
        KICK, HAT, HAT, KICK, SNARE, HAT, HAT, HAT,
        KICK, KICK, HAT, HAT, SNARE, HAT, HAT, HAT,
    ]
    for index, (lead, (arp_root, quality), root) in enumerate(zip(a2_leads, a_chords, a_roots)):
        drumline = list(a2_drums)
        if index == len(a2_leads) - 1:
            drumline[-4:] = [SNARE, SNARE, SNARE, SNARE]
        bars.append(bar(
            melody(lead),
            arp(arp_root + 12, quality, ARP_ROLL),
            bass(root, BASS_SYNC),
            drums(drumline),
        ))

    # Break: Dm | Am | F | E, long lead notes and a build back in.
    break_specs = [
        ([74, None, None, None, 77, None, None, None,
          81, None, None, None, 86, None, None, None],
         (62, "min"), dm, [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                           DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                           SNARE, DRUM_REST, DRUM_REST, DRUM_REST,
                           DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST]),
        ([84, None, None, None, 81, None, None, None,
          76, None, None, None, 81, None, None, None],
         (69, "min"), am, [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                           DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                           SNARE, DRUM_REST, DRUM_REST, DRUM_REST,
                           DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST]),
        ([77, None, None, None, 81, None, None, None,
          84, None, None, None, 89, None, None, None],
         (65, "maj"), f, [KICK, DRUM_REST, HAT, DRUM_REST,
                          SNARE, DRUM_REST, HAT, DRUM_REST,
                          KICK, DRUM_REST, HAT, DRUM_REST,
                          SNARE, DRUM_REST, HAT, HAT]),
        ([88, None, None, None, 87, None, None, None,
          83, None, None, None, 80, None, None, None],
         (64, "maj"), e, [SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, SNARE, SNARE, SNARE]),
    ]
    for lead, (arp_root, quality), root, drumline in break_specs:
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL if quality == "maj" else ARP_SPARSE),
            bass(root, BASS_DRIVE if quality == "maj" else BASS_PEDAL),
            drums(drumline),
        ))

    # Two-bar reprise, with a fill into the loop.
    for index, (lead, (arp_root, quality), root) in enumerate(
        zip(a_leads[:2], a_chords[:2], a_roots[:2])
    ):
        drumline = list(a_drums)
        if index == 1:
            drumline[-4:] = [SNARE, HAT, SNARE, SNARE]
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            bass(root, BASS_DRIVE),
            drums(drumline),
        ))

    return write_lab_song(
        "sector1-a-neon-assault", 144,
        "Neon Assault / sector 1 A - A minor Am-F-G-E, immediate 14-bar loop",
        bars,
    )


def sector1_b() -> Path:
    """Street Runner - D minor, Dm-Bb-C-A, 148 BPM."""
    dm, bb, c, a, gm = 38, 34, 36, 45, 43

    bars = []

    a_leads = [
        [74, None, 77, None, 81, 81, 79, 77, 74, None, 77, None, 81, None, 86, None],
        [70, None, 74, None, 77, 77, 76, 74, 70, None, 74, None, 77, None, 82, None],
        [72, None, 76, None, 79, 79, 77, 76, 72, None, 76, None, 79, None, 84, None],
        [73, None, 76, None, 81, 81, 79, 76, 73, None, 76, None, 81, None, 85, None],
    ]
    a_chords = [(62, "min"), (58, "maj"), (60, "maj"), (57, "maj")]
    a_roots = [dm, bb, c, a]
    a_drums = [
        KICK, DRUM_REST, HAT, DRUM_REST, SNARE, DRUM_REST, HAT, DRUM_REST,
        KICK, KICK, HAT, DRUM_REST, SNARE, DRUM_REST, HAT, HAT,
    ]
    for lead, (arp_root, quality), root in zip(a_leads, a_chords, a_roots):
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            bass(root, BASS_DRIVE),
            drums(a_drums),
        ))

    a2_leads = [
        a_leads[0], a_leads[1], a_leads[2],
        [73, None, 76, None, 81, 81, 79, 76, 73, None, 81, None, 85, None, 88, None],
    ]
    a2_drums = [
        KICK, HAT, HAT, KICK, SNARE, HAT, HAT, HAT,
        KICK, KICK, HAT, HAT, SNARE, HAT, HAT, HAT,
    ]
    for index, (lead, (arp_root, quality), root) in enumerate(zip(a2_leads, a_chords, a_roots)):
        drumline = list(a2_drums)
        if index == len(a2_leads) - 1:
            drumline[-4:] = [SNARE, SNARE, SNARE, SNARE]
        bars.append(bar(
            melody(lead),
            arp(arp_root + 12, quality, ARP_ROLL),
            bass(root, BASS_SYNC),
            drums(drumline),
        ))

    # Break: Gm | Bb | A | A.
    break_specs = [
        ([79, None, None, None, 82, None, None, None,
          86, None, None, None, 91, None, None, None],
         (55, "min"), gm, [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                           DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                           SNARE, DRUM_REST, DRUM_REST, DRUM_REST,
                           DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST]),
        ([70, None, None, None, 74, None, None, None,
          77, None, None, None, 82, None, None, None],
         (58, "maj"), bb, [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                           DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                           SNARE, DRUM_REST, DRUM_REST, DRUM_REST,
                           DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST]),
        ([81, None, None, None, 85, None, None, None,
          88, None, None, None, 85, None, None, None],
         (69, "maj"), a, [KICK, DRUM_REST, HAT, DRUM_REST,
                          SNARE, DRUM_REST, HAT, DRUM_REST,
                          KICK, DRUM_REST, HAT, DRUM_REST,
                          SNARE, DRUM_REST, HAT, HAT]),
        ([81, None, None, None, 85, None, None, None,
          88, None, None, None, 81, None, None, None],
         (69, "maj"), a, [SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, DRUM_REST, SNARE, DRUM_REST,
                          SNARE, SNARE, SNARE, SNARE]),
    ]
    for lead, (arp_root, quality), root, drumline in break_specs:
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL if quality == "maj" else ARP_SPARSE),
            bass(root, BASS_DRIVE if quality == "maj" else BASS_PEDAL),
            drums(drumline),
        ))

    for index, (lead, (arp_root, quality), root) in enumerate(
        zip(a_leads[:2], a_chords[:2], a_roots[:2])
    ):
        drumline = list(a_drums)
        if index == 1:
            drumline[-4:] = [SNARE, HAT, SNARE, SNARE]
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            bass(root, BASS_DRIVE),
            drums(drumline),
        ))

    return write_lab_song(
        "sector1-b-street-runner", 148,
        "Street Runner / sector 1 B - D minor Dm-Bb-C-A, immediate 14-bar loop",
        bars,
    )


# ---------------------------------------------------------------------------
# Sector 1 alternate directions - deliberately different grooves from the title
# ---------------------------------------------------------------------------

ACID_BASS = (0, None, 0, 3, None, 0, -2, None, 0, None, 7, None, 5, 3, 0, None)
STAB = (None, None, 0, None, None, None, 1, None, None, None, 2, None, None, None, 3, None)
MARCH_BASS = (0, None, 0, None, 0, None, 1, None, 0, None, 0, None, 3, 1, 0, None)
MARCH_HARMONY = (0, None, None, None, 2, None, None, None, 0, None, None, None, 1, None, None, None)


def sector1_c() -> Path:
    """Acid Runner - A minor funk/acid, 130 BPM, bass-led with off-beat stabs."""
    am, dm, em = 45, 50, 52
    roots = [am, am, dm, em, am, am, dm, em]

    bars = []
    for index, root in enumerate(roots):
        # Off-beat chord stabs instead of a continuous arpeggio.
        if index in (2, 6):
            harmony = arp(62, "min7", STAB)  # Dm7
        elif index in (3, 7):
            harmony = arp(64, "min7", STAB)  # Em7
        else:
            harmony = arp(57, "min7", STAB)  # Am7

        # Sparse, long-note lead: no melody for the first two bars.
        if index == 2:
            lead = melody([69, None, None, None, 72, None, None, None,
                           74, None, None, None, 76, None, None, None])
        elif index == 3:
            lead = melody([79, None, None, None, 76, None, None, None,
                           74, None, None, None, 72, None, None, None])
        elif index == 4:
            lead = melody([81, None, None, None, 84, None, None, None,
                           86, None, None, None, 88, None, None, None])
        elif index == 5:
            lead = melody([91, None, None, None, 88, None, None, None,
                           86, None, None, None, 84, None, None, None])
        elif index == 6:
            lead = melody([69, None, None, None, None, None, None, None,
                           72, None, None, None, None, None, None, None])
        else:
            lead = melody([REST] * 16)

        if index == 7:
            drumline = [SNARE, DRUM_REST, SNARE, DRUM_REST,
                        SNARE, DRUM_REST, SNARE, DRUM_REST,
                        SNARE, DRUM_REST, SNARE, DRUM_REST,
                        SNARE, SNARE, SNARE, SNARE]
        elif index == 6:
            drumline = [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                        DRUM_REST, DRUM_REST, SNARE, DRUM_REST,
                        DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                        DRUM_REST, DRUM_REST, HAT, DRUM_REST]
        elif index == 5:
            drumline = [KICK, DRUM_REST, HAT, KICK, SNARE, DRUM_REST, KICK, DRUM_REST,
                        HAT, DRUM_REST, KICK, DRUM_REST, SNARE, DRUM_REST, HAT, HAT]
        else:
            drumline = [KICK, DRUM_REST, HAT, DRUM_REST, SNARE, DRUM_REST, KICK, DRUM_REST,
                        HAT, DRUM_REST, KICK, DRUM_REST, SNARE, DRUM_REST, HAT, DRUM_REST]

        bars.append(bar(lead, harmony, bass(root, ACID_BASS), drums(drumline)))

    return write_lab_song(
        "sector1-c-acid-runner", 130,
        "Acid Runner / sector 1 C - A minor funk, bass-led, off-beat stabs",
        bars,
    )


def sector1_d() -> Path:
    """Iron March - E Phrygian, 136 BPM, heavy march with a sparse menacing lead."""
    e = 40
    roots = [e] * 8

    bars = []
    for index, root in enumerate(roots):
        harmony = arp(53, "maj", MARCH_HARMONY) if index in (2, 5) \
            else arp(52, "min", MARCH_HARMONY)

        if index == 2:
            lead = melody([76, None, None, None, 77, None, None, None,
                           76, None, None, None, 74, None, None, None])
        elif index == 3:
            lead = melody([72, None, None, None, 71, None, None, None,
                           77, None, None, None, 76, None, None, None])
        elif index == 4:
            lead = melody([76, None, None, None, 79, None, None, None,
                           77, None, None, None, 76, None, None, None])
        elif index == 5:
            lead = melody([74, None, None, None, 72, None, None, None,
                           71, None, None, None, 77, None, None, None])
        elif index == 6:
            lead = melody([76, None, None, None, None, None, None, None,
                           77, None, None, None, None, None, None, None])
        else:
            lead = melody([REST] * 16)

        if index == 7:
            drumline = [SNARE, DRUM_REST, SNARE, DRUM_REST,
                        SNARE, DRUM_REST, SNARE, DRUM_REST,
                        SNARE, DRUM_REST, SNARE, DRUM_REST,
                        SNARE, SNARE, SNARE, SNARE]
        elif index == 6:
            drumline = [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                        DRUM_REST, DRUM_REST, SNARE, DRUM_REST,
                        DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                        DRUM_REST, DRUM_REST, HAT, DRUM_REST]
        else:
            drumline = [KICK, HAT, SNARE, HAT, KICK, HAT, SNARE, HAT,
                        KICK, HAT, SNARE, HAT, KICK, HAT, SNARE, HAT]

        bars.append(bar(lead, harmony, bass(root, MARCH_BASS), drums(drumline)))

    return write_lab_song(
        "sector1-d-iron-march", 136,
        "Iron March / sector 1 D - E Phrygian, heavy march, sparse lead",
        bars,
    )


MARCH_BASS_A = (0, None, 0, None, 0, None, 1, None, 0, None, 0, None, 3, 1, 0, None)
MARCH_BASS_A2 = (0, None, 0, None, 0, None, 1, None, 0, None, 3, None, 5, 3, 1, None)
MARCH_BASS_BREAK = (0, None, 0, None, None, None, 7, None, 0, None, 0, None, 5, None, 3, None)

MARCH_A = [KICK, HAT, SNARE, HAT, KICK, HAT, SNARE, HAT,
           KICK, HAT, SNARE, HAT, KICK, HAT, SNARE, HAT]
MARCH_A2 = [KICK, HAT, SNARE, HAT, KICK, HAT, KICK, HAT,
            KICK, HAT, SNARE, HAT, KICK, SNARE, SNARE, HAT]
MARCH_BREAK_1 = [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                 DRUM_REST, DRUM_REST, SNARE, DRUM_REST,
                 DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                 DRUM_REST, DRUM_REST, HAT, DRUM_REST]
MARCH_BREAK_2 = [KICK, DRUM_REST, HAT, DRUM_REST,
                 SNARE, DRUM_REST, HAT, DRUM_REST,
                 KICK, DRUM_REST, HAT, DRUM_REST,
                 SNARE, DRUM_REST, HAT, HAT]
MARCH_BUILD = [SNARE, DRUM_REST, SNARE, DRUM_REST,
               SNARE, DRUM_REST, SNARE, DRUM_REST,
               SNARE, DRUM_REST, SNARE, DRUM_REST,
               SNARE, SNARE, SNARE, SNARE]


MARCH_BASS_WALK_UP = (0, None, 0, None, 1, None, 1, None, 3, None, 3, None, 5, None, 5, None)
MARCH_BASS_WALK_DOWN = (5, None, 5, None, 3, None, 3, None, 1, None, 1, None, 0, None, 0, None)


def sector1_d2(
    peak: int = 88,
    name: str = "sector1-d2-iron-march",
    comment: str = "Iron March expanded / sector 1 D2 - E Phrygian, 16-bar gameplay loop",
) -> Path:
    e = 40

    bars = []

    # A: the main march, four bars.
    a_leads = [
        [76, None, None, None, 77, None, None, None, 76, None, None, None, 74, None, None, None],
        [72, None, None, None, 71, None, None, None, 77, None, None, None, 76, None, None, None],
        [76, None, 77, None, 76, None, 74, None, 72, None, 71, None, 77, None, 76, None],
        [74, None, 76, None, 77, None, 76, None, 74, None, 72, None, 71, None, 77, None],
    ]
    a_chords = [(52, "min"), (53, "maj"), (52, "min"), (53, "maj")]
    for lead, (arp_root, quality) in zip(a_leads, a_chords):
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, MARCH_HARMONY),
            bass(e, MARCH_BASS_A),
            drums(MARCH_A),
        ))

    # A': a higher call, G-major colour, busier march.
    a2_leads = [
        [76, None, 79, None, 77, None, 76, None, 74, None, 72, None, 71, None, 77, None],
        [76, None, 77, None, 79, None, 77, None, 76, None, 74, None, 72, None, 71, None],
        [88, None, None, None, 89, None, None, None, 88, None, None, None, 86, None, None, None],
        [84, None, None, None, 83, None, None, None, 77, None, None, None, 76, None, None, None],
    ]
    if peak == 83:
        # A single B5 peak instead of the E6/F6 call, then a descending answer.
        a2_leads[2] = [83, None, None, None, None, None, None, None,
                       81, None, 79, None, 77, None, 76, None]
        a2_leads[3] = [77, None, None, None, 76, None, 74, None,
                       72, None, 71, None, 77, None, 76, None]
    elif peak == 79:
        # Keep the lift inside the main register: a G5 peak and a descending answer.
        a2_leads[2] = [79, None, None, None, None, None, None, None,
                       77, None, 76, None, 74, None, 72, None]
        a2_leads[3] = [71, None, None, None, 77, None, None, None,
                       76, None, None, None, 74, None, 72, None]
    a2_bass = [MARCH_BASS_A2] * 4
    if peak in (83, 79):
        a2_bass[2] = MARCH_BASS_WALK_UP
        a2_bass[3] = MARCH_BASS_WALK_DOWN
    a2_chords = [(52, "min"), (53, "maj"), (55, "maj"), (53, "maj")]
    a2_drums = [MARCH_A2, MARCH_A2, MARCH_A2, MARCH_A2]
    for index, (lead, (arp_root, quality)) in enumerate(zip(a2_leads, a2_chords)):
        drumline = list(a2_drums[index])
        if index == 3:
            drumline[-4:] = [SNARE, SNARE, SNARE, SNARE]
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, MARCH_HARMONY),
            bass(e, a2_bass[index]),
            drums(drumline),
        ))

    # B: Am | F | C | Dm, sparse then a full snare build.
    break_specs = [
        ([81, None, None, None, 84, None, None, None,
          88, None, None, None, 84, None, None, None],
         (57, "min"), 45, MARCH_BREAK_1),
        ([77, None, None, None, 81, None, None, None,
          84, None, None, None, 81, None, None, None],
         (53, "maj"), 41, MARCH_BREAK_1),
        ([79, None, None, None, 84, None, None, None,
          88, None, None, None, 84, None, None, None],
         (60, "maj"), 48, MARCH_BREAK_2),
        ([86, None, None, None, 84, None, None, None,
          81, None, None, None, 77, None, None, None],
         (62, "min"), 50, MARCH_BUILD),
    ]
    for lead, (arp_root, quality), root, drumline in break_specs:
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, MARCH_HARMONY),
            bass(root, MARCH_BASS_BREAK),
            drums(drumline),
        ))

    # A'': return to the march, with a fill into the loop.
    final_leads = [
        [76, None, 77, None, 76, None, 74, None, 72, None, 71, None, 77, None, 76, None],
        [74, None, 76, None, 77, None, 76, None, 74, None, 72, None, 71, None, 77, None],
        [76, None, 79, None, 77, None, 76, None, 74, None, 72, None, 71, None, 77, None],
        [76, None, None, None, 77, None, None, None, 76, None, None, None, REST, REST, REST, REST],
    ]
    final_chords = [(52, "min"), (53, "maj"), (55, "maj"), (53, "maj")]
    for index, (lead, (arp_root, quality)) in enumerate(zip(final_leads, final_chords)):
        drumline = list(MARCH_A2)
        if index == 3:
            drumline[-4:] = [SNARE, SNARE, SNARE, SNARE]
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, MARCH_HARMONY),
            bass(e, MARCH_BASS_A2 if index < 3 else MARCH_BASS_A),
            drums(drumline),
        ))

    return write_lab_song(
        name, 136,
        comment,
        bars,
    )


# ---------------------------------------------------------------------------
# Sector 2 candidates - faster and more aggressive than Iron March
# ---------------------------------------------------------------------------

def sector2_a() -> Path:
    """Overdrive - A minor one-chord techno, 152 BPM."""
    a = 45
    bars = []

    groove_basic = [KICK, HAT, HAT, HAT, SNARE, HAT, HAT, HAT,
                    KICK, KICK, HAT, HAT, SNARE, HAT, HAT, HAT]
    groove_busy = [KICK, HAT, HAT, KICK, SNARE, HAT, HAT, HAT,
                   KICK, KICK, HAT, HAT, SNARE, HAT, HAT, HAT]

    # 4 bars of groove, no lead: the arpeggio and bass carry it.
    bars.append(bar(melody([REST] * 16), arp(57, "min", ARP_ROLL),
                    bass(a, BASS_DRIVE), drums(groove_basic)))
    bars.append(bar(melody([REST] * 16), arp(57, "min", ARP_ROLL),
                    bass(a, BASS_DRIVE), drums(groove_basic)))
    bars.append(bar(melody([REST] * 16), arp(69, "min", ARP_ROLL),
                    bass(a, BASS_DRIVE), drums(groove_busy)))
    bars.append(bar(melody([REST] * 16), arp(69, "min", ARP_ROLL),
                    bass(a, BASS_SYNC), drums(groove_busy)))

    # 4 bars of a simple high stab motif.
    riff = [81, None, 84, None, 88, None, 84, None,
            81, None, 79, None, 76, None, 79, None]
    riff_b = [81, None, 84, None, 88, None, 86, None,
              84, None, 81, None, 79, None, 76, None]
    for lead in (riff, riff, riff_b, riff_b):
        bars.append(bar(melody(lead), arp(69, "min", ARP_ROLL),
                        bass(a, BASS_SYNC), drums(groove_busy)))

    # 2 bars of variation, then a break and a build.
    bars.append(bar(
        melody([81, None, 81, 84, None, 88, None, 84,
                81, None, 79, None, 76, 79, None, 81]),
        arp(57, "min", ARP_ROLL),
        bass(a, BASS_DRIVE),
        drums(groove_busy),
    ))
    bars.append(bar(
        melody([88, None, 86, None, 84, None, 81, None,
                79, None, 76, None, 79, None, 81, None]),
        arp(69, "min", ARP_ROLL),
        bass(a, BASS_SYNC),
        drums(groove_busy),
    ))
    bars.append(bar(
        melody([81, None, None, None, None, None, None, None,
                84, None, None, None, None, None, None, None]),
        arp(57, "min", ARP_SPARSE),
        bass(a, BASS_PEDAL),
        drums([KICK, DRUM_REST, DRUM_REST, DRUM_REST,
               DRUM_REST, DRUM_REST, SNARE, DRUM_REST,
               DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
               DRUM_REST, DRUM_REST, HAT, DRUM_REST]),
    ))
    bars.append(bar(
        melody([REST] * 16),
        arp(57, "min", ARP_ROLL),
        bass(a, BASS_DRIVE),
        drums([SNARE, DRUM_REST, SNARE, DRUM_REST,
               SNARE, DRUM_REST, SNARE, DRUM_REST,
               SNARE, DRUM_REST, SNARE, DRUM_REST,
               SNARE, SNARE, SNARE, SNARE]),
    ))

    return write_lab_song(
        "sector2-a-overdrive", 152,
        "Overdrive / sector 2 A - A minor one-chord techno, minimal lead",
        bars,
    )


def sector2_b() -> Path:
    """Chrome Rave - D minor breakbeat/rave, 150 BPM."""
    dm, bb, c, a = 50, 46, 48, 45
    roots = [dm, bb, c, a] * 3

    bars = []

    riff_a = [
        [74, None, 77, None, 81, None, 79, None, 77, None, 74, None, 72, None, 74, None],
        [70, None, 74, None, 77, None, 76, None, 74, None, 70, None, 69, None, 70, None],
        [72, None, 76, None, 79, None, 77, None, 76, None, 72, None, 71, None, 72, None],
        [73, None, 76, None, 81, None, 79, None, 76, None, 73, None, 69, None, 73, None],
    ]
    riff_b = [
        [86, None, 84, None, 81, None, 79, None, 77, None, 74, None, 77, None, 81, None],
        [82, None, 81, None, 77, None, 76, None, 74, None, 70, None, 74, None, 77, None],
        [84, None, 83, None, 79, None, 77, None, 76, None, 72, None, 76, None, 79, None],
        [85, None, 83, None, 81, None, 79, None, 76, None, 73, None, 69, None, 73, None],
    ]
    chords = [(62, "min"), (58, "maj"), (60, "maj"), (57, "maj")]

    rave_drums = [KICK, DRUM_REST, HAT, DRUM_REST, SNARE, DRUM_REST, KICK, DRUM_REST,
                  HAT, DRUM_REST, KICK, DRUM_REST, SNARE, DRUM_REST, HAT, HAT]
    rave_busy = [KICK, HAT, HAT, KICK, SNARE, HAT, HAT, HAT,
                 KICK, KICK, HAT, HAT, SNARE, HAT, HAT, HAT]

    # A: 4 bars, lead enters in the second half.
    for index, (lead, (arp_root, quality), root) in enumerate(zip(riff_a, chords, roots[:4])):
        drumline = rave_drums if index < 2 else rave_busy
        lead_tokens = melody([REST] * 16) if index < 2 else melody(lead)
        bars.append(bar(
            lead_tokens,
            arp(arp_root, quality, ARP_ROLL),
            bass(root, BASS_DRIVE),
            drums(drumline),
        ))

    # A': 4 bars, higher lead and busier drums.
    for lead, (arp_root, quality), root in zip(riff_b, chords, roots[4:8]):
        bars.append(bar(
            melody(lead),
            arp(arp_root + 12, quality, ARP_ROLL),
            bass(root, BASS_SYNC),
            drums(rave_busy),
        ))

    # Break: 2 bars, sparse then a snare build.
    bars.append(bar(
        melody([86, None, None, None, 84, None, None, None,
                81, None, None, None, 77, None, None, None]),
        arp(62, "min", ARP_SPARSE),
        bass(dm, BASS_PEDAL),
        drums([KICK, DRUM_REST, DRUM_REST, DRUM_REST,
               DRUM_REST, DRUM_REST, SNARE, DRUM_REST,
               DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
               DRUM_REST, DRUM_REST, HAT, DRUM_REST]),
    ))
    bars.append(bar(
        melody([81, None, None, None, 85, None, None, None,
                88, None, None, None, 85, None, None, None]),
        arp(57, "maj", ARP_ROLL),
        bass(a, BASS_DRIVE),
        drums([SNARE, DRUM_REST, SNARE, DRUM_REST,
               SNARE, DRUM_REST, SNARE, DRUM_REST,
               SNARE, DRUM_REST, SNARE, DRUM_REST,
               SNARE, SNARE, SNARE, SNARE]),
    ))

    # Two-bar reprise with a fill into the loop.
    for index, (lead, (arp_root, quality), root) in enumerate(
        zip(riff_a[2:], chords[2:], roots[2:4])
    ):
        drumline = list(rave_busy)
        if index == 1:
            drumline[-4:] = [SNARE, HAT, SNARE, SNARE]
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            bass(root, BASS_DRIVE),
            drums(drumline),
        ))

    return write_lab_song(
        "sector2-b-chrome-rave", 150,
        "Chrome Rave / sector 2 B - D minor breakbeat/rave with a big lead",
        bars,
    )


def _overdrive_v2_bars():
    """Overdrive v2 - 16 bars, quicker hook, Am-Bb-F-E B section, bigger arc."""
    a, bb, f, e = 45, 46, 41, 40
    bars = []

    groove_basic = [KICK, HAT, HAT, HAT, SNARE, HAT, HAT, HAT,
                    KICK, KICK, HAT, HAT, SNARE, HAT, HAT, HAT]
    groove_busy = [KICK, HAT, HAT, KICK, SNARE, HAT, HAT, HAT,
                   KICK, KICK, HAT, HAT, SNARE, HAT, HAT, HAT]

    riff = [81, None, 84, None, 88, None, 84, None,
            81, None, 79, None, 76, None, 79, None]
    riff_b = [81, None, 84, None, 88, None, 86, None,
              84, None, 81, None, 79, None, 76, None]
    riff_c = [81, None, 81, 84, None, 88, None, 84,
              81, None, 79, None, 76, 79, None, 81]
    riff_d = [88, None, 86, None, 84, None, 81, None,
              79, None, 76, None, 79, None, 81, None]

    # A: two bars of groove, then the hook.
    bars.append(bar(melody([REST] * 16), arp(57, "min", ARP_ROLL),
                    bass(a, BASS_DRIVE), drums(groove_basic)))
    bars.append(bar(melody([REST] * 16), arp(69, "min", ARP_ROLL),
                    bass(a, BASS_DRIVE), drums(groove_busy)))
    bars.append(bar(melody(riff), arp(69, "min", ARP_ROLL),
                    bass(a, BASS_SYNC), drums(groove_busy)))
    bars.append(bar(melody(riff_b), arp(69, "min", ARP_ROLL),
                    bass(a, BASS_SYNC), drums(groove_busy)))

    # A': keep the hook, add the rhythmic variation.
    bars.append(bar(melody(riff), arp(69, "min", ARP_ROLL),
                    bass(a, BASS_DRIVE), drums(groove_busy)))
    bars.append(bar(melody(riff_c), arp(57, "min", ARP_ROLL),
                    bass(a, BASS_SYNC), drums(groove_busy)))
    bars.append(bar(melody(riff_b), arp(69, "min", ARP_ROLL),
                    bass(a, BASS_SYNC), drums(groove_busy)))
    bars.append(bar(melody(riff_d), arp(57, "min", ARP_ROLL),
                    bass(a, BASS_DRIVE), drums(groove_busy)))

    # B: Am | Bb | F | E, a darker turn with a bigger lead.
    b_leads = [
        riff,
        [82, None, 86, None, 88, None, 86, None,
         82, None, 79, None, 77, None, 74, None],
        [81, None, 84, None, 88, None, 86, None,
         84, None, 81, None, 77, None, 72, None],
        [80, None, 83, None, 88, None, 86, None,
         83, None, 80, None, 76, None, 71, None],
    ]
    b_chords = [(57, "min"), (58, "maj"), (53, "maj"), (64, "maj")]
    b_roots = [a, bb, f, e]
    for lead, (arp_root, quality), root in zip(b_leads, b_chords, b_roots):
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            bass(root, BASS_DRIVE),
            drums(groove_busy),
        ))

    # Break: Bb | F, sparse then a build.
    bars.append(bar(
        melody([82, None, None, None, 86, None, None, None,
                88, None, None, None, 86, None, None, None]),
        arp(58, "maj", ARP_SPARSE),
        bass(bb, BASS_PEDAL),
        drums([KICK, DRUM_REST, DRUM_REST, DRUM_REST,
               DRUM_REST, DRUM_REST, SNARE, DRUM_REST,
               DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
               DRUM_REST, DRUM_REST, HAT, DRUM_REST]),
    ))
    bars.append(bar(
        melody([81, None, None, None, 84, None, None, None,
                88, None, None, None, 84, None, None, None]),
        arp(53, "maj", ARP_ROLL),
        bass(f, BASS_DRIVE),
        drums([SNARE, DRUM_REST, SNARE, DRUM_REST,
               SNARE, DRUM_REST, SNARE, DRUM_REST,
               SNARE, DRUM_REST, SNARE, DRUM_REST,
               SNARE, SNARE, SNARE, SNARE]),
    ))

    # Final two bars: back to the hook, fill into the loop.
    bars.append(bar(melody(riff), arp(69, "min", ARP_ROLL),
                    bass(a, BASS_SYNC), drums(groove_busy)))
    fill = list(groove_busy)
    fill[-4:] = [SNARE, HAT, SNARE, SNARE]
    bars.append(bar(melody(riff_b), arp(57, "min", ARP_ROLL),
                    bass(a, BASS_DRIVE), drums(fill)))

    return bars


def _transform_lead(bars, transform):
    return [(transform(lead), harmony, bassline, drumline)
            for lead, harmony, bassline, drumline in bars]


def _transpose_lead(tokens, semitones):
    return [
        token if token in (REST, HOLD) else note_name(parse_note(token) + semitones)
        for token in tokens
    ]


def _mute_lead(tokens):
    return [REST] * 16


def _sparsify_lead(tokens, keep_every=4):
    out = []
    for index, token in enumerate(tokens):
        if token in (REST, HOLD):
            out.append(token)
        elif index % keep_every == 0:
            out.append(token)
        else:
            out.append(HOLD)
    return out


def sector2_a2() -> Path:
    return write_lab_song(
        "sector2-a2-overdrive", 152,
        "Overdrive v2 / sector 2 A2 - 16 bars with an Am-Bb-F-E turn and a bigger arc",
        _overdrive_v2_bars(),
    )


def sector2_a3() -> Path:
    bars = _transform_lead(_overdrive_v2_bars(), lambda lead: _transpose_lead(lead, -12))
    return write_lab_song(
        "sector2-a3-overdrive-low", 152,
        "Overdrive v3 Low - the v2 arrangement with the lead an octave down",
        bars,
    )


def sector2_a4() -> Path:
    bars = _transform_lead(_overdrive_v2_bars(), _mute_lead)
    return write_lab_song(
        "sector2-a4-overdrive-nolead", 152,
        "Overdrive v4 No Lead - the v2 groove with the lead muted",
        bars,
    )


def sector2_a5() -> Path:
    bars = _transform_lead(
        _overdrive_v2_bars(),
        lambda lead: _sparsify_lead(_transpose_lead(lead, -12)),
    )
    return write_lab_song(
        "sector2-a5-overdrive-low-sparse", 152,
        "Overdrive v5 Low Sparse - low lead with long held notes",
        bars,
    )


def sector2_a6() -> Path:
    """Triangle Hook - the low-sparse lead moved to the bass channel."""
    bars = []
    for lead, harmony, _bassline, drumline in _overdrive_v2_bars():
        hook = _sparsify_lead(_transpose_lead(lead, -24))
        bars.append(([REST] * 16, harmony, hook, drumline))
    return write_lab_song(
        "sector2-a6-overdrive-triangle", 152,
        "Overdrive v6 Triangle - low-sparse hook on the triangle bass, lead muted",
        bars,
    )


def sector2_a7() -> Path:
    """Triangle Hybrid - the hook notes on the triangle, with the groove filling the gaps."""
    bars = []
    for lead, harmony, bassline, drumline in _overdrive_v2_bars():
        hook = _sparsify_lead(_transpose_lead(lead, -24))
        hybrid = [
            hook_token if hook_token not in (REST, HOLD) else groove_token
            for hook_token, groove_token in zip(hook, bassline)
        ]
        bars.append(([REST] * 16, harmony, hybrid, drumline))
    return write_lab_song(
        "sector2-a7-overdrive-triangle-hybrid", 152,
        "Overdrive v7 Triangle Hybrid - hook on the triangle, groove in the gaps",
        bars,
    )


def sector2_a8() -> Path:
    """Triangle Hook with groove intro - hook bars on the bass, groove bars kept."""
    bars = []
    for lead, harmony, bassline, drumline in _overdrive_v2_bars():
        hook = _sparsify_lead(_transpose_lead(lead, -24))
        new_bass = bassline if all(token == REST for token in hook) else hook
        bars.append(([REST] * 16, harmony, new_bass, drumline))
    return write_lab_song(
        "sector2-a8-overdrive-triangle-groove", 152,
        "Overdrive v8 Triangle + groove - hook on the triangle, groove kept in the intro",
        bars,
    )


def _accents(tokens):
    return [
        token if token in (REST, HOLD) or index in (0, 8) else HOLD
        for index, token in enumerate(tokens)
    ]


def _overdrive_hybrid_bars(lead_transform, harmony_transform=None):
    bars = []
    for lead, harmony, bassline, drumline in _overdrive_v2_bars():
        hook = _sparsify_lead(_transpose_lead(lead, -24))
        hybrid = [
            hook_token if hook_token not in (REST, HOLD) else groove_token
            for hook_token, groove_token in zip(hook, bassline)
        ]
        new_lead = lead_transform(lead)
        new_harmony = harmony_transform(harmony) if harmony_transform else harmony
        bars.append((new_lead, new_harmony, hybrid, drumline))
    return bars


def sector2_b1() -> Path:
    bars = _overdrive_hybrid_bars(
        lambda lead: _sparsify_lead(_transpose_lead(lead, -12))
    )
    return write_lab_song(
        "sector2-b1-overdrive-presence", 152,
        "Overdrive b1 Presence - triangle hybrid plus a low pulse lead",
        bars,
    )


def sector2_b2() -> Path:
    bars = _overdrive_hybrid_bars(
        lambda lead: _accents(_sparsify_lead(_transpose_lead(lead, -12)))
    )
    return write_lab_song(
        "sector2-b2-overdrive-accents", 152,
        "Overdrive b2 Accents - triangle hybrid plus sparse pulse accents",
        bars,
    )


def sector2_b3() -> Path:
    bars = _overdrive_hybrid_bars(
        lambda lead: [REST] * 16,
        lambda harmony: _transpose_lead(harmony, 12),
    )
    return write_lab_song(
        "sector2-b3-overdrive-high-arp", 152,
        "Overdrive b3 High Arp - triangle hybrid plus the arpeggio an octave up",
        bars,
    )


# ---------------------------------------------------------------------------
# Sector 3 candidates - faster, brighter, mid-register lead back
# ---------------------------------------------------------------------------

def sector3_a() -> Path:
    """Assault - F# minor, 164 BPM, lead-driven arcade escalation."""
    fs, d, e, cs = 42, 38, 40, 37
    roots = [fs, d, e, cs, fs, d, e, cs]
    chords = [(54, "min"), (62, "maj"), (64, "maj"), (61, "maj")] * 2

    a_leads = [
        [66, None, 69, None, 73, None, 78, None, 76, None, 73, None, 69, None, 73, None],
        [74, None, 73, None, 69, None, 66, None, 62, None, 66, None, 69, None, 74, None],
        [76, None, 74, None, 71, None, 68, None, 64, None, 68, None, 71, None, 76, None],
        [73, None, 71, None, 68, None, 65, None, 61, None, 65, None, 68, None, 73, None],
    ]
    a2_leads = [
        [66, 69, 73, 69, 78, None, 76, 73, 69, None, 73, None, 78, None, 76, None],
        [74, 77, 81, 77, 85, None, 83, 81, 77, None, 81, None, 85, None, 83, None],
        [76, 80, 83, 80, 85, None, 83, 80, 76, None, 80, None, 83, None, 85, None],
        [73, 76, 80, 76, 85, None, 83, 80, 76, None, 80, None, 85, None, 83, None],
    ]

    drums_a = [KICK, HAT, HAT, KICK, SNARE, HAT, HAT, HAT,
               KICK, KICK, HAT, HAT, SNARE, HAT, HAT, HAT]
    bars = []
    for index, (lead, (arp_root, quality), root) in enumerate(zip(a_leads, chords, roots)):
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            bass(root, BASS_DRIVE),
            drums(drums_a),
        ))
    for index, (lead, (arp_root, quality), root) in enumerate(zip(a2_leads, chords, roots)):
        drumline = list(drums_a)
        if index == len(a2_leads) - 1:
            drumline[-4:] = [SNARE, SNARE, SNARE, SNARE]
        bars.append(bar(
            melody(lead),
            arp(arp_root + 12, quality, ARP_ROLL),
            bass(root, BASS_SYNC),
            drums(drumline),
        ))

    return write_lab_song(
        "sector3-a-fsharp-assault", 164,
        "Assault / sector 3 A - F# minor, lead-driven, F#m-D-E-C#",
        bars,
    )


def sector3_b() -> Path:
    """D Minor Rush - D minor, 166 BPM, mid-register melody over a driving bass."""
    d, bb, c, a = 50, 46, 48, 45
    roots = [d, bb, c, a, d, bb, c, a]
    chords = [(62, "min"), (58, "maj"), (60, "maj"), (57, "maj")] * 2

    a_leads = [
        [74, None, 77, None, 81, None, 84, None, 81, None, 77, None, 74, None, 77, None],
        [70, None, 74, None, 77, None, 82, None, 81, None, 77, None, 74, None, 70, None],
        [72, None, 76, None, 79, None, 84, None, 83, None, 79, None, 76, None, 72, None],
        [73, None, 76, None, 81, None, 85, None, 83, None, 81, None, 76, None, 73, None],
    ]
    a2_leads = [
        [74, 77, 81, 77, 84, None, 81, 77, 74, None, 77, None, 81, None, 84, None],
        [70, 74, 77, 74, 82, None, 81, 77, 74, None, 77, None, 82, None, 81, None],
        [72, 76, 79, 76, 84, None, 83, 79, 76, None, 79, None, 84, None, 83, None],
        [73, 76, 81, 76, 85, None, 83, 81, 76, None, 81, None, 85, None, 83, None],
    ]

    drums_a = [KICK, HAT, HAT, KICK, SNARE, HAT, HAT, HAT,
               KICK, KICK, HAT, HAT, SNARE, HAT, HAT, HAT]
    bars = []
    for index, (lead, (arp_root, quality), root) in enumerate(zip(a_leads, chords, roots)):
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            bass(root, BASS_DRIVE),
            drums(drums_a),
        ))
    for index, (lead, (arp_root, quality), root) in enumerate(zip(a2_leads, chords, roots)):
        drumline = list(drums_a)
        if index == len(a2_leads) - 1:
            drumline[-4:] = [SNARE, SNARE, SNARE, SNARE]
        bars.append(bar(
            melody(lead),
            arp(arp_root + 12, quality, ARP_ROLL),
            bass(root, BASS_SYNC),
            drums(drumline),
        ))

    return write_lab_song(
        "sector3-b-d-minor-rush", 166,
        "D Minor Rush / sector 3 B - D minor melody over a driving Dm-Bb-C-A bass",
        bars,
    )


def sector3_a2() -> Path:
    """Assault expanded - 16 bars, A/A'/B/A'' with a Bm-D-E-C# break."""
    fs, d, e, cs, bm = 42, 38, 40, 37, 47
    a_roots = [fs, d, e, cs]
    a_chords = [(54, "min"), (62, "maj"), (64, "maj"), (61, "maj")]

    a_leads = [
        [66, None, 69, None, 73, None, 78, None, 76, None, 73, None, 69, None, 73, None],
        [74, None, 73, None, 69, None, 66, None, 62, None, 66, None, 69, None, 74, None],
        [76, None, 74, None, 71, None, 68, None, 64, None, 68, None, 71, None, 76, None],
        [73, None, 71, None, 68, None, 65, None, 61, None, 65, None, 68, None, 73, None],
    ]
    a2_leads = [
        [66, 69, 73, 69, 78, None, 76, 73, 69, None, 73, None, 78, None, 76, None],
        [74, 77, 81, 77, 85, None, 83, 81, 77, None, 81, None, 85, None, 83, None],
        [76, 80, 83, 80, 85, None, 83, 80, 76, None, 80, None, 83, None, 85, None],
        [73, 76, 80, 76, 85, None, 83, 80, 76, None, 80, None, 85, None, 83, None],
    ]

    drums_a = [KICK, HAT, HAT, KICK, SNARE, HAT, HAT, HAT,
               KICK, KICK, HAT, HAT, SNARE, HAT, HAT, HAT]
    drums_break_1 = [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                     DRUM_REST, DRUM_REST, SNARE, DRUM_REST,
                     DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                     DRUM_REST, DRUM_REST, HAT, DRUM_REST]
    drums_break_2 = [KICK, DRUM_REST, HAT, DRUM_REST,
                     SNARE, DRUM_REST, HAT, DRUM_REST,
                     KICK, DRUM_REST, HAT, DRUM_REST,
                     SNARE, DRUM_REST, HAT, HAT]
    drums_build = [SNARE, DRUM_REST, SNARE, DRUM_REST,
                   SNARE, DRUM_REST, SNARE, DRUM_REST,
                   SNARE, DRUM_REST, SNARE, DRUM_REST,
                   SNARE, SNARE, SNARE, SNARE]

    bars = []

    # A: the main hook.
    for lead, (arp_root, quality), root in zip(a_leads, a_chords, a_roots):
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            bass(root, BASS_DRIVE),
            drums(drums_a),
        ))

    # A': rhythmic variation, arp an octave up, fill into the break.
    for index, (lead, (arp_root, quality), root) in enumerate(zip(a2_leads, a_chords, a_roots)):
        drumline = list(drums_a)
        if index == 3:
            drumline[-4:] = [SNARE, SNARE, SNARE, SNARE]
        bars.append(bar(
            melody(lead),
            arp(arp_root + 12, quality, ARP_ROLL),
            bass(root, BASS_SYNC),
            drums(drumline),
        ))

    # B: Bm | D | E | C#, sparse then a build.
    b_leads = [
        [83, None, None, None, 78, None, None, None,
         74, None, None, None, 78, None, None, None],
        [74, None, None, None, 78, None, None, None,
         81, None, None, None, 78, None, None, None],
        [76, None, None, None, 80, None, None, None,
         83, None, None, None, 80, None, None, None],
        [85, None, None, None, 83, None, None, None,
         80, None, None, None, 76, None, None, None],
    ]
    b_chords = [(59, "min"), (62, "maj"), (64, "maj"), (61, "maj")]
    b_roots = [bm, d, e, cs]
    b_drums = [drums_break_1, drums_break_1, drums_break_2, drums_build]
    for lead, (arp_root, quality), root, drumline in zip(b_leads, b_chords, b_roots, b_drums):
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_SPARSE if quality == "min" else ARP_ROLL),
            bass(root, BASS_PEDAL if quality == "min" else BASS_DRIVE),
            drums(drumline),
        ))

    # A'': back to the hook with a fill into the loop.
    for index, (lead, (arp_root, quality), root) in enumerate(zip(a2_leads, a_chords, a_roots)):
        drumline = list(drums_a)
        if index == 3:
            drumline[-4:] = [SNARE, HAT, SNARE, SNARE]
        bars.append(bar(
            melody(lead),
            arp(arp_root if index < 2 else arp_root + 12, quality, ARP_ROLL),
            bass(root, BASS_DRIVE if index < 2 else BASS_SYNC),
            drums(drumline),
        ))

    return write_lab_song(
        "sector3-a2-fsharp-assault", 164,
        "Assault v2 / sector 3 A2 - 16 bars with a Bm-D-E-C# break and reprise",
        bars,
    )


# ---------------------------------------------------------------------------
# Boss candidates - darkest, fastest, biggest drums
# ---------------------------------------------------------------------------

def boss_a() -> Path:
    """Sable Warden - D minor, 180 BPM, Dm-Bb-Gm-A."""
    d, bb, g, a = 38, 34, 43, 45
    roots = [d, bb, g, a, d, bb, g, a]
    chords = [(62, "min"), (58, "maj"), (55, "min"), (57, "maj")] * 2

    a_leads = [
        [74, None, 77, None, 81, None, 84, None, 81, None, 77, None, 74, None, 77, None],
        [82, None, 81, None, 77, None, 74, None, 70, None, 74, None, 77, None, 82, None],
        [79, None, 82, None, 84, None, 82, None, 79, None, 74, None, 70, None, 74, None],
        [81, None, 85, None, 85, None, 81, None, 76, None, 73, None, 69, None, 73, None],
        [74, 77, 81, 77, 84, None, 81, 77, 74, None, 77, None, 81, None, 84, None],
        [82, 81, 77, 74, 70, None, 74, 77, 82, None, 81, None, 77, None, 74, None],
        [79, None, None, None, 82, None, None, None, 86, None, None, None, 82, None, None, None],
        [85, None, None, None, 81, None, None, None, 76, None, None, None, 73, None, None, None],
    ]

    drums_heavy = [KICK, HAT, KICK, HAT, SNARE, HAT, KICK, HAT,
                   KICK, KICK, HAT, KICK, SNARE, HAT, KICK, HAT]
    drums_busy = [KICK, KICK, HAT, KICK, SNARE, HAT, KICK, HAT,
                  KICK, KICK, HAT, KICK, SNARE, SNARE, HAT, HAT]
    drums_break = [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                   DRUM_REST, DRUM_REST, SNARE, DRUM_REST,
                   DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                   DRUM_REST, DRUM_REST, HAT, DRUM_REST]
    drums_build = [SNARE, DRUM_REST, SNARE, DRUM_REST,
                   SNARE, DRUM_REST, SNARE, DRUM_REST,
                   SNARE, DRUM_REST, SNARE, DRUM_REST,
                   SNARE, SNARE, SNARE, SNARE]

    bars = []
    for index, (lead, (arp_root, quality), root) in enumerate(zip(a_leads, chords, roots)):
        if index == 6:
            drumline = drums_break
            bassline = BASS_PEDAL
        elif index == 7:
            drumline = drums_build
            bassline = BASS_DRIVE
        elif index < 4:
            drumline = drums_heavy
            bassline = BASS_DRIVE
        else:
            drumline = drums_busy
            bassline = BASS_SYNC
        bars.append(bar(
            melody(lead),
            arp(arp_root, quality, ARP_SPARSE if index == 6 else ARP_ROLL),
            bass(root, bassline),
            drums(drumline),
        ))

    return write_lab_song(
        "boss-a-dreadnought", 180,
        "Sable Warden / boss A - D minor, Dm-Bb-Gm-A, heavy boss loop",
        bars,
    )


def boss_b() -> Path:
    """Phrygian Core - E Phrygian dominant, 178 BPM, Em-F-Am-B."""
    e, f, a, b = 40, 41, 45, 47
    roots = [e, f, a, b, e, f, a, b]
    chords = [(64, "min"), (65, "maj"), (69, "min"), (71, "maj")] * 2

    a_leads = [
        [76, None, 80, None, 83, None, 86, None, 83, None, 80, None, 76, None, 80, None],
        [77, None, 81, None, 84, None, 81, None, 77, None, 72, None, 69, None, 72, None],
        [81, None, 84, None, 86, None, 84, None, 81, None, 76, None, 72, None, 76, None],
        [83, None, 86, None, 86, None, 83, None, 78, None, 74, None, 71, None, 74, None],
        [76, 80, 83, 80, 86, None, 83, 80, 76, None, 80, None, 83, None, 86, None],
        [77, 81, 84, 81, 86, None, 84, 81, 77, None, 81, None, 84, None, 86, None],
        [81, None, None, None, 84, None, None, None, 86, None, None, None, 84, None, None, None],
        [83, None, None, None, 86, None, None, None, 83, None, None, None, 78, None, None, None],
    ]

    drums_heavy = [KICK, HAT, KICK, HAT, SNARE, HAT, KICK, HAT,
                   KICK, KICK, HAT, KICK, SNARE, HAT, KICK, HAT]
    drums_busy = [KICK, KICK, HAT, KICK, SNARE, HAT, KICK, HAT,
                  KICK, KICK, HAT, KICK, SNARE, SNARE, HAT, HAT]
    drums_break = [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                   DRUM_REST, DRUM_REST, SNARE, DRUM_REST,
                   DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                   DRUM_REST, DRUM_REST, HAT, DRUM_REST]
    drums_build = [SNARE, DRUM_REST, SNARE, DRUM_REST,
                   SNARE, DRUM_REST, SNARE, DRUM_REST,
                   SNARE, DRUM_REST, SNARE, DRUM_REST,
                   SNARE, SNARE, SNARE, SNARE]

    bars = []
    for index, (lead, (arp_root, quality), root) in enumerate(zip(a_leads, chords, roots)):
        if index == 6:
            drumline = drums_break
            bassline = BASS_PEDAL
            harmony = arp(arp_root, quality, ARP_SPARSE)
        elif index == 7:
            drumline = drums_build
            bassline = BASS_DRIVE
            harmony = arp(arp_root, quality, ARP_ROLL)
        elif index < 4:
            drumline = drums_heavy
            bassline = BASS_DRIVE
            harmony = arp(arp_root, quality, ARP_ROLL)
        else:
            drumline = drums_busy
            bassline = BASS_SYNC
            harmony = arp(arp_root + 12, quality, ARP_ROLL)
        bars.append(bar(melody(lead), harmony, bass(root, bassline), drums(drumline)))

    return write_lab_song(
        "boss-b-phrygian-core", 178,
        "Phrygian Core / boss B - E Phrygian dominant, Em-F-Am-B, exotic boss loop",
        bars,
    )


def boss_old_bass_up() -> Path:
    """The shipping boss with its bass channel raised one octave, for an A/B."""
    source = ROOT / "assets" / "music" / "boss.bleep"
    lines = source.read_text().splitlines()
    out = []
    for line in lines:
        if line.startswith("bass"):
            tokens = []
            for token in line.split()[1:]:
                if token in (REST, HOLD):
                    tokens.append(token)
                else:
                    tokens.append(note_name(parse_note(token) + 12))
            out.append("bass    " + " ".join(tokens))
        else:
            out.append(line)
    path = OUT_DIR / "boss-old-bass-up.bleep"
    path.write_text("\n".join(out) + "\n", newline="\n")
    return path


def main() -> None:
    songs = [
        title_a(), title_b(), title_b2(), title_b3(), title_c(),
        sector1_a(), sector1_b(), sector1_c(), sector1_d(), sector1_d2(),
        sector1_d2(83, "sector1-d3a-iron-march-b5",
                   "Iron March D3a - B5 peak instead of the E6/F6 call"),
        sector1_d2(79, "sector1-d3b-iron-march-g5",
                   "Iron March D3b - G5 peak, lift from the bass walk-up and drums"),
        sector2_a(), sector2_a2(), sector2_a3(), sector2_a4(), sector2_a5(),
        sector2_a6(), sector2_a7(), sector2_a8(), sector2_b(),
        sector2_b1(), sector2_b2(), sector2_b3(),
        sector3_a(), sector3_a2(), sector3_b(),
        boss_a(), boss_b(), boss_old_bass_up(),
    ]
    for song in songs:
        render(song)
        print(f"rendered {song.stem}")


if __name__ == "__main__":
    main()
