# Linux host architecture

Linux preview for x86-64 desktops and servers. The Mac download and update feed remain independent.

The package runs from an immutable application directory. Keep mutable user data outside it.
The desktop and terminal are two views of **one** session. Neither starts a second relay,
reads pairing data, implements a protocol with the watch or decides when to resume Dot.

```text
desktop (GTK) ─┐
               ├─ client ── private local socket ── service ── core (session decisions)
cli ───────────┘                                      └───── host (OS and helper I/O)
                                                                ├─ charm-network → charm-speech
                                                                ├─ charm-dot
                                                                └─ charm-watch → esptool
```

- Keep presentation in `desktop` and `cli`. Only the desktop imports GTK. The client
  translates user actions to local requests and receives status. The service owns
  lifetime and serialization. Core decisions are independent of the desktop, CLI and OS.
- Keep the shared vocabulary, translations and paths in `protocol`, `i18n` and `paths`.
  Platform adapters live in `host`. The composition root is `service`.
- Reuse the helpers under `mac/` and their private pipes. Platform-specific files handle
  serial discovery, rendering and native libraries. Keep the SwiftUI client, Mac installer
  checks, Keychain, Sparkle, wire protocol and firmware independent of Linux packaging.
- Each installation contains `dotcharm/`, `Helpers/` and `Resources/`. All helpers receive
  the same HOME and XDG_CONFIG_HOME. The owner-only `Dot charm` directory under the
  configuration root holds session preferences, local control socket and private
  Network, Dot and Recovery data. Keep tunnel credentials out of preferences, argv and logs.
  Preserve stopped connections, keys and setup state across upgrades. Reject incompatible
  state before replacing a working installation.

Run `cd linux && python3 -m unittest discover -s tests` for host tests.
Run `bash mac/check.sh` on macOS for the native client, helper and distribution checks.

## Native helper checks

On Ubuntu 24.04 x86-64 use the Go version in the modules, CMake 3.21 or later,
a C++17 toolchain, curl, pkg-config, libfreetype-dev, libharfbuzz-dev,
libopenblas-pthread-dev and fonts-noto-color-emoji. Run `bash linux/check-helpers.sh` from the repository root.
The native CI job runs these checks when helper sources or build inputs change.
Go runs the existing voice, authorization, Pet, picture and offline recovery tests.
The network helper uses the system FreeType, HarfBuzz and Noto Color Emoji packages.
Speech uses the same pinned whisper.cpp release and multilingual model as macOS.

For an optional recognition check, set `CHARM_SPEECH_TEST` to a private test
directory containing the built `test-speech/Helpers/charm-speech`, the reference
speech sample as `test.pcm` (mono 16 kHz signed little-endian 16-bit PCM) and a
verified `.cache/whisper/ggml-small.bin`. With no local model, the test downloads
it. In `mac/relay`, run `go test -tags=ts_omit_logtail -run '^TestSpeechSample$' -count=1 .`.
Use public test material only. No hardware or account is needed for these checks.

The Linux relay selects its AVX2/FMA/F16C worker at runtime when the processor
and OS support it. The baseline worker handles fallback and uses the system
OpenBLAS library (`libopenblas0-pthread`) for large matrix operations.
At worker startup the relay uses the Go runtime's CPU budget (including affinity
and cgroup quota hints) to select up to six threads for recognition and OpenBLAS.
Go rounds fractional quotas up and can choose two threads for a one-CPU quota
when affinity allows it. The worker keeps the same model loaded across turns.

Set `CHARM_CHECK_AUDIO=1` when running `linux/check-helpers.sh` to exercise the
packaged workers with 3, 10 and 30 seconds of public speech, silence and model
reuse. This downloads the pinned model once into disposable test storage.
The CI job enables the full audio test only for speech changes and manual runs.
It checks both normal selection and fallback when the optimized executable is
missing. Both use the same model and the application's 75-second deadline.

## StopWatch USB

The Go USB helper owns serial discovery, the existing firmware checks, owner
verification, write order and recovery. Detection only reads system device
metadata. An explicit inspection restarts the device. A later write must match
that inspection and still refer to the same connected device. The host clears
its in-memory selection after a disconnect, cancel or ambiguous detection.
Installation and updates require a ready network. Recovery can run offline.

On Linux, run `python3 tools/verify.py --linux-watch` with the public firmware
build dependencies, Go and OpenSSL. It validates an isolated Linux bundle using
a disposable public key, performs the in-memory migration and recovery tests,
and checks that the packaged USB tool starts. It never flashes a physical device.
Keep the test bundle separate from any distribution build.

## Session and terminal

Run the packaged launcher as the regular user. For development, use
`/usr/bin/python3 -I -B linux/run.py --help` on Linux. A complete session needs
the bundled helpers above. Use Python 3.12 or newer on the target distributions.

- A directory lock enforces one owner. A private Unix socket serves the terminal
  and desktop. The service checks the peer UID, validates settings before
  starting and serializes changes. The USB task leaves status available and
  protects inspection and writing from a second view.
- The service stores the language, network preference, stop flag, watch setup,
  random credential reference and confirmed Dot startup preference in
  `session.json`. It rejects an unknown or incomplete format. The launcher's
  `_check` mode validates the schema without starting helpers.
- On desktops, `secret-tool` uses the desktop Secret Service. Save and verify a
  fresh entry before switching references. On a server, `server enable` sets up
  a system unit running as the current user. The initial setup can run without
  a unit. Saving a key on the server uses sudo for systemd enrollment and starts
  that unit. The host-encrypted credential belongs to that machine. Keep the
  same account, home and configuration root across updates.
- `setup` walks through sign-in, USB, Wi-Fi and the Dot connection. Use a
  private interactive terminal. `status` excludes the login link and tunnel
  credentials. `stop` persists across restarts, `resume` reconnects and
  `quit` exits the process without changing that choice. `server start` starts
  an installed unit after quitting it. `server disable` stops automatic startup
  while keeping the credential. If only the home directory survived a reinstall,
  use `server save` to confirm a replacement even when the system credential is
  missing. On a desktop, unlock the keyring and use `dot save` to replace a
  missing entry. Neither command requires deleting session or pairing data.
- While the relay is offline, the service listens for Linux link, address and
  default route changes. A burst prompts one early check by the running relay.
  No extra permissions are needed. The normal retry continues if notifications
  are unavailable. A transient loss of the relay leaves a live Dot session alone.
- A saved key only enables automatic Dot startup after a voice-enabled reply. A new
  key needs a fresh reply. Updates to watch software always require a separate
  action and a current offer or an explicit USB inspection.

## Desktop

The GTK application uses a single instance on the login session bus. The
launcher opens the window. The login entry starts it in the background. The
menu and window act on the same service as the terminal. Closing the window
keeps the connection available. Quit closes the service and exits the tray.
A launcher activation can reopen the window even without a tray watcher.

On a Linux desktop use GTK 3, Python GObject, Ayatana AppIndicator 3, the SVG
loader, and fonts for the selected language. Run `bash linux/check-desktop.sh`
as an unprivileged test user with D-Bus, Xvfb and xauth. This script uses a
fresh home and a private display and session bus. It runs the GTK tests and
then exercises background launch, activation, close, stop, reopening and quit
with the actual launcher. It does not sign in, read an existing configuration
or establish a live connection.

Changes to the Linux session also run this desktop test on an Ubuntu runner.
The hosted server test uses a transient systemd unit, an unprivileged process
and a generated offline credential encrypted on that runner. It checks the
credential, language and stop setting after restarting the service. This test
does not enable a service at boot or use an existing installation.

## Linux installation and updates

The root installer selects the Linux downloader only on Linux. The downloader
prefers stable `linux-vX.Y.Z` releases and checks the exact GitHub asset URL and
SHA-256 digest before extraction. Until the first stable release it also accepts
the published GitHub prerelease `linux-v0.1.0`. Drafts and other prereleases are
excluded. Use a higher version for the first stable build so preview installations
can update. Keep the Mac DMG as GitHub's latest release with `--latest=false`
on Linux releases. Publishing is a separate step.

- Build on x86-64 Ubuntu 24.04 with the helper and public firmware prerequisites.
  Run `bash linux/build.sh X.Y.Z /absolute/output` with a fresh output location.
  It writes `Dot-charm-linux-x86_64.tar.gz` and its checksum. Use the approved
  watch verification **public** key as `CHARM_WATCH_PUBLIC_KEY` for a distribution
  build supporting wireless migration. Never distribute a test key.
- Keep the download, release assembly and activation separate. `bootstrap.py`
  has no dependencies on installed code. `archive.py` packages the public inputs.
  `host/upgrade.py` owns the session handoff and rollback. `host/installation.py`
  owns the selector, profile and launch entries. No app script runs as root.
- The current version lives under `~/.local/share/dot-charm/current`.
  The installer saves the chosen desktop or server mode and configuration path.
  If automatic detection would select the wrong mode, set `DOT_CHARM_MODE=desktop`
  or `DOT_CHARM_MODE=server` on the Bash side of the installer pipe. This also
  works after removal if there is no stored credential or server unit. Updating
  a current installation always preserves its mode. A server reinstall
  prints the command to resume with its previous boot preference.
  Updates validate the saved settings, wait for shutdown, replace one symlink
  and check a previously running session. An interrupted switch is reconciled
  by running the installer again. A disabled session stays disabled.
- For a disposable test account with dependencies installed, run
  `/usr/bin/python3 -I -B linux/tests/bundle_lifecycle.py /path/to/archive.tar.gz desktop`
  or change the last argument to `server`. This uses a temporary home, local
  release metadata and the actual archive. It tests the same code with earlier
  version metadata, then verifies upgrade, restart and removal.
