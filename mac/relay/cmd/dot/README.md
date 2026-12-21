# Check a private dot connection

This developer command checks whether one conversation can receive a test event and send a reply back to the same Mac. It can also receive a Pet file for a local compatibility check. It never installs a Pet or changes the watch. Keep the installer free of personal artwork.

## Scope

Use a separate [OpenAI Secure MCP Tunnel](https://developers.openai.com/api/docs/guides/secure-mcp-tunnels) and a private plugin accessible only to the intended user. The command relies on that access boundary. It supports one subscription per macOS user. Never publish it, share the tunnel, or use a shared workspace. A successful reply proves a round trip to the subscriber. The protocol does not attest which dot or avatar the subscriber represents.

## Get your own connection

Every owner needs their own connection. No account ID, API key, or Pet is distributed with the project. Use the same personal account for these steps and for the dot you normally talk to.

1. Open [Platform tunnels](https://platform.openai.com/settings/organization/tunnels). Check the selected organization. Choose **Create tunnel**, name it **Dot charm**, enter a description and select only your personal organization. Leave unrelated workspaces out. Save and copy the new tunnel ID.
2. Open [API keys](https://platform.openai.com/settings/organization/api-keys) and choose **Create new secret key**. Choose **You**, your personal project and **Restricted**. In **Tunnels**, select **Read** and **Use**. Verify that only those two permissions are selected. Choose an expiration and save the secret when it appears. Use a short lifetime for testing. The key's tunnel permissions apply at the organization level. Never grant model or admin access for this check.
3. Keep the ID and key together in a secure store such as macOS Keychain. A specific password manager is optional. The secret is shown once. If it is lost or expires, issue a replacement and retire the old key. Never paste keys into ChatGPT, a shell command or an issue.
4. The [official tunnel client](https://github.com/openai/tunnel-client/releases/latest) must run on the Mac with a separate profile for this tunnel. This preview still requires a developer to build and start the diagnostic below. Do not use another application's profile. The watch's Wi-Fi and Tailscale setup are independent.
5. In [ChatGPT Plugins](https://chatgpt.com/plugins), choose **+**, **Add custom MCP server**, then **Tunnel**. Select only the new tunnel. Review the access warning and keep the plugin private. If the option is missing, check [account and workspace permissions](https://developers.openai.com/api/docs/guides/secure-mcp-tunnels) before continuing. Do not widen access to a shared workspace to make it appear.

## Run

1. From `mac/relay`, run `go build -mod=readonly -o /path/to/charm-dot ./cmd/dot`. Configure the dedicated tunnel client's stdio command as `/path/to/charm-dot serve`. Use only the runtime permissions for reading and using tunnels. Keep credentials out of arguments and logs.
2. Add the tunnel as a private plugin. Confirm the plugin lists the `charm.connection_check` event and the `confirm_charm_connection` tool. In the intended dot conversation, request a subscription to that event and ask it to call the tool once per check using the supplied request ID. For checks that request a Pet, ask the dot to use only the original sheet matching the Pet ID in its own profile. If it cannot establish the match or attach the file privately, it should report `unavailable`. A standard avatar uses `standard`. Never send a public share link.
3. Run `charm-dot check` for a connection-only check. Run `charm-dot check-pet` only to request the selected sheet. Each command replaces the previous check. Use `charm-dot status` to see the result.

| Status | Meaning |
| --- | --- |
| `unsubscribed` | No active subscription |
| `subscribed` | Callback verified, no current check |
| `awaiting_reply` | Event accepted, waiting for a reply |
| `replied_ok` | Connection-only reply received |
| `replied_standard` | Subscriber reported a standard avatar |
| `replied_unavailable` | Subscriber could not provide a verified file |
| `replied_pet` | A supported sheet was received and converted |

The [event callback](https://developers.openai.com/plugins/build/mcp-events) must use HTTPS on an OpenAI or ChatGPT domain. The optional [file parameter](https://developers.openai.com/plugins/reference) must use an HTTPS subdomain of `oaiusercontent.com` or `cdn.openai.com`. Redirects and non-public destinations are rejected. The image limit is 8 MiB. Both supported PNG and WebP sheet layouts produce the same 13-frame watch format.

## Privacy and removal

The test event contains a random request ID and a flag indicating whether to include the Pet. No conversation text, audio or watch settings leave the Mac. A local owner-only file under `~/Library/Application Support/Dot charm/Dot` holds the callback, signing material, check state and any converted pixels. It excludes the downloaded file, its URL and file metadata. Check data expires after five minutes and is removed on the next access. Subscriptions expire within 24 hours unless renewed.

To stop, unsubscribe in the original conversation, run `charm-dot disconnect` to remove the local record, then stop the dedicated tunnel client. Local removal alone does not revoke a plugin or prevent a new subscription.
