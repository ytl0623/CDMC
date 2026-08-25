#!/usr/bin/env python3
import gi
gi.require_version('Gtk', '3.0')
gi.require_version('Gst', '1.0')
gi.require_version('GstVideo', '1.0')
from gi.repository import Gtk, Gst, GstVideo

Gst.init(None)

# W, H = 2048, 768
W, H = 1036, 1320
VIDEO = "./car.mp4"

w = Gtk.Window(type=Gtk.WindowType.POPUP)   # POPUP = override-redirect
w.set_default_size(W, H)
w.move(0, 0)
area = Gtk.DrawingArea()
w.add(area)
w.show_all()

# pipeline = Gst.parse_launch(
#     f'filesrc location={VIDEO} ! decodebin ! videoconvert ! videoscale ! '
#     f'video/x-raw,width={W},height={H} ! '
#     f'xvimagesink name=sink force-aspect-ratio=false'
# )

pipeline = Gst.parse_launch(
    f'filesrc location={VIDEO} ! decodebin ! nvvidconv ! '
    f'video/x-raw,width={W},height={H},format=BGRx ! videoconvert ! '
    f'xvimagesink name=sink force-aspect-ratio=false'
)

pipeline.get_by_name('sink').set_window_handle(area.get_window().get_xid())

def on_msg(bus, msg):
    if msg.type == Gst.MessageType.EOS:                    # 播完自動重播
        pipeline.seek_simple(Gst.Format.TIME,
                             Gst.SeekFlags.FLUSH | Gst.SeekFlags.KEY_UNIT, 0)
    elif msg.type == Gst.MessageType.ERROR:
        print("ERROR:", msg.parse_error())
        Gtk.main_quit()

bus = pipeline.get_bus()
bus.add_signal_watch()
bus.connect("message", on_msg)

pipeline.set_state(Gst.State.PLAYING)
try:
    Gtk.main()
finally:
    pipeline.set_state(Gst.State.NULL)


