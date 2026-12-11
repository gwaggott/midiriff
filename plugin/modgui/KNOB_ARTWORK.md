# Procedural MOD knob artwork

A configurable Python/Pillow generator for horizontal RGBA filmstrips. The
artwork is constructed from circles, radial dashes and colour interpolation;
it does not load or embed any source bitmap. The generator is offered under
GPL-3.0-or-later, to the extent copyright subsists. No claim of exclusive
copyright in AI-assisted material is made.

## Usage

Requires Python 3.9+ and Pillow 9.1+.

```sh
python -m pip install Pillow
python generate_knob.py
```

This produces `knob-teal.png`, a 4992 x 78 horizontal strip of 64 square frames,
matching the existing MidiRiff MOD artwork geometry. The default ring has 32
radial dashes across a 270-degree sweep (7:30 to 4:30 clockwise). Dash centres
lie inside equal angular cells; the pointer follows the corresponding value
continuously. At minimum all segments are unlit, at maximum all are lit.
Intermediate illumination is quantised to half brightness by default.

```sh
# Continuous colour gradient across the active ring
python generate_knob.py --output knob-gradient-example.png --stops '0:#2479d8,0.5:#13e5bc,1:#ffb43c'

# Three colour zones, independent meter ring and fixed centre pointer
python generate_knob.py --output knob-meter-example.png --stops '0:#13e5bc,0.65:#13e5bc,0.8:#ffb43c,0.95:#ff5555' --colour-mode sections --fixed-pointer 0.5

# Separate transparent strips for independent control and meter layers
python generate_knob.py --layer face --output knob-face.png
python generate_knob.py --layer ring --output knob-ring.png --stops '0:#13e5bc,0.8:#ffb43c,0.95:#ff5555' --colour-mode sections

# Alternate gate ring colours (future UI can select between these assets)
python generate_knob.py --layer ring --output gate-open.png --stops '0:#13e5bc' --fixed-ring 1 --frames 1
python generate_knob.py --layer ring --output gate-closed.png --stops '0:#ff5555' --fixed-ring 1 --frames 1
```

Use `--help` for all options. Colours accept Pillow colour strings; quote
hexadecimal colours in shell commands. Positions in colour stops and fixed
pointer/ring values are normalized to 0..1. In `gradient` mode colours are
interpolated between stops; in `sections` mode the colour changes at a stop.
Each dash's colour is evaluated at the centre of its angular cell. Use
`--no-half-steps` for continuously interpolated illumination instead of half
steps. The pointer and ring normally share the frame's value. `--fixed-pointer`
and `--fixed-ring` override either independently.

Face and ring layers have identical dimensions and transparent backgrounds.
A future UI can overlay the two and select each frame independently. These
assets do not add metering, gate state reporting or MOD event handling by
themselves. The existing MOD film widget can use the combined default strip;
independent layers require a separate GUI implementation and appropriate
monitored outputs. No runtime or build-time Pillow dependency is necessary
if the rendered PNG is checked into the repository.
