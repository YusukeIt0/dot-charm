# Dot charm

An independent voice-first interface for the M5Stack StopWatch. The device UI pairs a local companion sprite with a round conversation display. No glasses or phone companion app is required for device setup.

This is an offline hardware preview for the C152 StopWatch. The sample exchange is built into the firmware. There is no chat account, relay, wake word, or online voice service.

## Controls

| Input | Result |
| --- | --- |
| Yellow button | Return home immediately |
| Blue button, short press | Show a sample exchange |
| Blue button or on-screen microphone, hold for 350 ms | Show local microphone activity |
| Release | Stop the meter and return to the previous screen |
| Swipe down | Open settings |
| Settings → Wi-Fi | Run a passive scan and show up to three nearby 2.4 GHz network names |

The meter clears its sample buffer on exit. It also stops after 30 seconds. There is no audio file or speech upload. The scan does not join a network, request a password, or store network names. The red button retains the device's power controls.

The settings menu offers Japanese, English, Korean, Traditional Chinese, Simplified Chinese, French, German, Italian and Spanish. Text sizes are 26, 30 (default) and 34 pixels. The device remembers the language and size. The home screen reads the real-time clock and shows “Time not set” in the selected language if the time is unavailable. This preview does not set or synchronize the clock. The sample view demonstrates the selected text size. Live history and arbitrary text rendering are outside this preview.

## Build

Use Python 3.12, a native C++ compiler and a local copy of [Noto Sans CJK JP Medium](https://github.com/notofonts/noto-cjk/tree/main/Sans/OTF/Japanese) 2.004. The build uses the font to rasterize fixed labels with regional glyph forms. Review the [font license](https://github.com/notofonts/noto-cjk/blob/main/Sans/LICENSE) before distributing derived assets.

```sh
python3 -m venv .venv
source .venv/bin/activate
python -m pip install platformio==6.1.18 -r requirements.txt
python tools/prepare.py --font /path/to/NotoSansCJKjp-Medium.otf
c++ -std=c++11 -Wall -Wextra -Werror -Iinclude tests/interface.cpp -o .runtime/interface
.runtime/interface
pio run -e stopwatch
```

The default companion is a simple face. To use your own artwork, add `--sprite /path/to/sheet.png` to the preparation command and rebuild. The optional PNG or WebP sheet must be 1536 × 2288 with eight columns and eleven rows of 192 × 208 frames. The first row provides idle poses, the seventh listening poses and the fourth a greeting.

Keep local artwork and recovery data under the ignored `.runtime/` directory. A personalized firmware binary contains that artwork. When changing or removing artwork, rerun the preparation command with your new options, then run `pio run -e stopwatch -t clean` before rebuilding. This prevents the assembler from reusing an earlier copy of the image data.

## Hardware precautions

This prototype uses a custom partition layout. Building does not flash a device. A generic PlatformIO upload may also replace the bootloader or other data. Do not assume any partition is unused on another watch.

Before a hardware test, identify the board and inspect the installed partition table, security state and flash capacity. Keep a private, verified full-flash backup. Confirm the proposed application and data ranges are erased on that particular device. Check the new partition table and firmware against the expected offsets before any write. Do not erase the entire chip. Restore the original layout if startup fails.

For a running test build, the USB serial console at 115200 baud reports display dimensions, touch availability, preference storage, companion presence and the active view. It does not log SSIDs, credentials or audio.
