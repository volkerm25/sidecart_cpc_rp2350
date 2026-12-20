#!/usr/bin/env python3
"""Send a firmware to the Pico 2 W over Wi-Fi (rp/src/include/fwupdate.h).

    tools/upload.py <address> <firmware.uf2>
    tools/upload.py <address>                 only show what runs there

The ST must show the app's setup menu, which also shows the address.
"""
import hashlib
import socket
import struct
import sys
import time

PORT = 6128
FLASH_BASE = 0x10000000
IMAGE_MAX = 0x100000
UF2_MAGIC = (0x0A324655, 0x9E5D5157, 0x0AB16F30)
RP2350_ARM_S = 0xE48BFF59
RESTART_WAIT = 90  # seconds, with the Wi-Fi's connect


def read_uf2(path):
    """The image as it lies in flash, gaps filled with 0xFF."""
    data = open(path, "rb").read()
    if len(data) % 512:
        sys.exit(f"{path}: not a UF2 file")
    image = bytearray()
    for at in range(0, len(data), 512):
        block = data[at:at + 512]
        m0, m1, _, addr, size, _, _, family = struct.unpack("<8I", block[:32])
        if (m0, m1, struct.unpack("<I", block[508:])[0]) != UF2_MAGIC:
            sys.exit(f"{path}: not a UF2 file")
        if family != RP2350_ARM_S:  # the block for erratum E10
            continue
        start = addr - FLASH_BASE
        if start < 0 or start + size > IMAGE_MAX:
            sys.exit(f"{path}: address {addr:#x} is outside the firmware")
        image.extend(b"\xff" * (start + size - len(image)))
        image[start:start + size] = block[32:32 + size]
    if not image:
        sys.exit(f"{path}: not a firmware for the Pico 2")
    return bytes(image)


def connect(address, timeout=5):
    return socket.create_connection((address, PORT), timeout=timeout)


def header(command, image=b""):
    return struct.pack("<4sc3xI16s", b"CPCU", command, len(image),
                       hashlib.md5(image).digest())


def line(sock):
    text = b""
    while not text.endswith(b"\n"):
        part = sock.recv(128)
        if not part:
            break
        text += part
    return text.decode("ascii", "replace").strip()


def info(address, timeout=5):
    with connect(address, timeout) as sock:
        sock.sendall(header(b"I"))
        return line(sock)


def upload(address, image):
    with connect(address) as sock:
        sock.settimeout(20)
        sock.sendall(header(b"U", image))
        answer = line(sock)
        if answer != "READY":
            sys.exit(f"Refused: {answer or 'no answer'}")
        for at in range(0, len(image), 4096):
            sock.sendall(image[at:at + 4096])
            print(f"\r{min(at + 4096, len(image)) * 100 // len(image):3d} %",
                  end="", flush=True)
        print()
        answer = line(sock)
        if answer != "OK":
            sys.exit(f"Failed: {answer or 'no answer'}")


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    address = sys.argv[1]
    image = read_uf2(sys.argv[2]) if len(sys.argv) == 3 else None
    try:
        print(f"Running: {info(address)}")
        if image is None:
            return
        print(f"Sending {len(image)} bytes to {address}")
        upload(address, image)
    except OSError as err:
        sys.exit(f"{address}: {err}")
    print("Installing, waiting for the restart ...")
    time.sleep(5)
    end = time.time() + RESTART_WAIT
    while time.time() < end:
        try:
            print(f"Running: {info(address, 2)}")
            return
        except OSError:
            time.sleep(1)
    sys.exit("The module has not come back to the network. If the ST does not "
             "show the menu either, install over USB (BOOTSEL).")


if __name__ == "__main__":
    main()
