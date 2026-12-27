# The free set

Stand ins for everything in `assets/roccat/`, same file names (and mostly the same sizes), just as SVGs. Nothing in here came from ROCCAT, its all my drawings. They are under the same license as the code (GPL-3.0-only).

The mice and keyboards are semi-hand traced outlines of the devices with the details drawn in by hand, the logo is a cat and the lettering is in Michroma. The light zones of a mouse are drawn unlit in `top.svg`, every led gets a white mask (`lightN.svg`) the gui paints its colour through. Keyboards are the board (`body.svg`) and the caps (`keycaps-*.svg`), what is printed on them is in `legends-*.svg` (German on `eu`, white, the gui paints every print in the colour of its key).

Not everything is drawn yet. Whatever isnt (or wasnt good enough yet) is a see through picture of the right size, the gui still draws keys, markers and colours by itself in that case. Device icons that arent drawn on their own use the drawing of the mouse or keyboard with that id for now.

`-DROCKCAT_ROCCAT_ASSETS=OFF` makes the build use this folder.

The finished ones are in [SHOWCASE.md](SHOWCASE.md) (the `showcase/` pictures never end up in the build).

Todo : Fix fallbacks for device icons where multiple angles are shown.