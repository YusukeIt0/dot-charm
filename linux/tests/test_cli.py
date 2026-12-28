"""No real service, USB device, credentials or terminal are used."""
from contextlib import redirect_stderr, redirect_stdout
import getpass
from io import StringIO
import os
from pathlib import Path
import unittest
from unittest.mock import call, Mock, patch

from dotcharm.cli import main
from dotcharm.paths import Layout
from dotcharm.protocol import Error

PAIR = {"tunnelID": "tunnel_" + "t" * 20, "apiKey": "sk-" + "k" * 30}
LOGIN = "https://login.tailscale.com/a/fixture"


def status(**changes):
    initial = dict(language="en", server=False, stopped=False, autoDot=False, saved=False,
                   state="ready", percent=0, usb="detected", watch="unknown", offer=0,
                   watchUpdate="", pet="", paired=False, dot="idle", sync="confirm", error="")
    return initial | changes


class Terminal(unittest.TestCase):
    def invoke(self, args, results=(), inputs=(), secrets=(), tty=True, code=0, server=None):
        root = Path(__file__).resolve().parents[1]
        client = Mock(layout=Layout(root, root, root))
        client.server_recovery.return_value = dict(server=True, paired=True, saved=True, language="en")
        client.request.side_effect = results
        client.server.side_effect = server
        output = StringIO()
        output.isatty = lambda: tty
        with (redirect_stdout(output), redirect_stderr(output),
              patch.dict(os.environ, {"LANGUAGE": "en"}),
              patch("sys.stdin.isatty", return_value=tty),
              patch("builtins.input", side_effect=inputs),
              patch("getpass.getpass", side_effect=secrets),
              patch("time.sleep")):
            result = main(client, args)
        self.output = output.getvalue()
        self.assertNotIn(PAIR["apiKey"], self.output)
        if args != ["dot", "id"] or not tty:
            self.assertNotIn(PAIR["tunnelID"], self.output)
        if args not in (["login"], ["setup"]) or not tty:
            self.assertNotIn(LOGIN, self.output)
        self.assertEqual(result, code, self.output)
        return client

    def test_no_secrets_or_hardware_requests_in_status(self):
        client = self.invoke(["status"], [status(link=LOGIN, language="ja", **PAIR)], tty=False)
        client.request.assert_called_once_with("status")
        self.assertIn("Dotに未接続", self.output)
        self.invoke(["status"], [Error(PAIR["apiKey"])], tty=False, code=1)

    def test_private_operations_need_a_terminal(self):
        for args in (["setup"], ["login"], ["dot", "id"], ["dot", "save"],
                     ["usb"], ["server", "save"], ["update-watch"]):
            client = self.invoke(args, tty=False, code=1)
            self.assertIn("interactive terminal", self.output)
            client.request.assert_not_called()
            client.server.assert_not_called()
        for args in (["dot", "save", PAIR["apiKey"]], ["usb", "install"],
                     ["server", "save", PAIR["tunnelID"]], ["usb detect"]):
            client = self.invoke(args, code=2)
            client.request.assert_not_called()

    def test_first_setup_waits_for_real_confirmation(self):
        client = self.invoke(["setup"], [
            status(state="idle"), status(state="checking"), status(state="signin"),
            status(state="signin", link=LOGIN), status(state="preparing", percent=35), status(),
            status(), status(usb="inspecting"), status(usb="install"),
            status(usb="writing"), status(usb="installed", paired=True),
            status(dot="starting"), status(dot="plugin"), status(dot="waiting"),
            status(dot="confirmed", autoDot=True),
        ], ["y", "", "y", "y", "", ""], PAIR.values())
        self.assertIn(LOGIN, self.output)
        self.assertIn("35%", self.output)
        self.assertIn("accept_messages=true", self.output)
        self.assertIn("You’re ready", self.output)
        self.assertEqual([c.kwargs["action"] for c in client.request.call_args_list
                          if c.args[0] == "usb"], ["detect", "inspect", "install"])
        self.assertIn(call("dot-save", pair=PAIR, replacing=False), client.request.call_args_list)
        client.server.assert_not_called()

    def test_resume_skips_usb_and_credentials(self):
        client = self.invoke(["setup"], [status(paired=True, saved=True), status(dot="waiting"),
                                         status(dot="confirmed")], [""])
        self.assertEqual(client.request.call_args_list, [call("status"), call("dot-connect"),
                                                         call("status")])
        client = self.invoke(["setup"], [status(stopped=True)], [""], code=1)
        client.request.assert_called_once_with("status")

    def test_retry_after_unlock_uses_existing_entry(self):
        initial = status(paired=True, saved=True, autoDot=True, dot="failed", error="storage")
        client = self.invoke(["setup"], [initial, status(dot="confirmed")])
        self.assertEqual(client.request.call_args_list, [call("status"), call("dot-connect")])
        client = self.invoke(["setup"], [initial, Error("storage")], [""], code=1)
        self.assertEqual(client.request.call_args_list[-1], call("dot-connect"))

    def test_renewal_skips_plugin_creation(self):
        self.invoke(["setup"], [status(paired=True, saved=True, autoDot=True, dot="plugin"),
                                status(dot="confirmed")], [""])
        self.assertNotIn("https://chatgpt.com/plugins", self.output)
        self.assertIn("Subscribe to charm.connection_check", self.output)

    def test_missing_voice_consent_requires_explicit_reconnect(self):
        client = self.invoke(["setup"], [status(paired=True, saved=True, dot="enableVoice"),
                                         status(dot="keyRejected")], ["", ""], code=1)
        self.assertEqual(client.request.call_args_list[-1], call("dot-connect"))
        self.assertIn("rejected", self.output)
        self.assertNotIn("You’re ready", self.output)

    def test_declining_a_write_clears_the_offer(self):
        for response, expected in [("", 1), (EOFError(), 130), (KeyboardInterrupt(), 130)]:
            client = self.invoke(["usb"], [status(), status(), status(usb="blank"), status()],
                                 ["y", response], code=expected)
            self.assertEqual(client.request.call_args_list[-1], call("usb", action="cancel"))
            self.assertIn("C152", self.output)

    def test_inspection_retry_with_unchanged_device(self):
        from dotcharm.cli.setup import usb
        from dotcharm.host.usb import Watch
        from dotcharm.i18n import catalog
        root = Path(__file__).resolve().parents[1]
        layout = Layout(root, root, root)
        watch = Watch(layout)
        device = dict(State="detected", Port="/dev/ttyACM0", Selection="e"*64)
        results = iter([dict(State="usbRetry"), dict(State="current", Selection="a"*64)])

        def exchange(layout, **request):
            return device if request["Action"] == "detect" else next(results)

        def request(op, action):
            return status(usb=watch.detect() if action == "detect" else watch.perform(action, "en", True))

        client = Mock()
        client.request.side_effect = request
        with (patch("dotcharm.host.usb._exchange", exchange), patch("time.sleep"),
              patch("dotcharm.cli.setup.terminal"), patch("builtins.input", side_effect=["y", "y"]),
              redirect_stdout(StringIO())):
            self.assertEqual(usb(client, catalog(layout, "en"))["usb"], "usbRetry")
            self.assertEqual(usb(client, catalog(layout, "en"))["usb"], "current")

    def test_offline_recovery_never_connects(self):
        client = self.invoke(["usb"], [status(state="offline"), status(), status(usb="recover"),
                                       status(usb="restoring"), status(usb="restored")], ["y", "yes"])
        self.assertIn(call("usb", action="recover"), client.request.call_args_list)
        self.assertNotIn(call("connect"), client.request.call_args_list)

    def test_server_saves_and_reconnects_only_after_restart(self):
        initial = status(paired=True, saved=True, server=True)
        client = self.invoke(["server", "save"], [initial, status(state="checking"), initial,
                                                   status(dot="starting")], ["y"], PAIR.values())
        self.assertIn("encrypted", self.output)
        client.server.assert_called_once_with("save", pair=PAIR, replacing=True)
        self.assertEqual(client.request.call_args_list[-1], call("dot-connect"))
        client = self.invoke(["server", "save"], [initial], [""], code=1)
        client.server.assert_not_called()
        for action in ("enable", "disable", "start", "stop"):
            client = self.invoke(["server", action])
            client.server.assert_called_once_with(action)
            client.request.assert_not_called()

    def test_interrupted_first_enrollment_requires_a_new_confirmation(self):
        initial = status(paired=True, saved=False, server=True, stopped=True, state="idle")
        for response in ("", "y"):
            client = self.invoke(["server", "save"], [initial, initial], [response], PAIR.values(),
                                 code=0 if response else 1, server=[Error("confirm"), None])
            calls = [call("save", pair=PAIR, replacing=False)]
            if response:
                calls.append(call("save", pair=PAIR, replacing=True))
            self.assertEqual(client.server.call_args_list, calls)

    def test_explicit_reenrollment_when_systemd_cannot_start(self):
        initial = status(server=True, saved=True, stopped=True, paired=True, state="idle")
        client = self.invoke(["server", "save"], [Error("service"), initial], ["y"], PAIR.values())
        client.server_recovery.assert_called_once_with()
        client.server.assert_called_once_with("save", pair=PAIR, replacing=True)
        client = self.invoke(["server", "save"], [Error("service")], [""], code=1)
        client.server.assert_not_called()

    def test_unsafe_input_fails_before_saving(self):
        for values in ([getpass.GetPassWarning()], ["invalid"],
                       [PAIR["tunnelID"], "sk-admin-" + "k" * 20]):
            client = self.invoke(["dot", "save"], [status(paired=True)], secrets=values, code=1)
            client.request.assert_called_once_with("status")

    def test_login_rejects_untrusted_links_and_id_is_explicit(self):
        self.invoke(["login"], [status(), status(state="signin", link="https://example.org")], code=1)
        self.assertNotIn("example.org", self.output)
        self.invoke(["dot", "id"], [status(), status(**PAIR)])
        self.assertEqual(self.output.strip(), PAIR["tunnelID"])

    def test_confirmed_build_and_pet_sync(self):
        client = self.invoke(["update-watch"], [status(offer=123, watch="recent"),
                             status(watchUpdate="watchConnecting"), status(watchUpdate="watchUpdated")],
                             ["y"])
        self.assertIn(call("install-watch", offer=123), client.request.call_args_list)
        client = self.invoke(["pet"], [status(dot="confirmed"), status(sync="checking"),
                                      status(sync="same")], ["y"])
        self.assertIn(call("refresh-pet"), client.request.call_args_list)
        self.assertIn("No changes", self.output)
