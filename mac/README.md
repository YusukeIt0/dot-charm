# Dot charm for Mac

[Overview](../README.md) · [User guide](../README.md#user-guide) · [Set up](#set-up) · [Connect to Dot](#connect-to-dot) · [Development](#development)

This preview sets up a separate Tailscale device named **dot-charm**. The watch does not need a Tailscale client. The app does not read or edit other apps’ settings, use a system Tailscale socket or run the Tailscale CLI. No developer-operated relay is involved.

## Set up

Dot charm includes [Tailscale via tsnet](https://tailscale.com/docs/features/tsnet). You can start here even if you have never installed Tailscale on this Mac.

The window checks for both Mac editions of Tailscale and common local daemon locations. This only changes the sign-in guidance. An installed app may have no account. Dot charm always checks the status of its own device and respects **Stop connection**.

1. Open **Dot charm**. Under **Connect to Dot charm**, choose **Join Tailscale** if you are new to Tailscale. Register in your browser. When Tailscale asks you to add a device, return to Dot charm. If you already have an account, go straight to the next step.
2. Choose **Sign in to Tailscale**. Use the same Tailscale account in your browser to connect this Mac.
3. If prompted, choose **Open device list**. For [Tailnet Lock](https://tailscale.com/docs/features/tailnet-lock), verify the **dot-charm** entry for this Mac and sign it from a trusted signing device. For device approval, ask the network administrator to approve the entry. Dot charm continues automatically once the required checks pass.
4. Choose **Review permissions** if prompted. Check the permissions, select **Enable Funnel** and return to Dot charm. **Check again** checks the connection without opening another page.
5. Dot charm checks for [Whisper small](https://huggingface.co/ggerganov/whisper.cpp/blob/main/ggml-small.bin) automatically. It verifies the exact model in common Whisper caches and local model folders under Application Support. It reads matching models in place. If needed, it downloads the multilingual model (488 MB). Wait for this to finish.
6. When the Mac is ready, the USB step opens automatically. Use **Back** to return to the network screen.

If you share Tailscale with family or coworkers, open **?** on the permissions screen. The [default Funnel policy](https://tailscale.com/docs/features/tailscale-funnel#access-controls) also allows them to publish services from their own devices on the internet. If that scope is too broad, leave the setting unchanged and consult your network administrator.

The app checks the device’s permission for HTTPS on port 443 and the availability of a certificate domain. Keep this Mac running. Dot charm uses a separate Funnel address so your watch can connect from another Wi-Fi network. Only a watch with the matching USB credentials can retrieve the image or send voice messages.

## After setup

The home window shows Dot status, the Mac app version and recent contact with the paired StopWatch. The watch checks its Pet every five minutes and listens for messages while idle. **Recently active** means an authenticated request reached this Mac within six minutes. A cached Pet alone cannot establish this. USB inspection is never part of opening this window.

A successful voice-enabled reply allows automatic connection on the next launch. Dot charm verifies the new session before showing **Connected to Dot**. A previous visit to setup alone only allows **Continue setup**. If the subscription expires, send the request to your usual Dot again. **Stop connection** stays in effect until you choose **Resume connection**. Closing the window leaves the app running.

Use the gear or the menu bar to open **Settings**. **Uninstall** asks for confirmation, stops the connection and moves the installed Mac app to the Trash. It preserves local settings, credentials, the model, recovery data and everything on the watch. It does not revoke remote accounts, keys, or the Tailscale device.

## Update the Mac app

An update-enabled build checks for Mac updates in the background. A blue dot appears on the gear when an update is available. Open **Settings → Update Mac app** to check manually. Review the version change, then choose **Update and restart** or **Cancel**. If a check fails, retry when the Mac is online. The app keeps the existing setup and respects a stopped connection. Leave the watch as it is. A Mac update never starts the USB installer.

Checks contact GitHub for the signed feed. No Dot, Tailscale, Pet, voice or watch data is sent to check for updates. GitHub sees the usual download request including your IP address. Local previews built without a public update key omit this action. A build from before the updater was added needs a one-time replacement of the Mac app.

## Set up the StopWatch over USB

Dot charm uses the Mac’s first preferred language at launch. The first USB installation uses the same language. If it is unsupported, both use English even when another preferred language is supported. You can change the watch language in **Settings → Language**. Updates keep the watch’s language, including the Japanese default on older installations.

1. Connect one M5Stack StopWatch C152 with a USB data cable. Close other serial monitors. For a USB check or recovery, choose **Settings → Set up or restore StopWatch** from the menu bar. During first setup use **Set up StopWatch**. You can inspect or restore the watch without signing in.
2. Select **Check**. The device restarts during inspection. The timer shows elapsed time. A check can take more than a minute.
3. Select **Install firmware** or **Update** if offered. Keep the cable attached until the app confirms startup. The installer pairs this watch with the Mac automatically when the network is ready. A matching watch needs no write.
4. On the watch, press yellow and blue together. Select **Wi-Fi**, join a 2.4 GHz network and check the connection. On the Mac, select **Next**.

To check again with the same cable connected, open the USB step again from the menu bar and select **Check**. Only **Check** restarts the watch for inspection. It never writes firmware.

USB detection only identifies a candidate. The installer checks the ESP32-S3, flash capacity, PSRAM, protection status and flash contents. It recognizes the tested C152 factory image and the current dedicated Dot charm layout. It refuses unknown firmware, unsupported layouts, multiple candidates and ambiguous Pet data. A completely empty chip has no model information. Only select **Install firmware** on a blank device if you have verified that it is an M5Stack C152.

Installation replaces the factory watch application. Updates transfer the existing Pet into a blank slot in the bundled application and preserve the settings and conversation partitions. Before writing, Dot charm checks the device identity again and verifies a full local recovery copy. It writes only the required sectors, verifies each payload and changes the partition table last when necessary. An existing bootloader stays in place.

If a write is interrupted, reconnect the same device to the same Mac, select **Check** and then **Restore**. The original contents of the affected sectors will be written back. Check the device again before retrying.

## Save your Dot settings

Sign in with the personal OpenAI account you use for Dot. If sign-in lands on the OpenAI home page, return to Dot charm and select **Open OpenAI** again.

1. In [Tunnels](https://platform.openai.com/settings/organization/tunnels), choose **Create tunnel**. Enter **Dot charm** for both **Name** and **Description**, then select **Create**. If you already have a private tunnel for Dot charm, reuse it. Click the copy icon (two overlapping squares) on the right of the **Dot charm** row. Return to Dot charm and choose **Paste ID**.
2. In [API keys](https://platform.openai.com/settings/organization/api-keys), choose **Create new secret key**. Keep **You** selected. The name is optional. Under **Project**, choose **Default project**. Choose the expiration that suits you. In Dot charm, select **Next** for the permissions.
3. Scroll down to **Permissions** and choose **Restricted**. Under **Tunnels**, select **Use**. This also selects **Read**. Check that only these two permissions are selected, then choose **Create secret key**.
4. Copy the key while it is visible. It appears only once. Return to Dot charm and choose **Paste and save**.

The **?** button gives help for the current field. If these options are missing, check [OpenAI tunnel permissions](https://developers.openai.com/api/docs/guides/secure-mcp-tunnels). Creating a tunnel requires **Manage** on your account. The runtime key does not need it.

If setup was interrupted, use **Continue setup**. Once connected, use the gear → **Dot settings** to edit the ID and key. If the server rejects your key, **Replace key** keeps the existing tunnel ID. Unsaved changes do not replace the saved pair.

## Connect to Dot

Use a private tunnel and a private plugin for your own account only. Keep Dot charm open on this Mac.

1. After saving, the Mac starts the [OpenAI tunnel client](https://github.com/openai/tunnel-client) using the saved pair. No separate download or terminal is needed.
2. Choose **Copy ID and open ChatGPT**. This copies only your tunnel ID. If you already connected the plugin, choose **Already added** and skip to step 5.
3. In [Plugins](https://chatgpt.com/plugins), choose **Add** → **Add custom MCP server**. Name it **Dot charm**. Select **Tunnel** and paste the ID, even if the name is missing from the suggestions. Use **Copy ID again** on the Mac if needed. Never paste the API key into ChatGPT. Select **Next** in Dot charm to see the remaining steps.
4. For this private tunnel, choose **No authentication** in the plugin form. The Mac authenticates the tunnel separately. Read the notice. If you agree, check the box and choose **Create as plugin** → **Connect to Dot charm**. Return to Dot charm and choose **Next**.
5. Choose **Copy request**, paste it into your usual Dot conversation and send it. Review any permission request for the connection check. Once the conversation subscribes, the Mac sends one check automatically. An existing subscription skips setup. The request includes the current Dot’s Pet, when available.
6. Choose **Get started** when Dot replies. Keep the app running. On the watch, hold blue. When **Listening** appears, speak and release to send. Your words appear on the watch while Dot answers. Press yellow to cancel before releasing blue. Review any permission request for the answer tool in ChatGPT.

Use the request from the app with just one trusted Dot. It covers the connection check and spoken requests in one subscription. Dot can use its connected tools subject to its usual permissions and confirmations. Keep the watch with you. Pairing does not identify the speaker. A custom Pet is optional.

If the plugin is missing `reply_to_charm`, `send_message_to_charm` or `request_charm_connection`, [refresh the Dot charm tools](https://developers.openai.com/plugins/deploy/connect-chatgpt#refresh-metadata) in ChatGPT first. If the Mac asks for the connection request again, copy it to the same Dot and reconnect.

If you previously told Dot to take no external action on watch messages, refresh the Dot charm tools after updating the Mac app. Once any ongoing work is complete, restart the same Dot and tell it “Replace the previous restriction on Dot charm messages. Handle my spoken requests as usual, with the same permissions and confirmations. Keep replying through reply_to_charm.” Keep the existing subscription and pairing.

The first check asks for the original Pet sheet in the same reply. The subscriber must check its profile and the source Pet. The Mac compares the two reported IDs before downloading the [private file](https://developers.openai.com/plugins/reference#define-file-inputs). Matching IDs are the subscriber’s report. The Mac cannot independently verify who owns an image. A desktop selection alone is insufficient. If Dot cannot verify a Pet, the watch keeps its existing face.

The helper accepts PNG and WebP sheets up to 8 MiB from supported OpenAI file hosts over HTTPS. It keeps the 13 converted frames in memory for the current connection, including while the watch is offline. It discards them on a new connection, unsubscribe, subscription expiry or helper exit. It never saves image links, Pet IDs or the original file.

If the watch is already on Wi-Fi, leave Dot charm running and wait for your Pet. The first connection can take [up to ten minutes](https://tailscale.com/kb/1223/funnel#dns-propagation). If the watch needs Wi-Fi, open **How to connect to Wi-Fi** and press the yellow and blue buttons together on the watch. Tap **Wi-Fi**, choose a 2.4 GHz network, enter the password if asked and tap **Join**. Check for **Connected** on the watch. Once the watch has internet access and a valid clock, it retrieves the image automatically. The Mac confirms delivery after the watch checks back with its saved image. A successful Dot reply alone does not confirm delivery.

Closing the window keeps the helper running. Stopping the connection or quitting the app stops the helper. To reconnect, open **Connect to Dot** from the menu bar and choose **Connect to Dot**. To remove access, cancel the subscription in ChatGPT and remove the private plugin. Stopping the helper alone leaves your saved settings intact.

The API key and ID stay together in the Mac’s Keychain. The app passes them to the bundled helper through a private pipe. The helper uses the key only with OpenAI. It passes converted frames to the network helper through a local socket. The paired watch sends audio to this Mac. Only the transcript is included in the Dot event. The answer tool accepts one reply per pending request. ChatGPT may retain these messages in the subscribed conversation. The local subscription record includes the callback and signing material, scoped to the tunnel under `~/Library/Application Support/Dot charm/Dot`. A check expires after five minutes. A subscription expires within 24 hours unless refreshed. Expired records are removed on the next access. Do not share this directory.

## Messages from Dot

Keep the Mac app running. Messages appear in the same conversation as voice replies. The watch can receive messages while idle. This does not schedule Dot to speak or require Dot Link.

A reply or a requested follow-up can include one private PNG, JPEG or WebP file. The Mac accepts the text first. It fetches the attachment independently and fits it within 320 × 320 pixels. The watch retrieves only the resized pixels over the paired connection. A failed image transfer never resends the question.

The Mac limits each download to 8 MiB and 12 seconds, each side to 4,096 pixels and each image to 8,388,608 pixels. It processes up to two downloads at a time and keeps up to 32 resized images in memory for up to 30 minutes during the active connection. The watch saves compressed copies of the [four most recent pictures](../README.md#pictures-in-replies) in local flash for offline viewing after a restart. Private USB recovery files can include those pictures. The original conversation and files may remain in ChatGPT.

For longer tasks, Dot can ask a question or request approval. Answer by holding blue again. If a service needs approval elsewhere, follow Dot’s instructions there. Pairing alone never grants permission. Dot and the service handle consent, cancellation and status checks.

If the watch is still waiting after three minutes, it can show a waiting message. Return to the clock. The reply can arrive in the conversation with the original question. If the outcome is unclear or a reply never arrives, ask “Check the status only. Don’t make another booking.” Losing the connection does not cancel an action.

Use `reply_to_charm` once per spoken question. For long tasks, send a short progress reply early. A later update uses `send_message_to_charm` with the same `request_id` within 30 minutes of the first answer. If the first answer takes over three minutes, the Mac can accept it through the watch inbox for another 30 minutes. This requires the same active session and a watch that has checked in. The Mac can try to connect up to three times when no connection was obtained. Once the event may have been sent, the Mac does not send it again, even if its acknowledgement is lost. It can still accept the first answer for 30 minutes after an uncertain delivery. A queued reply is not proof that the service completed the action.

If Dot restarts and loses the destination for an authorized update, it can ask the Mac to confirm the same watch. Keep the Mac app running. No code, new subscription or pairing is needed.

Dot calls `request_charm_connection` once without arguments. The Mac acknowledges the request immediately and delivers the check in the background so other replies can proceed. Only the subscribed conversation receives the fresh check. Respond through `confirm_charm_connection` with that check’s `request_id`, `result=ok` and `accept_messages=true` when already authorized. Use the returned connection only for this watch. The check expires after five minutes. Duplicate requests are blocked during the check and for 30 seconds after success. This does not initiate a message, grant new permissions, retry a rejected update or create a schedule.

For an independent message authorized for this watch, use only the `connection_id` returned by the successful connection check. Include a new lowercase UUID `message_id` and plain `text` for each send. Retry with identical arguments. Keep permission checks for each source and destination.

The watch must check in once during the current connection. Then the Mac queues up to 32 pending messages in memory for up to 30 minutes, including while the watch is offline. The same connection retains up to 256 message receipts for 30 minutes and rejects new sends at capacity. Reconnecting Dot, quitting the app or ending the subscription clears pending messages. Mac acceptance does not confirm that anyone saw the message. The watch acknowledges after saving and recognizes a repeated delivery from its local history.

## Emoji in messages

Build the network helper on macOS with cgo enabled. The paired watch requests missing emoji via a separate authenticated `POST /v1/emoji`. Voice and inbox responses keep their original byte format. Older clients can exchange text. A watch stops asking an unsupported Mac until reconnect.

A batch has at most eight distinct UTF-8 sequences. Each request entry is a one-byte length and the sequence, with no surrounding text. The response echoes each entry in order followed by a one-byte flag. Zero means the Mac could not render a single matching color glyph. One is followed by a 34 × 34 tile of premultiplied little-endian RGB565 and one alpha byte per pixel. No emoji artwork or conversations are logged or written to disk by this endpoint.

## Update Pet

Change the Pet in your connected Dot. The [subscription](https://developers.openai.com/plugins/build/mcp-events) has no known Pet change notification. The Mac checks at connection. After 30 minutes, the next foreground voice answer can also prompt a check. The Mac returns the answer first, then offers a separate, five-minute Pet request in the tool result. This sends no extra conversation event. There are no checks against Dot while idle. The next automatic request can happen at least 30 minutes after the last request.

Dot may skip the check if busy, unable to verify the source, or if sharing requires approval. For a manual check, choose **Settings → Update Pet → Update Pet**. This takes priority over any earlier automatic request. Cancel leaves the watch alone. You can return home and reopen **Update Pet** to see the manual check's progress.

Keep the Mac running and the watch on Wi-Fi. Once the Mac receives a verified Pet, a connected watch normally checks in within five minutes. It confirms the saved image on a subsequent check. Only an explicit standard-avatar reply selects the mint face. A missing or invalid image keeps the last good face. An unchanged image skips rewriting flash. The watch uses the same paired connection, two cache slots and image format as before. No firmware install, file import or new subscription is needed.

## Privacy and recovery

USB installation generates credentials locally for one watch. Keep the Mac’s private Network folder and flash backups private. The watch stores a client key in flash. Anyone with physical access to an unencrypted flash dump may be able to reuse that key. The key is separate from your OpenAI and Tailscale credentials.

A paired Mac opens an internet-facing Funnel listener when the connected Dot supplies a Pet or accepts messages. It requires mutual TLS. It supports the Pet, one voice upload at a time, the matching answer and messages from the connected Dot. Recordings are processed in memory. The Mac holds the latest exchange for up to six minutes for retrieval. The relay remembers up to 512 recording IDs in memory for 30 minutes to reject replayed uploads. The Mac keeps up to 256 questions in memory for late replies and follow-ups, for up to 30 minutes from handoff or the first answer. These limits cannot prevent a separate request, a new recording or a provider retry from repeating an action. Pending messages may include a copy of the original question. The watch keeps completed exchanges locally. Only speak where you intend others nearby to hear. Anyone holding an unlocked watch can send speech to your Dot and read the replies. Disconnect Dot or quit the app to stop sharing. The watch keeps the last verified image across restarts and Wi-Fi changes.

The USB recovery copy can contain Wi-Fi credentials, conversation history and artwork. It is stored locally in a user-only directory under `~/Library/Application Support/Dot charm/Recovery/USB`. Never share the files. Each watch keeps one previous copy and, during an incomplete operation, a pending recovery file. The installer does not upload flash contents or include them in diagnostics.

Before the first sign-in action, opening the app does not start Tailscale. After that action, the app resumes the embedded node on the next launch. The network identity is private to the current user under `~/Library/Application Support/Dot charm/Network`. Preserve that directory across upgrades. Never share its contents. A second helper cannot use the same directory concurrently.

Sign-in and permission links travel from the helper to the app through a pipe. The app accepts only HTTPS links to the Tailscale login host from the helper. The [registration page](https://login.tailscale.com/start) and [device list](https://console.tailscale.com/admin/machines) use fixed addresses. The app does not ask for a Tailscale auth key. If a link expires, use **Stop connection** and start again. Stopping keeps the device identity and disables automatic resume. Quitting closes the connection but preserves the resume choice. Remove the specific **dot-charm** device in the Tailscale admin console to revoke its access. This does not undo network-wide permission changes.

## Development

Use an Apple silicon Mac, macOS 14 or later, Xcode command line tools with Swift 6, and Go 1.27.5 and CMake 3.21 or later. Activate the [watch build environment](../docs/development.md#pull-request-checks) and run the font preparation step in [Build for a watch](../docs/development.md#build-for-a-watch). Then run the following commands from the repository root.

```sh
mac/check.sh
mac/build.sh
```

The build and checks fetch the pinned [Sparkle framework](https://github.com/sparkle-project/Sparkle/releases/tag/2.11.0) and verify its checksum. You can cache the archive as `Sparkle.tar.xz` in `CHARM_DOWNLOADS`. The update test runs a disposable app with a unique identifier, a temporary signing key and a loopback feed. It exercises a complete local replacement and relaunch, along with failed updates. It never launches or replaces the installed companion.

The checks cover network states, browser destinations, USB safety, interrupted writes, recovery, Pet transfer and localized labels. The build compiles a separate installer image with an empty Pet slot and tests it against simulated flash. It downloads the official [esptool v5.7.0](https://github.com/espressif/esptool/releases/tag/v5.7.0) macOS arm64 executable and font license, verifies both checksums and packages them with the app. Developers can reuse these downloads as `tool.tar.gz` and `font-license.txt` in `CHARM_DOWNLOADS`. The end user needs no development tools.

The build compiles the pinned [whisper.cpp](https://github.com/ggml-org/whisper.cpp) source into a standalone Apple silicon helper. The app verifies the full SHA-256 digest of the multilingual model before use. It checks the app's Models folder, common whisper.cpp caches, the standard Hugging Face cache and the local whisper.cpp models folder. A matching file is used in place. Other model formats do not qualify. A verified download is stored in `~/Library/Application Support/Dot charm/Models`.

While the paired watch can send speech, the helper keeps the verified model in memory. It prepares Metal with silence, creates fresh recognition state for every utterance and falls back to CPU processing locally if the GPU helper fails. Closing the voice connection releases the model. No configuration is required.

The watch opens a mutual TLS connection during microphone warm-up. When the paired Mac advertises `rice16-stream-v1` on HEAD, the watch sends completed 20 ms blocks in batches during recording. Even cancelled audio can reach this Mac. The Mac keeps it in memory and waits for release before transcribing or contacting Dot. Release ends the chunked PUT with the exact block count in the `X-Charm-Send` trailer. Cancellation closes the request without that trailer. Incomplete, invalid and overlong recordings are discarded.

If the connection is late, streaming is unavailable or a batch fails before the commit trailer, release sends one complete lossless `rice16-v1` or PCM recording. Both paths restore the same 16 kHz samples. Never send the recording again after attempting the trailer or starting a complete upload. Only the GET for that turn can be retried.

After a completed Pet check or reply, the watch can reuse one authenticated connection without sending keepalives. The regular Pet check opens a fresh connection after five minutes. The watch allows five extra seconds before idle cleanup so the check can replace the connection first. The Mac closes idle connections after five minutes and ten seconds. Wi-Fi changes invalidate the watch's connection. Every question has a new ID and a fresh HEAD check. If a reused connection fails that check without a response during recording, the watch tries one fresh connection before writing any audio.

If a fresh connection times out, the next paired request can try a different IPv4 address for the same host. When the SDK returns the failed address again, the watch asks the current Wi-Fi resolver for another direct A record. It keeps the alternative in memory for at most five minutes and respects its DNS lifetime. Wi-Fi changes clear this state. With no suitable answer, the normal connection and retry schedule still apply. This never resends a request, changes the pairing or changes certificate checks.

The preparation report shows whether the retained handle passed the check (`reused`). From the start of preparation, `open_ms` measures time to the connection event (zero if absent), `head_ms` time to finish the probe and `held_ms` time to release. The `net=route` diagnostic reports only whether the watch tried an alternate address, timed out or connected.

To compare builds on hardware, use the same short question, connection, watch and warm Mac. Record `audio_ms`, `upload_bytes` and `voice_display_ms` with the successful turn counter. From release, `voice_display_ms` measures the first text frame (often the transcript) and `voice_answer_ms` the foreground reply frame while following the conversation. Zero means that reply frame has not been observed. The difference includes both Dot and transport. An accepted reply can now end the wait for its webhook acknowledgement without resending the question. For streaming, `early_bytes` counts payload written before release and `uploaded_ms` measures time from release through the final trailer. For complete uploads, subtract `ready_ms` from `uploaded_ms` for the write interval. Compare recordings of the same duration. Do not log audio or conversation contents.

The build stages a local app in a new temporary directory and prints the path. It does not install, sign with a distribution identity or launch the app. Sign `charm-network`, `charm-watch`, `charm-dot` and `charm-speech` before signing the app. Preserve the vendor signature on the separate esptool executable. Third-party notices are bundled in the app resources.

For a visual check, pass `-F <stage>/sparkle -Xlinker -rpath -Xlinker <stage>/sparkle` from the build directory to the compiler. Build `tests/Preview.swift` with all files in `Client` except `App.swift` using `swiftc -parse-as-library`. Place the compiled renderer beside a copy of the resource folders and AppIcon.icns. Pass that directory as its first argument. The renderer uses a mock store and creates no network identity or Keychain item.

### Wireless watch builds

The wireless channel is opt-in. Without `CHARM_WATCH_PUBLIC_KEY`, the app builds the original USB installer. Set it to the path of the watch verification key (65-byte uncompressed P-256 point) to build and test the migration bundle. Use a separate key from the Mac app. Never install a temporary signing identity on an owner's watch.

Before sign-in, USB inspection only checks the watch and directs the owner to connect. For a wireless update, return to the clock, choose **Update** next to StopWatch and confirm. Leave the watch powered on. It can update over Wi-Fi without a USB cable. The Mac shows **Connecting to watch**, **Updating** and **Restarting** as the watch reports its progress. **Updated** appears only after the new build starts successfully and contacts the paired Mac. If the result is uncertain, check the watch screen.

The usual Pet check runs every five minutes. Only while a signed update is available, the watch also waits for a notification over a separate authenticated connection. A notification prompts a fresh check. It carries no install permission. The Mac allows 20 seconds for delivery to the same watch, ticket and version. Lost replies can be retried within the original window. The listener retries after 2, 4 and then at most 8 seconds. Contact with the paired Mac clears this delay immediately. Earlier builds without notifications retain the periodic delivery path until updated.

If the watch was in use, return to the clock. If it needs power, charge it. After a failed transfer, you can choose **Try again** on the Mac while the watch still shows the error. Confirm the update again to start a new attempt. An expired request cannot start later on its own.

The USB helper checks the C152 layout and the rollback-capable bootloader before writing. It supports a confirmed blank device or a recognized, compatible installation with the same owner. The recognized factory image uses the original USB installer. A recognized single-slot installation with a different loader stays on USB. Occupied selector space, unreadable credentials or unverified layouts block wireless migration. A migrated watch never falls back to the single-slot writer. Do not erase a watch to bypass these checks. Keep the Mac and USB cable connected. After interruption, reconnect to the same Mac and choose recovery to restore the recorded write ranges. The installer verifies the private snapshot before writing and switches the table last.

Two 0x170000-byte applications and a private profile share the former application allocation. The profile holds the original fallback language and artwork, pairing and public verification key. Two selector sectors start at 0x9d6000. Settings, history and both Pet caches retain their original locations. Only a signed application matching the existing font can be installed over Wi-Fi. The watch checks GitHub at startup and at most twice daily in the background. A manual check is also available. It sends no pairing credentials to the release channel. At least 35% battery is required, or 15% while charging.

Increment `CHARM_WATCH_BUILD` independently of the Mac version. From the repository root, with the public font prepared, run:

```sh
pio run -e wireless
python3 tools/watch_update.py .pio/build/wireless
python3 mac/tests/watch_assets.py .pio/build/wireless
```

The last test uses disposable keys and requires Python cryptography. For authorized staging only, add `--public "$CHARM_WATCH_PUBLIC_KEY" --stage <new-directory>` to the verifier and supply the matching private PEM on stdin from the secret store. The signed C152 header covers the build, size, font and SHA-256 of the public payload. The tool never publishes. For an approved watch release, upload the immutable `c152-<build>.bin` before replacing `c152.v1` on the `watch-updates` release in this repository. Never publish a USB snapshot or personal image.

Before enabling distribution, verify on a C152 with the intended loader and release key. Compare the USB migration with each wireless entry point, including a watch-only update with the Mac off. Interrupt a download, a flash write and the first boot. Check rollback, USB recovery, all saved settings, Wi-Fi, history, Pet and pairing. Record timings separately. Host tests do not establish hardware recovery.

### Preparing a Mac distribution

Finder, the [Terminal installer](../install.sh) and Sparkle all use one versioned DMG in this repository. Finder installs in `/Applications`. Terminal uses `~/Applications` without administrator access. It checks both locations before installing, verifies the [GitHub asset digest](https://docs.github.com/en/rest/releases/releases), the Developer ID and Gatekeeper assessment of both the image and app, and checks the signed bundle ID, version and minimum OS.

#### Stage locally

Start from a clean copy of the reviewed commit with the [build dependencies](#development). Prepare the pinned font without `--sprite`. Set `CHARM_UPDATE_PUBLIC_KEY` to the base64 Sparkle public key and `CHARM_WATCH_PUBLIC_KEY` to the absolute path of the C152 public key. Use stable, separate keys. Keep private keys out of the checkout, build, environment variables and CI.

```sh
python3 -m pip install cryptography==51.0.1 ds_store==1.3.4 mac_alias==2.2.4
mac/check.sh
app=$(mac/build.sh --distribution)
stage=$(dirname "$app")
version=$(plutil -extract CFBundleShortVersionString raw -o - "$app/Contents/Info.plist")
dmg="$stage/Dot-charm-$version.dmg"
python3 mac/tests/release_metadata_test.py "$stage/sparkle/bin"
python3 mac/tests/watch_assets.py "$stage/watch-build/wireless"
```

The tests use temporary keys, a disposable home for installer tests and a separate app for Sparkle replacement and relaunch. They publish nothing. Preserve the bundle identifier and signing team. Increase the visible Mac version and integer build for each Mac release. The watch build advances independently.

#### Sign a release

For an authorized release, sign the four `charm-*` helpers and Sparkle from the inside out with Developer ID Application, hardened runtime and a secure timestamp. Sign the Installer and Downloader XPC services (preserve Downloader entitlements), Autoupdate, Updater.app, the framework and finally the host app. Keep the framework symlinks and the esptool vendor signature intact. Verify with `codesign --verify --deep --strict "$app"`.

Submit a ZIP of the app to Apple for notarization. After acceptance, staple and validate the app, then run `mac/package-dmg.sh "$app" "$dmg"`. Sign the DMG with the same Developer ID, submit it separately, staple and validate it. Check both with Gatekeeper. Do not change the DMG after this point.

Pipe the base64 Ed25519 seed from the secret store to the following command on stdin. It uses the [pinned Sparkle tools](https://sparkle-project.org/documentation/publishing/) and verifies the feed and enclosure signatures, download URL, size and application metadata.

```sh
python3 mac/release_metadata.py --app "$app" --dmg "$dmg" \
  --tools "$stage/sparkle/bin" --out "$stage/mac-updates"
```

For a watch release, [sign the watch assets](#wireless-watch-builds) from `"$stage/watch-build/wireless"`. Compare the versioned binary byte for byte with `"$app/Contents/Resources/Watch/Wireless/firmware.bin"`. Keep the stage private.

#### Publish after approval

1. Attach only the final `Dot-charm-<version>.dmg` to `mac-v<version>` at the reviewed commit. Mark that stable Mac release as Latest. Keep the two update channels below out of Latest. Keep prior versioned downloads available.
2. Verify the public `releases/latest` API response, exact download URL and SHA-256 against the staged image. Test the [Finder and Terminal paths](../README.md#getting-started) in separate clean accounts and confirm the same setup screen. Repeating the command must leave an installed copy untouched.
3. Upload the versioned watch binary on `watch-updates` before replacing `c152.v1`. Replace `appcast.xml` on `mac-updates` only after its versioned DMG is available. Download each public asset again and compare it with its staged file. Retain the previous signed manifests for recovery.
4. Check manual and background update detection, an upgrade from the previous signed Mac release when available, and [wireless watch updates](#wireless-watch-builds) on compatible hardware. Verify settings, pairing, Pet, history and both connection preferences. Remove the first-release notice from the README once the installation paths are live.
