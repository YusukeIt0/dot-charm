# Dot charm

An independent voice-first interface for the M5Stack StopWatch. The device UI pairs a local companion sprite with a round conversation display. No glasses or phone companion app is required for device setup.

Set up the C152 StopWatch with the [Mac app](mac/README.md). Connect the watch to Wi-Fi. Hold blue, wait for **Listening**, speak and release to send. Read your question and Dot’s reply on the watch. Keep the Mac online with Dot charm connected.

## Mac companion

The [Mac setup preview](mac/README.md) detects Tailscale and USB devices. It prepares an independent network connection and can install or update StopWatch firmware over USB. It can request a reply and an optional Pet sheet from your Dot via a private OpenAI tunnel. The USB installer pairs the watch with the Mac. Join Wi-Fi on the watch to get your Pet automatically. The watch keeps the last complete image offline. After changing your Pet in Dot, use [Settings → Update Pet](mac/README.md#update-pet) on the connected Mac.

The Mac app and a new StopWatch installation use the Mac’s first preferred language, with English as the fallback. Updates keep the watch’s current language.

## Controls

| Input | Result |
| --- | --- |
| Red button, short press | Turn the screen off |
| Any button while the screen is off | Wake the screen without performing the button’s usual action |
| Red button, double press | Power off the watch |
| Yellow button | Return home |
| Blue button, short press | Switch between the clock and the conversation |
| Blue button, hold for 350 ms | Prepare the microphone |
| Release | Confirm the question for transcription and delivery to Dot |
| Yellow and blue together | Open settings |
| Drag up or down in the conversation | Read newer or older messages |
| Settings → Wi-Fi | Pick a 2.4 GHz network or manage up to ten connections |
| Settings → Date & time | Use automatic settings or edit the city, date and time |

The home screen centers Wi-Fi and battery icons above the local date, weekday, time and companion. A slash marks a disconnected network. The battery shows an estimated level, turns red below 20% and shows a lightning bolt while charging. A dash indicates an unavailable reading.

**Early battery checks.** Both runs started at 100% with Wi-Fi and new message delivery on. On [Watch 15](https://github.com/YusukeIt0/dot-charm/issues/92#issuecomment-7973471342), the owner confirmed the starting charge and the battery icon showed about 38% after 4 hours 7 minutes with the clock on. A [Watch 22 test build](https://github.com/YusukeIt0/dot-charm/issues/92#issuecomment-7983267587) logged an estimated 46% after 4 hours with one-minute auto-off and some screen activity. The builds and measurement methods differed, so these readings cannot isolate the effect of auto-off or predict total runtime.

Hang the watch from its strap or turn it upright. A steady tilt of about 25° from flat is enough. The screen and touch controls turn together by 180° after about a third of a second. The buttons keep their functions. Laying it flat or on its side keeps the last orientation. Rotation pauses during touch, button presses, microphone use and touch calibration.

Press yellow and blue together to open settings. Either button can lead by up to 150 ms while the presses overlap. Release both before the next action. Swiping down no longer opens settings.

On any screen with page arrows, swipe left for the next page or right for the previous one. The arrows still work. You can start over a row or switch without selecting it. Settings and Language stop at the ends. Wi-Fi, region and city lists wrap around.

The first settings page shows Wi-Fi, Display and, on wireless builds, Update. Wi-Fi shows the connected network name or the connection state. Long names end in an ellipsis. The second page has Date & time, Language and Vibration.

Open **Display** for **Text size** and **Auto-off**. The screen goes dark after one minute without input. Change this to 30 seconds, 3 minutes or **Never**. Red still turns the screen off with **Never** selected. The watch remembers the choice after a restart or update.

When the screen is off, touch is ignored and the watch keeps receiving messages. A new message lights the green indicator without waking the screen. Press any button once to turn the screen back on and clear the light. Release it before using the buttons again. The watch stays on the same screen, including a zoomed picture. It keeps the display on during voice input, sending, waiting for a reply, touch calibration and installation.

The watch vibrates twice when it saves a new message or follow-up. Tap anywhere on the **Vibration** row and lift your finger to switch it off or on. It starts on and remembers your choice across restarts and updates. The mint ring still shows unread messages when vibration is off.

Hold blue alone. Wait for **Listening**, then speak. The mint ring shrinks clockwise from the top to show how much of the 30 seconds remains. Audio can reach the paired Mac while you hold blue. Release to transcribe and send your question to Dot. Press yellow while holding blue to cancel. Cancellation and the 30-second limit discard the recording on both devices without transcription. Tapping the screen never starts recording.

While the screen is on, the green light shines steadily while listening and gently pulses while sending and waiting for a reply. It turns off when the turn ends. The watch keeps its own power and download signals.

The Mac runs multilingual Whisper small locally. It sends the transcript to the Dot that accepted your connection. The audio stays between the watch and this Mac. Dot charm does not save audio files. Check the transcript on the watch because speech recognition can make mistakes. Use one question at a time.

The settings menu offers Japanese, English, Korean, Traditional Chinese, Simplified Chinese, French, German, Italian and Spanish. Text sizes are 26, 30 (default) and 34 pixels. In **Language** and **Text size**, tap an option to save it or **Back** to return without changing the selection. The keyboard, network names and clock share the same local font as the settings and conversation.

## Conversation history

A steady mint ring around the clock means you have unread messages. Press blue to read them. The ring disappears when you reach the latest message. A follow-up quotes the original question. A new message from Dot appears on its own. Receiving either leaves the microphone off. Waking to the clock clears the green light but keeps the mint ring until you see the latest message.

Open the conversation to see the latest exchange. Drag down to read older messages and up to return to recent ones. Release to coast or touch to stop. A thin indicator follows the right edge while scrolling. A new watch starts empty.

The watch shows your transcript and three moving dots while it waits for Dot. The answer replaces the dots. Only completed turns and received messages enter history. If the watch shows **Could not send**, delivery is uncertain. The watch does not resend the recording. Demo entries are hidden without deleting the underlying records.

A dedicated 192 KiB partition stores question and reply pairs, messages from Dot, local sequence numbers and timestamps. Space is reserved for the storage engine and the next write. When the budget is exceeded, the oldest complete records are removed after the new record commits. Short messages fit in greater numbers. A single record including metadata must fit within 24 KiB. An oversized record is rejected before eviction.

The history is local to this watch. Anyone holding an unlocked watch can read it. Automatic removal of older exchanges does not guarantee physical erasure of flash cells.

### Pictures in replies

Ask Dot for a picture. A small ring spins below the reply while the picture loads. Tap the picture to open it. Tap anywhere to return to the same place. You can still scroll by dragging over a picture. A picture can also arrive later with a follow-up.

The watch keeps up to four recent pictures with their messages. Open the conversation to see them offline, even after a restart or an update. New text does not displace a picture while its message is still in history. After a restart, the saved copy may show less detail. Pictures lost before this update cannot be recovered.

Only pictures saved for the current pairing appear. If a download or save fails, the text stays readable. A picture that could not be saved may disappear on restart. Anyone with an unlocked watch can see the pictures. Flash memory and private USB recovery copies can contain image data even after a picture leaves the conversation.

Update both the watch and Mac app for pictures. Older versions continue to show the text. If Dot still offers only text, refresh the [Dot charm tools](mac/README.md#connect-to-dot). ChatGPT may ask before sending a picture.

### Color emoji

The watch saves the original text first. When it needs an emoji, it asks the paired Mac for that sequence alone. The Mac uses its system emoji face. No extra font or account is required. Update both apps for color. Either update order preserves the text. Reconnect the watch after updating an older Mac if an image is still missing.

A cached emoji can be read offline. A square marks a missing or unsupported image. Support depends on the Mac's system version. The watch keeps up to 320 distinct images for the current pairing in separate flash space. If every slot is needed by saved messages, additional images use temporary memory and may need the Mac again after a restart. The watch keeps the conversation and does not fetch the surrounding text.

## Wi-Fi

Open Settings → Wi-Fi. The list shows known networks in range first, followed by up to 36 other names from the passive scan. The current connection is green. Out-of-range entries appear in gray at the end. Use the arrows to move three names at a time or **Rescan** to refresh the list.

You can rescan while connected. If **Scan failed** appears, the watch still lists your saved networks. Tap **Rescan** to try again.

Select a known network and tap **Join** to switch without retyping its password. Use **Password** to enter a replacement if the old one stops working. To remove one entry, select it, tap **Forget** and confirm. This also works out of range. Removing a different network leaves the current connection alone.

Joining a new open network requires an explicit **Join** tap. For personal WPA2/WPA3 networks, enter 8–63 printable ASCII characters. Touch a letter to preview it at the top of the screen. Slide across the seven-column keyboard to correct the selection, then lift to enter the highlighted character. Slide out of the character grid before releasing to cancel. The left arrow at the top returns to network selection.

The lower row responds on contact. **ABC** toggles case, **123** selects numbers, and the delete key erases one character. In numeric mode use **#+=** for additional symbols and **abc** to return to letters. Hold the eye to reveal the end of the passphrase. Tap **Join** to connect.

If touches consistently land away from their displayed targets, press yellow and blue together and hold the Settings heading for one second. Tap the center of each of the four highlighted dots in order. A consistent set of readings applies a local correction and returns home. Inconsistent samples repeat the check. Yellow cancels without changing the saved calibration. No keyboard coordinates are logged. A network that requires a browser sign-in or enterprise credentials is outside this preview.

The watch remembers up to ten network names and passwords locally. On startup or after losing the connection, it tries compatible networks in range in order of most recent successful use. It keeps a working connection even if a more recently used network comes back. Only a successful join with a fresh IP address changes the saved password or priority. Joining an eleventh distinct network replaces the least recently used entry.

Firmware updates preserve the list and its order. A watch with the original single entry can use it immediately. The next change writes the versioned 972-byte list to the same key. If the stored data cannot be read or validated, the watch blocks changes to the list. Stop the update and retain the existing settings for recovery.

Forgetting a network does not securely erase the entire flash. On a device without flash encryption, someone with physical access may read saved credentials. Keep flash dumps private. USB status excludes network names and secrets.

## Date and time

**Automatic** is on by default. The watch shows local time, date and city. After connecting, it requests UTC from [Google Public NTP](https://developers.google.com/time/faq) and a time zone from the [World Time API by Time.Now](https://time.now) over HTTPS. The latter sees the public IP of the connection. The watch sends no Wi-Fi credentials, access point list, coordinates or audio to these services. Updates run in the background after reconnecting and every six hours. A failed update is retried after five minutes.

If roaming or a VPN causes a wrong time zone, switch **Automatic** off and select **City**. Changing the city preserves UTC and adjusts the local date and time. Tap the ellipsis for the full list by region or UTC. The first page shows three shortcuts and includes the current selection. City names use local translations where available.

In manual mode, use **Date** or **Time**, tap the arrows and choose **Done** to save. **Back** discards the edit. If the city is unknown, select it first. The supported editing years are 2025–2037. During daylight saving changes, a nonexistent time is rejected and a repeated time uses the current offset when possible. Turning **Automatic** back on resumes both network updates and keeps the previous clock until a new reading arrives.

The switch and city persist on the watch. An older preview with either automatic setting disabled starts in manual mode. The RTC stores UTC and keeps time offline while powered. The build derives local offsets from the pinned IANA data through early January 2038, limited by the SDK's signed 32-bit time. Changes to future daylight saving rules require updated zone data and a rebuild.

## Pull request checks

Use a Git checkout, Python 3.12, curl, a C++11 compiler and zlib development headers. Run the same check locally as on GitHub.

```sh
python3 -m venv .venv
source .venv/bin/activate
python -m pip install -r requirements.txt
python tools/verify.py
```

The required job always validates the workflow files and the structured review schema. To run those checks locally, install `check-jsonschema==0.38.2`, run `check-jsonschema --builtin-schema vendor.github-workflows .github/workflows/*.yml` and then `python -m tools.review_config`.

[Check selection](tools/ci_scope.py) compares the checked-out pull request merge with its base. Only ordinary edits to the two review workflows, `tools/review.py`, `tests/test_review.py` and the body of **Independent review** below qualify for review tests alone. The job runs `python -m unittest discover -v -s tests -p test_review.py` without installing build tools or downloading the font. Mixed changes, additions, removals, shared CI edits, manual runs and missing or ambiguous evidence use the full suite.

The full runner copies source files into a temporary directory. It includes new non-ignored tests and leaves your local Pet, recovery files and firmware untouched. It tests the build validator, downloads the pinned public font, checks its SHA-256, generates assets, runs the host tests and builds the default and wireless firmware. The final check validates the partition layout, capacity and the pairing of application and font. It never uploads a binary or flashes a device. Pass `--font /path/to/NotoSansCJKjp-Medium.otf` to use a matching local copy.

### Extending the checks

- Add a standalone C++ program with a `main` under `tests/`. Every `.cpp` there is compiled separately with warnings as errors. Use headers for shared helpers.
- Put Python `unittest` cases in `tests/test_*.py`. Use packages for nested Python suites. Both suites must contain tests.
- Keep shared build steps in [tools/verify.py](tools/verify.py). [GitHub Actions](.github/workflows/checks.yml) runs it for the full suite and on manual request. A new commit cancels an outdated run on the same PR.
- Main requires the `StopWatch checks` result. Keep that job name stable and avoid filters that leave a required check pending. If a new job must replace it, run both first, verify the new result, update the rule, then retire the old job. Keep physical observations separate from automated checks.

### Independent review

New public issues and ready pull requests to `main` get a static review from **charmsweeper**. New PR commits request a fresh review. Maintainers with write access can comment `/charm review` to repeat it after edits or new evidence. The result updates one comment. Never post credentials, personal data, private artwork, recordings or flash backups.

When there are findings, the comment starts with severity counts. **High** covers data loss, privacy or security failures and blocked core use without recovery. **Medium** covers impaired behavior with a workaround or recoverable failures. **Low** covers minor, concrete problems. Each finding gives the trigger, user impact, suggested fix and a way to verify it. PR findings cite a file and line. Issues can omit unknown locations. The reviewer lists next steps and limitations separately when relevant.

All three levels require resolution before merging. An incomplete or failed review also blocks the merge check.

Issue reviews, pull request reviews and manual re-reviews use Claude Opus 5.6 through a separate Claude subscription token. Reviews consume subscription usage. There is no API key fallback. No credentials or review software are required on the watch or in the Mac app.

For maintainers, install the private `charmsweeper` GitHub App on this repository only with Issues and Pull requests read/write and no webhook. Use the Mac stopwatch icon from `mac/Icon.swift`. Set the Actions variable `CHARMSWEEPER_CLIENT_ID` and secrets `CHARMSWEEPER_PRIVATE_KEY` and `CLAUDE_CODE_OAUTH_TOKEN` using [subscription authentication](https://code.claude.com/docs/en/github-actions). Only the publisher requests a short-lived App token. It requests Pull requests write access only for PRs. The app needs no Contents write access. Keep all credentials out of comments, logs and the checkout.

Identical automatic requests reuse a verified completed result, including unresolved findings. A manual request always asks for a fresh review. After a publishing failure use the command to start a fresh review. Retrying only the report job cannot verify a result from another attempt. For external contributors the workflow checks the previous 24 hours for 3 public review starts by the same person or 10 across the repository. Skipped model steps, ordinary comments and maintainer reviews do not spend this allowance. Requests starting at the same time can overlap. Maintainers can still request a review if a limit is reached.

The reviewer receives the public title, description, human conversation comments, PR diff and relevant public source from `main`. Inline reviews and attachments are outside this input. No PR checkout, artifacts or caches enter the privileged workflow. The model job has read-only GitHub access. A separate job publishes the result. Large or binary patches, failed authentication and incomplete reviews require maintainer attention.

Before merging, read the findings and use an up-to-date trusted copy of `main` with Python 3 and the authenticated GitHub CLI.

```sh
python3 tools/review.py check PR_NUMBER
```

This read-only command checks the review against the current changes, discussion, base, publishing workflow and successful `StopWatch checks`. Resolve findings and request a fresh review if anything changed. Check relevant device evidence and obtain merge approval separately. The reviewer never approves, merges or closes an item.

## Build for a watch

Use the same virtual environment and a local copy of [Noto Sans CJK JP Medium](https://github.com/notofonts/noto-cjk/tree/main/Sans/OTF/Japanese) 2.004. Review the [font license](https://github.com/notofonts/noto-cjk/blob/main/Sans/LICENSE) before distributing derived assets.

```sh
python tools/prepare.py --font /path/to/NotoSansCJKjp-Medium.otf
pio run -e stopwatch -t clean
pio run -e stopwatch
python tools/check_build.py
```

The build converts every glyph to a 34 px, four-level coverage mask. Each group of 32 glyphs is compressed independently. The watch caches decoded groups in PSRAM and scales them for labels, keys, the clock and other text. All locales share the same file. The build derives regional glyph substitutions and variation sequences from the source font. Outside recognized emoji sequences in conversations, the renderer maps one Unicode scalar at a time, with support for variation selectors. It does not perform general complex-script shaping. Unsupported characters display as an outline square without changing the source text.

The default companion is a simple face. To use your own artwork, add `--sprite /path/to/sheet.png` to the preparation command and rebuild. The optional PNG or WebP sheet can be 1536 × 1872 or 1536 × 2288. Both formats use eight columns of 192 × 208 frames. The first row provides idle poses, the seventh listening poses and the fourth a greeting.

Keep local artwork and recovery data under the ignored `.runtime/` directory. A personalized firmware binary contains that artwork. When changing the font, labels, zone data or artwork, rerun the preparation command with your new options, then run `pio run -e stopwatch -t clean` before rebuilding. This prevents the assembler from reusing an earlier copy of the image data.

## Wi-Fi updates (development builds)

Wireless updates require a compatible USB installation and a signed watch release. The standard preview still uses USB. No public watch feed or physical recovery test is implied by this build.

On an enabled watch, press yellow and blue together and choose **Update**. Connect to Wi-Fi or tethering, charge the watch and tap **Update now**. Keep it powered through restart. Checking and installing on the watch work without a Mac or Dot.

To update from the paired Mac, return the watch to the clock. Choose **Update** next to StopWatch and confirm. No USB cable is needed. The watch shows the download and installation progress. If the Mac loses contact, check the watch screen. If it asks you to try again, check Wi-Fi and confirm the update again.

Use the [Mac installer and recovery procedure](mac/README.md#wireless-watch-builds) for this layout. The single-slot addresses and commands below **must never be used on a wireless installation**. They would overwrite the second slot and could destroy pairing data.

## Hardware precautions

This layout dedicates a 16 MB C152 to Dot charm. The font overwrites the original watch application and overlaps the application of the earlier preview. **Back up and verify the original device first.** Keep a private recovery copy of the running preview if you need to return to it. Never publish a full flash dump or a personalized firmware image.

The offline checker inspects the following three parts of a single update. Install the matching set in one maintenance session with stable USB power, verifying each write. Switch the partition table last. Do not boot between writes. An interrupted migration may require USB recovery.

| Part | File | Address |
| --- | --- | --- |
| Application | `.pio/build/stopwatch/firmware.bin` | `0xa10000` |
| Compressed font | `.runtime/font.bin` | `0x10000` |
| Partition table | `.pio/build/stopwatch/partitions.bin` | `0x8000` |

Inspect the specific board, flash capacity, security state, existing table and contents of target ranges before migrating. The application destination must be available. The previous preview's settings at `0x9d0000` and the bootloader stay in place. Do not erase the entire chip, write a padded image across these gaps or use a generic PlatformIO upload. If startup fails, restore the prior application and partition table from verified backups before retrying.

### Upgrade from the dedicated layout without history

The two Pet cache slots occupy 0xe00000 through 0xffffff. The USB installer checks that this area is unused before adding the partition. The device downloads a new image into the inactive slot and verifies it before marking it complete. Use the Mac installer for a paired watch. A standalone build has no pairing credentials.

The font must end by `0x842000`. The next 14 sectors, `[0x842000, 0x850000)`, hold seven rotating 8 KiB picture records. Four recent pictures can be visible at once. The extra slots let the watch write and verify a replacement before retiring an older copy. Each record stores a compressed image, a pairing fingerprint, a message sequence, a digest of the original history row and checksums. No link or download token is saved. Opening the conversation and restarting require no picture writes. Never clear an unknown sector to make space.

The last 336 sectors of the typeface partition, `[0x850000, 0x9a0000)`, are reserved for pairing-specific emoji. The emoji cache ignores unknown, incomplete, corrupt or foreign sectors. A full cache never evicts an emoji used by retained history. Changing pairing prevents reuse of old images and may reduce available capacity.

The table reserves `0x9a0000` through `0x9cffff` for history in the unused tail of the former font area. The application and settings offsets are unchanged. Verify the installed table and the old and new font sizes before switching. Stop if the old font overlaps this range, if its contents cannot be accounted for or if any existing settings cannot be retained. Keep the preceding table with the previous application for rollback. When the installed font already matches, only the application and table need replacement, in that order. Verify both before restarting. Never erase the settings or a previously initialized history partition.

For subsequent updates on a watch **already migrated to this exact layout**, verify the connected device and its current table first. With esptool 5 and the correct serial port in `PORT`, install both payloads in a single operation. This leaves the table, bootloader and settings intact. Do not use this command for an original watch or a previous layout.

```sh
python tools/check_build.py && python -m esptool --chip esp32s3 --port "$PORT" --baud 921600 write-flash 0x10000 .runtime/font.bin 0xa10000 .pio/build/stopwatch/firmware.bin
```

For a running test build, the USB serial console at 115200 baud reports display dimensions, touch availability, preference storage, companion presence and the active view, along with clock, connection and sync states. Verify `charm: history=ready` after migration and another restart. In the conversation view, `voice_display_ms` measures the time from button release through the first draw with the recognized question. Starting a new recording clears the previous timing. The USB console reports the operation, last network phase, HTTP status (zero if unavailable) and elapsed milliseconds. The phases distinguish connection setup, a reported TLS handshake or certificate error, request headers, audio upload, waiting for the response and completion. A timeout without a TLS error does not identify which relay failed. The report also includes the elapsed milliseconds to start and finish writing audio and a count of displayed turns. It omits SSIDs, credentials, audio and conversation content.

For a C152 cold-start check, disconnect USB, power off, then turn the watch on and check that the clock is visible. Reconnect without resetting. The periodic `charm: reset=` line reports the ESP reset reason, whether the display expander responded (`ioe_ready`) and time spent waiting (`ioe_wait_ms`). The watch stops starting new probes after two seconds and hands the bus back to M5Unified. A ready report alone cannot confirm a lit panel.

## License

Copyright 2026 YusukeIt0

Dot charm's original code and documentation are licensed under the [Apache License, Version 2.0](LICENSE).

Third-party libraries and data retain their own licenses. Noto Sans CJK and the compressed font generated by the build are covered by the [SIL Open Font License 1.1](https://github.com/notofonts/noto-cjk/blob/main/Sans/LICENSE). If you distribute a firmware image, check the licenses of its dependencies and make sure you have permission to share any custom artwork it contains.

The emoji matcher uses [Unicode 17 emoji data](https://www.unicode.org/Public/17.0.0/emoji/emoji-test.txt) under the [Unicode License](mac/Resources/Unicode-LICENSE.txt). Regenerate the lookup table with `python tools/emoji_table.py /path/to/emoji-test.txt > include/emoji_table.h` using the pinned input. The product contains no system emoji font or pre-rendered emoji collection.
