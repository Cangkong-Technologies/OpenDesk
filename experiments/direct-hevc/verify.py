"""Independent offline check for guest-v1 HEVC output, RTP and decoded pixels."""
import argparse
from pathlib import Path
import struct
import subprocess
import tempfile

import cv2
import numpy as np


def check(test, reason):
    if not test:
        raise ValueError(reason)


def access_units(raw):
    offset = 0
    while offset < len(raw):
        size, number = struct.unpack_from(">II", raw, offset)
        offset += 8
        check(0 < size <= 2**21 and offset + size <= len(raw), "bad input length")
        yield number, raw[offset:offset + size]
        offset += size


def reassemble(wire, aggregate):
    """Parse MiniRTC's single NAL, AP without DONL, and FU. Require ordered delivery."""
    offset = seq = 0
    current = None
    units = []
    fragment = None
    while offset < len(wire):
        length, = struct.unpack_from(">H", wire, offset)
        offset += 2
        packet = wire[offset:offset + length]
        offset += length
        check(len(packet) == length, "truncated RTP")
        flags, pt, index, stamp, ssrc = struct.unpack_from(">BBHII", packet)
        seq = (seq + 1) & 65535
        check(flags == (0x90 if aggregate else 0x80) and pt & 127 == 101,
              "RTP header or payload type")
        check(ssrc == 0x41423136 and index == seq, "SSRC or sequence gap")
        check(current is None or current == stamp, "timestamp changed before marker")
        current = stamp
        if aggregate:
            check(packet[12:17] == b"\xbe\xde\x00\x01\x32", "absolute-send-time header")
        payload = packet[20 if aggregate else 12:]
        check(3 <= len(payload) <= (1100 if aggregate else 1150), "RTP payload size")
        kind = (payload[0] >> 1) & 63
        check(kind == 49 or fragment is None, "interleaved NAL")
        if kind == 48:
            check(aggregate, "aggregation not negotiated")
            pos = 2
            while pos < len(payload):
                size, = struct.unpack_from(">H", payload, pos)
                pos += 2
                check(size >= 3 and pos + size <= len(payload), "AP length")
                units.append(payload[pos:pos + size])
                pos += size
        elif kind == 49:
            header = bytes([(payload[0] & 0x81) | ((payload[2] & 63) << 1), payload[1]])
            if payload[2] & 128:
                check(fragment is None, "overlapping fragments")
                fragment = bytearray(header)
            check(fragment is not None and fragment[:2] == header, "FU identity")
            fragment.extend(payload[3:])
            if payload[2] & 64:
                units.append(bytes(fragment))
                fragment = None
        else:
            check(kind < 48, "invalid NAL type")
            units.append(payload)
        if pt & 128:
            check(fragment is None and units and units[0] == b"\x46\x01\x50", "AUD or marker")
            yield current, b"".join(b"\0\0\0\1" + nal for nal in units)
            units.clear()
            current = None
    check(current is None, "no final marker")


def compare_pixels(original, restored, count):
    x, y = cv2.VideoCapture(str(original)), cv2.VideoCapture(str(restored))
    try:
        check(x.isOpened() and y.isOpened(), "need an OpenCV build with HEVC decoding")
        for i in range(count):
            ok_x, a = x.read()
            ok_y, b = y.read()
            check(ok_x and ok_y and a.shape == (1440, 2560, 3) and np.array_equal(a, b),
                  f"decoded image mismatch at {i + 1}")
        check(not x.read()[0] and not y.read()[0], "extra decoded frames")
    finally:
        x.release()
        y.release()


def run(probe, fixture, folder):
    source = fixture.read_bytes()
    frames = list(access_units(source))
    check([n for n, _ in frames] == list(range(1, len(frames) + 1)), "need sequential input")
    idrs = [i for i, (_, data) in enumerate(frames) if data.startswith(b"\0\0\0\1\x40")]
    check(len(idrs) >= 2 and idrs[0] == 0 and idrs[1] > 3, "need two closed GOPs")
    original = folder / "input.hevc"
    original.write_bytes(b"".join(au for _, au in frames))
    wire = folder / "packets.dat"

    def verify(path, expected, mode, pixels=False):
        subprocess.run([probe, path, wire, mode], check=True)
        received = list(reassemble(wire.read_bytes(), mode == "aggregate"))
        check(len(received) == len(expected), "frame count mismatch")
        for (number, au), (ts, restored) in zip(expected, received):
            check(ts == (0xffff0000 + (number - expected[0][0]) * 1000) & 0xffffffff,
                  "wrong 90 kHz timestamp, including wrap")
            check(restored[7:] == au, f"encoded NAL mismatch at {number}")
        if pixels:
            decoded = folder / "received.hevc"
            decoded.write_bytes(b"".join(au for _, au in received))
            compare_pixels(original, decoded, len(expected))
            print(f"{mode}: {len(expected)} identical AUs after AUD removal and "
                  f"{len(expected)} matching 2560x1440 decoded frames", flush=True)

    for mode in ("plain", "aggregate"):
        verify(fixture, frames, mode, True)

    def record(frame):
        n, au = frame
        return struct.pack(">II", len(au), n) + au

    damaged = folder / "case.bin"
    damaged.write_bytes(b"".join(record(f) for f in frames if f[0] != 2))
    verify(damaged, frames[:1] + frames[idrs[1]:], "plain")
    print(f"gap: suppressed dependent frames through frame {idrs[1]}, resumed at "
          f"{idrs[1] + 1}", flush=True)
    # Independent rejection checks. No network session, FIR or simulated transport.
    for bad in (b"", source[:7], source[:-1], struct.pack(">II", 2**21 + 1, 1),
                record(frames[0]) * 2, record(frames[1]), record((1, b"\0\0\0\1\x26\x01\x80"))):
        damaged.write_bytes(bad)
        error = subprocess.run([probe, damaged, wire, "plain"], capture_output=True)
        check(error.returncode == 1, "invalid input accepted or probe crashed")
    print("7 malformed or unsynchronized streams rejected")


if __name__ == "__main__":
    args = argparse.ArgumentParser()
    args.add_argument("probe", type=Path)
    args.add_argument("fixture", type=Path)
    options = args.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        run(options.probe.resolve(), options.fixture.resolve(), Path(temp))
