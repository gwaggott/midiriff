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

Initial implementation: test controls, output monitoring, model switching,
bypass, pedalboard reload, multiple instances and connector positioning on
MODEP. The included screenshot.png and thumbnail.png are provisional illustrations
of the GUI layout, not captures from a running host. Both are included for
host compatibility. Replace them with actual host captures after visual
validation.

The read-only piano strip spans C2–C7 (MIDI 36–96). Green indicates an
observed held pitch, red fades to the idle key colour over 1.5 seconds after
release. Note-slot updates are coalesced once per browser frame, with no
continuous animation loop or polling. The strip uses monitored output snapshots,
not raw MIDI, so very fast retriggers and pitches outside the displayed six
lowest held notes may not appear. The numeric note displays remain unchanged.
