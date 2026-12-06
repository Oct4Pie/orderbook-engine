#!/usr/bin/env python3

import argparse
import gzip
import struct
from pathlib import Path
from typing import Protocol

LENGTHS = {
    ord(tag): length
    for tag, length in {
        "S": 12,
        "R": 39,
        "H": 25,
        "h": 21,
        "Y": 20,
        "L": 26,
        "V": 35,
        "W": 12,
        "K": 28,
        "J": 35,
        "A": 36,
        "F": 40,
        "E": 31,
        "C": 36,
        "X": 23,
        "D": 19,
        "U": 35,
        "P": 44,
        "Q": 40,
        "B": 19,
        "I": 50,
        "N": 20,
        "O": 48,
    }.items()
}
U16 = struct.Struct(">H").unpack_from
U64 = struct.Struct(">Q").unpack_from
U32 = struct.Struct(">I").unpack_from
REDUCE = struct.Struct(">QI").unpack_from
REPLACE = struct.Struct(">QQII").unpack_from
ADD = struct.Struct(">QcI").unpack_from
MASK = (1 << 64) - 1
Orders = dict[int, tuple[int, bool, int, int]]


class Readable(Protocol):
    def read(self, size: int, /) -> bytes: ...


def checkpoint(active: Orders, label: str, sequence: int) -> None:
    # Stable sort keeps dictionary arrival order within each price.
    def priority(item: tuple[int, tuple[int, bool, int, int]]) -> tuple[int, bool, int]:
        _, (symbol, sell, price, _) = item
        return symbol, sell, price if sell else -price

    digest = 14695981039346656037
    previous = -1
    levels = 0
    for order_id, (symbol, sell, price, shares) in sorted(active.items(), key=priority):
        key = (symbol << 33) | (sell << 32) | price
        if key != previous:
            levels += 1
            previous = key
        for word in (key, order_id, shares):
            digest = ((digest ^ word) * 1099511628211) & MASK
    print(f"{label},{sequence},{len(active)},{levels},{digest:x}", flush=True)


def replay(stream: Readable, interval: int, require_day: bool) -> None:
    active: Orders = {}
    sequence = 0
    carry = b""
    day_events: list[str] = []
    end_seen = False
    while chunk := stream.read(2**20):
        data = carry + chunk
        offset = 0
        while offset + 2 <= len(data):
            length = U16(data, offset)[0]
            start_at = offset + 2
            next_offset = start_at + length
            if next_offset > len(data):
                break
            if end_seen:
                raise ValueError("frame after End of Messages")
            sequence += 1
            kind = data[start_at] if length else 0
            if LENGTHS.get(kind) != length:
                raise ValueError(
                    f"invalid frame {sequence} type {kind} length {length}"
                )
            body = start_at + 11
            if require_day and sequence == 1 and (kind != 83 or data[body] != ord("O")):
                raise ValueError("capture must start with the full-day O event")
            if kind in (65, 70):  # A, F
                ref, side, quantity = ADD(data, body)
                if ref in active or side not in (b"B", b"S") or not quantity:
                    raise ValueError(f"invalid addition at frame {sequence}")
                active[ref] = (
                    U16(data, start_at + 1)[0],
                    side == b"S",
                    U32(data, start_at + 32)[0],
                    quantity,
                )
            elif kind in (69, 67, 88):  # E, C, X
                ref, quantity = REDUCE(data, body)
                symbol, sell, price, old_quantity = active[ref]
                if (
                    not 0 < quantity <= old_quantity
                    or U16(data, start_at + 1)[0] != symbol
                ):
                    raise ValueError(f"invalid reduction at frame {sequence}")
                if quantity == old_quantity:
                    del active[ref]
                else:
                    active[ref] = (symbol, sell, price, old_quantity - quantity)
            elif kind == 68:  # D
                ref = U64(data, body)[0]
                if U16(data, start_at + 1)[0] != active[ref][0]:
                    raise ValueError(f"invalid deletion at frame {sequence}")
                del active[ref]
            elif kind == 85:  # U
                old, new, quantity, price = REPLACE(data, body)
                symbol, sell, _, _ = active[old]
                if (
                    new in active
                    or not quantity
                    or U16(data, start_at + 1)[0] != symbol
                ):
                    raise ValueError(f"invalid replacement at frame {sequence}")
                del active[old]
                active[new] = (symbol, sell, price, quantity)
            if kind == 83:  # S
                code = chr(data[body])
                if code not in "OSQMEC":
                    raise ValueError("invalid system event code")
                if require_day:
                    day_events.append(code)
                    if not "OSQMEC".startswith("".join(day_events)):
                        raise ValueError(
                            f"unexpected full-day event at frame {sequence}"
                        )
                end_seen = code == "C"
                checkpoint(active, code, sequence)
            elif interval and sequence % interval == 0:
                checkpoint(active, "P", sequence)
            offset = next_offset
        carry = data[offset:]
    if carry:
        raise ValueError("truncated ITCH frame")
    if require_day and "".join(day_events) != "OSQMEC":
        raise ValueError("capture lacks full-day OSQMEC events")
    checkpoint(active, "F", sequence)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("--checkpoint", type=int, default=25_000_000)
    parser.add_argument("--require-day", action="store_true")
    args = parser.parse_args()
    with args.capture.open("rb") as raw:
        if raw.peek(2)[:2] == b"\x1f\x8b":
            with gzip.GzipFile(fileobj=raw) as stream:
                replay(stream, args.checkpoint, args.require_day)
        else:
            replay(raw, args.checkpoint, args.require_day)


if __name__ == "__main__":
    main()
