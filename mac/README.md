# Dot charm for Mac

This preview sets up a separate Tailscale device named **dot-charm**. The watch does not need a Tailscale client. The app does not read or edit other apps’ settings, use a system Tailscale socket or run the Tailscale CLI. No developer-operated relay is involved.

## Set up

Dot charm includes [Tailscale via tsnet](https://tailscale.com/docs/features/tsnet). You can start here even if you have never installed Tailscale on this Mac.

1. Open **Dot charm**. Under **Connect to Dot charm**, choose **Create account** if you are new to Tailscale. Register in your browser. When Tailscale asks you to add a device, return to Dot charm. If you already have an account, go straight to the next step.
2. Choose **Sign in**. Use the same Tailscale account in your browser to connect this Mac.
3. If prompted, choose **Open device list**. For [Tailnet Lock](https://tailscale.com/docs/features/tailnet-lock), verify the **dot-charm** entry for this Mac and sign it from a trusted signing device. For device approval, ask the network administrator to approve the entry. Dot charm continues automatically once the required checks pass.
4. If the app offers **Review permissions**, read the Tailscale prompt before approving. It can enable HTTPS and change who can use Funnel on the network. On managed networks, ask the administrator if required.
5. When the Mac is ready, close the window. Use the stopwatch in the menu bar to reopen it, stop the connection or quit.

The app checks the device’s permission for HTTPS on port 443 and the availability of a certificate domain. This build does not start a public listener. Watch pairing, speech and chat are not available yet. A ready state means the network prerequisites passed.

## Privacy and recovery

Before the first sign-in action, opening the app does not start Tailscale. After that action, the app resumes the embedded node on the next launch. The network identity is private to the current user under `~/Library/Application Support/Dot charm/Network`. Preserve that directory across upgrades. Never share its contents. A second helper cannot use the same directory concurrently.

Sign-in and permission links travel from the helper to the app through a pipe. The app accepts only HTTPS links to the Tailscale login host from the helper. The [registration page](https://login.tailscale.com/start) and [device list](https://console.tailscale.com/admin/machines) use fixed addresses. The app does not ask for a Tailscale auth key. If a link expires, use **Stop connection** and start again. Stopping keeps the device identity and disables automatic resume. Quitting closes the connection but preserves the resume choice. Remove the specific **dot-charm** device in the Tailscale admin console to revoke its access. This does not undo network-wide permission changes.

## Development

Use an Apple silicon Mac, macOS 14 or later, Xcode command line tools with Swift 6, and Go 1.27.5. From the repository root, run:

```sh
mac/check.sh
mac/build.sh
```

The check covers the connection state machine, browser destinations and localized labels. The build stages a local app in a new temporary directory and prints the path. It does not install, sign with a distribution identity or launch the app. Sign the nested helper first, then the app, before installing on another Mac. Third-party notices are bundled in the app resources.

For a visual check, build `tests/Preview.swift` together with `Client/Panel.swift` and `Client/Connection.swift` using `swiftc -parse-as-library`. Place the compiled renderer beside a copy of the resource folders and AppIcon.icns. Pass that directory as its first argument. The renderer uses local sample states and creates no network identity.
