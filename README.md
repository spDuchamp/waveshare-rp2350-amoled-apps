# Waveshare RP2350 1.8inch AMOLED Touch Display Apps and Launcher

> [!IMPORTANT]
> **This project is an experiment in 100% vibe-coded development.** Every line of code here was written by an AI (Claude) from plain-language requests. I claim no credit for any of the programming.
>
> **There is no support.** Issues and pull requests are not monitored. If you want changes, fork this project or make your own. It is released into the public domain (see [License](#license)), so you can do anything you like with it.
>
> Use it at your own risk. It works on my board, but it has not been tested widely.

A home-screen launcher and 13 small apps for the [Waveshare RP2350-Touch-AMOLED-1.8](https://www.waveshare.com/wiki/RP2350-Touch-AMOLED-1.8) (RP2350 with a 368×448 AMOLED touch screen, battery PMU, real-time clock, motion sensor, microphone, speaker and TF card slot).

The launcher lives in the board's flash. The apps are ordinary `.uf2` files that you copy to a folder on the TF (microSD) card. Tap an app in the list and the launcher loads it from the card and starts it. Press **BOOT** to go back to the launcher.

![Launcher: app list, scrolled list, Power screen, Set clock](docs/screenshots/launcher.png)

## Contents

- [Screenshots](#screenshots)
- [What you need](#what-you-need)
- [Install it on the board](#install-it-on-the-board)
- [Using the launcher](#using-the-launcher)
- [The apps](#the-apps)
- [The two side keys](#the-two-side-keys)
- [Build from source](#build-from-source)
- [Writing your own apps](#writing-your-own-apps)
- [How launching works](#how-launching-works)
- [Hardware notes](#hardware-notes)
- [License](#license)

## Screenshots

These are real screens. They were rendered by running the actual launcher and app code on a desktop computer, with the display, touch and sensors simulated (see [`tools/screenshot-sim`](tools/screenshot-sim)).

**Clocks:** Alarm, Stopwatch, Timer (setting), Timer (running)

![Alarm, Stopwatch and Timer](docs/screenshots/clocks.png)

**Games:** Snake, Bird, Maze, Dice

![Snake, Bird, Maze and Dice](docs/screenshots/games.png)

**Music:** Tuner, Metronome, Recorder (recording), Recorder (list)

![Tuner, Metronome and Recorder](docs/screenshots/music.png)

**Tools:** Level, Doodle, Doodle tools, Gallery

![Level, Doodle and Gallery](docs/screenshots/tools.png)

## What you need

- A Waveshare **RP2350-Touch-AMOLED-1.8** board. Both board revisions are supported (V1 with the SH8601 panel and FT3168 touch, V2 with the CO5300 panel and CST820 touch). The launcher detects which one you have.
- A USB-C data cable (some cables only charge).
- A TF / microSD card, formatted **FAT32**. Cards of 32 GB or smaller are simplest.
- Optional: a 3.7 V Li-ion/LiPo battery on the battery connector.

## Install it on the board

### 1. Download the files

Go to the [**Releases**](../../releases) page of this repository and download, from the latest release:

- `launcher.uf2`, the launcher
- `apps.zip`, all of the apps

### 2. Flash the launcher (you only do this once)

The board must be completely off before you start, and it may still be running on its battery even when USB is unplugged.

1. **Unplug USB.**
2. **Power the board off.** Press and hold the **PWR** key for about **6 seconds**, then let go. The screen goes dark. (The power chip on the board switches everything off after a 6 second hold, whatever firmware is running. That is the chip's default, and the launcher keeps it.) If the launcher is already installed, it shows a "Power off?" bar first; keep holding.
   - If the board has no battery, unplugging USB is enough.
   - If the screen doesn't go dark, unplug the battery.
3. **Hold down the BOOT key**, and while holding it, plug the board into your computer with USB.
4. Let go of BOOT. A USB drive named **RP2350** appears on your computer.
5. Drag `launcher.uf2` onto the **RP2350** drive.
6. The drive disappears by itself and the board restarts into the launcher. This is normal. (Your computer may warn that the disk wasn't ejected properly. You can ignore it.)

The launcher stays in flash. You only repeat this to update the launcher.

### 3. Put the apps on the TF card

1. Put the TF card in your computer.
2. Make a folder named `apps` in the top level of the card. (If you forget, the launcher creates it the first time it sees the card.)
3. Unzip `apps.zip` and copy the `.uf2` files into the `apps` folder. You can copy all of them or only the ones you want.
4. Eject the card safely, then put it in the board's TF slot.

Your card should look like this:

```
TF card
└── apps/
    ├── Alarm.uf2
    ├── Bird.uf2
    ├── Dice.uf2
    ├── ...
    └── Tuner.uf2
```

The launcher list shows each file name as it is, without `.uf2` and with underscores turned into spaces, so `Alarm.uf2` appears as **Alarm**. You can rename apps, but keep `Alarm.uf2` and `Timer.uf2` named Alarm and Timer (capitals don't matter): the launcher looks for those names when an alarm or a countdown goes off.

### 4. Set the clock

Press and hold the time in the top left of the launcher, set the date and time, and tap **Save** (see [Set clock screen](#set-clock-screen-hold-the-clock)). The clock keeps time while the board is off as long as it has a battery or USB power.

### Updating

- **New apps:** copy the new `.uf2` files over the old ones on the card. Nothing else to do.
- **New launcher:** repeat step 2 (unplug, power off, hold BOOT while plugging in, drag `launcher.uf2`). The apps on the card stay as they are.

### Going back to the original firmware

Follow step 2, but drag any other RP2350 `.uf2` (for example Waveshare's demo firmware) onto the RP2350 drive. Nothing here permanently changes the board.

## Using the launcher

- The list shows every `.uf2` (or raw `.bin`) file in `/apps` on the card. Scroll it with your finger and tap an app to start it.
- The first start of an app takes a few seconds while it is copied from the card into flash. Opening the same app again starts almost at once.
- Press **BOOT** in any app to return to the launcher.
- Press and hold an app, then drag it to change the order. The order is saved on the card in `/apps/.order`.
- The battery icon in the top right shows a lightning bolt while charging, and a blue dot when USB is connected but the battery isn't charging (usually because it is full).
- The screen dims after 30 s and turns off after 60 s without a touch. On battery, the board switches itself off after the screen has been off for 15 minutes.

### Power screen (hold the battery icon)

Press and hold the **battery icon** in the top right for 0.7 seconds. The Power screen opens (third picture at the top of this page). It shows:

- **Charge state**, in colour: *Charging* or *Charging, almost full* (yellow), *Fully charged* or *On USB, not charging* (green), *On battery*, or *No battery*.
- **Battery** percentage and voltage, and the **USB** voltage when USB is plugged in. These update every couple of seconds.
- **Board V1 / V2**, the board revision the launcher detected.

It has three buttons:

- **Screen off** turns the display off. Press PWR, press BOOT or tap the screen to turn it back on.
- **Power off** switches the whole board off at once. Press PWR to turn it back on.
- **Back** returns to the app list. A short BOOT press, or a tap on the top bar, does the same.

### Set clock screen (hold the clock)

Press and hold the **time** in the top left for 0.7 seconds. Tap the year, month, day, hour or minute to select it (it turns blue; its name shows at the top right), then use **-** and **+** to change it. **Save** sets the real-time clock; **Cancel** leaves it as it was.

If the launcher says **"No TF card"**, check that the card is FAT32 and pushed all the way in. See also the TF card note under [Hardware notes](#hardware-notes).

You can also talk to the launcher over USB serial at 115200 baud:

```
time 2026-12-09 15:30:00    sets the clock
status                      prints time, battery, charging and key states
ls                          lists /apps
```

## The apps

### Clocks

| App | What it does | Files it writes on the card |
|---|---|---|
| **Alarm** | Daily alarm stored in the real-time clock; roll the hour and minute numbers with a finger. It can wake the board from sleep (hold BOOT in the launcher). Stop or Snooze (9 min). It can't ring while the board is fully powered off. | `/alarm.cfg` |
| **Stopwatch** | Start/Stop, Lap/Reset, scrollable lap list. Keeps running with the screen off. | none |
| **Timer** | Countdown: roll the minutes and seconds (flick to spin), Pause/Resume, beeps at zero. Keeps counting in the real-time clock, so it rings even if you switch apps or put the board to sleep. | `/timer.cfg` |

### Games

| App | What it does | Files it writes on the card |
|---|---|---|
| **Snake** | Tilt to steer. Best score is saved. | `/snake.cfg` |
| **Bird** | Tap to flap a little bird through the gaps between brick towers. The gaps get tighter and faster. | `/bird.cfg` |
| **Maze** | Tilt to roll a steel ball to the green hole. Mazes get bigger each level, with holes to avoid from level 3. Tap to pause. | `/maze.cfg` |
| **Dice** | Shake the board or tap to roll. Long press to choose 1 to 6 dice. Shows the total. | `/dice.cfg` |

### Music

| App | What it does | Files it writes on the card |
|---|---|---|
| **Tuner** | Shows the nearest note, octave, frequency and cents on a needle (green within 5 cents), from the microphone. About 40 Hz to 1 kHz. Tap the A4 button to change the reference pitch. | none |
| **Metronome** | Roll the tempo (30 to 250 BPM) or use Tap; 2 to 7 beats per bar with an accented first beat. Keeps clicking with the screen off. | `/metronome.cfg` |
| **Recorder** | Records the built-in microphone (24 kHz, 16-bit mono WAV). **List** shows recordings, newest first; tap one to play or delete it. Hold play to loop. While looping, tilt left/right for slower/faster and tilt the top edge up/down for higher/lower pitch. PWR turns the screen off while recording continues. | `/recordings/*.wav` |

### Tools

| App | What it does | Files it writes on the card |
|---|---|---|
| **Level** | Bubble level and inclinometer using the motion sensor. Shows the angle from flat and the slope in percent. Turns green only at 0.0. **Calibrate** once: put it down, tap Next, turn it 180 degrees, tap Next. The surface doesn't need to be level. | `/level.cfg` |
| **Doodle** | Full-screen finger painting. Swipe up from the bottom edge for the tools: 10 colours (black works as an eraser), 4 brush sizes, Undo, Clear and Save. | `/doodles/*.bmp` |
| **Gallery** | Swipe through the pictures saved by Doodle. Tap a picture to see its date and a Delete button. | none |

## The two side keys

These work the same in the launcher and in every app.

| Key | Action | Result |
|---|---|---|
| **BOOT** | Short press | Back / Home. Apps return to the launcher. |
| **BOOT** | Hold 1 s (launcher only) | Sleep: screen off, low power. PWR, BOOT, an alarm or the end of a Timer countdown wakes it. Touch does not. |
| **BOOT** | Hold while plugging in USB | Firmware update mode (RP2350 drive). Built into the chip, always works. |
| **PWR** | Short press | Screen off, or back on. A tap or a BOOT press also wakes the screen. |
| **PWR** | Hold | A "Power off?" bar fills. Keep holding until it says "Release to power off", then let go. Release early to cancel. |
| **PWR** | Press while off | Power on. The launcher starts. |
| **PWR** | Hold 6 s | Hardware power-off. Works even if an app has frozen. |

## Build from source

You only need this if you want to change the code. The ready-made `.uf2` files are on the [Releases](../../releases) page.

You need the **Raspberry Pi Pico SDK 2.x** and the **Arm GNU toolchain**.

**Easiest: VS Code.** Install the official **Raspberry Pi Pico** extension for VS Code, choose *Import Project*, pick this folder, and click *Compile*. The project brings its own board file (`boards/waveshare_rp2350_touch_amoled_1_8.h`, 16 MB flash), so you don't need to choose a board.

**Command line:**

```sh
git clone https://github.com/spDuchamp/waveshare-rp2350-amoled-apps.git
cd waveshare-rp2350-amoled-apps
export PICO_SDK_PATH=/path/to/pico-sdk     # with the lib/tinyusb submodule checked out
mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j
```

The build produces:

- `build/launcher/launcher.uf2`, the launcher
- `build/apps/<name>/<name>.uf2`, one file per app, named in lower case (`alarm.uf2`). Rename them with a capital letter (`Alarm.uf2`) if you want the launcher list to match the release.

To force a board revision instead of auto-detecting it, add `-DBOARD_FORCE_REV=1` or `-DBOARD_FORCE_REV=2` to the `cmake` line.

## Writing your own apps

Any RP2350 **Arm** `.uf2` can go in `/apps`. Builds made for the RP2040 or for RISC-V are refused with a message.

To reuse this board's drivers, copy `apps/level` as a starting point and add it to the top-level `CMakeLists.txt`. It links `amoled_board`, which gives you the display, touch, power chip, clock, motion sensor (`qmi8658.h`) and graphics code, plus `ui.h` for launcher-style buttons and colours. Also link `amoled_sd` for the TF card (`sdcard_mount()`, then FatFs `f_open` etc. on `0:/...`) and `amoled_audio` for the microphone and speaker (`audio.h`).

Conventions:

- **Side keys:** call `sys_poll()` from `board/syskeys.h` in your main loop. It handles PWR (screen off/on, hold to power off) and returns `SYS_HOME` when BOOT is pressed. Then call `return_to_launcher()` from `board/launcher_api.h`.
- **Text:** use `gfx_text()` with `font_small` (20 px), `font_body` (26 px), `font_large` (36 px) or `font_huge` (60 px, digits only). These are anti-aliased fonts made from Inter. To add sizes, regenerate them with `tools/gen_fonts.py`.
- **Don't write to flash at fixed offsets.** The app runs from flash offset 0x200000, so code written for "the end of a 4 MB Pico 2" would overwrite the app itself. Keep save data on the TF card.
- For the same reason, MicroPython `.uf2` files and Arduino sketches that use LittleFS/EEPROM in flash are **not safe** as card apps. Plain Arduino-Pico sketches with no flash filesystem are fine.

## How launching works

```
Flash (16 MB)
0x000000  launcher (~150 KB)
0x1FF000  slot info (which card file is in the slot)
0x200000  app slot, 14 MB
```

1. When you tap an app, the launcher copies its `.uf2` from the card into the app slot. If the slot already holds that exact file (same name, size and date), the copy is skipped.
2. The launcher sets a flag in a watchdog scratch register and reboots.
3. On that boot, the launcher sees the flag at the very start of `main()` and calls the RP2350 bootrom's `rom_chain_image()` on the slot. The bootrom maps the slot to `0x10000000` and starts the app, so **apps are ordinary Pico SDK (or Arduino-Pico) programs** with no special linker script.
4. Any reset brings you back to the launcher.

## Hardware notes

From Waveshare's schematic and demo code ([waveshareteam/RP2350-Touch-AMOLED-1.8](https://github.com/waveshareteam/RP2350-Touch-AMOLED-1.8)).

| Function | Pins / address |
|---|---|
| AMOLED QSPI (PIO0) | CS 9, SCLK 10, D0–D3 11–14, RST 15, TE 16, panel power 17 |
| I2C1 (shared) | SDA 6, SCL 7. Touch 0x38 (FT3168, V1) or 0x15 (CST820, V2), AXP2101 0x34, PCF85063A 0x51, QMI8658 0x6B |
| Touch | INT 4, RST 5 |
| AXP2101 IRQ / RTC INT | GPIO 2 / GPIO 3 |
| Power key | PWRON on the AXP2101, mirrored to GPIO 18 (high = pressed) |
| TF card (SPI1) | SCK 26, MOSI 27, MISO 28, CS 25 |
| ES8311 codec (I2C 0x18) | MCLK 22, LRCK 23, BCLK 24, mic in 21, speaker out 20, amp enable 19. Uses PIO1 and PIO2 |

- **Charging** is set to 4.2 V with **300 mA** charge current. Set `AXP_CHARGE_CURRENT_MA` in `board/axp2101.h` to about half your battery's mAh rating.
- **Level axes:** if the bubble moves the wrong way, flip the signs in `SCREEN_X` / `SCREEN_Y` at the top of `apps/level/main.c`.
- **Microphone level:** if recordings are too quiet or distorted, change register `0x17` (ADC volume) or `0x16` (mic gain) in `codec_init()` in `board/audio.c`.
- **TF card MISO** is GPIO 28 according to the schematic. One Waveshare example uses GPIO 24 instead. If the launcher always says "No TF card", change `PIN_SD_MISO` in `board/board.h` to 24 and rebuild.

## License

My part of this project is released into the **public domain** under [The Unlicense](LICENSE). You may copy, change, sell or redistribute it for any purpose, with no credit needed and no conditions.

A few parts come from other people and keep their own licenses, which are compatible with any use but ask that you keep their notices. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and the [`third_party/`](third_party) folder:

- `third_party/no-OS-FatFS`: carlk3's SD card library (Apache-2.0), which includes ChaN's FatFs (BSD-style).
- Display/touch init sequences and the QSPI PIO idea from Waveshare's examples (Apache-2.0).
- ES8311 audio codec setup following Waveshare's example and Espressif's driver (MIT).
- Fonts in `board/fonts_aa.c` rendered from Inter (SIL Open Font License 1.1).
