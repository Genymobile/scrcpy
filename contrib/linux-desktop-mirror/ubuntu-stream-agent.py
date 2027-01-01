#!/usr/bin/env python3
"""Session-scoped Ubuntu mirror agent: hardware H.264 encoder + XTest return.

The agent is started only when a mirror is opened. It detects an available
GStreamer H.264 encoder (RK3588 MPP, V4L2 M2M, OpenMAX, or software x264),
serves the byte-stream on loopback and injects Windows input through XTest.
It owns the encoder subprocess: when the input connection closes or this agent
exits, the encoder is terminated. No encoder is left running between sessions.
"""
import collections
import ctypes
import os
import shutil
import signal
import socket
import struct
import subprocess
import sys
import threading
import time

PROTO_MAGIC = b"SCU1"
running = True


def log(message):
    print(message, file=sys.stderr, flush=True)


def stop_signal(_signum, _frame):
    global running
    running = False


signal.signal(signal.SIGTERM, stop_signal)
signal.signal(signal.SIGINT, stop_signal)

parser = __import__("argparse").ArgumentParser()
parser.add_argument("--video-port", type=int, default=5000)
parser.add_argument("--input-port", type=int, default=5001)
parser.add_argument("--width", type=int, default=1440)
parser.add_argument("--height", type=int, default=900)
parser.add_argument("--fps", type=int, default=60)
parser.add_argument("--bitrate", type=int, default=8000000)
parser.add_argument("--encoder", default="auto", choices=("auto", "mpp", "v4l2", "omx", "x264"))
parser.add_argument("--idle-timeout", type=float, default=15.0)
args = parser.parse_args()
W, H, FPS, BPS = args.width, args.height, args.fps, args.bitrate

GST = shutil.which("gst-launch-1.0") or "/usr/bin/gst-launch-1.0"
GST_INSPECT = shutil.which("gst-inspect-1.0") or "/usr/bin/gst-inspect-1.0"
X11 = None
XTST = None
DISPLAY_OBJ = None


def initialize_x11():
    global X11, XTST, DISPLAY_OBJ
    X11 = ctypes.CDLL("libX11.so.6")
    XTST = ctypes.CDLL("libXtst.so.6")
    X11.XOpenDisplay.argtypes = [ctypes.c_char_p]
    X11.XOpenDisplay.restype = ctypes.c_void_p
    X11.XFlush.argtypes = [ctypes.c_void_p]
    X11.XSync.argtypes = [ctypes.c_void_p, ctypes.c_int]
    X11.XCloseDisplay.argtypes = [ctypes.c_void_p]
    XTST.XTestFakeMotionEvent.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_ulong]
    XTST.XTestFakeMotionEvent.restype = ctypes.c_int
    XTST.XTestFakeButtonEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong]
    XTST.XTestFakeButtonEvent.restype = ctypes.c_int
    XTST.XTestFakeKeyEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong]
    XTST.XTestFakeKeyEvent.restype = ctypes.c_int
    DISPLAY_OBJ = X11.XOpenDisplay(None)
    if not DISPLAY_OBJ:
        raise RuntimeError("XOpenDisplay failed; check DISPLAY/XAUTHORITY")


def has_gst_element(name):
    try:
        return subprocess.run([GST_INSPECT, name], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=6).returncode == 0
    except Exception:
        return False


def make_candidate(backend):
    head = [GST, "-q", "ximagesrc", "display-name=" + os.environ.get("DISPLAY", ":0"), "use-damage=false",
            "startx=0", "starty=0", "endx=%d" % (W - 1), "endy=%d" % (H - 1), "!",
            "video/x-raw,framerate=%d/1,format=BGRx" % FPS, "!", "queue", "leaky=downstream",
            "max-size-buffers=1", "max-size-time=0", "max-size-bytes=0", "!"]
    tail = ["!","h264parse","config-interval=-1","!",
            "video/x-h264,stream-format=byte-stream,alignment=au","!","tcpserversink","host=127.0.0.1",
            "port=%d" % args.video_port,"sync-method=latest"]
    if backend == "mpp":
        return head + ["videoconvert","!","video/x-raw,format=NV12","!","mpph264enc","rc-mode=cbr",
                       "bps=%d" % BPS,"gop=%d" % max(1, FPS // 2),"header-mode=each-idr","profile=baseline",
                       "level=42","max-reenc=0"] + tail
    if backend == "v4l2":
        # Raspberry Pi kernels expose the hardware encoder through V4L2 M2M.
        return head + ["videoconvert","!","video/x-raw,format=NV12","!","v4l2h264enc"] + tail
    if backend == "omx":
        return head + ["videoconvert","!","video/x-raw,format=NV12","!","omxh264enc","control-rate=variable",
                       "target-bitrate=%d" % BPS,"inline-header=true","periodicty-idr=%d" % max(1, FPS // 2)] + tail
    if backend == "x264":
        return head + ["videoconvert","!","video/x-raw,format=I420","!","x264enc","tune=zerolatency",
                       "speed-preset=superfast","bitrate=%d" % max(1, BPS // 1000),"key-int-max=%d" % max(1, FPS // 2),
                       "bframes=0","byte-stream=true","rc-lookahead=0","sliced-threads=true"] + tail
    raise ValueError(backend)


order = [args.encoder] if args.encoder != "auto" else ["mpp", "v4l2", "omx", "x264"]
element_for = {"mpp": "mpph264enc", "v4l2": "v4l2h264enc", "omx": "omxh264enc", "x264": "x264enc"}
encoder_proc = None
encoder_backend = None
stderr_tail = collections.deque(maxlen=24)


def drain_stderr(proc):
    try:
        while True:
            line = proc.stderr.readline()
            if not line:
                break
            text = line.decode("utf-8", "replace").rstrip()
            if text:
                stderr_tail.append(text)
                log("encoder: " + text)
    except Exception:
        pass


# Make sure a SIGKILL of the Python supervisor cannot orphan the encoder.
libc = ctypes.CDLL(None)
PR_SET_PDEATHSIG = 1


def child_parent_death_signal():
    libc.prctl(PR_SET_PDEATHSIG, signal.SIGTERM)


for backend in order:
    if not running:
        break
    if not has_gst_element(element_for[backend]):
        log("encoder backend unavailable: %s" % backend)
        continue
    stderr_tail.clear()
    candidate = make_candidate(backend)
    log("trying encoder backend: %s" % backend)
    try:
        encoder_proc = subprocess.Popen(candidate, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                         stderr=subprocess.PIPE, bufsize=0, preexec_fn=child_parent_death_signal)
    except Exception as exc:
        log("encoder spawn failed: %s: %r" % (backend, exc))
        encoder_proc = None
        continue
    threading.Thread(target=drain_stderr, args=(encoder_proc,), daemon=True).start()
    deadline = time.monotonic() + 2.5
    while time.monotonic() < deadline and running and encoder_proc.poll() is None:
        time.sleep(0.1)
    if encoder_proc.poll() is None and running:
        encoder_backend = backend
        break
    code = encoder_proc.poll()
    log("encoder backend %s failed early (exit=%r)" % (backend, code))
    if encoder_proc.poll() is None:
        encoder_proc.terminate()
    try:
        encoder_proc.wait(timeout=1.5)
    except Exception:
        encoder_proc.kill()
    encoder_proc = None

if encoder_proc is None or encoder_backend is None:
    log("ENCODER_START_FAILED")
    sys.exit(3)

log("ENCODER_SELECTED=%s PID=%d VIDEO_PORT=%d" % (encoder_backend, encoder_proc.pid, args.video_port))
try:
    with open("/tmp/scrcpy-ubuntu-stream-agent.pid", "w") as _pidfile:
        _pidfile.write("%d %d %s\n" % (os.getpid(), encoder_proc.pid, encoder_backend))
except Exception as _exc:
    log("pidfile write failed: %r" % (_exc,))
initialize_x11()
server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
server.bind(("127.0.0.1", args.input_port))
server.listen(1)
server.settimeout(0.25)
print("READY", flush=True)
conn = None
try:
    deadline = time.monotonic() + args.idle_timeout
    while running and conn is None and time.monotonic() < deadline and encoder_proc.poll() is None:
        try:
            conn, _ = server.accept()
        except socket.timeout:
            continue
    if conn is not None:
        conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        conn.settimeout(0.25)
        header = bytearray()
        while running and encoder_proc.poll() is None and len(header) < len(PROTO_MAGIC):
            try:
                chunk = conn.recv(4 - len(header))
            except socket.timeout:
                continue
            if not chunk:
                break
            header.extend(chunk)
        if bytes(header) == PROTO_MAGIC:
            buf = bytearray()
            buttons = 0
            tokens = set()
            button_for_bit = ((1, 1), (2, 3), (4, 2))
            while running and encoder_proc.poll() is None:
                try:
                    chunk = conn.recv(8192)
                except socket.timeout:
                    continue
                if not chunk:
                    break
                buf.extend(chunk)
                changed = False
                while buf:
                    packet_type = buf[0]
                    if packet_type == 1 and len(buf) >= 6:
                        _, x, y, mask = struct.unpack_from("<BHHB", buf, 0)
                        del buf[:6]
                        XTST.XTestFakeMotionEvent(DISPLAY_OBJ, 0, x, y, 0)
                        diff = buttons ^ mask
                        for bit, xbutton in button_for_bit:
                            if diff & bit:
                                XTST.XTestFakeButtonEvent(DISPLAY_OBJ, xbutton, 1 if mask & bit else 0, 0)
                        buttons = mask
                        changed = True
                    elif packet_type == 2 and len(buf) >= 2:
                        _, delta = struct.unpack_from("<Bb", buf, 0)
                        del buf[:2]
                        xbutton = 4 if delta > 0 else 5
                        for _ in range(min(abs(delta), 20)):
                            XTST.XTestFakeButtonEvent(DISPLAY_OBJ, xbutton, 1, 0)
                            XTST.XTestFakeButtonEvent(DISPLAY_OBJ, xbutton, 0, 0)
                        changed = True
                    elif packet_type == 3 and len(buf) >= 4:
                        _, keycode, pressed = struct.unpack_from("<BHB", buf, 0)
                        del buf[:4]
                        XTST.XTestFakeKeyEvent(DISPLAY_OBJ, keycode, 1 if pressed else 0, 0)
                        if pressed:
                            tokens.add(keycode)
                        else:
                            tokens.discard(keycode)
                        changed = True
                    else:
                        break
                if changed:
                    X11.XFlush(DISPLAY_OBJ)
            # Never leave a remote key/button held after the viewer closes.
            for bit, xbutton in button_for_bit:
                if buttons & bit:
                    XTST.XTestFakeButtonEvent(DISPLAY_OBJ, xbutton, 0, 0)
            for keycode in list(tokens):
                XTST.XTestFakeKeyEvent(DISPLAY_OBJ, keycode, 0, 0)
            X11.XSync(DISPLAY_OBJ, 0)
finally:
    if conn is not None:
        conn.close()
    server.close()
    if DISPLAY_OBJ:
        X11.XCloseDisplay(DISPLAY_OBJ)
    if encoder_proc is not None and encoder_proc.poll() is None:
        encoder_proc.terminate()
        try:
            encoder_proc.wait(timeout=1.5)
        except Exception:
            encoder_proc.kill()
            encoder_proc.wait(timeout=1.0)
    try:
        with open("/tmp/scrcpy-ubuntu-stream-agent.pid", "r") as _pidfile:
            if int(_pidfile.read().split()[0]) == os.getpid():
                os.unlink("/tmp/scrcpy-ubuntu-stream-agent.pid")
    except Exception:
        pass
    log("ENCODER_STOPPED" if encoder_proc is not None else "NO_ENCODER")
