# Dot charm for Linux

[Overview](../README.md) · [Install](#install) · [First setup](#first-setup) · [Troubleshooting](#troubleshooting)

> [!IMPORTANT]
> **Linux 0.1.1** · [Release notes](https://github.com/YusukeIt0/dot-charm/releases/tag/linux-v0.1.1)
>
> Testing has used virtual Linux environments. Physical USB setup, wireless updates and a live watch conversation still need testing on Linux. If your watch is already paired with a Mac, installing this app on a PC won’t transfer that pairing.

Your Linux computer transcribes speech locally and sends text to your Dot. Leave it **awake, online and running Dot charm**.

## What you need

Use an **x86-64 PC** with Python 3.12 or later, Bash and curl.

| Computer | Setup |
| --- | --- |
| Ubuntu 24.04 or 26.04 | Desktop or server |
| Linux Mint 22.x, Ubuntu-based | Cinnamon desktop |
| Debian 13 | Headless server |

These configurations were tested in virtual x86-64 environments. Desktop checks
used a virtual display. The Mint checks used the 22.3 Cinnamon packages and XApp
tray service on an Ubuntu 24.04 base. They did not include a full desktop login
or a physical watch.

You’ll need an **M5Stack StopWatch C152**, a USB data cable and 2.4 GHz Wi-Fi. Before buying a watch, [check your accounts](../README.md#check-your-accounts) for Tailscale and access to Dot, private tunnels and custom plugins in ChatGPT.

## Install

Run this **as your regular user** in a desktop terminal or an interactive SSH session. The installer chooses desktop mode when it detects a graphical session and server mode otherwise.

```sh
curl -qfsS https://raw.githubusercontent.com/YusukeIt0/dot-charm/main/install.sh | /bin/bash
```

To override detection on first install, replace `| /bin/bash` with `| DOT_CHARM_MODE=desktop /bin/bash` or `| DOT_CHARM_MODE=server /bin/bash`. Review any missing packages and approve their installation when prompted. Server setup and installing missing packages require access to `sudo`. Run Dot charm itself as your regular user.

- **Desktop** — If the window doesn’t open, choose **Dot charm** in the applications menu.
- **Server** — Run `~/.local/bin/dot-charm setup` in a private terminal. Open sign-in links in a trusted browser on another device.

If your shell can’t find `dot-charm`, use `~/.local/bin/dot-charm`.

## First setup

1. **Sign in to Tailscale** when prompted. Review **Enable Funnel** if asked. On a shared network, check the [Funnel permissions](https://tailscale.com/docs/features/tailscale-funnel#access-controls) with your administrator. Wait for the speech model download if needed (488 MB).
2. **Pair the watch.** Plug it into the computer running Dot charm. If you use SSH, plug it into the server. Choose **Check** to restart and inspect it. **Install firmware** replaces the factory app. Keep USB connected until startup is confirmed. Press yellow and blue together, release both, then tap **Wi-Fi** and join your network.
3. **Connect your Dot.** Follow the prompts to enter a private tunnel ID and a restricted API key with **Tunnels → Use**. In [ChatGPT plugins](https://chatgpt.com/plugins), add **Dot charm** as a custom MCP server. Select **Tunnel**, paste **only the ID** and choose **No authentication** for this private tunnel. Keep the API key out of chats and command lines.
4. **Send the connection request** from Dot charm to your usual Dot conversation. Review any permission prompt. On a server, press Enter after sending.

When you see **You’re ready**, hold blue, speak when **Listening** appears, then release. [Buttons and gestures](guide.md#buttons-and-gestures) · [Messages and pictures](guide.md#messages-and-pictures)

## Everyday use

**On a desktop**, Dot charm saves the ID and key in your keyring and starts at login. Closing the window keeps it running. Reopen it from the tray or applications menu.

**On a server**, saving the first key requires administrator approval. Dot charm encrypts the credential for this machine and starts a systemd service as your regular user at boot, even when signed out. Use `dot-charm server disable` to stop it and disable startup, or `dot-charm server enable` to restore both.

| Action | Desktop | Terminal |
| --- | --- | --- |
| Check the connection | Open Dot charm | `dot-charm status` |
| Pause until you resume | **Settings → Stop connection** | `dot-charm stop` |
| Reconnect | **Resume connection** | `dot-charm resume` |
| Check for a new Pet | **Settings → Update Pet** | `dot-charm pet` |
| Exit without changing startup preferences | **Quit Dot charm** | `dot-charm quit` |

After quitting on a server, run `dot-charm server start`. Automatic reconnection to Dot requires a successful voice-enabled reply for each new key.

## Updates and removal

**Upgrading from the 0.1.0 preview?** Choose **Settings → Update Linux app** or run `~/.local/bin/dot-charm update` as the user who installed it. The preview requires a manual check.

- **Linux app** — Starting with 0.1.1, the desktop checks GitHub Releases at startup and every 24 hours. You can also check manually in **Settings → Update Linux app**. If a check fails, it retries after 5 minutes and gradually waits longer between attempts, up to 6 hours. The home screen keeps any previous **Update available** notice until the next successful check.
  Review the current and new stable versions, then choose **Update and restart** to install. If the release changes, check again. If the latest version was selected before an interruption, choose **Resume interrupted update** and confirm in Settings.
  From a terminal, run `dot-charm update` from the same account, home and configuration directory. Updates keep your settings and respect a stopped connection. If the first installation was interrupted, the app won't start or a required package is missing, rerun the installer.
- **Watch** — When offered, choose **Update** next to StopWatch or run `dot-charm update-watch` and confirm. For USB, use **Settings → Set up or restore StopWatch** or `dot-charm usb`.
- **Remove the app** — Choose **Settings → Uninstall** or run `dot-charm uninstall` and confirm. This stops the connection and disables the Dot charm service on a server. Settings, credentials, pairing, recovery copies and watch data remain. To retire the installation, revoke the key and remove the ChatGPT plugin and Tailscale device separately. To resume after reinstalling on a server, follow the printed command.

## Troubleshooting

- **USB access denied.** Check `ls -l /dev/ttyACM*` with the watch connected. If the watch port belongs to `dialout` and you have administrator rights, run `sudo usermod -aG dialout "$(id -un)"` from your usual account. This grants [serial access](https://docs.espressif.com/projects/esp-idf/en/release-v4.4/esp32/get-started/establish-serial-connection.html) to all ports in that group. Quit Dot charm, sign out and back in, then restart Dot charm and retry setup.
- **USB write interrupted.** Reconnect the same watch to the same computer. Choose **Check**, then **Restore** if offered. Keep recovery copies private. They can contain Wi-Fi credentials and messages.
- **Saved key unavailable.** Unlock the desktop keyring and retry. To replace a missing entry, use `dot-charm dot save` on the desktop or `dot-charm server save` on the server. A restored home directory alone cannot recover the machine’s encrypted credential.
- **Setup interrupted.** Reopen the app or run `dot-charm setup`. Use `dot-charm dot prompt` to see the connection request again.
