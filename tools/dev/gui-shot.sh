#!/bin/sh
# Ohnoes stuff for LLM models for when I dont feel like checking every view manually myself (Shocked Emoji) Now the entire project is AI SLOP (Atleast to some people)
# If you read this, a) Congrats on actually checking out the codebase and not trusting it blindly and b) Please dont assume that I submit any generated fixes or code without at a minimum testing it on real hardware.
# 
# takes a picture of the gui without putting a window on anybodys screen: the gui runs on gtks broadway backend (a display
# that only exists as a web page nobody opens) and draws its own window into a png (the hidden --shot option)
# for checking gui changes from a terminal, or by a machine
# usage: tools/dev/gui-shot.sh OUT.png [PAGE] [SIM] [PROFILE] [DEVICE]
#   PAGE     settings (default), buttons, illumination, lcd or advanced
#   SIM      which simulated device to show (several with commas), default kone-aimo-remastered. "none" = whatever is really plugged in
#   PROFILE  1-5, the profile to open instead of the active one. "" = the active one
#   DEVICE   with several real devices: which one, the way rockcat-cli --device takes it (2fda)
#   PRESS="PREVIEW" in the environment presses the button that says that (several with commas) 0.7 s after the start
#   SIZE=1600x1000 in the environment makes the window that big
#   KEY=60 in the environment picks that key on the key assignment page
#   PLUG=kova-2016,ryos-mk-fx in the environment plugs those pretend devices in (with SIM=none), DEBUG=1 shows the debug menu
#   EFFECT=17 in the environment chooses that effect (a rockcat_effect number) on the illumination page first
#   ROCKCAT_SIM_LCD=1 in the environment: the pretend Valo misses its LCD driver (1 to 4, rockcat_lcd_driver says what they are)
#   ROCKCAT_SIM_SLOW=5000 in the environment: the device needs that many ms to answer (valo=5000 for only that one)
#   SHOT_DELAY=2500 in the environment waits that many ms before the picture is taken (default 1500), for catching an
#   animation at another moment
#   ROCKCAT_DRAW_BENCH=20 in the environment draws the window 20 more times before the picture and prints how many ms one
#   draw took, for finding pages that redraw slowly (scrolling stutters above ~16 ms)
# needs broadwayd (comes with gtk3). touches no real config: the gui gets a throwaway config dir
# idempotent, cleans up after itself
set -u

OUT="${1:?usage: gui-shot.sh OUT.png [PAGE] [SIM] [PROFILE] [DEVICE]}"
PAGE="${2:-settings}"
SIM="${3:-kone-aimo-remastered}"
HERE="$(cd "$(dirname "$0")" && pwd)"
GUI="${ROCKCAT_GUI:-$HERE/../../build/rockcat-swarm}"
[ -x "$GUI" ] || { echo "no gui at $GUI, build first (or set ROCKCAT_GUI)" >&2; exit 1; }

WORK="$(mktemp -d)"
# the engine locks live in there: a Rockcat that is really running would keep the pretend device from getting its engine.
# real devices keep the real locks, two engines on one of those is what they are there to prevent
[ "$SIM" = none ] || export XDG_RUNTIME_DIR="$WORK"
N=17
broadwayd ":$N" >/dev/null 2>&1 &
BW=$!
trap 'kill $BW 2>/dev/null; rm -rf "$WORK"' EXIT
sleep 0.5
[ "$SIM" = none ] || export ROCKCAT_SIM="$SIM"
rm -f "$OUT"
# no tray icon: the tray is the real one even when the window isnt, a row of pictures looked like a program crashing in a loop
mkdir -p "$WORK/rockcat"
printf '[gui]\ntray_icon=false\n' >"$WORK/rockcat/gui.ini"
GDK_BACKEND=broadway BROADWAY_DISPLAY=":$N" XDG_CONFIG_HOME="$WORK" timeout 30 "$GUI" --page "$PAGE" \
    ${4:+--profile "$4"} ${5:+--device "$5"} ${PRESS:+--press "$PRESS"} ${EFFECT:+--pick-effect "$EFFECT"} ${SIZE:+--shot-size "$SIZE"} ${KEY:+--pick-key "$KEY"} ${PLUG:+--plug "$PLUG"} ${DEBUG:+--debug} --shot "$OUT" --shot-delay "${SHOT_DELAY:-1500}" >"$WORK/log" 2>&1
[ -s "$WORK/log" ] && cat "$WORK/log" >&2
[ -s "$OUT" ]
