import gzip
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ITCH, MATCH, CASE = sys.argv[1:]
CAPACITY = ("--orders", "8000", "--levels", "8000", "--flat-depth", "32")
MODES: tuple[tuple[str, ...], ...] = ((), ("--threaded",))


def run(*args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(args, check=True, capture_output=True, text=True, timeout=20)


def fails(*args: str, reason: str) -> subprocess.CompletedProcess[str]:
    result = subprocess.run(
        args, check=False, capture_output=True, text=True, timeout=20
    )
    assert result.returncode == 1 and reason in result.stderr, (args, result)
    assert not any(
        line.startswith(("F,", "final,")) for line in result.stdout.splitlines()
    ), result
    return result


def synthetic(work: Path) -> Path:
    sample = work / "test.itch"
    run(
        sys.executable,
        str(ROOT / "scripts/generate.py"),
        str(sample),
        "--steps",
        "4000",
    )
    return sample


def replay_oracle(work: Path) -> None:
    sample = synthetic(work)
    compressed = sample.with_suffix(".gz")
    compressed.write_bytes(gzip.compress(sample.read_bytes()))
    flags = ("--checkpoint", "101", "--require-day")
    expected = run(
        sys.executable, str(ROOT / "scripts/reference.py"), str(sample), *flags
    ).stdout
    for layout in ("--tree", "--array"):
        for path in (sample, compressed):
            for mode in MODES:
                result = run(
                    ITCH,
                    str(path),
                    layout,
                    *flags,
                    *CAPACITY,
                    "--ticker",
                    "TEST1",
                    *mode,
                )
                assert result.stdout == expected, (layout, path, mode)
                assert "strategy orders=" in result.stderr


def frame(kind: bytes, body: bytes, symbol: int = 0) -> bytes:
    payload = struct.pack(">cH8x", kind, symbol) + body
    return struct.pack(">H", len(payload)) + payload


def addition(ref: int, quantity: int) -> bytes:
    return frame(b"A", struct.pack(">QcI8sI", ref, b"B", quantity, b"TEST    ", 100), 1)


def replay_boundaries(work: Path) -> None:
    sample = work / "buffer.itch"
    opening = frame(b"S", b"O") + frame(b"S", b"S") + addition(9, 20)
    # Put the two bytes of the C frame's length on opposite sides of the C++ refill.
    prefix = opening + frame(b"B", bytes(8)) * 17 + frame(b"Y", bytes(9)) * 23_812
    assert len(prefix) == 512 * 1024 - 1
    # The execution prints at 300, but the remaining order stays at price 100.
    execution = frame(b"C", struct.pack(">QIQcI", 9, 7, 1, b"Y", 300), 1)
    raw = (
        prefix
        + execution
        + addition(2, 12)
        + frame(b"S", b"Q")
        + frame(b"U", struct.pack(">QQII", 9, 1, 10, 100), 1)
        + b"".join(frame(b"S", bytes([code])) for code in b"MEC")
    )
    sample.write_bytes(raw)
    flags = ("--checkpoint", "0", "--require-day")
    expected = run(
        sys.executable, str(ROOT / "scripts/reference.py"), str(sample), *flags
    ).stdout
    split = len(prefix) + 17
    compressed = work / "buffer.gz"
    compressed.write_bytes(gzip.compress(raw[:split]) + gzip.compress(raw[split:]))
    for layout in ("--tree", "--array"):
        for path in (sample, compressed):
            for mode in MODES:
                result = run(ITCH, str(path), layout, *flags, *CAPACITY, *mode)
                assert result.stdout == expected, (layout, path, mode)


def replay_failures(work: Path) -> None:
    sample = synthetic(work)
    raw = sample.read_bytes()
    corrupt = work / "broken.itch"
    for mode in MODES:
        corrupt.write_bytes(raw[:-1])
        fails(ITCH, str(corrupt), *CAPACITY, *mode, reason="truncated ITCH frame")
        fails(
            ITCH,
            str(sample),
            "--orders",
            "1",
            "--levels",
            "8",
            *mode,
            reason="book error",
        )
        corrupt.write_bytes(raw[:14])
        fails(ITCH, str(corrupt), *CAPACITY, *mode, "--require-day", reason="full-day")
        corrupt.write_bytes(raw + raw[:14])
        fails(ITCH, str(corrupt), *CAPACITY, *mode, reason="after End of Messages")
        compressed = gzip.compress(raw)
        corrupt.write_bytes(compressed[:-6])
        fails(ITCH, str(corrupt), *CAPACITY, *mode, reason="unexpected end of file")
        crc = compressed[-8] ^ 1
        corrupt.write_bytes(compressed[:-8] + bytes([crc]) + compressed[-7:])
        fails(ITCH, str(corrupt), *CAPACITY, *mode, reason="gzip read failed")
        fails(
            ITCH,
            str(sample),
            *CAPACITY,
            *mode,
            "--ticker",
            "NOPE",
            reason="ticker was not",
        )
        fails(
            ITCH,
            str(sample),
            *CAPACITY,
            *mode,
            "--ticker",
            "TEST1",
            "--fee",
            "1e308",
            reason="strategy accounting overflow",
        )


def threaded_shutdown(work: Path) -> None:
    # More than two ring lengths of valid frames surround a consumer error. A
    # producer blocked on a full queue must be stoppable during stack unwinding.
    sample = work / "threaded.itch"
    padding = frame(b"Y", bytes(9)) * 18_000
    add = addition(9, 20)
    foreign_cancel = frame(b"X", struct.pack(">QI", 9, 1), 2)
    for layout in ("--tree", "--array"):
        sample.write_bytes(padding + add + foreign_cancel + padding)
        fails(
            ITCH,
            str(sample),
            *CAPACITY,
            layout,
            "--threaded",
            reason="book error 1 at frame 18002 type X id 9 locate 2",
        )
        sample.write_bytes(padding + add + b"\x00\x24A")
        result = fails(
            ITCH,
            str(sample),
            *CAPACITY,
            layout,
            "--threaded",
            "--checkpoint",
            "18001",
            reason="truncated ITCH frame",
        )
        assert result.stdout.startswith("P,18001,1,1,"), result


def day_events(work: Path) -> None:
    sample = work / "day.itch"
    for codes in (b"OC", b"OSQMOC", b"SOQMEC", b"OSQEC"):
        sample.write_bytes(b"".join(frame(b"S", bytes([code])) for code in codes))
        for mode in MODES:
            fails(
                ITCH, str(sample), *CAPACITY, *mode, "--require-day", reason="full-day"
            )
        fails(
            sys.executable,
            str(ROOT / "scripts/reference.py"),
            str(sample),
            "--require-day",
            reason="full-day",
        )
    sample.write_bytes(frame(b"S", b"\n"))
    result = fails(ITCH, str(sample), *CAPACITY, reason="malformed")
    assert result.stdout == ""


def match_determinism(work: Path) -> None:
    log = ROOT / "examples/orders.log.txt"
    expected = (
        "order,1,1,0,80\norder,2,1,0,75\norder,3,2,0,200\n"
        "trade,1,4,1000100,80\ntrade,2,4,1000100,20\norder,4,0,100,0\n"
        "order,5,3,0,80\ntrade,2,6,1000100,55\norder,6,2,55,5\n"
        "cancel,2,2\nfinal,0,0,cbf29ce484222325\n"
    )
    assert run(MATCH, str(log)).stdout == expected

    # Verify replay determinism with resting state, surviving quantities, and
    # owner rejection. The example's empty digest cannot catch lost state.
    live = work / "live.txt"
    live.write_text(
        "LIMIT 1 2 S 100 10\nLIMIT 2 3 S 100 20\nCANCEL 1 3\nIOC 3 3 B 100 7\n"
    )
    first = run(MATCH, str(live)).stdout
    assert first.splitlines()[2:5] == ["cancel,1,1", "trade,1,3,100,7", "order,3,0,7,0"]
    assert first.splitlines()[-1].startswith("final,2,1,")
    assert run(MATCH, str(live)).stdout == first


def malformed_commands(work: Path) -> None:
    log = work / "bad.txt"
    for body, reason in (
        ("LIMIT 1 2 B 12 -1", "invalid numeric field"),
        ("LIMIT 18446744073709551616 2 B 12 1", "invalid numeric field"),
        ("LIMIT 1 2 B 4294967296 1", "invalid numeric field"),
        ("LIMIT 1 2 B 12", "missing numeric field"),
        ("LIMIT 1 2 X 12 7", "invalid side"),
        ("STOP 1 2 B 12 7", "invalid order type"),
        ("CANCEL 1 2 extra", "unexpected trailing field"),
        ("#" + "x" * 256, "command line exceeds 256 bytes"),
        ("LIMIT 4 3 B 12 1\0", "invalid numeric field"),
    ):
        log.write_text(
            f"# initial command\nLIMIT 1 2 S 12 7\n{body}\nMARKET 3 3 B 0 7\n"
        )
        result = fails(MATCH, str(log), reason=f"line 3 {reason}")
        assert result.stdout == "order,1,1,0,7\n", result
    log.write_bytes(b"#" + b"x" * 255 + b"\nLIMIT 1 2 B 12 7")
    assert run(MATCH, str(log)).stdout.startswith("order,1,1,0,7\n")


def output_failures(work: Path) -> None:
    sample = synthetic(work)
    for command, reason in (
        (
            (MATCH, str(ROOT / "examples/orders.log.txt")),
            "failed to write matching output",
        ),
        ((ITCH, str(sample), *CAPACITY), "failed to write checkpoint"),
        ((ITCH, str(sample), *CAPACITY, "--threaded"), "failed to write checkpoint"),
    ):
        reader, writer = os.pipe()
        os.close(reader)
        with os.fdopen(writer, "wb") as output:
            # Inherit Python's ignored SIGPIPE so the CLI has to report the failed write.
            result = subprocess.run(
                command,
                check=False,
                stdout=output,
                stderr=subprocess.PIPE,
                text=True,
                restore_signals=False,
                timeout=20,
            )
        assert result.returncode == 1 and reason in result.stderr, result


def download_integrity(work: Path) -> None:
    scripts = work / "scripts"
    scripts.mkdir()
    download = scripts / "download_sample.sh"
    shutil.copyfile(ROOT / "scripts" / download.name, download)
    fake_bin = work / "bin"
    fake_bin.mkdir()
    curl = fake_bin / "curl"
    curl.write_text(
        '#!/usr/bin/env bash\nprintf "bad download" > "${!#}"\ntouch curl-called\n'
    )
    curl.chmod(0o755)
    env = {**os.environ, "PATH": f"{fake_bin}{os.pathsep}{os.environ['PATH']}"}
    command = ("bash", str(download))
    sample = work / "data" / "12302019.NASDAQ_ITCH50.gz"
    result = subprocess.run(command, check=False, env=env, capture_output=True, timeout=20)
    assert result.returncode == 1 and (work / "curl-called").exists(), result
    assert not sample.exists() and not sample.with_suffix(".gz.part").exists()
    (work / "curl-called").unlink()
    sample.write_bytes(b"corrupt cached sample")
    result = subprocess.run(command, check=False, env=env, capture_output=True, timeout=20)
    assert result.returncode == 1 and not (work / "curl-called").exists(), result
    assert sample.read_bytes() == b"corrupt cached sample"


def main() -> None:
    cases = {
        "replay_oracle": replay_oracle,
        "replay_boundaries": replay_boundaries,
        "replay_failures": replay_failures,
        "threaded_shutdown": threaded_shutdown,
        "match_determinism": match_determinism,
        "malformed_commands": malformed_commands,
        "output_failures": output_failures,
        "day_events": day_events,
        "download_integrity": download_integrity,
    }
    with tempfile.TemporaryDirectory(prefix="case-", dir=Path.cwd()) as work:
        cases[CASE](Path(work))


if __name__ == "__main__":
    main()
