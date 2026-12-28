"""Presentation primitives shared by the setup and dashboard pages."""
from pathlib import Path

from gi.repository import Gdk, GdkPixbuf, Gtk, Pango


def install_styles():
    style = Gtk.CssProvider()
    style.load_from_path(str(Path(__file__).with_name("style.css")))
    Gtk.StyleContext.add_provider_for_screen(Gdk.Screen.get_default(), style,
                                              Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)


def styled(widget, style):
    if style:
        widget.get_style_context().add_class(style)
    return widget


def _box(axis, children, gap):
    box = Gtk.Box(orientation=axis, spacing=gap)
    for child in children:
        if child is not None:
            expand = child.get_hexpand() if axis == Gtk.Orientation.HORIZONTAL else child.get_vexpand()
            box.pack_start(child, expand, True, 0)
    return box


def column(*children, gap=15):
    return _box(Gtk.Orientation.VERTICAL, children, gap)


def row(*children, gap=10):
    return _box(Gtk.Orientation.HORIZONTAL, children, gap)


def spacer():
    return Gtk.Box(hexpand=True)


def label(text, style="", width=42):
    widget = Gtk.Label(label=text, xalign=0)
    widget.set_line_wrap(True)
    widget.set_line_wrap_mode(Pango.WrapMode.WORD_CHAR)
    if width:
        widget.set_max_width_chars(width)
    return styled(widget, style)


def button(text, callback, style="", sensitive=True):
    widget = Gtk.Button(label=text)
    widget.set_valign(Gtk.Align.CENTER)
    widget.set_sensitive(sensitive)
    if style in ("primary", "danger"):
        styled(widget, "suggested-action" if style == "primary" else "destructive-action")
    elif style == "link":
        widget.set_relief(Gtk.ReliefStyle.NONE)
    caption = widget.get_child()
    caption.set_line_wrap(True)
    caption.set_line_wrap_mode(Pango.WrapMode.WORD_CHAR)
    caption.set_max_width_chars(28)
    caption.set_justify(Gtk.Justification.CENTER)
    widget.connect("clicked", lambda *_: callback())
    return styled(widget, style)


def card(*children, gap=12):
    return styled(column(*children, gap=gap), "card")


def icon(name, size=20):
    image = Gtk.Image.new_from_icon_name(name, Gtk.IconSize.BUTTON)
    image.set_pixel_size(size)
    return styled(image, "accent")


def logo_path(layout):
    path = layout.resources / "dot-charm.svg"
    return path if path.is_file() else layout.bundle.parent / "assets/readme/icon.svg"


def brand(ui, size=46):
    pixbuf = GdkPixbuf.Pixbuf.new_from_file_at_size(str(logo_path(ui.client.layout)), size, size)
    return Gtk.Image.new_from_pixbuf(pixbuf)


def header(ui, step, help_key=None):
    title = label("Dot charm", "title")
    title.set_line_wrap(False)
    caption = label(ui.t[("macStep", "watchStep", "dotSettings")[step - 1]], "muted", 17)
    caption.set_xalign(1)
    progress = row(*(styled(Gtk.Box(width_request=14, height_request=5),
                            "completed" if n < step else "remaining") for n in range(3)), gap=4)
    progress.set_valign(Gtk.Align.CENTER)
    progress.get_accessible().set_name(f"{step} / 3")
    help_button = None
    if help_key:
        help_button = Gtk.Button.new_from_icon_name("help-about-symbolic", Gtk.IconSize.BUTTON)
        help_button.set_relief(Gtk.ReliefStyle.NONE)
        help_button.set_tooltip_text(ui.t["help"])
        help_button.set_valign(Gtk.Align.CENTER)
        help_button.connect("clicked", lambda *_: ui.help(help_key))
    return row(brand(ui), title, spacer(), caption, progress, help_button, gap=8)
