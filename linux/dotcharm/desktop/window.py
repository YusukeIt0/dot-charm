"""System dialogs and one fixed-width, scrollable setup window."""
from gi.repository import Gdk, GLib, Gtk

from .widgets import label, logo_path, styled


class Window:
    def __init__(self, app, ui):
        self.widget = Gtk.ApplicationWindow(application=app, title="Dot charm")
        self.widget.set_icon_from_file(str(logo_path(ui.client.layout)))
        self.widget.set_resizable(False)
        self.widget.set_size_request(466, -1)
        self.widget.set_position(Gtk.WindowPosition.CENTER)
        self.widget.connect("delete-event", lambda *_: ui.hide())
        self.scroll = Gtk.ScrolledWindow()
        self.scroll.set_policy(Gtk.PolicyType.NEVER, Gtk.PolicyType.AUTOMATIC)
        self.scroll.set_min_content_width(466)
        self.scroll.set_min_content_height(100)
        self.scroll.set_propagate_natural_height(True)
        display = self.widget.get_display()
        monitor = display.get_primary_monitor() or display.get_monitor(0)
        self.limit = max(250, monitor.get_workarea().height - 130)
        self.scroll.set_max_content_height(self.limit)
        self.container = styled(Gtk.Box(orientation=Gtk.Orientation.VERTICAL), "charm")
        self.container.set_margin_start(28)
        self.container.set_margin_end(28)
        self.container.set_margin_top(15)
        self.container.set_margin_bottom(26)
        self.alert = label("", "error", 36)
        self.alert.set_margin_start(28)
        self.alert.set_margin_end(28)
        self.alert.set_margin_top(12)
        self.alert.set_no_show_all(True)
        content = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        content.add(self.alert)
        content.add(self.container)
        self.scroll.add(content)
        self.widget.add(self.scroll)

    def report(self, text):
        self.alert.set_text(text)
        self.alert.set_visible(bool(text))
        if text:
            self.scroll.get_vadjustment().set_value(0)

    def replace(self, view, reset):
        for child in self.container.get_children():
            self.container.remove(child)
        self.container.add(view)
        self.scroll.show_all()
        _, height = view.get_preferred_height_for_width(410)
        self.scroll.set_min_content_height(min(height + 41, self.limit))
        if reset:
            self.scroll.get_vadjustment().set_value(0)

    def message(self, text, confirm=None, cancel=None):
        dialog = Gtk.MessageDialog(transient_for=self.widget, modal=True,
                                   destroy_with_parent=True, text="Dot charm")
        dialog.format_secondary_text(text)
        if confirm:
            dialog.add_button(cancel, Gtk.ResponseType.CANCEL)
            dialog.add_button(confirm, Gtk.ResponseType.OK)
            dialog.set_default_response(Gtk.ResponseType.CANCEL)
        else:
            dialog.add_buttons(Gtk.STOCK_OK, Gtk.ResponseType.OK)
        try:
            return dialog.run() == Gtk.ResponseType.OK
        finally:
            dialog.destroy()

    def open(self, url):
        if not (url.startswith("https://login.tailscale.com/") or url in {
                "https://console.tailscale.com/admin/machines",
                "https://platform.openai.com/settings/organization/tunnels",
                "https://platform.openai.com/settings/organization/api-keys",
                "https://chatgpt.com/plugins"}):
            return False
        try:
            return Gtk.show_uri_on_window(self.widget, url, Gdk.CURRENT_TIME)
        except GLib.Error:
            return False

    def copy(self, text):
        clipboard = Gtk.Clipboard.get(Gdk.SELECTION_CLIPBOARD)
        if not clipboard:
            return False
        clipboard.set_text(text, -1)
        return True
