# Dot charm for Mac

This preview sets up a separate Tailscale device named **dot-charm**. The watch does not need a Tailscale client. The app does not read or edit other apps’ settings, use a system Tailscale socket or run the Tailscale CLI. No developer-operated relay is involved.

## Set up

Dot charm includes [Tailscale via tsnet](https://tailscale.com/docs/features/tsnet). You can start here even if you have never installed Tailscale on this Mac.

The window checks for both Mac editions of Tailscale and common local daemon locations. This only changes the sign-in guidance. An installed app may have no account. Dot charm always checks the status of its own device and respects **Stop connection**.

1. Open **Dot charm**. Under **Connect to Dot charm**, choose **Create account** if you are new to Tailscale. Register in your browser. When Tailscale asks you to add a device, return to Dot charm. If you already have an account, go straight to the next step.
2. Choose **Sign in**. Use the same Tailscale account in your browser to connect this Mac.
3. If prompted, choose **Open device list**. For [Tailnet Lock](https://tailscale.com/docs/features/tailnet-lock), verify the **dot-charm** entry for this Mac and sign it from a trusted signing device. For device approval, ask the network administrator to approve the entry. Dot charm continues automatically once the required checks pass.
4. Choose **Review permissions** if prompted. Check the permissions, select **Enable Funnel** and return to Dot charm. **Check again** checks the connection without opening another page.
5. When the Mac is ready, select **Set up StopWatch**. Use **Back** to return to the network screen.

If you share Tailscale with family or coworkers, open **?** on the permissions screen. The [default Funnel policy](https://tailscale.com/docs/features/tailscale-funnel#access-controls) also allows them to publish services from their own devices on the internet. If that scope is too broad, leave the setting unchanged and consult your network administrator.

The app checks the device’s permission for HTTPS on port 443 and the availability of a certificate domain. This build does not start a public listener. Watch pairing, speech and chat are not available yet. A ready state means the network prerequisites passed.

## Set up the StopWatch over USB

Dot charm uses the Mac’s first preferred language at launch. The first USB installation uses the same language. If it is unsupported, both use English even when another preferred language is supported. You can change the watch language in **Settings → Language**. Updates keep the watch’s language, including the Japanese default on older installations.

1. Connect one M5Stack StopWatch C152 with a USB data cable. Close other serial monitors. For independent USB setup or recovery, choose **Set up StopWatch** from the stopwatch menu in the Mac menu bar. This works without Tailscale.
2. Select **Check**. The device restarts during inspection. The timer shows elapsed time. A check can take more than a minute.
3. Select **Install** or **Update** if offered. Keep the cable attached until the app confirms startup. A matching watch needs no write.
4. When the app confirms startup or reports that no update was needed, select **Connect to Dot**.

To check again with the same cable connected, choose **Set up StopWatch** from the menu bar and select **Check**. Only **Check** restarts the watch for inspection. It never writes firmware.

USB detection only identifies a candidate. The installer checks the ESP32-S3, flash capacity, PSRAM, protection status and flash contents. It recognizes the tested C152 factory image and the current dedicated Dot charm layout. It refuses unknown firmware, unsupported layouts, multiple candidates and ambiguous Pet data. A completely empty chip has no model information. Only select **Install** on a blank device if you have verified that it is an M5Stack C152.

Installation replaces the factory watch application. Updates transfer the existing Pet into a blank slot in the bundled application and preserve the settings and conversation partitions. Before writing, Dot charm checks the device identity again and verifies a full local recovery copy. It writes only the required sectors, verifies each payload and changes the partition table last when necessary. An existing bootloader stays in place.

If a write is interrupted, reconnect the same device to the same Mac, select **Check** and then **Restore**. The original contents of the affected sectors will be written back. Check the device again before retrying.

## Save your Dot settings

Sign in with the personal OpenAI account you use for Dot. If sign-in lands on the OpenAI home page, return to Dot charm and select **Open OpenAI** again.

1. In [Tunnels](https://platform.openai.com/settings/organization/tunnels), choose **Create tunnel**. Enter **Dot charm** for both **Name** and **Description**, then select **Create**. If you already have a private tunnel for Dot charm, reuse it. Click the copy icon (two overlapping squares) on the right of the **Dot charm** row. Return to Dot charm and choose **Paste** → **Next**.
2. In [API keys](https://platform.openai.com/settings/organization/api-keys), choose **Create new secret key**. Keep **You** selected. The name is optional. Under **Project**, choose **Default project**.
3. Scroll down to **Permissions** and choose **Restricted**. Under **Tunnels**, select **Use**. This also selects **Read**. Check that only these two permissions are selected, then choose **Create secret key**.
4. Copy the key while it is visible. It appears only once. Return to Dot charm and choose **Paste** → **Save**.

The **?** button gives help for the current field. If these options are missing, check [OpenAI tunnel permissions](https://developers.openai.com/api/docs/guides/secure-mcp-tunnels). Creating a tunnel requires **Manage** on your account. The runtime key does not need it.

After starting this step, you can return from the menu bar using **Connect to Dot** without restarting the watch. To replace the key, choose **Edit**, keep the existing ID and paste the new key. Unsaved changes do not replace the saved pair.

This build checks the format and saves both values together in the Mac’s Keychain. It does not send them to the watch, run the tunnel client, or verify a ChatGPT connection. A saved configuration is not a live connection.

## Privacy and recovery

The USB recovery copy can contain Wi-Fi credentials, conversation history and artwork. It is stored locally in a user-only directory under `~/Library/Application Support/Dot charm/Recovery/USB`. Never share the files. Each watch keeps one previous copy and, during an incomplete operation, a pending recovery file. The installer does not upload flash contents or include them in diagnostics.

Before the first sign-in action, opening the app does not start Tailscale. After that action, the app resumes the embedded node on the next launch. The network identity is private to the current user under `~/Library/Application Support/Dot charm/Network`. Preserve that directory across upgrades. Never share its contents. A second helper cannot use the same directory concurrently.

Sign-in and permission links travel from the helper to the app through a pipe. The app accepts only HTTPS links to the Tailscale login host from the helper. The [registration page](https://login.tailscale.com/start) and [device list](https://console.tailscale.com/admin/machines) use fixed addresses. The app does not ask for a Tailscale auth key. If a link expires, use **Stop connection** and start again. Stopping keeps the device identity and disables automatic resume. Quitting closes the connection but preserves the resume choice. Remove the specific **dot-charm** device in the Tailscale admin console to revoke its access. This does not undo network-wide permission changes.

## Development

Use an Apple silicon Mac, macOS 14 or later, Xcode command line tools with Swift 6, and Go 1.27.5. Activate the [watch build environment](../README.md#pull-request-checks) and run the font preparation step in [Build for a watch](../README.md#build-for-a-watch). Then run the following commands from the repository root.

```sh
mac/check.sh
mac/build.sh
```

The checks cover network states, browser destinations, USB safety, interrupted writes, recovery, Pet transfer and localized labels. The build compiles a separate installer image with an empty Pet slot and tests it against simulated flash. It downloads the official [esptool v5.7.0](https://github.com/espressif/esptool/releases/tag/v5.7.0) macOS arm64 executable and font license, verifies both checksums and packages them with the app. Developers can reuse these downloads as `tool.tar.gz` and `font-license.txt` in `CHARM_DOWNLOADS`. The end user needs no development tools.

The build stages a local app in a new temporary directory and prints the path. It does not install, sign with a distribution identity or launch the app. Sign both `charm-network` and `charm-watch` before signing the app. Preserve the vendor signature on the separate esptool executable. Third-party notices are bundled in the app resources.

For a visual check, build `tests/Preview.swift` with all files in `Client` except `App.swift` using `swiftc -parse-as-library`. Place the compiled renderer beside a copy of the resource folders and AppIcon.icns. Pass that directory as its first argument. The renderer uses a mock store and creates no network identity or Keychain item.
