# cans

A control panel for the Sony WH-CH720N in a terminal, instead of Sony's phone
app. Vim keys, mouse, no account. C and nothing else: no curses, no Python, no
Electron.

![cans, with noise control and the equalizer on the left](docs/cans.png)

## Install

Linux needs a C compiler and BlueZ, whose `bluetoothctl` finds the headphones.

    make && sudo make install

macOS needs Xcode's command line tools (`xcode-select --install`), then the
same command. Allow your terminal to use Bluetooth when macOS asks.

Windows 10 or newer: run `cans.exe` in Windows Terminal. To build it, install
mingw-w64 on Linux and run `make cans.exe`.

Pair the headphones as usual first. If cans finds nothing, give it the address:
`cans -a AA:BB:CC:DD:EE:FF`, or set it in `config.h`.

## Use

`?` lists every key.

| key | |
|---|---|
| `j k`, `gg G`, `{ }`, `tab` | move |
| `h l`, `5l` | change |
| `space` or enter | switch, press, connect |
| `n a o` | noise cancelling, ambient, off |
| `e E`, `=` | next and previous equalizer preset, band back to 0 |
| `p < >`, `- +` | play or pause, previous, next, volume |
| `x` | make the headphones forget a device |
| `:` | any command: `:eq bass`, `:autooff never` |

## Script it

Keys, `:` and the shell share one set of commands:

    cans mode nc              or ambient, off, toggle; bind it to a key
    cans eq 4 1 0 0 2 3       clear bass, 400 Hz, 1k, 2.5k, 6.3k, 16k
    cans connect laptop       switch devices
    cans mode                 without a value, print it
    cans status               print everything
    cans -s                   "82% nc", for a status bar

A command goes through the open panel if there is one, and is instant.
Otherwise it connects by itself, which takes a second or two.

## What it does

Noise cancelling, ambient level, focus on voices, equalizer, DSEE, sound
quality or stable connection, two devices at once, pairing mode, connecting and
forgetting devices, the NC/AMB button, voice assistant, auto power off, voice
guidance, volume, playback, battery, reset and turning off. Only what your
headphones say they support is shown.

Left out: firmware updates, because a failed one can ruin the headphones; and
Adaptive Sound Control and 360 Reality Audio setup, which need a phone's
sensors and camera.

## Limits

- The headphones take one control connection at a time. Close Sony's app on a
  connected phone if cans says that another program has it.
- Sony doesn't document the protocol. It is known from other projects, above
  all [SonyHeadphonesClient](https://github.com/mos9527/SonyHeadphonesClient)
  and [sony-headphones-linux](https://github.com/skaka/sony-headphones-linux).
- LE Audio has no control channel: pair them as `WH-CH720N`, not `LE-WH-CH720N`.

`make check` runs the tests against a simulated headset, no Bluetooth needed.
cans is [MIT licensed](LICENSE) and not affiliated with Sony.
