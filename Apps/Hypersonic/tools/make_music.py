#!/usr/bin/env python3
"""Generate the Hypersonic .bleep tracks.

The generated files are ordinary Bleep songs: open them in BleepMixer to edit or preview. Run this
script after changing the patterns. Every channel line is validated to have exactly 16 tokens.
"""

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
    SNARE,
    arp,
    bar as make_bar,
    bass as make_bass,
    drums as make_drums,
    melody,
    note_name,
    parse_note,
)

OUT_DIR = Path(__file__).resolve().parent.parent / "assets" / "music"

REST = "..."
HOLD = "---"


def kick():
    return "K.."


def snare():
    return "S.."


def hat():
    return "H.."


def render(name, bpm, comment, bars):
    lines = [f"# Hypersonic: {comment}", f"bpm {bpm}"]
    for bar in bars:
        lines.append("bar")
        for channel, tokens in zip(("lead", "harmony", "bass", "drums"), bar):
            if isinstance(tokens, str):
                tokens = tokens.split()
            if len(tokens) != 16:
                raise ValueError(f"{name}: {channel} has {len(tokens)} tokens")
            lines.append(f"{channel:<8}" + " ".join(tokens))
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    (OUT_DIR / f"{name}.bleep").write_text("\n".join(lines) + "\n", newline="\n")
    print(f"{name}: {len(bars)} bars, {bpm} bpm")


def gameplay_bar(lead, harmony, root, fifth, drums):
    # Driving 16th-note root/fifth bass.
    bass = [root, root, REST, root, REST, root, root, REST, root,
            fifth, fifth, REST, fifth, REST, fifth, fifth]
    return (lead, harmony, bass, drums)


def main():
    # --- Sector 3: "Assault" ---------------------------------------------------
    fs, d, e, cs, bm = 42, 38, 40, 37, 47
    s3_roots = [fs, d, e, cs]
    s3_chords = [(54, "min"), (62, "maj"), (64, "maj"), (61, "maj")]
    s3_leads = [
        [66, None, 69, None, 73, None, 78, None, 76, None, 73, None, 69, None, 73, None],
        [74, None, 73, None, 69, None, 66, None, 62, None, 66, None, 69, None, 74, None],
        [76, None, 74, None, 71, None, 68, None, 64, None, 68, None, 71, None, 76, None],
        [73, None, 71, None, 68, None, 65, None, 61, None, 65, None, 68, None, 73, None],
    ]
    s3_leads_b = [
        [66, 69, 73, 69, 78, None, 76, 73, 69, None, 73, None, 78, None, 76, None],
        [74, 77, 81, 77, 85, None, 83, 81, 77, None, 81, None, 85, None, 83, None],
        [76, 80, 83, 80, 85, None, 83, 80, 76, None, 80, None, 83, None, 85, None],
        [73, 76, 80, 76, 85, None, 83, 80, 76, None, 80, None, 85, None, 83, None],
    ]
    s3_drums = [KICK, HAT, HAT, KICK, SNARE, HAT, HAT, HAT,
                KICK, KICK, HAT, HAT, SNARE, HAT, HAT, HAT]
    s3_break_1 = [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                  DRUM_REST, DRUM_REST, SNARE, DRUM_REST,
                  DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                  DRUM_REST, DRUM_REST, HAT, DRUM_REST]
    s3_break_2 = [KICK, DRUM_REST, HAT, DRUM_REST,
                  SNARE, DRUM_REST, HAT, DRUM_REST,
                  KICK, DRUM_REST, HAT, DRUM_REST,
                  SNARE, DRUM_REST, HAT, HAT]
    s3_build = [SNARE, DRUM_REST, SNARE, DRUM_REST,
                SNARE, DRUM_REST, SNARE, DRUM_REST,
                SNARE, DRUM_REST, SNARE, DRUM_REST,
                SNARE, SNARE, SNARE, SNARE]

    sector3 = []
    for lead, (arp_root, quality), root in zip(s3_leads, s3_chords, s3_roots):
        sector3.append(make_bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            make_bass(root, BASS_DRIVE),
            make_drums(s3_drums),
        ))
    for index, (lead, (arp_root, quality), root) in enumerate(zip(s3_leads_b, s3_chords, s3_roots)):
        drumline = list(s3_drums)
        if index == 3:
            drumline[-4:] = [SNARE, SNARE, SNARE, SNARE]
        sector3.append(make_bar(
            melody(lead),
            arp(arp_root + 12, quality, ARP_ROLL),
            make_bass(root, BASS_SYNC),
            make_drums(drumline),
        ))

    s3_b_leads = [
        [83, None, None, None, 78, None, None, None,
         74, None, None, None, 78, None, None, None],
        [74, None, None, None, 78, None, None, None,
         81, None, None, None, 78, None, None, None],
        [76, None, None, None, 80, None, None, None,
         83, None, None, None, 80, None, None, None],
        [85, None, None, None, 83, None, None, None,
         80, None, None, None, 76, None, None, None],
    ]
    s3_b_chords = [(59, "min"), (62, "maj"), (64, "maj"), (61, "maj")]
    s3_b_roots = [bm, d, e, cs]
    s3_b_drums = [s3_break_1, s3_break_1, s3_break_2, s3_build]
    for lead, (arp_root, quality), root, drumline in zip(s3_b_leads, s3_b_chords, s3_b_roots, s3_b_drums):
        sector3.append(make_bar(
            melody(lead),
            arp(arp_root, quality, ARP_SPARSE if quality == "min" else ARP_ROLL),
            make_bass(root, BASS_PEDAL if quality == "min" else BASS_DRIVE),
            make_drums(drumline),
        ))

    for index, (lead, (arp_root, quality), root) in enumerate(zip(s3_leads_b, s3_chords, s3_roots)):
        drumline = list(s3_drums)
        if index == 3:
            drumline[-4:] = [SNARE, HAT, SNARE, SNARE]
        sector3.append(make_bar(
            melody(lead),
            arp(arp_root if index < 2 else arp_root + 12, quality, ARP_ROLL),
            make_bass(root, BASS_DRIVE if index < 2 else BASS_SYNC),
            make_drums(drumline),
        ))
    render("sector3", 164, "sector 3 - assault", sector3)

    # --- Sector 1: "Iron March" ---------------------------------------------------
    march_harmony = (0, None, None, None, 2, None, None, None,
                     0, None, None, None, 1, None, None, None)
    march_bass_a = (0, None, 0, None, 0, None, 1, None, 0, None, 0, None, 3, 1, 0, None)
    march_bass_a2 = (0, None, 0, None, 0, None, 1, None, 0, None, 3, None, 5, 3, 1, None)
    march_bass_break = (0, None, 0, None, None, None, 7, None, 0, None, 0, None, 5, None, 3, None)
    march_bass_walk_up = (0, None, 0, None, 1, None, 1, None, 3, None, 3, None, 5, None, 5, None)
    march_bass_walk_down = (5, None, 5, None, 3, None, 3, None, 1, None, 1, None, 0, None, 0, None)
    march_a = [KICK, HAT, SNARE, HAT, KICK, HAT, SNARE, HAT,
               KICK, HAT, SNARE, HAT, KICK, HAT, SNARE, HAT]
    march_a2 = [KICK, HAT, SNARE, HAT, KICK, HAT, KICK, HAT,
                KICK, HAT, SNARE, HAT, KICK, SNARE, SNARE, HAT]
    march_break_1 = [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                     DRUM_REST, DRUM_REST, SNARE, DRUM_REST,
                     DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                     DRUM_REST, DRUM_REST, HAT, DRUM_REST]
    march_break_2 = [KICK, DRUM_REST, HAT, DRUM_REST,
                     SNARE, DRUM_REST, HAT, DRUM_REST,
                     KICK, DRUM_REST, HAT, DRUM_REST,
                     SNARE, DRUM_REST, HAT, HAT]
    march_build = [SNARE, DRUM_REST, SNARE, DRUM_REST,
                   SNARE, DRUM_REST, SNARE, DRUM_REST,
                   SNARE, DRUM_REST, SNARE, DRUM_REST,
                   SNARE, SNARE, SNARE, SNARE]

    e = 40
    iron = []

    # A: the main march.
    a_leads = [
        [76, None, None, None, 77, None, None, None, 76, None, None, None, 74, None, None, None],
        [72, None, None, None, 71, None, None, None, 77, None, None, None, 76, None, None, None],
        [76, None, 77, None, 76, None, 74, None, 72, None, 71, None, 77, None, 76, None],
        [74, None, 76, None, 77, None, 76, None, 74, None, 72, None, 71, None, 77, None],
    ]
    a_chords = [(52, "min"), (53, "maj"), (52, "min"), (53, "maj")]
    for lead, (arp_root, quality) in zip(a_leads, a_chords):
        iron.append(make_bar(
            melody(lead),
            arp(arp_root, quality, march_harmony),
            make_bass(e, march_bass_a),
            make_drums(march_a),
        ))

    # A': a B5 peak (not E6/F6), a bass walk-up and a drum fill.
    a2_leads = [
        [76, None, 79, None, 77, None, 76, None, 74, None, 72, None, 71, None, 77, None],
        [76, None, 77, None, 79, None, 77, None, 76, None, 74, None, 72, None, 71, None],
        [83, None, None, None, None, None, None, None, 81, None, 79, None, 77, None, 76, None],
        [77, None, None, None, 76, None, 74, None, 72, None, 71, None, 77, None, 76, None],
    ]
    a2_chords = [(52, "min"), (53, "maj"), (55, "maj"), (53, "maj")]
    a2_bass = [march_bass_a2, march_bass_a2, march_bass_walk_up, march_bass_walk_down]
    for index, (lead, (arp_root, quality)) in enumerate(zip(a2_leads, a2_chords)):
        drumline = list(march_a2)
        if index == 3:
            drumline[-4:] = [SNARE, SNARE, SNARE, SNARE]
        iron.append(make_bar(
            melody(lead),
            arp(arp_root, quality, march_harmony),
            make_bass(e, a2_bass[index]),
            make_drums(drumline),
        ))

    # B: Am | F | C | Dm, sparse then a full snare build.
    break_specs = [
        ([81, None, None, None, 84, None, None, None,
          88, None, None, None, 84, None, None, None],
         (57, "min"), 45, march_break_1),
        ([77, None, None, None, 81, None, None, None,
          84, None, None, None, 81, None, None, None],
         (53, "maj"), 41, march_break_1),
        ([79, None, None, None, 84, None, None, None,
          88, None, None, None, 84, None, None, None],
         (60, "maj"), 48, march_break_2),
        ([86, None, None, None, 84, None, None, None,
          81, None, None, None, 77, None, None, None],
         (62, "min"), 50, march_build),
    ]
    for lead, (arp_root, quality), root, drumline in break_specs:
        iron.append(make_bar(
            melody(lead),
            arp(arp_root, quality, march_harmony),
            make_bass(root, march_bass_break),
            make_drums(drumline),
        ))

    # A'': return to the march with a fill into the loop.
    final_leads = [
        [76, None, 77, None, 76, None, 74, None, 72, None, 71, None, 77, None, 76, None],
        [74, None, 76, None, 77, None, 76, None, 74, None, 72, None, 71, None, 77, None],
        [76, None, 79, None, 77, None, 76, None, 74, None, 72, None, 71, None, 77, None],
        [76, None, None, None, 77, None, None, None, 76, None, None, None, REST, REST, REST, REST],
    ]
    final_chords = [(52, "min"), (53, "maj"), (55, "maj"), (53, "maj")]
    for index, (lead, (arp_root, quality)) in enumerate(zip(final_leads, final_chords)):
        drumline = list(march_a2)
        if index == 3:
            drumline[-4:] = [SNARE, SNARE, SNARE, SNARE]
        iron.append(make_bar(
            melody(lead),
            arp(arp_root, quality, march_harmony),
            make_bass(e, march_bass_a2 if index < 3 else march_bass_a),
            make_drums(drumline),
        ))

    render("sector1", 136, "sector 1 - iron march", iron)

    # --- Sector 2: "Overdrive" ----------------------------------------------------
    o_groove_basic = [KICK, HAT, HAT, HAT, SNARE, HAT, HAT, HAT,
                      KICK, KICK, HAT, HAT, SNARE, HAT, HAT, HAT]
    o_groove_busy = [KICK, HAT, HAT, KICK, SNARE, HAT, HAT, HAT,
                     KICK, KICK, HAT, HAT, SNARE, HAT, HAT, HAT]
    o_riff = [81, None, 84, None, 88, None, 84, None,
              81, None, 79, None, 76, None, 79, None]
    o_riff_b = [81, None, 84, None, 88, None, 86, None,
                84, None, 81, None, 79, None, 76, None]
    o_riff_c = [81, None, 81, 84, None, 88, None, 84,
                81, None, 79, None, 76, 79, None, 81]
    o_riff_d = [88, None, 86, None, 84, None, 81, None,
                79, None, 76, None, 79, None, 81, None]
    o_a, o_bb, o_f, o_e = 45, 46, 41, 40

    overdrive = []
    overdrive.append(make_bar(melody([REST] * 16), arp(57, "min", ARP_ROLL),
                              make_bass(o_a, BASS_DRIVE), make_drums(o_groove_basic)))
    overdrive.append(make_bar(melody([REST] * 16), arp(69, "min", ARP_ROLL),
                              make_bass(o_a, BASS_DRIVE), make_drums(o_groove_busy)))
    overdrive.append(make_bar(melody(o_riff), arp(69, "min", ARP_ROLL),
                              make_bass(o_a, BASS_SYNC), make_drums(o_groove_busy)))
    overdrive.append(make_bar(melody(o_riff_b), arp(69, "min", ARP_ROLL),
                              make_bass(o_a, BASS_SYNC), make_drums(o_groove_busy)))
    overdrive.append(make_bar(melody(o_riff), arp(69, "min", ARP_ROLL),
                              make_bass(o_a, BASS_DRIVE), make_drums(o_groove_busy)))
    overdrive.append(make_bar(melody(o_riff_c), arp(57, "min", ARP_ROLL),
                              make_bass(o_a, BASS_SYNC), make_drums(o_groove_busy)))
    overdrive.append(make_bar(melody(o_riff_b), arp(69, "min", ARP_ROLL),
                              make_bass(o_a, BASS_SYNC), make_drums(o_groove_busy)))
    overdrive.append(make_bar(melody(o_riff_d), arp(57, "min", ARP_ROLL),
                              make_bass(o_a, BASS_DRIVE), make_drums(o_groove_busy)))

    o_b_leads = [
        o_riff,
        [82, None, 86, None, 88, None, 86, None, 82, None, 79, None, 77, None, 74, None],
        [81, None, 84, None, 88, None, 86, None, 84, None, 81, None, 77, None, 72, None],
        [80, None, 83, None, 88, None, 86, None, 83, None, 80, None, 76, None, 71, None],
    ]
    o_b_chords = [(57, "min"), (58, "maj"), (53, "maj"), (64, "maj")]
    o_b_roots = [o_a, o_bb, o_f, o_e]
    for lead, (arp_root, quality), root in zip(o_b_leads, o_b_chords, o_b_roots):
        overdrive.append(make_bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            make_bass(root, BASS_DRIVE),
            make_drums(o_groove_busy),
        ))

    overdrive.append(make_bar(
        melody([82, None, None, None, 86, None, None, None,
                88, None, None, None, 86, None, None, None]),
        arp(58, "maj", ARP_SPARSE),
        make_bass(o_bb, BASS_PEDAL),
        make_drums([KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                    DRUM_REST, DRUM_REST, SNARE, DRUM_REST,
                    DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                    DRUM_REST, DRUM_REST, HAT, DRUM_REST]),
    ))
    overdrive.append(make_bar(
        melody([81, None, None, None, 84, None, None, None,
                88, None, None, None, 84, None, None, None]),
        arp(53, "maj", ARP_ROLL),
        make_bass(o_f, BASS_DRIVE),
        make_drums([SNARE, DRUM_REST, SNARE, DRUM_REST,
                    SNARE, DRUM_REST, SNARE, DRUM_REST,
                    SNARE, DRUM_REST, SNARE, DRUM_REST,
                    SNARE, SNARE, SNARE, SNARE]),
    ))
    overdrive.append(make_bar(melody(o_riff), arp(69, "min", ARP_ROLL),
                              make_bass(o_a, BASS_SYNC), make_drums(o_groove_busy)))
    o_fill = list(o_groove_busy)
    o_fill[-4:] = [SNARE, HAT, SNARE, SNARE]
    overdrive.append(make_bar(melody(o_riff_b), arp(57, "min", ARP_ROLL),
                              make_bass(o_a, BASS_DRIVE), make_drums(o_fill)))

    # The final Sector 2 lead is the triangle hybrid: take the hook down two octaves,
    # thin it to one note per beat, and fill its gaps with the groove.
    def o_transpose(tokens, semitones):
        return [
            token if token in (REST, HOLD) else note_name(parse_note(token) + semitones)
            for token in tokens
        ]

    def o_sparsify(tokens):
        return [
            token if token in (REST, HOLD) or index % 4 == 0 else HOLD
            for index, token in enumerate(tokens)
        ]

    sector2 = []
    for lead, harmony, bassline, drumline in overdrive:
        hook = o_sparsify(o_transpose(lead, -24))
        hybrid = [
            hook_token if hook_token not in (REST, HOLD) else groove_token
            for hook_token, groove_token in zip(hook, bassline)
        ]
        # A low pulse lead doubles the triangle hook for presence on tiny speakers.
        presence = o_sparsify(o_transpose(lead, -12))
        sector2.append((presence, harmony, hybrid, drumline))
    render("sector2", 152, "sector 2 - overdrive", sector2)

    # --- Sector 4: "Static Front" -------------------------------------------------
    s4_a_leads = [
        [69, None, 72, None, 76, None, 81, None, 79, None, 76, None, 72, None, 76, None],
        [77, None, 72, None, 69, None, 72, None, 77, None, 81, None, 79, None, 77, None],
        [76, None, 79, None, 84, None, 79, None, 76, None, 72, None, 69, None, 72, None],
        [74, None, 71, None, 67, None, 71, None, 74, None, 79, None, 77, None, 74, None],
    ]
    s4_a2_leads = [
        [81, None, 84, None, 88, None, 84, None, 81, None, 79, None, 76, None, 79, None],
        [77, None, 81, None, 84, None, 81, None, 77, None, 74, None, 72, None, 74, None],
        [76, None, 79, None, 84, None, 81, None, 79, None, 76, None, 72, None, 76, None],
        [76, None, 79, None, 83, None, 80, None, 76, None, 71, None, 68, None, 71, None],
    ]
    s4_break_leads = [
        [74, None, None, None, 77, None, None, None, 81, None, None, None, 77, None, None, None],
        [72, None, None, None, 76, None, None, None, 81, None, None, None, 76, None, None, None],
        [77, None, None, None, 81, None, None, None, 84, None, None, None, 81, None, None, None],
        [80, None, None, None, 83, None, None, None, 88, None, None, None, 83, None, None, None],
    ]
    s4_return_leads = [
        [69, 72, 76, 72, 81, None, 79, 76, 72, None, 76, None, 81, None, 79, None],
        [77, 81, 84, 81, 77, None, 74, 72, 69, None, 72, None, 77, None, 81, None],
        [76, 79, 84, 79, 76, None, 72, 69, 72, None, 76, None, 79, None, 84, None],
        [74, 79, 83, 79, 74, None, 71, 67, 71, None, 74, None, 79, None, 83, None],
    ]
    s4_chords = [(57, "min"), (53, "maj"), (48, "maj"), (55, "maj")]
    s4_roots = [45, 41, 36, 43]
    s4_break_chords = [(62, "min"), (57, "min"), (53, "maj"), (52, "maj")]
    s4_break_roots = [38, 45, 41, 40]
    s4_drums_a = [KICK, HAT, HAT, HAT, SNARE, HAT, HAT, HAT,
                  KICK, KICK, HAT, HAT, SNARE, HAT, HAT, HAT]
    s4_drums_b = [KICK, HAT, HAT, KICK, SNARE, HAT, HAT, HAT,
                  KICK, KICK, HAT, HAT, SNARE, HAT, HAT, HAT]
    s4_break_drums = [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                      DRUM_REST, DRUM_REST, SNARE, DRUM_REST,
                      DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                      DRUM_REST, DRUM_REST, HAT, DRUM_REST]
    s4_build_drums = [SNARE, DRUM_REST, SNARE, DRUM_REST,
                      SNARE, DRUM_REST, SNARE, DRUM_REST,
                      SNARE, DRUM_REST, SNARE, DRUM_REST,
                      SNARE, SNARE, SNARE, SNARE]

    sector4 = []
    for lead, (arp_root, quality), root in zip(s4_a_leads, s4_chords, s4_roots):
        sector4.append(make_bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            make_bass(root, BASS_DRIVE),
            make_drums(s4_drums_a),
        ))
    for lead, (arp_root, quality), root in zip(s4_a2_leads, s4_chords, s4_roots):
        sector4.append(make_bar(
            melody(lead),
            arp(arp_root + 12, quality, ARP_ROLL),
            make_bass(root, BASS_SYNC),
            make_drums(s4_drums_b),
        ))
    for index, (lead, (arp_root, quality), root) in enumerate(
            zip(s4_break_leads, s4_break_chords, s4_break_roots)):
        drumline = list(s4_break_drums) if index < 3 else list(s4_build_drums)
        sector4.append(make_bar(
            melody(lead),
            arp(arp_root, quality, ARP_SPARSE if index < 3 else ARP_ROLL),
            make_bass(root, BASS_PEDAL if index < 3 else BASS_DRIVE),
            make_drums(drumline),
        ))
    for index, (lead, (arp_root, quality), root) in enumerate(
            zip(s4_return_leads, s4_chords, s4_roots)):
        drumline = list(s4_drums_b)
        if index == 3:
            drumline[-4:] = [SNARE, HAT, SNARE, SNARE]
        sector4.append(make_bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            make_bass(root, BASS_SYNC),
            make_drums(drumline),
        ))
    render("sector4", 168, "sector 4 - static front", sector4)

    # --- Sector 5: "Null Citadel" -------------------------------------------------
    s5_a_leads = [
        [74, None, 77, None, 81, None, 86, None, 84, None, 81, None, 77, None, 74, None],
        [70, None, 74, None, 77, None, 82, None, 81, None, 77, None, 74, None, 70, None],
        [67, None, 70, None, 74, None, 79, None, 77, None, 74, None, 70, None, 67, None],
        [69, None, 73, None, 76, None, 81, None, 79, None, 76, None, 73, None, 69, None],
    ]
    s5_a2_leads = [
        [86, None, 84, None, 81, None, 77, None, 74, None, 77, None, 81, None, 86, None],
        [82, None, 81, None, 77, None, 74, None, 70, None, 74, None, 77, None, 82, None],
        [79, None, 77, None, 74, None, 70, None, 67, None, 70, None, 74, None, 79, None],
        [81, None, 79, None, 76, None, 73, None, 69, None, 73, None, 76, None, 81, None],
    ]
    s5_break_leads = [
        [74, None, None, None, 77, None, None, None, 81, None, None, None, 86, None, None, None],
        [82, None, None, None, 81, None, None, None, 77, None, None, None, 74, None, None, None],
        [79, None, None, None, 74, None, None, None, 70, None, None, None, 67, None, None, None],
        [81, None, None, None, 76, None, None, None, 73, None, None, None, 69, None, None, None],
    ]
    s5_return_leads = [
        [74, 77, 81, 77, 86, None, 84, 81, 77, None, 81, None, 86, None, 84, None],
        [70, 74, 77, 74, 82, None, 81, 77, 74, None, 77, None, 82, None, 81, None],
        [67, 70, 74, 70, 79, None, 77, 74, 70, None, 74, None, 79, None, 77, None],
        [69, 73, 76, 73, 81, None, 79, 76, 73, None, 76, None, 81, None, 84, None],
    ]
    s5_chords = [(62, "min"), (58, "maj"), (55, "min"), (57, "maj")]
    s5_roots = [38, 34, 31, 33]
    s5_break_chords = [(62, "min"), (58, "maj"), (55, "min"), (57, "maj")]
    s5_break_roots = [38, 34, 31, 33]
    s5_drums_a = [KICK, HAT, SNARE, HAT, KICK, KICK, SNARE, HAT,
                  KICK, HAT, SNARE, HAT, KICK, SNARE, SNARE, HAT]
    s5_drums_b = [KICK, SNARE, HAT, SNARE, KICK, SNARE, HAT, SNARE,
                  KICK, SNARE, HAT, SNARE, KICK, SNARE, SNARE, HAT]
    s5_break_drums = [KICK, DRUM_REST, DRUM_REST, DRUM_REST,
                      DRUM_REST, DRUM_REST, SNARE, DRUM_REST,
                      DRUM_REST, DRUM_REST, DRUM_REST, DRUM_REST,
                      DRUM_REST, DRUM_REST, HAT, DRUM_REST]
    s5_build_drums = [SNARE, DRUM_REST, SNARE, DRUM_REST,
                      SNARE, DRUM_REST, SNARE, DRUM_REST,
                      SNARE, DRUM_REST, SNARE, DRUM_REST,
                      SNARE, SNARE, SNARE, SNARE]

    sector5 = []
    for lead, (arp_root, quality), root in zip(s5_a_leads, s5_chords, s5_roots):
        sector5.append(make_bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            make_bass(root, BASS_DRIVE),
            make_drums(s5_drums_a),
        ))
    for lead, (arp_root, quality), root in zip(s5_a2_leads, s5_chords, s5_roots):
        sector5.append(make_bar(
            melody(lead),
            arp(arp_root + 12, quality, ARP_ROLL),
            make_bass(root, BASS_SYNC),
            make_drums(s5_drums_b),
        ))
    for index, (lead, (arp_root, quality), root) in enumerate(
            zip(s5_break_leads, s5_break_chords, s5_break_roots)):
        drumline = list(s5_break_drums) if index < 3 else list(s5_build_drums)
        sector5.append(make_bar(
            melody(lead),
            arp(arp_root, quality, ARP_SPARSE if index < 3 else ARP_ROLL),
            make_bass(root, BASS_PEDAL if index < 3 else BASS_DRIVE),
            make_drums(drumline),
        ))
    for index, (lead, (arp_root, quality), root) in enumerate(
            zip(s5_return_leads, s5_chords, s5_roots)):
        drumline = list(s5_drums_b)
        if index == 3:
            drumline[-4:] = [SNARE, HAT, SNARE, SNARE]
        sector5.append(make_bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            make_bass(root, BASS_DRIVE),
            make_drums(drumline),
        ))
    render("sector5", 176, "sector 5 - null citadel", sector5)

    # --- Bonus tunnel: "Slipstream" ------------------------------------------------
    tunnel_leads = [
        [69, None, None, None, 76, None, None, None, 81, None, None, None, 76, None, None, None],
        [77, None, None, None, 81, None, None, None, 84, None, None, None, 81, None, None, None],
        [76, None, None, None, 79, None, None, None, 84, None, None, None, 79, None, None, None],
        [74, None, None, None, 79, None, None, None, 83, None, None, None, 79, None, None, None],
        [81, None, None, None, 84, None, None, None, 88, None, None, None, 84, None, None, None],
        [77, None, None, None, 81, None, None, None, 84, None, None, None, 81, None, None, None],
        [74, None, None, None, 77, None, None, None, 81, None, None, None, 77, None, None, None],
        [76, None, None, None, 79, None, None, None, 83, None, None, None, 79, None, None, None],
    ]
    tunnel_chords = [
        (57, "min"), (53, "maj"), (48, "maj"), (55, "maj"),
        (57, "min"), (53, "maj"), (50, "min"), (52, "maj"),
    ]
    tunnel_roots = [45, 41, 36, 43, 45, 41, 38, 40]
    tunnel_drums = [HAT, DRUM_REST, DRUM_REST, DRUM_REST,
                    DRUM_REST, DRUM_REST, HAT, DRUM_REST,
                    HAT, DRUM_REST, DRUM_REST, DRUM_REST,
                    DRUM_REST, DRUM_REST, HAT, DRUM_REST]
    tunnel = []
    for lead, (arp_root, quality), root in zip(tunnel_leads, tunnel_chords, tunnel_roots):
        tunnel.append(make_bar(
            melody(lead),
            arp(arp_root, quality, ARP_SPARSE),
            make_bass(root, BASS_PEDAL),
            make_drums(tunnel_drums),
        ))
    render("tunnel", 116, "tunnel - slipstream", tunnel)

    # --- Stage clear jingle: "Clear Vector" ---------------------------------------
    clear_leads = [
        [81, None, None, None, 85, None, None, None,
         88, None, None, None, 93, None, None, None],
        [93, None, 91, None, 88, None, 85, None,
         88, None, 91, None, 93, None, None, None],
    ]
    clear_chords = [(57, "maj"), (69, "maj")]
    clear = []
    clear_drums = [KICK, HAT, HAT, HAT, SNARE, HAT, HAT, HAT,
                   KICK, HAT, HAT, HAT, SNARE, SNARE, SNARE, SNARE]
    for lead, (arp_root, quality) in zip(clear_leads, clear_chords):
        clear.append(make_bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            make_bass(45, BASS_DRIVE),
            make_drums(clear_drums),
        ))
    render("clear", 180, "stage clear - clear vector", clear)

    # --- Boss: "Core Breach" ------------------------------------------------------
    boss_drums_a = ["K..", "H..", "S..", "H..", "K..", "K..", "S..", "H..",
                    "K..", "H..", "S..", "H..", "K..", "S..", "S..", "H.."]
    boss_drums_b = ["K..", "S..", "H..", "S..", "K..", "S..", "H..", "S..",
                    "K..", "S..", "H..", "S..", "K..", "S..", "S..", "H.."]
    boss = [
        gameplay_bar(
            "D-4 F-4 A-4 D-5 C-5 A-4 F-4 A-4 D-4 F-4 A-4 D-5 E-5 D-5 C-5 A-4",
            "A-2 D-3 F-3 A-3 D-4 A-3 F-3 D-3 A-2 D-3 F-3 A-3 C-4 A-3 F-3 D-3",
            "D-2", "A-2", boss_drums_a),
        gameplay_bar(
            "A#3 D-4 F-4 A#4 A-4 F-4 D-4 F-4 A#3 D-4 F-4 A#4 C-5 A#4 A-4 F-4",
            "F-2 A#2 D-3 F-3 A#3 F-3 D-3 A#2 F-2 A#2 D-3 F-3 A-3 F-3 D-3 A#2",
            "A#1", "F-2", boss_drums_b),
        gameplay_bar(
            "G-4 A#4 D-5 G-5 F-5 D-5 A#4 D-5 G-4 A#4 D-5 G-5 A-5 G-5 F-5 D-5",
            "D-3 G-3 A#3 D-4 G-4 D-4 A#3 G-3 D-3 G-3 A#3 D-4 F-4 D-4 A#3 G-3",
            "G-1", "D-2", boss_drums_a),
        gameplay_bar(
            "A-3 C#4 E-4 A-4 G-4 E-4 C#4 E-4 A-3 C#4 E-4 A-4 B-4 A-4 G-4 E-4",
            "A-2 C#3 E-3 A-3 E-4 A-3 E-3 C#3 A-2 C#3 E-3 A-3 G-3 E-3 C#3 A-2",
            "A-1", "E-2", boss_drums_b),
        gameplay_bar(
            "D-5 F-5 A-5 D-6 C-6 A-5 F-5 A-5 D-5 F-5 A-5 D-6 E-6 D-6 C-6 A-5",
            "A-3 D-4 F-4 A-4 D-5 A-4 F-4 D-4 A-3 D-4 F-4 A-4 C-5 A-4 F-4 D-4",
            "D-2", "A-2", boss_drums_a),
        gameplay_bar(
            "A#4 D-5 F-5 A#5 A-5 F-5 D-5 F-5 A#4 D-5 F-5 A#5 C-6 A#5 A-5 F-5",
            "F-3 A#3 D-4 F-4 A#4 F-4 D-4 A#3 F-3 A#3 D-4 F-4 A-4 F-4 D-4 A#3",
            "A#1", "F-2", boss_drums_b),
        gameplay_bar(
            "C-5 E-5 G-5 C-6 A#5 G-5 E-5 G-5 C-5 E-5 G-5 C-6 D-6 C-6 A#5 G-5",
            "G-3 C-4 E-4 G-4 C-5 G-4 E-4 C-4 G-3 C-4 E-4 G-4 A#4 G-4 E-4 C-4",
            "C-2", "G-1", boss_drums_a),
        gameplay_bar(
            "A-4 C#5 E-5 A-5 G-5 E-5 C#5 E-5 A-4 C#5 E-5 A-5 A#5 A-5 G-5 E-5",
            "A-2 C#3 E-3 A-3 E-4 A-3 E-3 C#3 A-2 C#3 E-3 A-3 G-3 E-3 C#3 A-2",
            "A-1", "E-2", boss_drums_b),
    ]
    render("boss", 176, "core breach", boss)

    # --- Title: "Ignition" --------------------------------------------------------
    em, c, g, d, am, b = 40, 36, 43, 38, 45, 47

    bars = []
    # Two-bar intro: sparse, then the arpeggio and a two-note pickup into the riff.
    bars.append(make_bar(
        melody([REST] * 16),
        arp(64, "min", ARP_SPARSE),
        make_bass(em, BASS_OCT8),
        make_drums([DRUM_REST] * 16),
    ))
    bars.append(make_bar(
        melody([REST] * 14 + [71, 75]),
        arp(64, "min", ARP_ROLL),
        make_bass(em, BASS_DRIVE),
        make_drums([KICK, DRUM_REST, HAT, DRUM_REST,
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
        bars.append(make_bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            make_bass(root, BASS_DRIVE),
            make_drums(drumline),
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
        bars.append(make_bar(
            melody(lead),
            arp(arp_root + 12, quality, ARP_ROLL),
            make_bass(root, BASS_SYNC),
            make_drums(drumline),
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
        bars.append(make_bar(
            melody(lead),
            arp(arp_root, quality, ARP_ROLL),
            make_bass(root, BASS_PEDAL if quality == "min" else BASS_DRIVE),
            make_drums(drumline),
        ))

    render("title", 126, "ignition", bars)


if __name__ == "__main__":
    main()
