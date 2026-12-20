# Models

The models bundled with the player, and the data they were trained on.
The Model menu lists them in this order; the first is the default.

## v1-0-alpha3-lite

`models/v1-0-alpha3-lite.g2m`, the default since v1.0-alpha4 (named
`v1-0-alpha2-lite` until 2026-12-20, when it became format version 7;
sessions and presets that name the old name load it): a smaller
network taught by `v1-0-alpha3` (below), for less CPU. Format version 7
since 2026-12-15 (6 before; the same heads, projected, float16), 1.34 MB, 676 k multiply-adds per
block: 64 % of `v1-0-alpha3`'s. On a Raspberry Pi 4 it takes 25 % of the
real-time budget (`v1-0-alpha3` 38 %). Trained 2026-12-02 (the run
`distil-po-c96-g192`) on the same data as `v1-0-alpha3`, with that
model's notes and bends as a second target (distillation), and a decoder
tuned for it (onset threshold 0.35, legato threshold 0.8 as
`v1-0-alpha3`).

Re-exported 2026-12-15 with the same weights and the decoder's frame
threshold 0.5 (it was 0.3, tuned for the fastest note-ons, as
`v1-0-alpha3`'s is): at 0.3 a pitch the model only guesses at a pick
starts a note, and it played about twice `v1-0-alpha3`'s wrong notes at
the attack. On a 45 s take of picked single notes, 10 extra notes for 30
played instead of 19 (`v1-0-alpha3`: 9); on the training code's
validation set, as the player decodes, 8 % fewer notes (precision
within 50 ms 0.350 → 0.389, recall 0.626 → 0.640), for 3.3 ms more
median latency (6.5 → 9.8 ms; `v1-0-alpha3` 11.9 ms).

Against `v1-0-alpha3` as bundled, its bends are the same on GuitarSet's
real bends (46 % missed against 47 %, a median 54 % of each bend's peak
reached, as many false bends) and its note-on F1 on validation as the
player decodes was 0.262 (0.242) with the frame threshold at 0.3, mostly
thanks to that tuning: `v1-0-alpha3` with the same retuning would reach
0.281. Note-on F1 counts only notes within 10 ms, so it favours the
faster, noisier setting; at 0.5 it is 0.244. In the author's
listening it is about as good. Its known weaknesses are `v1-0-alpha3`'s,
and a few more bends come out as new notes.

Data, credits and licence: as `v1-0-alpha3`'s below (GuitarSet and
Geoff's Guitar DI; CC BY 4.0).

## v1-0-alpha3

`models/v1-0-alpha3.g2m` (named `v1-0-alpha2` until 2026-12-20, the
same file; sessions and presets that name the old name load it), the
default in v1.0-alpha2 and v1.0-alpha3 and second since v1.0-alpha4: the second alpha, replacing `v1-0-alpha`
(2026-11-22, still in the `v1.0-alpha` release). Format version 6 (MPE heads: string, onset type and per-note
pitch bend; projected gated layers; float16 weights), 2.1 MB, 1.05 M
multiply-adds per block. Trained 2026-11-28 (the run `bends-real4-po05`;
the training code isn't public), with the decoder's legato threshold set
to 0.8.

Against `v1-0-alpha` it follows real bends much better: on GuitarSet's
real bends it misses 47 % of them (`v1-0-alpha` 63 %), reaches a median
54 % of each bend's peak (39 %) and bends 3.4 % of held unbent notes'
time (7.5 %). Held notes and chords on a DI guitar stay unbent. Note-on
F1 is about 0.01 lower (0.242 against 0.253 on validation). Subtle vibrato (under about
0.15 semitone) is mostly not sent, in favour of steady held notes.

Trained only on:

- **GuitarSet**: Q. Xi, R. Bittner, J. Pauwels, X. Ye and J. P. Bello,
  "GuitarSet: A Dataset for Guitar Transcription", ISMIR 2018.
  [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). Its recordings
  were converted to training pairs (resampled to 48 kHz mono, with labels
  realigned to the note attacks); the recordings aren't distributed here.
- **Geoff's Guitar DI**, the author's own sampled electric guitar
  ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)), playing MIDI
  made by the project's own generator.

Copyright (c) 2026 Geoffrey Waggott. Licensed under
[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/): you may share
and adapt it, also commercially, if you credit it (and, through it,
GuitarSet) and say what you changed. The player's code is under the
GPL (`LICENSE`); the model file isn't code and has its own licence.

Known weaknesses: some bends still come out as chromatic legato notes (a
run of new notes a semitone apart), and fast legato sometimes as small
false bends; subtle vibrato is mostly missed; low notes, note ends and
velocity are weaker than on the project's private models; and it has
heard only one electric guitar.
