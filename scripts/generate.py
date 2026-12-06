#!/usr/bin/env python3

import argparse
import random
import struct
from pathlib import Path
from typing import BinaryIO


def generate(stream: BinaryIO, steps: int, seed: int) -> None:
    rng = random.Random(seed)
    clock = 0
    reference = 0
    active: dict[int, tuple[int, bool, int, int]] = {}
    levels: dict[tuple[int, bool, int], dict[int, None]] = {}
    ids: list[int] = []
    positions: dict[int, int] = {}

    def remember(ref: int, symbol: int, buy: bool, price: int, shares: int) -> None:
        active[ref] = (symbol, buy, price, shares)
        levels.setdefault((symbol, buy, price), {})[ref] = None
        positions[ref] = len(ids)
        ids.append(ref)

    def forget(ref: int) -> None:
        symbol, buy, price, _ = active.pop(ref)
        level = (symbol, buy, price)
        del levels[level][ref]
        if not levels[level]:
            del levels[level]
        index = positions.pop(ref)
        last = ids.pop()
        if index < len(ids):
            ids[index] = last
            positions[last] = index

    def frame(kind: bytes, symbol: int, body: bytes) -> None:
        nonlocal clock
        clock += 100_000
        header = struct.pack(">cHH", kind, symbol, clock & 65535) + clock.to_bytes(
            6, "big"
        )
        stream.write(struct.pack(">H", len(header) + len(body)) + header + body)

    def stock(symbol: int) -> bytes:
        return f"TEST{symbol}".encode().ljust(8)

    def add(symbol: int, buy: bool, price: int, shares: int) -> int:
        nonlocal reference
        reference += 1
        body = struct.pack(
            ">QcI8sI", reference, b"B" if buy else b"S", shares, stock(symbol), price
        )
        attributed = reference % 3 == 0
        frame(
            b"F" if attributed else b"A",
            symbol,
            body + (b"DEMO" if attributed else b""),
        )
        remember(reference, symbol, buy, price, shares)
        return reference

    def reduce(kind: bytes, ref: int, amount: int, match: int) -> None:
        symbol, buy, price, shares = active[ref]
        body = struct.pack(">QI", ref, amount)
        if kind != b"X":
            body += struct.pack(">Q", match)
        if kind == b"C":
            body += struct.pack(">cI", b"Y", price)
        frame(kind, symbol, body)
        if amount == shares:
            forget(ref)
        else:
            active[ref] = (symbol, buy, price, shares - amount)

    frame(b"S", 0, b"O")
    for symbol in range(1, 9):
        directory = struct.pack(">2sI9sI1s", b"QN", 100, b"NC  TNN2N", 0, b"N")
        frame(b"R", symbol, stock(symbol) + directory)
        frame(b"H", symbol, stock(symbol) + b"T " + b"    ")
    frame(b"S", 0, b"S")
    for symbol in range(1, 9):
        add(symbol, True, 999_900, 500)
        add(symbol, False, 1_000_100, 200)
    frame(b"S", 0, b"Q")
    # At default latency a TEST1 quote lands behind two bids and ahead of the third.
    earlier = add(1, True, 999_900, 25)
    add(2, True, 999_800, 25)
    add(2, True, 999_800, 25)
    later = add(1, True, 999_900, 100)
    reduce(b"E", 1, 500, 1)
    reduce(b"E", earlier, 25, 2)
    reduce(b"E", later, 40, 3)
    for step in range(steps):
        selector = rng.randrange(100)
        if not active or selector < 28 or len(active) < 32:
            symbol = rng.randint(1, 8)
            buy = rng.choice((True, False))
            price = 1_000_000 + rng.randint(1, 30) * (-100 if buy else 100)
            add(symbol, buy, price, rng.randint(1, 10) * 25)
            continue
        ref = rng.choice(ids)
        symbol, buy, price, shares = active[ref]
        if selector < 47:
            frame(b"D", symbol, struct.pack(">Q", ref))
            forget(ref)
        elif selector < 65:
            reference += 1
            price += -100 if buy else 100
            frame(b"U", symbol, struct.pack(">QQII", ref, reference, shares, price))
            forget(ref)
            remember(reference, symbol, buy, price, shares)
        else:
            # Executes target the earliest order at their chosen price.
            kind = rng.choice((b"X", b"E", b"C"))
            if kind != b"X":
                ref = next(iter(levels[(symbol, buy, price)]))
                shares = active[ref][3]
            reduce(kind, ref, rng.randint(1, shares), step + 4)
    frame(b"S", 0, b"M")
    for ref, (symbol, _, _, _) in active.items():
        frame(b"D", symbol, struct.pack(">Q", ref))
    frame(b"S", 0, b"E")
    frame(b"S", 0, b"C")


def main() -> None:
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
