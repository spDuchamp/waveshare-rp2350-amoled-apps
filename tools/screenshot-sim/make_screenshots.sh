#!/bin/sh
# Renders the README screenshots by running the real launcher and app code on
# a desktop computer. sim.c stands in for the hardware: the display writes into
# a picture, and touches, tilt, sound and the clock come from the scripts in
# scripts/. Needs gcc and Python 3 with Pillow. Run from this folder.
set -e
R=../..
CC="gcc -O1 -w -std=gnu11 -Iinclude -I$R/board -I$R/board/sd -I$R/launcher"
COMMON="sim.c $R/board/gfx.c $R/board/fonts_aa.c $R/board/sd/sdcard.c -lm"
rm -rf bin out sd && mkdir -p bin out sd/apps sd/recordings
for a in alarm dice doodle gallery level maze metronome recorder stopwatch timer tuner; do
  $CC -o bin/$a $R/apps/$a/main.c $COMMON
done
$CC -o bin/snake ap/snake_ap.c $COMMON      # snake and bird get a simple autopilot
$CC -o bin/bird ap/bird_ap.c $COMMON
$CC -o bin/launcher $R/launcher/main.c $R/launcher/app_store.c $COMMON
python3 gen_doodle.py > scripts/doodle.txt

# A TF card with the 13 apps, a few recordings and saved settings.
for a in Alarm Bird Dice Doodle Gallery Level Maze Metronome Recorder Snake Stopwatch Timer Tuner; do
  head -c 4096 /dev/zero > sd/apps/$a.uf2
done
python3 -c "
import wave
for n, s in [('20261208211730', 97), ('20261209090351', 57), ('20261209154207', 17)]:
    w = wave.open('sd/recordings/%s.wav' % n, 'wb'); w.setnchannels(1); w.setsampwidth(2); w.setframerate(24000)
    w.writeframes(bytes(2 * 24000 * s)); w.close()"
printf '1 6 45 127 -1 -1\n' > sd/alarm.cfg
printf '0 300 0\n' > sd/timer.cfg
printf 'cal 0 0\n' > sd/level.cfg
printf '120 4\n' > sd/metronome.cfg
printf '3\n' > sd/dice.cfg
printf '23\n' > sd/snake.cfg
printf '12\n' > sd/bird.cfg
printf '5\n' > sd/maze.cfg

run() { b=$1; s=$2; shift 2; env SIM_SCRIPT=scripts/$s.txt SIM_SD=sd "$@" ./bin/$b; }
run launcher launcher SIM_USB=1
run launcher launcher2 SIM_USB=1
run alarm alarm
run stopwatch stopwatch
run timer timer
run snake snake
run bird bird
run maze maze
run dice dice
run tuner tuner
run metronome metronome
run recorder recorder SIM_RTC="2026-12-10 09:41:00"
run level level
run doodle doodle SIM_RTC="2026-12-10 09:12:00"
run gallery gallery
python3 compose.py
