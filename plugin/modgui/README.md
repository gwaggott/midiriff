# MidiRiff MOD GUI

Native MOD/MODEP pedalboard interface. The DSP and native LVGL UI are unchanged.
All writable LV2 parameters use host-managed widgets; read-only status uses
the MOD monitored-output callback. Six note displays show the lowest held
pitches, not guitar strings. Bypass is the host's normal bypass.

All nine dropdowns are generated from the compiled plugin's LV2 metadata
(`midiriff_dsp.ttl`), using RDFLib to read integer ranges, scale points and
boolean properties. MOD-UI manages defaults and saved values. The model
list excludes the external file state (value 0), retaining bundled indices.
Use the native desktop UI or a host that supports the file state to choose
a custom model file. MODEP factory presets remain in the settings dialog.

The teal knob filmstrip is generated specifically for MidiRiff using
`generate_knob.py`, with contributor-directed geometry and colours and
AI-assisted implementation. It replaces the earlier GuitarMidi-LV2-inspired
asset and does not load or embed third-party artwork. The generator and
filmstrip are contributed under GPL-3.0-or-later to the extent copyright
subsists. See [KNOB_ARTWORK.md](KNOB_ARTWORK.md) for reproduction instructions
and configurable colour gradients, zones and independent meter layers.
The GUI is distributed under GPL-3.0-or-later.

## Building the GUI

LV2 builds require Python 3.9 or newer and RDFLib. Install the build dependency
from the repository root before configuring CMake:

```sh
python -m pip install -r plugin/cmake/modgui-requirements.txt
```

The `midiriff-modgui` target runs after the LV2 plugin and its DPF metadata
generator. Normal builds and packaging include this target; it updates
`icon.html` only if its contents change. For GUI-only edits, build this target
explicitly with `cmake --build build --target midiriff-modgui`. A direct
LV2 build also generates the GUI when the binary is linked. Python and
RDFLib are not required on the device running the plugin.

The `modgui_options` test checks the generated HTML against the current
TTL and template; `modgui_generator` covers range, enumeration, toggle,
model and error cases. If DPF's TTL is missing, rebuild the LV2 binary.

## Preview images

![MidiRiff MOD GUI with input peak hold and held and recently released notes](screenshot.png)

`screenshot.png` (600 × 630) and `thumbnail.png` (150 × 158) are
background-removed preview illustrations derived from an active piStomp
GUI capture showing the segmented knobs at varied settings, input peak
hold and held and recently released notes. Both use the same source image,
resized with transparency preserved; they are not pixel-exact host
captures. Both are included in the LV2 bundle and referenced by
`modgui.ttl` for host compatibility.

Test controls, output monitoring, model switching, bypass, pedalboard
reload, multiple instances and connector positioning on each target host.

The read-only piano strip spans C2–C7 (MIDI 36–96). Green indicates an
observed held pitch, red fades to the idle key colour over 1 second after
release. Note-slot updates are coalesced once per browser frame, with no
continuous animation loop or polling. The strip uses monitored output snapshots,
not raw MIDI, so very fast retriggers and pitches outside the displayed six
lowest held notes may not appear. The numeric note displays remain unchanged.

## Model status

The GUI ignores the initial values of `model_loaded`, `model_format` and
`model_error` in MOD-UI's start event, because they may be TTL defaults
rather than current readings. It displays "Waiting for model status" until
it receives an applicable monitored-output change. If the initial report
is missed, the status can remain unknown until another report arrives
(e.g. after changing models or reloading the page).

## Input peak hold

The input meter marks the model's typical training-audio peak range of
−17 to −1 dBFS. The amber marker holds the highest recent observed level
for three seconds, then falls at 12 dB per second, never below the live
meter. The numerical maximum remains until clicked or the input gain
changes. At 0 dBFS or above the peak indication turns red. This indicates
full-scale model input, not necessarily hardware clipping. Peak tracking
uses the existing monitored input_level output, so it cannot guarantee
capture of individual sample peaks between host updates. No DSP or LV2
port changes are needed. Clicking the maximum clears it immediately; the next
reported input level establishes a new maximum. Model changes do not explicitly
reset the peak state. The moving marker disappears at the −60 dBFS display floor.
