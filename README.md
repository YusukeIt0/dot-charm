# <img src="assets/readme/icon.svg" alt="" width="40" align="top"> Dot charm

**Your Dot, small enough to carry.**

Dot charm brings [your Dot in ChatGPT](https://help.openai.com/en/articles/20001530-getting-started-with-your-dot) to an [M5Stack StopWatch](https://shop.m5stack.com/products/m5stack-stopwatch-dev-kit-esp32-s3). Talk to Dot and read replies on the round screen without taking out your phone.

**Available in 9 languages on both the watch and Mac.**

English · 日本語 · 한국어 · 繁體中文 · 简体中文 · Français · Deutsch · Italiano · Español

Voice input automatically detects the language you speak.

[Getting started](#getting-started) · [User guide](#user-guide)

https://github.com/user-attachments/assets/5db81c54-1b5a-4b18-b8a9-8050c805f5c8

## Your Pet comes with you

The Pet you chose for your Dot comes to life on the clock. Hang the charm from its strap and the screen flips to stay upright.

<p align="center">
  <img src="assets/readme/your-pet.svg" alt="Illustrated examples of the clock with three different Pets, a rabbit, a calico cat and a bird" width="760">
</p>

## Talk to Dot

Before heading out, ask Dot, “What do I need to make pancakes?” At the store, you can check the list on your charm even without Wi-Fi.

Pictures appear right in the conversation. Tap one for a closer look.

<p align="center">
  <img src="assets/readme/conversation.svg" alt="Illustrated conversation showing the Pet listening and Dot replying to “Draw an orange” with a smiling orange" width="560">
</p>

**New messages.** A mint ring around the clock means you have unread messages. If the screen is off, a green light comes on.

**Your Mac can stay home.** Keep it awake and online with Dot charm running. You can talk to Dot from another Wi-Fi network.

## Getting started

You’ll need an Apple silicon Mac with macOS 14 or later, an [M5Stack StopWatch (C152)](https://docs.m5stack.com/en/core/StopWatch), a USB data cable and 2.4 GHz Wi-Fi. Check the [account requirements](#check-your-accounts) before you start.

**First public release pending.** Both installation options below need the first signed DMG on [GitHub Releases](https://github.com/YusukeIt0/dot-charm/releases).

**In Finder**, open the DMG from the [latest release](https://github.com/YusukeIt0/dot-charm/releases/latest), drag **Dot charm** to **Applications**, then open it.

**Or paste one command into Terminal.** The [installer](install.sh) verifies the same DMG, installs Dot charm in `~/Applications` and opens it.

```sh
curl -qfsS https://raw.githubusercontent.com/YusukeIt0/dot-charm/main/install.sh | /bin/bash
```

Continue with [first setup](#check-your-accounts). Installing the Mac app leaves the watch untouched. The USB step replaces the factory watch app.

**Already installed?** The command leaves existing copies in place. Use [Settings → Update Mac app](mac/README.md#update-the-mac-app). If your preview has no update option, quit Dot charm and replace just the app in its current folder with the copy from the DMG. Your settings and watch pairing stay in place.

## User guide

<details>
<summary><strong>First setup</strong></summary>

### Check your accounts

- **A Tailscale account.** The [Mac app](mac/README.md#set-up) helps you set up [Tailscale Funnel](https://tailscale.com/docs/features/tailscale-funnel) so the watch can reach your Mac.
- **Your Dot in ChatGPT** with access to [private OpenAI tunnels](https://developers.openai.com/api/docs/guides/secure-mcp-tunnels) and [custom plugins](mac/README.md#connect-to-dot). A Pet is optional.

### Connect your watch

1. **On your Mac**, open Dot charm and follow [Mac setup](mac/README.md#set-up). The app prepares its own network connection and downloads the speech model if needed.
2. **Connect one M5Stack StopWatch C152** with a USB data cable. Follow [Set up the StopWatch over USB](mac/README.md#set-up-the-stopwatch-over-usb). Installation replaces the factory watch app and pairs the watch with your Mac. Leave the cable connected until the app confirms startup.
3. **On the watch**, press yellow and blue together, release both, then tap **Wi-Fi**. Choose a 2.4 GHz network, enter the password if prompted and tap **Join**. Look for **Connected**.
4. **Back on your Mac**, [save your Dot settings](mac/README.md#save-your-dot-settings) and [connect your usual Dot in ChatGPT](mac/README.md#connect-to-dot). Check that the Mac shows **Connected to Dot**.

Keep your Mac awake, online and running Dot charm. You can close its window and leave it at home. The watch can use a different Wi-Fi network with internet access. You don’t need a phone app or glasses.

[Ask your first question](#ask-by-voice)

</details>

<details>
<summary><strong>Buttons and gestures</strong></summary>

| To do this | Use |
| --- | --- |
| Wake the screen | Press and release any button once |
| Turn off just the screen | Press red once |
| Power off the watch | Double-press red |
| Return to the clock | Press yellow |
| Switch between the clock and conversation | Press blue briefly |
| Talk | Hold blue until **Listening** appears, speak, then release |
| Open settings | Press yellow and blue together, then release both |
| Read older or newer messages | Drag down or up in the conversation |
| Change pages | Swipe left for the next page, right for the previous one, or tap an arrow |

When the screen is dark, the first button press only wakes it. On the clock, your Pet gives a brief greeting. Release the button before trying the next action. Touch is ignored until the screen wakes.

### Reading the clock

Your Pet appears with the local date, day and time. A slash through the Wi-Fi icon means the watch is offline. The battery icon estimates remaining charge. It turns red below 20%, shows a lightning bolt while charging and displays a dash when a reading is unavailable.

Hang the watch from its strap or turn it upright. Tilt it roughly 25° or more from flat and hold it steady for about a third of a second. The screen and touch controls turn together by 180°. The buttons keep their functions. Laying the watch flat or on its side keeps the last orientation. Rotation pauses while you touch the screen, press a button, use the microphone or calibrate touch.

### Ask by voice

If the screen is dark, press and release any button to wake it first.

1. Hold the **blue** button by itself. Wait for **Listening**.
2. Ask one question. The shrinking mint ring shows how much of the 30 seconds is left.
3. Release blue to send. Check the words on the screen in case the transcription missed something. Three moving dots give way to Dot’s reply.

**To cancel**, press yellow while still holding blue. If you cancel or reach 30 seconds, both devices discard the recording without transcribing it. Tapping the screen never starts recording.

<p align="center">
  <img src="assets/readme/how-it-works.svg" alt="The StopWatch sends your voice to your Mac. Your Mac sends text to your Dot. Replies travel back through the Mac." width="820">
</p>

While you hold blue, audio can already reach the paired Mac. After you release it, the Mac uses Whisper small to transcribe your speech locally and sends the text to the Dot you connected. Audio stays between the watch and Mac. Dot charm does not save audio files.

</details>

<details>
<summary><strong>Messages and pictures</strong></summary>

**A mint ring around the clock means you have unread messages.** Press blue briefly to open the conversation. The ring clears when you reach the latest message. A follow-up quotes the original question. A message from Dot can also arrive on its own. Receiving either leaves the microphone off.

The conversation opens at the latest exchange. When you’re following a spoken question, a long answer starts at its first line. Drag down for older messages or up to return to recent ones. Lift your finger to let the conversation coast, or touch it again to stop. A thin line on the right shows your position.

A new watch starts empty. The watch saves completed exchanges and incoming messages locally. Shorter messages leave room for more history. When space runs low, the oldest complete entries make way for new ones. [How the watch stores history](docs/development.md#conversation-storage)

### Pictures in replies

Ask Dot for a picture. A small ring spins under the reply while the picture loads. **Tap the picture to enlarge it. Tap anywhere to return to the same place.** Dragging across a picture still scrolls the conversation. Pictures can also arrive in follow-ups.

The watch keeps up to four recent pictures with their messages for offline viewing, including after a restart or update. New text alone won't push a picture out while its message remains in history. Only pictures saved for the current pairing appear. After a restart the saved copy can show less detail.

If a picture fails to download or save, you can still read the text. An unsaved picture can disappear on restart. Updating cannot recover pictures that were already lost.

### Color emoji

The watch saves the text first. For an emoji it needs, it asks the paired Mac for just that sequence. The Mac renders it with its system emoji font. No extra font or account is needed.

Cached emoji work offline. A square can mean the image is missing or the Mac's system version doesn't support it. The watch can keep up to 320 distinct emoji images for the current pairing. When all slots are needed by saved messages, additional images may need the Mac again after a restart. The text stays on the watch.

</details>

<details>
<summary><strong>Your Pet</strong></summary>

During setup, Dot charm asks the Dot you connected for its Pet. A custom Pet is optional. Once the watch is online and its clock is set, it retrieves the image automatically. Keep the Mac app running. The first connection can take up to ten minutes. The Mac confirms delivery when the watch checks back with the saved image.

Change the Pet in your connected Dot first. Once 30 minutes have passed since connection or the last check, the Mac asks for the current Pet after the next voice answer. If Dot can verify and share it, the watch normally picks it up within five minutes of the Mac receiving it. To check sooner or if the face hasn't changed, use **Settings → Update Pet → Update Pet** on the Mac. The watch keeps its last good face offline. [Pet update details](mac/README.md#update-pet)

</details>

<details>
<summary><strong>Settings</strong></summary>

[Wi-Fi](#wi-fi) · [Display and notifications](#display-and-notifications) · [Date and time](#date-and-time) · [Language](#language)

Press **yellow and blue together**, then release both to open settings. Either button can go down first if the presses overlap within 150 ms. Swiping down does not open settings.

| Page | Options |
| --- | --- |
| 1 | **Wi-Fi**, **Display**, **Update** on watches set up for wireless updates |
| 2 | **Date & time**, **Language**, **Vibration** |

Where you see page arrows, you can also swipe across a row or switch without selecting it. Settings and Language stop at the first and last pages. Wi-Fi, region and city lists wrap around.

### Display and notifications

- **Display → Auto-off** offers **30 sec**, **1 min** (default), **3 min** and **Never**. A short press of red still works with **Never**. The screen stays on during voice input, sending, waiting for a reply, touch calibration and installation.
- **Display → Text size** offers **Small** (26 px), **Medium** (30 px, default) and **Large** (34 px).
- **Vibration** is on by default. The watch vibrates twice when it saves a new message or follow-up. Tap anywhere on the row and lift your finger to toggle it. The unread ring works even with vibration off.

The watch remembers your choices after a restart or update. [See the battery tests](#battery-tests).

| Green light | What it means |
| --- | --- |
| Screen off, light on | A message arrived. Press any button to wake the screen and clear the light. Your place is preserved, even in an enlarged picture. |
| Screen on, steady light during a question | Listening |
| Screen on, gently pulsing during a question | Sending or waiting for a reply |

Waking the screen leaves the unread ring in place until you view the latest message. The light goes out when a voice exchange ends. The watch also has its own power and download signals.

### Wi-Fi

Open **Settings → Wi-Fi**. The row in Settings shows the current network or connection state. Long names end in an ellipsis. The list shows saved networks in range first, followed by up to 36 other names from a passive scan. Green marks the current connection. Saved networks out of range appear in gray at the end.

- **Find a network.** Swipe or use the arrows to move three names at a time. Tap **Rescan** to refresh, even while connected.
- **Join a network.** Select it and tap **Join**. A new open network also needs an explicit tap on **Join**. Personal WPA2/WPA3 passwords must contain 8–63 printable ASCII characters. Browser sign-in and enterprise credentials are unsupported in the preview.
- **Switch networks.** Choose a known network and tap **Join**. If its password changed, tap **Password** to replace it.
- **Forget a network.** Select it, tap **Forget** and confirm. This works even when it's out of range. Removing a different network leaves your current connection alone.

#### Entering a password

Touch a character to preview it above the seven-column keyboard. Slide to correct the selection, then lift to enter it. Slide outside the grid before lifting to cancel. The upper left arrow returns to the network list.

The bottom row responds as soon as you touch it. **ABC** changes case, **123** shows numbers and **#+=** shows more symbols. Use **abc** to return to letters. The delete key removes one character. Hold the eye to reveal the end of the password. Tap **Join** when done.

#### Reconnecting

The watch remembers up to ten networks and their passwords. At startup or after losing a connection, it tries compatible networks in range, starting with the most recently used. It keeps a working connection when another saved network returns. A new password or priority takes effect only after a successful connection with a fresh IP address. Joining an eleventh network replaces the least recently used one.

### Date and time

Open **Settings → Date & time**. **Automatic** is on by default. The watch shows local time, date and city, and keeps time offline while powered.

If roaming or a VPN puts you in the wrong time zone, turn off **Automatic** and tap **City**. The three shortcuts include your current selection. Tap the ellipsis to see all cities by region or to select UTC. Names use local translations when available. Changing cities adjusts local time and date while preserving UTC.

To set **Date** or **Time** manually, choose a city first if needed, use the arrows and tap **Done**. **Back** discards the edit. The watch accepts years from 2025 through 2037. During daylight saving changes it rejects skipped times and uses the current offset for repeated times when possible. Turn **Automatic** back on to resume both updates. The current clock stays in place until a new reading arrives.

With **Automatic** on, the watch requests UTC from [Google Public NTP](https://developers.google.com/time/faq) and the time zone over HTTPS from [Time.Now](https://time.now). The time zone service sees your public IP address. Neither service receives Wi-Fi credentials, a list of access points, coordinates or audio from the watch. Checks run after reconnection and every six hours. A failed check retries after five minutes.

### Language

A new USB installation uses your Mac’s first preferred language, or English if that language is unsupported. **Language** offers English, Japanese, Korean, Traditional Chinese, Simplified Chinese, French, German, Italian and Spanish. In **Language** or **Text size**, tap an option to save or **Back** to leave without changing it. Updates keep the watch's current language.

</details>

<details>
<summary><strong>Battery life</strong></summary>

### Battery tests

The screen turns off after one minute by default. The table shows estimated charge at the start and after four hours on the same StopWatch with Wi-Fi connected (Watch 22 test builds).

| Screen | Message checks | Charge estimate |
| --- | --- | --- |
| Always on | On | 100% → 38% |
| Off after 1 minute | On | 100% → 46% |
| Off after 1 minute | Off for testing | 96% → 41% |

These voltage estimates can’t predict total battery life. The last two runs started at different voltages. Over comparable periods we couldn’t measure a clear benefit from disabling message checks. [Display tests](https://github.com/YusukeIt0/dot-charm/issues/110) · [Message tests](https://github.com/YusukeIt0/dot-charm/issues/92)

</details>

<details>
<summary><strong>Updates</strong></summary>

Use the [Mac app and a USB cable](mac/README.md#set-up-the-stopwatch-over-usb) for the standard preview. [Mac app updates](mac/README.md#update-the-mac-app) are separate.

### Update over Wi-Fi

Wireless updates require a compatible USB installation and a signed watch release. If your watch supports them, charge it, connect to Wi-Fi or a hotspot and keep it powered through restart.

- **From the watch**, open **Settings → Update** and tap **Update now**. The watch can check and install on its own, even with the Mac off.
- **From the paired Mac**, return the watch to the clock, click **Update** next to StopWatch and confirm. You can follow progress on the watch without a cable. If the Mac loses contact, check the watch. If prompted to retry, check Wi-Fi and confirm again.

</details>

<details>
<summary><strong>Troubleshooting</strong></summary>

| If you see this | Try this |
| --- | --- |
| **Could not send** | Check the conversation before repeating a request. Delivery is uncertain and the watch does not resend the recording. Check Wi-Fi and [the Mac connection](mac/README.md#after-setup). |
| **Scan failed** | Saved Wi-Fi networks remain available. Tap **Rescan** to try again. |
| Replies contain only text | Update the Mac app and watch, then [refresh the Dot charm tools](mac/README.md#connect-to-dot) if needed. ChatGPT may ask for permission before sending a picture. |
| An emoji is missing | Update the watch and Mac in either order, then reconnect the watch. Existing text is preserved. |
| Taps consistently land in the wrong place | Open Settings and hold its heading for one second. Tap the centers of the four dots in order. Consistent readings save the correction and return to the clock. Otherwise the check repeats. Yellow cancels without changing calibration. Keyboard coordinates are never logged. |
| USB installation stopped midway | Reconnect the same watch to the same Mac. Choose **Check**, then **Restore**. [USB recovery](mac/README.md#set-up-the-stopwatch-over-usb) |

</details>

<details>
<summary><strong>Privacy</strong></summary>

Anyone holding an unlocked watch can read messages, view pictures and speak to your Dot. ChatGPT may retain the conversation. Stop the connection or quit Dot charm on the Mac to stop sharing.

Removing a network or an older exchange does not guarantee physical erasure from flash. Someone with physical access could read credentials on a watch without flash encryption. Keep USB recovery copies private. They can contain Wi-Fi credentials, messages, artwork and pictures, even after a picture leaves the conversation. [Mac privacy and recovery](mac/README.md#privacy-and-recovery)

</details>

## Development

[Development guide](docs/development.md) · [Dot charm for Mac](mac/README.md)

## License

Dot charm’s original code and documentation are licensed under the [Apache License, Version 2.0](LICENSE). [Third-party licenses](docs/development.md#license)
