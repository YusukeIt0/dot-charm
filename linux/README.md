# Linux host architecture

Development target only. The existing Mac download and update feed remain independent.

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
