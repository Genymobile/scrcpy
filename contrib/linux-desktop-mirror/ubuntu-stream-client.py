#!/usr/bin/env python3
"""Low-latency Ubuntu mirror client: hardware H.264 video + XTest input return.

The video is decoded by PyAV (FFmpeg) and painted by a Qt full-screen window.
Pointer/keyboard events are carried by a separate tiny TCP connection to the
board-side input agent; video and input processes exist only for this session.
"""
import argparse
import json
import socket
import struct
import sys
import threading
import time

import av
import numpy as np
from PySide6.QtCore import Qt, QTimer
from PySide6.QtGui import QImage, QPainter, QColor, QKeyEvent
from PySide6.QtWidgets import QApplication, QWidget

PROTO_MAGIC = b"SCU1"


def err(message):
    print(message, file=sys.stderr, flush=True)


class VideoWorker(threading.Thread):
    def __init__(self, port, started_at):
        super().__init__(daemon=True)
        self.port = port
        self.started_at = started_at
        self.sock = None
        self.reader = None
        self.container = None
        self.stop_event = threading.Event()
        self.lock = threading.Lock()
        self.latest = None
        self.latest_number = 0
        self.decoded = 0
        self.decoded_first = None
        self.decoded_last = None
        self.first_frame_at = None
        self.fatal = None
        self.tcp_at = None
        self.container_at = None
        self.width = 0
        self.height = 0

    def run(self):
        try:
            self.sock = socket.create_connection(("127.0.0.1", self.port), timeout=8)
            self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            self.sock.settimeout(8)
            self.tcp_at = time.perf_counter()
            self.reader = self.sock.makefile("rb", buffering=0)
            self.container = av.open(self.reader, format="h264", options={"fflags": "nobuffer", "flags": "low_delay"})
            self.container_at = time.perf_counter()
            stream = self.container.streams.video[0]
            self.width = stream.codec_context.width
            self.height = stream.codec_context.height
            for frame in self.container.decode(video=0):
                if self.stop_event.is_set():
                    break
                # PyAV pads RGB lines to 32 bytes; QImage needs a packed contiguous buffer.
                arr = np.ascontiguousarray(frame.to_ndarray(format="rgb24"))
                now = time.perf_counter()
                h, w, channels = arr.shape
                if channels != 3:
                    raise RuntimeError("unexpected decoded channel count")
                image = QImage(arr.data, w, h, arr.strides[0], QImage.Format.Format_RGB888)
                self.decoded += 1
                if self.decoded_first is None:
                    self.decoded_first = now
                    self.first_frame_at = now
                self.decoded_last = now
                with self.lock:
                    # Keep arr alive: QImage references its buffer without a copy.
                    self.latest = (image, arr, now)
                    self.latest_number += 1
        except Exception as exc:
            if not self.stop_event.is_set():
                self.fatal = repr(exc)
                err(f"video worker stopped: {self.fatal}")
        finally:
            try:
                if self.container is not None:
                    self.container.close()
            except Exception:
                pass
            try:
                if self.sock is not None:
                    self.sock.close()
            except Exception:
                pass

    def take_latest(self, after):
        with self.lock:
            if self.latest is not None and self.latest_number != after:
                return self.latest_number, self.latest
        return None, None

    def stop(self):
        self.stop_event.set()
        try:
            if self.sock is not None:
                self.sock.shutdown(socket.SHUT_RDWR)
        except Exception:
            pass
        try:
            if self.sock is not None:
                self.sock.close()
        except Exception:
            pass


# Windows Set1 hardware scan codes map almost one-to-one to Linux evdev codes.
# Extended keys arrive with 0x100 (or a distinguishing code); handle those via
# the explicit table below. Sending physical key codes preserves Shift/Ctrl
# combinations, punctuation and keyboard layout instead of injecting text.
EXT_SCAN_TO_LINUX = {
    0x1D: 97,   # right control
    0x38: 100,  # right alt
    0x35: 98,   # keypad slash
    0x37: 99,   # print screen / keypad multiply handled below
    0x47: 102, 0x48: 103, 0x49: 104, 0x4B: 105, 0x4D: 106,
    0x4F: 107, 0x50: 108, 0x51: 109, 0x52: 110, 0x53: 111,
    0x1C: 96,   # keypad enter
    0x5B: 125, 0x5C: 126, 0x5D: 127,
}


def scan_to_linux_evdev(scan):
    if scan & 0x100:
        return EXT_SCAN_TO_LINUX.get(scan & 0xFF)
    # Normal unextended set covers letters, digits, F1-F12, modifiers,
    # navigation keys absent the extended prefix, punctuation and keypad.
    if 1 <= scan <= 88:
        return scan
    return None


class InputSender:
    def __init__(self, port):
        self.lock = threading.Lock()
        self.sock = None
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=4)
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.sock.sendall(PROTO_MAGIC)
        self.keys = set()
        self.last_x = 0
        self.last_y = 0

    def _send(self, packet):
        if self.sock is None:
            return
        try:
            self.sock.sendall(packet)
        except Exception as exc:
            err(f"input send failed: {exc!r}")

    def pointer(self, x, y, mask):
        self.last_x, self.last_y = x, y
        self._send(struct.pack("<BHHB", 1, x, y, mask))

    def wheel(self, steps):
        steps = max(-20, min(20, int(steps)))
        if steps:
            self._send(struct.pack("<Bb", 2, steps))

    def key(self, keycode, pressed):
        if pressed:
            if keycode in self.keys:
                return
            self.keys.add(keycode)
        else:
            if keycode not in self.keys:
                return
            self.keys.remove(keycode)
        self._send(struct.pack("<BHB", 3, keycode, 1 if pressed else 0))

    def release_all(self):
        if self.sock is None:
            return
        try:
            self.pointer(self.last_x, self.last_y, 0)
            for code in list(self.keys):
                self._send(struct.pack("<BHB", 3, code, 0))
            self.keys.clear()
        except Exception:
            pass

    def close(self):
        if self.sock is None:
            return
        try:
            self.release_all()
        finally:
            sock = self.sock
            self.sock = None
            try:
                sock.close()
            except Exception:
                pass


class MirrorWindow(QWidget):
    def __init__(self, video, input_port, fullscreen=True):
        super().__init__()
        self.video = video
        self.input = InputSender(input_port)
        self.input_port = input_port
        self.image = None
        self.last_number = 0
        self.displayed = 0
        self.paints = 0
        self.display_first = None
        self.display_last = None
        self.buttons = 0
        self.held_scan = set()
        self.fullscreen = fullscreen
        self.title = "Ubuntu - scrcpy hardware H.264"
        self.setWindowTitle(self.title)
        self.setFocusPolicy(Qt.FocusPolicy.StrongFocus)
        self.setMouseTracking(True)
        self.setAttribute(Qt.WidgetAttribute.WA_OpaquePaintEvent, True)
        self.setAttribute(Qt.WidgetAttribute.WA_InputMethodEnabled, False)
        self.setCursor(Qt.CursorShape.BlankCursor)
        self.timer = QTimer(self)
        self.timer.setTimerType(Qt.TimerType.PreciseTimer)
        self.timer.setInterval(4)
        self.timer.timeout.connect(self.pump)
        self.timer.start()

    def pump(self):
        number, latest = self.video.take_latest(self.last_number)
        if latest is None:
            if self.video.fatal is not None:
                self.close()
            return
        image, _arr, timestamp = latest
        self.image = image
        self.last_number = number
        self.displayed += 1
        if self.display_first is None:
            self.display_first = time.perf_counter()
        self.display_last = time.perf_counter()
        self.update()

    def map_pointer(self, pos):
        w = max(1, self.width())
        h = max(1, self.height())
        vw = self.video.width or w
        vh = self.video.height or h
        x = max(0, min(vw - 1, int(round(pos.x() * vw / w))))
        y = max(0, min(vh - 1, int(round(pos.y() * vh / h))))
        return x, y

    @staticmethod
    def mask_from_buttons(state):
        mask = 0
        if state & Qt.MouseButton.LeftButton:
            mask |= 1
        if state & Qt.MouseButton.RightButton:
            mask |= 2
        if state & Qt.MouseButton.MiddleButton:
            mask |= 4
        return mask

    def mouseMoveEvent(self, event):
        x, y = self.map_pointer(event.position())
        self.input.pointer(x, y, self.mask_from_buttons(event.buttons()))

    def mousePressEvent(self, event):
        x, y = self.map_pointer(event.position())
        self.input.pointer(x, y, self.mask_from_buttons(event.buttons()))
        event.accept()

    def mouseReleaseEvent(self, event):
        x, y = self.map_pointer(event.position())
        self.input.pointer(x, y, self.mask_from_buttons(event.buttons()))
        event.accept()

    def wheelEvent(self, event):
        delta = event.angleDelta().y()
        if delta:
            steps = int(round(delta / 120.0))
            if steps == 0:
                steps = 1 if delta > 0 else -1
            self.input.wheel(steps)
        event.accept()

    def keyPressEvent(self, event):
        if (event.modifiers() & (Qt.KeyboardModifier.ControlModifier | Qt.KeyboardModifier.AltModifier)) == (
                Qt.KeyboardModifier.ControlModifier | Qt.KeyboardModifier.AltModifier) and event.key() == Qt.Key.Key_M:
            self.close()
            return
        if event.isAutoRepeat():
            return
        scan = int(event.nativeScanCode())
        code = scan_to_linux_evdev(scan)
        if code is not None:
            self.held_scan.add(scan)
            # X keycodes are evdev codes offset by 8 (default Xorg keymap).
            self.input.key(code + 8, True)
        else:
            err(f"unmapped key key={event.key()} scan={scan:#x} vk={event.nativeVirtualKey():#x}")
        event.accept()

    def keyReleaseEvent(self, event):
        if event.isAutoRepeat():
            return
        scan = int(event.nativeScanCode())
        code = scan_to_linux_evdev(scan)
        if code is not None:
            self.held_scan.discard(scan)
            self.input.key(code + 8, False)
        event.accept()

    def focusOutEvent(self, event):
        # Avoid stuck remote modifiers/buttons when local focus is lost.
        self.input.release_all()
        self.held_scan.clear()
        super().focusOutEvent(event)

    def paintEvent(self, event):
        painter = QPainter(self)
        if self.image is None:
            painter.fillRect(self.rect(), QColor(20, 20, 20))
            painter.setPen(QColor(230, 230, 230))
            painter.drawText(self.rect(), Qt.AlignmentFlag.AlignCenter, "Connecting to Ubuntu hardware H.264 stream...")
        else:
            painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, True)
            painter.drawImage(self.rect(), self.image)
            self.paints += 1
        painter.end()

    def closeEvent(self, event):
        self.timer.stop()
        self.video.stop()
        self.input.close()
        self.video.join(timeout=1.5)
        event.accept()
        QApplication.instance().quit()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--video-port", type=int, required=True)
    parser.add_argument("--input-port", type=int, required=True)
    parser.add_argument("--windowed", action="store_true")
    parser.add_argument("--auto-exit-ms", type=int, default=0)
    parser.add_argument("--stats-file", default="")
    args = parser.parse_args()
    started = time.perf_counter()
    app = QApplication(sys.argv[:1])
    app.setApplicationName("scrcpy Ubuntu hardware stream")
    worker = VideoWorker(args.video_port, started)
    worker.start()
    window = MirrorWindow(worker, args.input_port, fullscreen=not args.windowed)
    if args.windowed:
        window.resize(1280, 800)
        window.show()
    else:
        window.showFullScreen()
    window.raise_()
    window.activateWindow()
    window.setFocus()
    if args.auto_exit_ms > 0:
        QTimer.singleShot(args.auto_exit_ms, window.close)
    exit_code = app.exec()
    worker.stop()
    worker.join(timeout=1.0)
    ended = time.perf_counter()
    stats = {
        "exit_code": exit_code,
        "fullscreen_requested": not args.windowed,
        "remote_width": worker.width,
        "remote_height": worker.height,
        "first_frame_ms_from_launch": round((worker.first_frame_at - started) * 1000, 1) if worker.first_frame_at else None,
        "tcp_connect_ms": round((worker.tcp_at - started) * 1000, 1) if worker.tcp_at else None,
        "container_open_ms": round((worker.container_at - started) * 1000, 1) if worker.container_at else None,
        "decoded_frames": worker.decoded,
        "displayed_frames": window.displayed,
        "paints": window.paints,
        "session_seconds": round(ended - started, 3),
        "decode_fps": round((worker.decoded - 1) / (worker.decoded_last - worker.decoded_first), 1) if worker.decoded > 1 and worker.decoded_last > worker.decoded_first else None,
        "display_fps": round((window.displayed - 1) / (window.display_last - window.display_first), 1) if window.displayed > 1 and window.display_last > window.display_first else None,
        "worker_fatal": worker.fatal,
    }
    text = json.dumps(stats, ensure_ascii=False)
    print("STREAM_STATS " + text, flush=True)
    if args.stats_file:
        with open(args.stats_file, "w", encoding="utf-8") as f:
            f.write(text)
    return 0 if worker.fatal is None and worker.decoded > 0 else 1


if __name__ == "__main__":
    sys.exit(main())
