#!/usr/bin/env python3
"""Read Dream Chord's timing measurements from a running card (CARD_PROFILE builds).

Talks to OpenOCD's Tcl port and reads the dream_profile struct (see profile.h)
straight from RAM while the card keeps playing: nothing is halted.

    python3 scripts/read_profile.py <address of dream_profile> [host] [port]

Get the address from the build:   arm-none-eabi-nm build-profile/dream_chord.elf | grep dream_profile
"""
import socket
import struct
import sys

END = b"\x1a"


def tcl(sock, command):
    sock.sendall(command.encode() + END)
    reply = b""
    while not reply.endswith(END):
        chunk = sock.recv(4096)
        if not chunk:
            break
        reply += chunk
    return reply[:-1].decode()


def read_words(sock, address, count):
    # read_memory returns the words as a Tcl list of hex values.
    text = tcl(sock, f"read_memory 0x{address:08x} 32 {count}")
    return [int(word, 0) for word in text.split()]


# The layout of DreamProfile in profile.h: (name, format) in order.
FIELDS = [
    ("samples", "I"), ("audioMax", "I"), ("audioTotal", "Q"),
    ("processMax", "I"), ("_pad1", "I"), ("processTotal", "Q"),
    ("cvPwmCount", "I"), ("cvPwmMax", "I"), ("cvPwmTotal", "Q"),
    ("overBudget", "I"), ("intervalMin", "I"), ("intervalMax", "I"), ("lateStarts", "I"),
    ("elapsed", "Q"), ("budget", "I"), ("stress", "I"),
]
FORMAT = "<" + "".join(f for _, f in FIELDS)


def main():
    address = int(sys.argv[1], 16)
    host = sys.argv[2] if len(sys.argv) > 2 else "127.0.0.1"
    port = int(sys.argv[3]) if len(sys.argv) > 3 else 6666
    with socket.create_connection((host, port), timeout=5) as sock:
        words = read_words(sock, address, struct.calcsize(FORMAT) // 4)
    p = dict(zip([n for n, _ in FIELDS], struct.unpack(FORMAT, struct.pack(f"<{len(words)}I", *words))))
    if p["samples"] == 0 or p["budget"] == 0:
        print("No measurements yet: is a CARD_PROFILE build running?")
        return 1
    budget = p["budget"]
    elapsed = max(p["elapsed"], 1)
    audio_avg = p["audioTotal"] / p["samples"]
    process_avg = p["processTotal"] / p["samples"]
    cv_avg = p["cvPwmTotal"] / max(p["cvPwmCount"], 1)
    load = (p["audioTotal"] + p["cvPwmTotal"]) / elapsed
    print(f"{'STRESS' if p['stress'] else 'Normal'} build, {p['samples']:,} samples measured "
          f"({p['samples'] / 48000:.0f} s), budget {budget} cycles per sample\n")
    print(f"  Audio interrupt (ComputerCard + ProcessSample)")
    print(f"     longest {p['audioMax']:5d} cycles  {100 * p['audioMax'] / budget:5.1f}% of a sample")
    print(f"     average {audio_avg:7.1f}        {100 * audio_avg / budget:5.1f}%")
    print(f"  ProcessSample alone")
    print(f"     longest {p['processMax']:5d} cycles  {100 * p['processMax'] / budget:5.1f}%")
    print(f"     average {process_avg:7.1f}        {100 * process_avg / budget:5.1f}%")
    print(f"  CV-output PWM interrupt: {p['cvPwmCount'] / (elapsed / budget) :.2f} per sample, "
          f"longest {p['cvPwmMax']} cycles, average {cv_avg:.1f}")
    print(f"  Core 0 busy overall: {100 * load:.1f}%")
    print(f"  Gap between audio interrupts: {p['intervalMin']}..{p['intervalMax']} cycles "
          f"(should stay close to {budget})")
    print(f"  Audio interrupts over budget: {p['overBudget']}   starts >10% early/late: {p['lateStarts']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
