# MidiRiff MOD GUI

Browser-based interface for MOD/MODEP hosts.
All writable LV2 parameters use host-managed widgets; read-only status uses
the MOD monitored-output callback. Six note displays show the lowest held
pitches, not guitar strings. Bypass is the host's normal bypass.

All nine dropdowns are generated from the compiled plugin's LV2 metadata
(`midiriff_dsp.ttl`), using RDFLib to read integer ranges, scale points and
boolean properties. MOD-UI manages defaults and saved values. The model
list excludes the external file state (value 0), retaining bundled indices.
Use the native desktop UI or a host that supports the file state to choose
a custom model file. MODEP factory presets remain in the settings dialog.

The teal knob filmstrip is procedurally generated for MidiRiff with
contributor-directed geometry and colours and AI-assisted implementation.
It does not load or embed third-party artwork. The GUI is distributed under
GPL-3.0-or-later; the generator and artwork are contributed under that licence
to the extent copyright subsists. See [KNOB_ARTWORK.md](KNOB_ARTWORK.md)
for artwork generation and configuration.

## Building the GUI

The GUI needs Python 3.9 or newer with RDFLib (6.1 or later) at build time:
a distribution's package (`python3-rdflib` on Debian and Ubuntu), or, from
the repository root (in a virtual environment where needed; `.venv/` is
git-ignored):

```sh
python -m pip install -r plugin/cmake/modgui-requirements.txt
```

`G2M_MODGUI` chooses whether the LV2 bundle has the GUI: `AUTO` (the
default) builds it when Python and RDFLib are found and otherwise leaves it
out with a CMake warning; `ON` makes them required (CI uses it, so packages
always have the GUI); `OFF` leaves the GUI out. Without the GUI, DPF's
manifest doesn't reference `modgui.ttl` and the MOD GUI tests aren't added.

The `midiriff-modgui` target runs after the LV2 plugin and its DPF metadata
generator. Normal builds and packaging include this target; it updates
`icon.html` only if its contents change. For GUI-only edits, build this target
explicitly with `cmake --build build --target midiriff-modgui`. A direct
LV2 build also generates the GUI when the binary is linked. Python and
RDFLib are not required on the device running the plugin.

The `modgui_bundle` test checks resources and port bindings;
`modgui_options` checks generated HTML against the TTL and template;
`modgui_generator` tests range, enumeration, toggle, model and error cases.
If DPF's TTL is missing, rebuild the LV2 binary.

## Preview images

![MidiRiff MOD GUI with input peak hold and held and recently released notes](screenshot.png)

`screenshot.png` (600 × 630) and `thumbnail.png` (150 × 158) are
transparent, AI-assisted preview illustrations based on an active piStomp
GUI capture, not pixel-exact host captures. Both are included in the LV2
bundle and referenced by `modgui.ttl`.

## Note activity

The read-only piano strip spans C2–C7 (MIDI 36–96). Green indicates an
observed held pitch, red fades to the idle key colour over 1 second after
release. Note-slot updates are coalesced once per browser frame, with no
continuous animation loop or polling. The strip uses monitored output snapshots,
not raw MIDI, so very fast retriggers and pitches outside the displayed six
lowest held notes may not appear.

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
capture of individual sample peaks between host updates. Clicking the maximum
clears it immediately; the next reported input level establishes a new maximum.
Changing models does not reset the peak state. The moving marker disappears
at the −60 dBFS display floor.
