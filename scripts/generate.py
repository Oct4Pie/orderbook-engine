#!/usr/bin/env python3
"""Generate a reproducible multi-symbol, valid synthetic ITCH session."""

import argparse
import random
import struct
from pathlib import Path


def generate(stream, steps, seed):
    rng = random.Random(seed)
    clock = 0
    reference = 0
    active = {}

    def frame(kind, symbol, body):
        nonlocal clock
        clock += 100_000
        header = struct.pack(">cHH", kind, symbol, clock & 65535) + clock.to_bytes(6, "big")
        stream.write(struct.pack(">H", len(header) + len(body)) + header + body)

    def stock(symbol):
        return f"TEST{symbol}".encode().ljust(8)

    def add(symbol, buy, price, shares):
        nonlocal reference
        reference += 1
        body = struct.pack(">QcI8sI", reference, b"B" if buy else b"S", shares, stock(symbol), price)
        attributed = reference % 3 == 0
        frame(b"F" if attributed else b"A", symbol, body + (b"DEMO" if attributed else b""))
        active[reference] = (symbol, buy, price, shares)

    frame(b"S", 0, b"O")
    for symbol in range(1, 9):
        frame(b"R", symbol, stock(symbol) + bytes(20))
    frame(b"S", 0, b"S")
    for symbol in range(1, 9):
        add(symbol, True, 999_900, 500)
        add(symbol, False, 1_000_100, 200)
    frame(b"S", 0, b"Q")
    for step in range(steps):
        selector = rng.randrange(100)
        if not active or selector < 28 or len(active) < 32:
            symbol = rng.randint(1, 8)
            buy = rng.choice((True, False))
            price = 1_000_000 + rng.randint(1, 30) * (-100 if buy else 100)
            add(symbol, buy, price, rng.randint(1, 10) * 25)
            continue
        ref = rng.choice(tuple(active))
        symbol, buy, price, shares = active[ref]
        if selector < 47:
            frame(b"D", symbol, struct.pack(">Q", ref))
            del active[ref]
        elif selector < 65:
            reference += 1
            price += -100 if buy else 100
            frame(b"U", symbol, struct.pack(">QQII", ref, reference, shares, price))
            del active[ref]
            active[reference] = (symbol, buy, price, shares)
        else:
            # Executes target the earliest order at their chosen price.
            kind = rng.choice((b"X", b"E", b"C"))
            if kind != b"X":
                ref = next(key for key, value in active.items() if value[:3] == (symbol, buy, price))
                shares = active[ref][3]
            amount = rng.randint(1, shares)
            body = struct.pack(">QI", ref, amount)
            if kind != b"X":
                body += struct.pack(">Q", step)
            if kind == b"C":
                body += struct.pack(">cI", b"Y", price)
            frame(kind, symbol, body)
            if amount == shares:
                del active[ref]
            else:
                active[ref] = (symbol, buy, price, shares - amount)
    frame(b"S", 0, b"M")
    for ref, (symbol, _, _, _) in active.items():
        frame(b"D", symbol, struct.pack(">Q", ref))
    frame(b"S", 0, b"E")
    frame(b"S", 0, b"C")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--steps", type=int, default=50_000)
    parser.add_argument("--seed", type=int, default=7)
    args = parser.parse_args()
    if not 0 <= args.steps <= 50_000_000:
        parser.error("steps must be between 0 and 50,000,000")
    with args.output.open("wb") as stream:
        generate(stream, args.steps, args.seed)


if __name__ == "__main__":
    main()
