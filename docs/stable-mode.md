# Format version 7: stable mode

Branch `stable-mode`, 2026-12-15.

The training code added a **stable mode** to the decoder and made it
`.g2m` format version 7. The format spec has it in "Decoder" ("Stable
mode") and "Versions". In brief:
- Two new decoder settings: `stable` (0 or 1, off in every export) and
  `stable_frames` (frames, at least 1; 4 by default). The plugin's
  **Stable** control turns the mode on, with the file's `stable_frames`.
- New state per pitch: `run`, the active frames in a row since the
  pitch's last onset edge.
- With `stable` on, every note started by an onset waits until its frame
  probability has been at or above `frame_threshold` for `stable_frames`
  frames in a row, counted from the onset's own frame. An active frame
  or a strong onset no longer starts it at once, and frames before the
  onset don't count, so a pitch still sounding from the previous note
  can't start again straight away. An onset is dropped if it hasn't
  started a note `gate_frames + stable_frames - 1` frames after its edge.
  The late fallback needs at least `stable_frames` high frames.
- Version 7 also has four bend-decoding settings (`bend_hysteresis`,
  `bend_smoothing`, `bend_continuation`, `bend_hold`) that the training
  code tried and kept off. This player doesn't implement them and
  refuses a file that sets any of them to anything but 0.
- A version 1–6 file is read with `stable` off and `stable_frames` 4, so
  the Stable control works with every model, the bundled version 6 ones
  included. The weights and the network are unchanged.

## Why

When playing single notes, wrong notes appeared at the attack: a note a
semitone or a tone away, or the pitch played just before, for 20–30 ms
before the right note. On a 45 s recording of picked single notes on a
real guitar (30 notes, 2026-12-14), the model's outputs showed why:
- at a pick, the onset output fires for one frame on 3–5 neighbouring
  pitches at once;
- the frame output takes 5–20 ms to settle on the right pitch, and in
  its first frame it favours the pitch played just before;
- the decoder starts a pitch at once when its onset and frame outputs
  are both up in the same frame, so that pitch sounds first.

A higher Onset Threshold doesn't help: those onsets are 0.6–0.8.
Waiting for the frame output to stay up for a few frames does. The
training code measured it on its validation set (131 files, this
player's decoder settings: onset 0.45, gate 6, strong onset 0.9,
fallback 2 frames at 0.7), scored within 50 ms:

| `stable_frames` | notes (53,556 labelled) | precision | recall | median latency |
|---|---|---|---|---|
| off | 67,932 | 0.467 | 0.592 | 11.9 ms |
| 3 | 62,673 | 0.504 | 0.590 | 13.9 ms |
| **4** | 59,986 | 0.521 | 0.583 | 15.0 ms |
| 6 | 55,507 | 0.548 | 0.568 | 17.4 ms |

On its real-guitar recordings alone, 4 frames take precision from 0.445
to 0.509 at recall 0.629 → 0.620, for 4.4 ms more median latency. On
the recording above, `v1-0-alpha2`'s extra notes fall from 9 to 6, with
every note still found. Stable doesn't remove notes started by the pick
touching a ringing string, or a model being confidently wrong for longer
than the wait: those need training changes.

A per-string mono mode was considered and not done: it adds a control,
and a mono synth patch gives the same result.

## Changes

- `core/include/g2m/model.h`: `kFormatVersion` 7;
  `DecoderSettings::stable` (false) and `stable_frames` (4).
- `core/src/model_file.cpp`: reads `stable` and `stable_frames` from
  version 7; refuses a version 7 file with a bend-decoding setting other
  than 0.
- `core/src/decoder.h`: stable mode, ported from the spec; `run` is kept
  in either mode, so the plugin can switch it at any time.
- `g2m-transcribe --set` accepts `stable` and `stable_frames`.
- The plugin: a **Stable** parameter (`stable`, appended as LV2 port 30,
  off by default, automatable), applied with the Onset Threshold and
  Bend Range to the decoder settings; a switch in the Model card of the
  window and a select in the MOD GUI's Model panel. Presets that don't
  name it turn it off.

## Test vectors

`core/test/make_vectors.py` adds `stable`: version 7, `half`'s structure
with stable mode on (3 frames), the gate and the fallback (63 note-ons,
against 192 with stable mode off). `half` is still written as version 6.
Tests: the transcriber matches the reference's notes and bends on
`stable`; switching the mode off and on again gives the model's notes;
the loader reads the settings, defaults them before version 7 and
refuses bad ones; the plugin's Stable port gives the core's notes with
stable mode on, and fewer than without.
