# Developing Dot charm

[Overview](../README.md) · [User guide](guide.md) · [Mac development](../mac/README.md#development) · [Checks](#pull-request-checks) · [Build](#build-for-a-watch) · [Hardware](#hardware-precautions) · [License](#license)

Run the commands in this document from the repository root. You can run the checks and build the watch software without a device. For a paired watch, use the [Mac installer](../mac/README.md#set-up-the-stopwatch-over-usb). A standalone build has no pairing credentials.

To report a problem or suggest a change, [open an issue](https://github.com/YusukeIt0/dot-charm/issues). Keep private messages, Pet files and device backups out of public reports.

## Pull request checks

Use a Git checkout, Python 3.12, curl, a C++11 compiler and zlib development headers. Prepare the environment and run the full watch checks.

```sh
python3 -m venv .venv
source .venv/bin/activate
python -m pip install -r requirements.txt
python tools/verify.py
```

[The runner](../tools/verify.py) copies source and new, non-ignored tests to a temporary directory. Your local Pet, recovery data and firmware stay in place. It runs the Python tests, including the build validator tests, downloads the pinned public font and verifies its SHA-256. It generates the assets, runs the C++ tests and builds both the default and wireless firmware. It checks partition layout, capacity and the match between each application and the font. It never uploads a binary or flashes a watch.

To use an existing copy of the font, run `python tools/verify.py --font /path/to/NotoSansCJKjp-Medium.otf`. The same checksum must match.

[GitHub Actions](../.github/workflows/checks.yml) always validates the workflow files and the structured review schema. Run those checks locally in the same environment.

```sh
python -m pip install check-jsonschema==0.38.2
check-jsonschema --builtin-schema vendor.github-workflows .github/workflows/*.yml
python -m tools.review_config
```

### How GitHub selects checks

[Check selection](../tools/ci_scope.py) compares the checked-out pull request merge with its base. Ordinary edits confined to the two review workflows, `tools/review.py` and `tests/test_review.py` can run the review tests alone, without installing build tools or downloading the font.

```sh
python -m unittest discover -v -s tests -p test_review.py
```

Edits confined to listed Linux desktop modules, styles, translations and their
tests run the selector tests and the Linux suite, including the architecture
and installation checks. The companion job still runs the GTK and service
checks. These edits skip the watch build tools, font download and firmware builds.
The desktop launcher entries and shared Mac resources still get full checks.

Edits confined to `README.md`, `docs/linux.md` and `linux/README.md` run the
selector tests and `git diff --check` with Markdown line breaks allowed.
These files are outside the firmware and Linux package inputs. The required
job and independent review still run. Other Markdown files, mixed changes,
additions, removals, renames, mode changes, edits to shared CI, manual runs
and missing or ambiguous evidence use the full suite.

### Extending the checks

- Add a standalone C++ program with a `main` under `tests/`. Every `.cpp` there is compiled separately with warnings as errors. Use headers for shared helpers.
- Put Python `unittest` cases in `tests/test_*.py`. Use packages for nested Python suites. Both suites must contain tests.
- Keep shared build steps in [tools/verify.py](../tools/verify.py). A new commit cancels an outdated run on the same pull request.
- The main branch requires the **StopWatch checks** result. Keep that job name stable and avoid filters that leave it pending. If a job must replace it, run both first, verify the new result, update the rule, then retire the old job. Record physical observations separately from automated checks.

### Independent review

**charmsweeper** reviews new public issues and ready pull requests to `main`. Each new PR commit requests a fresh static review. The result updates one comment. Maintainers with write access can comment `/charm review` to request another review after edits or new evidence. Never post credentials, personal data, private artwork, recordings or flash backups.

When there are findings, the comment starts with severity counts. Each finding describes a trigger, user impact, suggested fix and verification method. PR findings cite a file and line. Issues can omit unknown locations. When relevant, the reviewer lists next steps and limitations separately.

| Severity | Impact |
| --- | --- |
| High | Data loss, privacy or security failures, or blocked core use without recovery |
| Medium | Impaired behavior with a workaround or a recoverable failure |
| Low | A minor, concrete problem |

Resolve findings at all three levels before merging. Failed or incomplete reviews also block the merge check. Read the findings, then use an up-to-date trusted checkout of `main` with Python 3 and the authenticated GitHub CLI. Replace `PR_NUMBER` with the pull request number.

```sh
python3 tools/review.py check PR_NUMBER
```

This read-only command checks the review against the current changes, discussion, base, publishing workflow and successful **StopWatch checks**. Request a fresh review if anything changed. Check relevant device evidence and obtain merge approval separately. The reviewer never approves, merges or closes an item.

#### Review configuration for maintainers

Install the private `charmsweeper` GitHub App on this repository only, with Issues and Pull requests read/write and no webhook. Use the Mac stopwatch icon from [mac/Icon.swift](../mac/Icon.swift). Set the Actions variable `CHARMSWEEPER_CLIENT_ID` and secrets `CHARMSWEEPER_PRIVATE_KEY` and `CLAUDE_CODE_OAUTH_TOKEN` using [subscription authentication](https://code.claude.com/docs/en/github-actions). Keep credentials out of comments, logs and the checkout.

Issue reviews, pull request reviews and manual re-reviews use Claude Opus 5.6 through a separate Claude subscription token. Reviews count against subscription usage. There is no API key fallback. The watch and Mac app need no review software or credentials.

The reviewer receives the public title, description, human conversation comments, PR diff and relevant public sources from `main`. Inline reviews and attachments are excluded. The privileged workflow uses no PR checkout, artifacts or caches. The model job has read-only GitHub access. A separate publisher requests a short-lived App token and asks for Pull requests write access only for PRs. It needs no Contents write access.

Identical automatic requests reuse a verified completed result, including unresolved findings. A manual request always asks for a fresh review. After a publishing failure, use `/charm review`. Retrying only the report job cannot verify another attempt's result. Large or binary patches, failed authentication and incomplete reviews require maintainer attention.

For external contributors, the workflow checks whether the previous 24 hours contain 3 public review starts by the same person or 10 across the repository. Skipped model steps, ordinary comments and maintainer reviews do not spend this allowance. Requests starting at the same time can overlap. Maintainers can still request a review if a limit is reached.

## Build for a watch

Activate the [watch build environment](#pull-request-checks). Use a local copy of [Noto Sans CJK JP Medium](https://github.com/notofonts/noto-cjk/tree/main/Sans/OTF/Japanese) 2.004. Review the [font license](https://github.com/notofonts/noto-cjk/blob/main/Sans/LICENSE) before distributing derived assets.

```sh
python tools/prepare.py --font /path/to/NotoSansCJKjp-Medium.otf
pio run -e stopwatch -t clean
pio run -e stopwatch
python tools/check_build.py
```

The first command prepares assets for the watch and Mac builds. The remaining commands build and validate the standalone firmware. For the paired installer and network helpers, continue with [Mac development](../mac/README.md#development).

### Pet artwork

The standalone build uses a simple face by default. To try your own artwork, add `--sprite /path/to/sheet.png` to the preparation command and rebuild. Supply a PNG or WebP sheet of 1536 × 1872 or 1536 × 2288 pixels. Both formats use eight columns of 192 × 208 frames. Row 1 provides idle poses, row 7 provides listening poses and row 4 provides a greeting.

Keep private artwork and local recovery data under the ignored `.runtime/` directory. A personalized firmware image contains your artwork. When changing the font, labels, zone data or artwork, prepare the assets again with the intended options, then run `pio run -e stopwatch -t clean` before rebuilding. This prevents the assembler from reusing earlier image data.

### Fonts, language and time

The build converts each glyph to a 34 px, four-level coverage mask. It compresses groups of 32 glyphs independently. The watch caches decoded groups in PSRAM and scales them for the keyboard, network names, clock, conversation, settings and other labels. All locales share one file. The build derives regional glyph substitutions and variation sequences from the source font.

Outside recognized emoji sequences in conversations, the renderer maps one Unicode scalar at a time with support for variation selectors. General complex-script shaping is unsupported. An outline square represents an unsupported character. The original text stays intact.

The real-time clock stores UTC. The automatic setting and selected city persist on the watch. Older previews with either automatic switch disabled start in manual mode. The build derives local offsets from pinned IANA data through early January 2038, limited by the SDK's signed 32-bit time. Changes to future daylight saving rules require updated zone data and a rebuild. [Setting the date and time](guide.md#date-and-time)

## Wi-Fi updates (development builds)

Local builds use USB by default. Wireless updates require a compatible USB installation and a signed watch release. Verify recovery separately on a physical watch. See [wireless watch builds and recovery](../mac/README.md#wireless-watch-builds) for the installer, verification, signing and hardware tests. See [updating a paired watch](guide.md#update-over-wi-fi) for the watch and Mac controls.

> [!WARNING]
> **Never use the single-slot addresses or commands below on a wireless installation.** They can overwrite the second application slot and destroy pairing data. Use the [Mac installer and recovery procedure](../mac/README.md#wireless-watch-builds).

## Hardware precautions

The [single-slot layout](../partitions.csv) dedicates a 16 MB M5Stack StopWatch C152 to Dot charm. The font overwrites the factory watch application and overlaps the application of the earlier preview.

**Back up and verify the original device first.** Keep a private recovery copy of the running preview if you need to return to it. Never publish a full flash dump or a personalized firmware image. For a watch already paired with a Mac, use [USB setup and recovery](../mac/README.md#set-up-the-stopwatch-over-usb).

Before migration, inspect the board, flash capacity, protection state, existing partition table and contents of the target ranges. The application destination must be free. Stop if any existing setting cannot be retained. Leave the preview's settings at `0x9d0000` and the bootloader in place. Never erase the entire chip, write a padded image across the gaps or use a generic PlatformIO upload.

The [offline checker](../tools/check_build.py) inspects these three matching parts of a single-slot build. Keep USB power stable, verify each write and switch the partition table last. Do not boot between writes. An interrupted migration may require USB recovery.

| Order | Part | File | Address |
| --- | --- | --- | --- |
| 1 | Application | `.pio/build/stopwatch/firmware.bin` | `0xa10000` |
| 2 | Compressed font | `.runtime/font.bin` | `0x10000` |
| 3 | Partition table | `.pio/build/stopwatch/partitions.bin` | `0x8000` |

If startup fails, restore the previous application and partition table from verified backups before retrying.

### Upgrade from the dedicated layout without history

Check the installed table and the old and new font sizes before switching. The new table reserves `0x9a0000` through `0x9cffff` for history in the unused tail of the former font area. Application and settings offsets stay the same. Stop if the old font overlaps this range, its contents are unknown or existing settings cannot be retained.

Keep the previous table and application together for rollback. If the installed font already matches, replace only the application and then the table. Verify both before restarting. Never erase settings or an initialized history partition.

### Updating an existing single-slot installation

> [!WARNING]
> Use this command only for a standalone watch **already migrated to this exact single-slot layout**. It is unsafe for a factory watch, a previous layout or a wireless installation. Use the Mac installer for a paired watch.

Verify the connected device and its current partition table first. Use esptool 5 with the correct serial port in `PORT`. This installs both payloads in one operation, leaving the table, bootloader and settings intact.

```sh
python tools/check_build.py && python -m esptool --chip esp32s3 --port "$PORT" --baud 921600 write-flash 0x10000 .runtime/font.bin 0xa10000 .pio/build/stopwatch/firmware.bin
```

## Preserving data

### Conversation storage

A dedicated 192 KiB partition stores question and reply pairs, incoming messages, local sequence numbers and timestamps. The watch reserves space for the storage engine and the next write. When the budget is exceeded, it removes the oldest complete records only after committing a new record. Each record including metadata must fit within 24 KiB. An oversized record is rejected before eviction. Demo entries are hidden without deleting the underlying records.

### Pictures, emoji and Pet

- **Pictures.** The font must end by `0x842000`. The next 14 sectors, `[0x842000, 0x850000)`, hold seven rotating 8 KiB records. Four recent pictures can be visible at once. The extra slots let the watch write and verify a replacement before retiring an older copy. Each record stores a compressed image, pairing fingerprint, message sequence, digest of the original history row and checksums. It stores no link or download token. Opening a conversation and restarting require no picture writes. Never clear an unknown sector to make space.
- **Emoji.** The last 336 sectors of the typeface partition, `[0x850000, 0x9a0000)`, are reserved for pairing-specific emoji. The cache ignores unknown, incomplete, corrupt or foreign sectors. A full cache never evicts an emoji used by retained history. Changing pairing prevents reuse of old images and may reduce available capacity.
- **Pet.** Two cache slots occupy `0xe00000` through `0xffffff`. The USB installer verifies that this area is unused before adding the partition. The watch downloads a new image to the inactive slot and verifies it before marking it complete.

### Wi-Fi settings

Updates preserve the [saved networks](guide.md#reconnecting) and their order. The watch can use the original single entry immediately. The next change writes a versioned 972-byte list to the same key. If the stored data cannot be read or validated, the watch blocks list changes. Stop the update and retain the existing settings for recovery.

## Checking a physical watch

The USB console runs at 115200 baud. It reports display dimensions, touch availability, preference storage, companion presence, active view, clock, connection and sync state. It excludes network names, credentials, audio and conversation content.

- **Migration.** Verify `charm: history=ready` after migration and again after a restart. Check saved settings, network order, history, pairing, pictures and Pet on the watch.
- **Voice.** In the conversation view, `voice_display_ms` measures the time from button release through the first draw showing the recognized question. Starting a new recording clears the previous timing. The log includes elapsed milliseconds to start and finish writing audio and the number of displayed turns.
- **Network.** Inspect the operation, last network phase, HTTP status (zero if unavailable) and elapsed milliseconds. Phases distinguish connection setup, reported TLS handshake or certificate errors, request headers, audio upload, response wait and completion. A timeout without a TLS error does not identify which relay failed.
- **Cold start.** Disconnect USB, turn the watch off, then power it on and confirm that the clock is visible. Reconnect without resetting. The periodic `charm: reset=` line reports the ESP reset reason, display expander response (`ioe_ready`) and wait time (`ioe_wait_ms`). After two seconds the watch stops starting new probes and hands the bus back to M5Unified. A ready report alone cannot confirm a lit panel.
- **Battery.** See the [Watch 22 display comparison](https://github.com/YusukeIt0/dot-charm/issues/110) and [idle message comparison](https://github.com/YusukeIt0/dot-charm/issues/92). Both include the test conditions and limits of voltage-based estimates. The [earlier Watch 15 observation](https://github.com/YusukeIt0/dot-charm/issues/92#issuecomment-7973471342) used the battery icon. The [first logged Watch 22 run](https://github.com/YusukeIt0/dot-charm/issues/92#issuecomment-7983267587) used automatic readings. Neither predicts total runtime.

## License

Copyright 2026 YusukeIt0

Dot charm’s original code and documentation are licensed under the [Apache License, Version 2.0](../LICENSE).

Third-party libraries and data retain their own licenses. Noto Sans CJK and the compressed font generated by the build are covered by the [SIL Open Font License 1.1](https://github.com/notofonts/noto-cjk/blob/main/Sans/LICENSE). Before distributing a firmware image, check dependency licenses and obtain permission to share any custom artwork it contains.

The emoji matcher uses [Unicode 17 emoji data](https://www.unicode.org/Public/17.0.0/emoji/emoji-test.txt) under the [Unicode License](../mac/Resources/Unicode-LICENSE.txt). Regenerate the lookup table using the pinned input.

```sh
python tools/emoji_table.py /path/to/emoji-test.txt > include/emoji_table.h
```

The product includes no system emoji font or pre-rendered emoji collection.
