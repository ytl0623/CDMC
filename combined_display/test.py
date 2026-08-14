#!/usr/bin/env python3


import gi
gi.require_version('Gtk', '3.0')
from gi.repository import Gtk, GdkPixbuf

w = Gtk.Window(type=Gtk.WindowType.POPUP)   # POPUP = override-redirect
# w.set_default_size(2048, 768)
w.set_default_size(1920, 1080)
w.move(0, 0)
# pb = GdkPixbuf.Pixbuf.new_from_file_at_scale("halfbw.png", 2048, 768, False)
pb = GdkPixbuf.Pixbuf.new_from_file_at_scale("halfbw.png", 1920, 1080, False)
w.add(Gtk.Image.new_from_pixbuf(pb))
w.show_all()
Gtk.main()

