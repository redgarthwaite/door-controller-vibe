#!/usr/bin/env python
"""demo_capture.py - reset the ESP32 and print the MCUboot decision for each boot.

Used by the OTA demo scripts so the very first boot after flashing is captured
(the flash step uses --after no_reset, and this script does the resets once the
port is open). Needs pyserial, which the ESP-IDF Python environment includes.

Usage:
    python demo_capture.py --port COM3 --boot "label:seconds" [--boot ...] [--log-dir DIR]

Each --boot pulses EN (via RTS) and records serial output for the given time.
A full log of each boot is written to DIR (default: current directory).
"""
import argparse
import os
import re
import sys
import time

try:
    import serial
except ImportError:
    sys.exit("pyserial not found - run this with the ESP-IDF Python environment")

KEY_LINES = re.compile(
    r"Primary image:|Secondary image:|Scratch:|Boot source|Swap type|"
    r"Firmware version|Image .*(invalid|not valid|bad)|signature|\[ERR\]|\[WRN\]|Guru",
    re.IGNORECASE,
)
ANSI = re.compile(r"\x1b\[[0-9;]*m")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", required=True)
    ap.add_argument("--boot", action="append", required=True,
                    help='"label:seconds", e.g. "1st boot:30"')
    ap.add_argument("--log-dir", default=".")
    args = ap.parse_args()

    s = serial.Serial()
    s.port, s.baudrate, s.timeout = args.port, 115200, 0.2
    s.dtr = False   # keep IO0 high so the chip boots normally, not into download mode
    s.rts = False
    s.open()

    os.makedirs(args.log_dir, exist_ok=True)
    for n, spec in enumerate(args.boot, 1):
        label, _, secs = spec.rpartition(":")
        s.reset_input_buffer()
        s.rts = True            # EN low = reset
        time.sleep(0.1)
        s.rts = False
        end, buf = time.time() + float(secs), b""
        while time.time() < end:
            buf += s.read(4096)
        text = ANSI.sub("", buf.decode("utf-8", "replace"))

        name = "boot%d_%s.log" % (n, re.sub(r"\W+", "_", label).strip("_").lower())
        with open(os.path.join(args.log_dir, name), "w", encoding="utf-8") as f:
            f.write(text)

        print("")
        print("=== Boot %d: %s ===" % (n, label))
        lines = [l.strip() for l in text.splitlines() if KEY_LINES.search(l)]
        print("\n".join(lines) if lines else "(no MCUboot/version lines captured)")
        sys.stdout.flush()

    s.close()


if __name__ == "__main__":
    main()
