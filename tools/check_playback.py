#!/usr/bin/env python3
"""Read audio and frame counters from Cherry Rain without changing its settings."""
import argparse
import struct
import time

from fm1_install import MidoBackend, Updater, pack7, unpack7


def counters(link):
    request = bytes([0, 0x59, 0x75, 0, 0, 0, 255])
    link.drain()
    if not link.send(b"\xf0" + pack7(request) + b"\xf7"):
        raise SystemExit("Could not request the playback counters.")
    deadline = time.monotonic() + 3
    while time.monotonic() < deadline:
        packet = link.read(max(0, deadline - time.monotonic()))
        if not packet or packet[0] != 0xf0 or packet[-1] != 0xf7:
            continue
        reply = unpack7(packet[1:-1])
        if len(reply) == 27 and reply[:6] == bytes([0, 0x59, 0x75, 20, 0, 0]):
            body = reply[6:-1]
            if (~sum(body) & 255) == reply[-1]:
                return struct.unpack("<5I", body)
    raise SystemExit("The firmware did not return playback counters.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--identity", default="FM-1_8810312", help="expected Cherry Rain release identity")
    parser.add_argument("--port", help="MIDI port on which to look for the instrument")
    args = parser.parse_args()
    device = Updater(MidoBackend(), args.port).find(want=lambda identity: identity.text == args.identity)
    if device is None:
        raise SystemExit("Cherry Rain did not answer the identity check.")
    try:
        first = counters(device.link)
        time.sleep(6)
        last = counters(device.link)
    finally:
        device.link.close()
    delta = lambda index: (last[index] - first[index]) & 0xffffffff
    seconds = delta(4) / 1000
    if not seconds or not delta(0) or not delta(3):
        raise SystemExit("Audio or display did not advance.")
    print(f"Observed {delta(0)} audio blocks and {delta(3)} frames in {seconds:.2f} seconds "
          f"({delta(3)/seconds:.1f} fps). Late audio blocks: {delta(2)}, {last[2]} since boot. "
          f"Longest block: {last[1]} microseconds.")
    if delta(2):
        raise SystemExit(1)
