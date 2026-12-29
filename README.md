# <img src="assets/readme/icon.svg" alt="" width="40" align="top"> Dot charm

**Your Dot, small enough to carry.**

Dot charm puts [your Dot in ChatGPT](https://help.openai.com/en/articles/20001530-getting-started-with-your-dot) on a small round watch, the [M5Stack StopWatch](https://shop.m5stack.com/products/m5stack-stopwatch-dev-kit-esp32-s3). Hold a button, talk, and read the reply on the screen. Your phone can stay in your pocket.

**Works with a Mac or a Linux PC.** Leave the computer at home and take the watch with you.

<p align="center">
  <a href="https://github.com/YusukeIt0/dot-charm/releases/latest"><img src="https://img.shields.io/badge/Download%20for%20Mac-1a55d0?style=for-the-badge" alt="Download for Mac"></a>
  <a href="#on-linux"><img src="https://img.shields.io/badge/Install%20on%20Linux-1a55d0?style=for-the-badge" alt="Install on Linux"></a>
  <a href="#quickstart"><img src="https://img.shields.io/badge/Quickstart-183043?style=for-the-badge" alt="Quickstart"></a>
  <a href="docs/guide.md"><img src="https://img.shields.io/badge/User%20guide-183043?style=for-the-badge" alt="User guide"></a>
  <a href="docs/guide.md#troubleshooting"><img src="https://img.shields.io/badge/Get%20help-183043?style=for-the-badge" alt="Get help"></a>
</p>

**Nine languages on the watch, Mac and Linux:** English · 日本語 · 한국어 · 繁體中文 · 简体中文 · Français · Deutsch · Italiano · Español

https://github.com/user-attachments/assets/5db81c54-1b5a-4b18-b8a9-8050c805f5c8

## What you can do

- **Talk to your Dot.** Hold the blue button and speak. Dot charm detects your language automatically.
- **See pictures.** Ask Dot to draw something, then tap the picture for a closer look.
- **Read it again later.** Ask “What do I need to make pancakes?” at home, then check the list at the store, even without Wi-Fi.
- **Hear from Dot.** A mint ring around the clock means a new message. If the screen is off, a green light comes on.

<p align="center">
  <img src="assets/readme/conversation.svg" alt="Illustrated conversation showing the Pet listening and Dot replying to “Draw an orange” with a smiling orange" width="560">
</p>

### Your Pet comes with you

The Pet you chose for your Dot lives on the clock. Hang the watch from its strap and the screen flips to stay upright.

<p align="center">
  <img src="assets/readme/your-pet.svg" alt="Illustrated examples of the clock with three different Pets, a rabbit, a calico cat and a bird" width="760">
</p>

## How it works

<p align="center">
  <img src="assets/readme/how-it-works.svg" alt="The StopWatch sends your voice to your Mac or Linux PC. The computer sends text to your Dot. Replies travel back through the computer." width="820">
</p>

Your computer turns your voice into text and passes it to your Dot. It can stay at home while you go out. Just leave it **awake, online and running Dot charm**, and connect the watch to Wi-Fi wherever you are.

<a id="check-your-accounts"></a>

## What you need

| | |
| --- | --- |
| **Watch** | [M5Stack StopWatch (C152)](https://docs.m5stack.com/en/core/StopWatch) |
| **Computer** | One of these, kept awake and online:<br>**Mac** with Apple silicon (M1 or later) and macOS 14 or later<br>**Linux PC** with a 64-bit Intel or AMD processor and [Ubuntu, Linux Mint or Debian](docs/linux.md#what-you-need) |
| **Cable** | A USB cable that carries data. Charge-only cables won’t work. |
| **Wi-Fi** | A 2.4 GHz network. The watch can’t join 5 GHz networks. |
| **ChatGPT** | An account with [Dot](https://help.openai.com/en/articles/20001530-getting-started-with-your-dot) that can use [private tunnels](https://developers.openai.com/api/docs/guides/secure-mcp-tunnels) and custom plugins. Check this before buying a watch. |
| **Tailscale** | An account. It lets the watch reach your computer from outside. You can create one during setup. |

You don’t need a phone app.

<a id="getting-started"></a>

## Quickstart

<p align="center">
  <img src="assets/readme/quickstart.svg" alt="Four steps: install Dot charm on your Mac or Linux PC, connect your watch with a USB cable and then Wi-Fi, connect your Dot on the computer and in ChatGPT, then hold blue and say hello." width="880">
</p>

Only the installation differs between Mac and Linux. After that, the app guides you through the same steps.

### 1. Set up your computer

#### On a Mac

1. **[Download Dot charm](https://github.com/YusukeIt0/dot-charm/releases/latest)** and open the downloaded file.
2. Drag **Dot charm** to **Applications**, then open it.

<details>
<summary>Prefer Terminal?</summary>

This command installs the same app in `~/Applications` and opens it. It won’t replace a copy you already have.

```sh
curl -qfsS https://raw.githubusercontent.com/YusukeIt0/dot-charm/main/install.sh | /bin/bash
```

</details>

#### On Linux

1. Open a terminal and paste this command. If it asks to install missing packages, review and approve them.

   ```sh
   curl -qfsS https://raw.githubusercontent.com/YusukeIt0/dot-charm/main/install.sh | /bin/bash
   ```

2. If the window doesn’t open, choose **Dot charm** in your applications menu.

No desktop on your Linux computer? [Set it up as a server](docs/linux.md#install).

> [!NOTE]
> The Linux version is new. So far it has been tested in virtual environments. USB setup, wireless updates and conversations with a real watch haven’t been tested on Linux yet.

#### Then, on either one

1. Sign in to **Tailscale** when the app asks. If it asks for permission, review it and choose **Enable Funnel**. This lets the watch reach your computer from outside.
2. Wait while the app prepares speech recognition (a download of up to 488 MB).

**Help with this step:** [Mac](mac/README.md#set-up) · [Linux](docs/linux.md#first-setup) · **Already installed?** [Mac](docs/guide.md#updates) · [Linux](docs/linux.md#updates-and-removal)

### 2. Connect your watch

> [!IMPORTANT]
> This replaces the app that came with the watch.

1. Connect the watch to your computer with the USB cable. Choose **Check**, then **Install firmware**.
2. Keep the cable connected until the app says the watch has started.
3. On the watch, press **yellow and blue together** and release. Tap **Wi-Fi**, choose your network and tap **Join**.
4. Back on the computer, choose **Next**.

**Help with this step:** [Mac](mac/README.md#set-up-the-stopwatch-over-usb) · [Linux](docs/linux.md#first-setup) · [USB access on Linux](docs/linux.md#troubleshooting)

### 3. Connect your Dot

1. Follow the app to create a **tunnel** and an **API key** on the OpenAI website, then paste both into the app. They give your computer a private connection to your Dot.
2. In ChatGPT, add **Dot charm** as a plugin. The app shows you what to choose.
3. Copy the request from the app and send it to your usual Dot. When Dot replies, choose **Get started**.

**Help with this step:** [Mac](mac/README.md#save-your-dot-settings) · [Linux](docs/linux.md#first-setup)

### 4. Say hello

1. If the watch screen is dark, press any button once to wake it, then release.
2. Hold the **blue** button. When **Listening** appears, speak.
3. Release to send. Dot’s reply appears on the watch.

Your Pet may take up to ten minutes to appear the first time.

<a id="user-guide"></a>
<a id="update-over-wi-fi"></a>

## Everyday use

<p align="center">
  <img src="assets/readme/buttons.svg" alt="Yellow, upper left: back to the clock, or cancel while talking. Blue, upper right: hold to talk, or press briefly to open or close the conversation. Red, lower left: screen off, or double-press to power off. Yellow and blue together: settings." width="820">
</p>

If the screen is dark, press any button once to wake it.

**More in the user guide:** [Messages and pictures](docs/guide.md#messages-and-pictures) · [Your Pet](docs/guide.md#your-pet) · [Settings](docs/guide.md#settings) · [Battery life](docs/guide.md#battery-life) · [Updates](docs/guide.md#updates) · [Troubleshooting](docs/guide.md#troubleshooting)

**Using Linux?** The [Linux guide](docs/linux.md) covers everyday commands, updates and troubleshooting.

## Privacy

- **Your voice stays between your watch and computer.** The computer turns it into text and doesn’t save the recording. Only the text goes to your Dot in ChatGPT.
- **The developer runs no server in between.** Messages travel through your own Tailscale and OpenAI accounts.
- **Keep the watch with you.** Anyone holding it can read messages and talk to your Dot.

[More about privacy](docs/guide.md#privacy)

## Development

[Development guide](docs/development.md) · [Dot charm for Mac](mac/README.md) · [Dot charm for Linux](linux/README.md) · [Report a problem](https://github.com/YusukeIt0/dot-charm/issues)

## License

Dot charm’s original code and documentation are licensed under the [Apache License, Version 2.0](LICENSE). [Third-party licenses](docs/development.md#license)
