# <img src="assets/readme/icon.svg" alt="" width="40" align="top"> Dot charm

**Your Dot, small enough to carry.**

Dot charm brings [your Dot in ChatGPT](https://help.openai.com/en/articles/20001530-getting-started-with-your-dot) to a round [M5Stack StopWatch](https://shop.m5stack.com/products/m5stack-stopwatch-dev-kit-esp32-s3). Your Pet greets you on the clock. Hold the blue button to talk to the same Dot you already know, then read the reply right on the charm.

<p align="center">
  <a href="#how-it-works">How it works</a> ·
  <a href="#what-you-need">What you need</a> ·
  <a href="docs/guide.md">User guide</a>
</p>

<p align="center">
  <img src="assets/readme/your-pet.svg" alt="Three illustrated StopWatches with a rabbit, a calico cat and a little bird on their clocks" width="880">
  <br><strong>Your own Pet, right on the clock.</strong>
  <br>Illustrated examples. Your charm shows the animated Pet from the Dot you connect.
</p>

> **Coming soon** — We’re preparing the first public version of Dot charm. We’re still deciding how to distribute it and will share instructions here when it’s ready.

## Talk to Dot

If the screen is dark, press and release any button to wake it first.

1. **Ask.** Hold blue, wait for **Listening**, then speak. Release to send.
2. **Read.** Your words appear first, followed by Dot’s reply. Tap a picture to enlarge it and tap again to go back.
3. **Come back later.** Press yellow to return to the clock. A mint ring means there’s a new message. Press blue briefly to read it.

<p align="center">
  <img src="assets/readme/conversation.svg" alt="Illustrated example of the listening screen and the conversation after you ask Dot to draw an orange. A smiling orange appears under Dot’s reply." width="760">
</p>

When the screen is off, a green light lets you know a message arrived. You can also [turn vibration on or off](docs/guide.md#display-and-notifications). Offline, you can still see your Pet, read saved messages and open up to [four recent pictures](docs/guide.md#pictures-in-replies).

## How it works

<p align="center">
  <img src="assets/readme/how-it-works.svg" alt="The StopWatch sends your voice to your Mac. Your Mac sends text to your Dot. Replies travel back through the Mac." width="820">
</p>

Your Mac transcribes your voice locally and sends the text to Dot. Dot charm doesn’t save recordings. Anyone holding the watch can read saved messages and talk to your Dot. [Privacy and storage](docs/guide.md#privacy)

**You can leave your Mac at home.** Keep it awake, online and running Dot charm. The watch can use a different Wi-Fi network as long as it has internet access. You don’t need a phone app or glasses.

## What you need

- **[M5Stack StopWatch (C152)](https://shop.m5stack.com/products/m5stack-stopwatch-dev-kit-esp32-s3)**, a USB data cable for setup and 2.4 GHz Wi-Fi. Installation replaces the factory watch app. [Hardware details](https://docs.m5stack.com/en/core/StopWatch)
- **An Apple silicon Mac** running macOS 14 or later. You’ll also need a Tailscale account. The [Mac app](mac/README.md#set-up) helps you set up [Tailscale Funnel](https://tailscale.com/docs/features/tailscale-funnel) so the watch can reach your Mac.
- **Your Dot in ChatGPT** with access to [private OpenAI tunnels](https://developers.openai.com/api/docs/guides/secure-mcp-tunnels) and [custom plugins](mac/README.md#connect-to-dot). A [Pet](docs/guide.md#your-pet) is optional.

<details>
<summary>How much battery did the prototype use in four hours?</summary>

The screen turns off after one minute by default. We ran three four-hour tests on the same StopWatch with Wi-Fi connected (Watch 22 test builds).

| Screen | Checking for messages | Estimated charge at start → after 4 hours |
| --- | --- | --- |
| Always on | On | 100% → 38% |
| Off after 1 minute | On | 100% → 46% |
| Off after 1 minute | Off for testing | 96% → 41% |

These voltage estimates can’t predict total battery life. The last two runs started at different voltages. Over comparable periods we couldn’t measure a clear benefit from disabling message checks. [Display tests](https://github.com/YusukeIt0/dot-charm/issues/110) · [Message tests](https://github.com/YusukeIt0/dot-charm/issues/92)

</details>

## Guides and development

Already testing the preview? Start with [first setup](docs/guide.md#first-setup), [watch controls](docs/guide.md#controls) or [troubleshooting](docs/guide.md#troubleshooting).

To contribute, see the [development guide](docs/development.md) or [open an issue](https://github.com/YusukeIt0/dot-charm/issues). Keep private messages, Pet files and device backups out of public reports.

[Apache License 2.0](LICENSE) · [Third-party licenses](docs/development.md#license)
