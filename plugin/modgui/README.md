# MidiRiff MOD GUI

Native MOD/MODEP pedalboard interface. The DSP and native LVGL UI are unchanged.
All writable LV2 parameters use host-managed widgets; read-only status uses
the MOD monitored-output callback. Six note displays show the lowest held
pitches, not guitar strings. Bypass is the host's normal bypass.

The model list is generated from G2M_BUNDLED_MODELS in build order. "Model
file" selects the existing external-model state; this GUI does not implement
a file browser. Use the native desktop UI or a host that supports the file
state to choose a custom file. MODEP factory presets remain in the settings
dialog.

The teal knob filmstrip is reused from
https://github.com/tothoseofus/GuitarMidi-LV2/tree/master/hardware/moddevices/gui/modgui
(GPL-3.0-or-later; copyright notices in that project's LICENSE: Gerald Mwangi
and Ken Spanks). The filmstrip is retained unmodified. The GUI is distributed
under GPL-3.0-or-later.

## Preview images

![MidiRiff MOD GUI with held and recently released notes](screenshot.png)

`screenshot.png` (600 × 569) and `thumbnail.png` (150 × 132) replace the
initial mockups. They are background-removed preview illustrations derived
from the active GUI capture, with a held note and a fading released note.
They have been cropped and resized with transparency preserved; they are
not pixel-exact host captures. Both are included in the LV2 bundle and
referenced by `modgui.ttl` for host compatibility.

Test controls, output monitoring, model switching, bypass, pedalboard
reload, multiple instances and connector positioning on each target host.

The read-only piano strip spans C2–C7 (MIDI 36–96). Green indicates an
observed held pitch, red fades to the idle key colour over 1 second after
release. Note-slot updates are coalesced once per browser frame, with no
continuous animation loop or polling. The strip uses monitored output snapshots,
not raw MIDI, so very fast retriggers and pitches outside the displayed six
lowest held notes may not appear. The numeric note displays remain unchanged.

## Input peak hold

The input meter marks the model's typical training-audio peak range of
−17 to −1 dBFS. The amber marker holds the highest recent observed level
for three seconds, then falls at 12 dB per second, never below the live
meter. The numerical maximum remains until clicked or the input gain
changes. At 0 dBFS or above the peak indication turns red. This indicates
full-scale model input, not necessarily hardware clipping. Peak tracking
uses the existing monitored input_level output, so it cannot guarantee
capture of individual sample peaks between host updates. No DSP or LV2
port changes are needed. Preview images predate this meter refinement.
