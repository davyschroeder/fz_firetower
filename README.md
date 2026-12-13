# Lighthouse

*Formerly called Firetower.*

A 1-bit game for the Flipper Zero. The sea is dark: sweep the beam of your lighthouse to find the hidden rocks, and flash the ships away from them.

![Lighthouse on the 128x64 screen: the beam lights up a ship and a rock](screenshots/lighthouse.png)

**Play it in your browser:** [davyschroeder.nl/lighthouse.html](https://davyschroeder.nl/lighthouse.html)

## How to play

- Ships sail across the dark sea, and you only see their lantern blink. Every ship that reaches the other side is 1 point.
- Rocks only show up in your beam. A ship that hits one sinks and costs a heart. After three hearts you're out.
- Press OK to flash: every ship in the beam turns away from the next rock. The LAMP bar then charges again.
- Every 6 ships a new rock appears, and on some nights the fog makes your beam shorter. The flash still carries through the fog.

| | Flipper | Browser |
|---|---|---|
| Turn the beam | Left / Right | ← → |
| Flash | OK or Up | Space, Enter or ↑ |
| Pause | Back | Esc |
| Quit | Back on the title screen, or hold Back | |

## On your real Flipper

### Download (easiest)

1. Download [`lighthouse.fap`](https://github.com/davyschroeder/fz_firetower/releases/latest/download/lighthouse.fap). It is built automatically from the newest code on `main` for the official firmware.
2. Open [qFlipper](https://flipper.net/downloads) and connect your Flipper with USB.
3. In the file manager, drag the file to `SD Card/apps/Games`.
4. Start it on your Flipper with **Apps → Games**.

Does the Flipper say the API doesn't match? Update the firmware in qFlipper first.

### Build it yourself

1. Download this repository (Code → Download ZIP) or clone it. The app needs `application.fam`, `lighthouse.c` and `lighthouse.png` together in one folder.
2. Install [ufbt](https://github.com/flipperdevices/flipperzero-ufbt) and connect your Flipper with USB.
3. Build and start the game in that folder:

```
pip install --upgrade ufbt
cd fz_firetower
ufbt launch
```

After that the game is also listed under Apps → Games. The high score is kept on the SD card (`apps_data/lighthouse/best.bin`).

## Status

The game logic and the drawing of the C version have been run on a PC against a small stand-in for the Flipper API, with the warning flags of the Flipper app build and with address and undefined-behaviour checks on. It has **not** been built with ufbt or played on a real Flipper yet. If `ufbt launch` reports an error, please open an issue with the message.

## Files

| File | What it is |
|---|---|
| `lighthouse.c` | The game for the Flipper |
| `application.fam` | App manifest for ufbt |
| `lighthouse.png` | Icon in the app menu (10x10) |
| `web/index.html` | The browser version, one file that also works from disk |

The browser version is made from the game's page on [davyschroeder.nl](https://davyschroeder.nl/lighthouse.html); both versions have the same rules and the same sprites.

Invict Game Studio · [davyschroeder.nl](https://davyschroeder.nl)
