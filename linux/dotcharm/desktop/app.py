"""Keep one presentation instance per desktop session."""
from gi.repository import Gio, Gtk

from .controller import Controller
from .widgets import install_styles


def start(client, background=False):
    app = Gtk.Application(application_id="io.github.YusukeIt0.DotCharm",
                          flags=Gio.ApplicationFlags.HANDLES_COMMAND_LINE)
    controller = None

    def command(application, request):
        nonlocal controller
        silent = request.get_arguments()[1:] == ["background"]
        if controller is None:
            install_styles()
            application.hold()
            controller = Controller(application, client)
            controller.start(silent)
        elif not silent:
            controller.show(launch=True)
        return 0

    app.connect("command-line", command)
    result = app.run(["dot-charm", "background" if background else "show"])
    if controller is not None and controller.relaunch_background is not None:
        client.relaunch(background=controller.relaunch_background)
    return result
