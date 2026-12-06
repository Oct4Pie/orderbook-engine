"""Exercise real CLI entry points against the independent oracle and command log."""

import gzip
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ITCH, MATCH = sys.argv[1:]


def run(*args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(args, check=True, capture_output=True, text=True, timeout=20)


def fails(*args: str, reason: str) -> subprocess.CompletedProcess[str]:
    result = subprocess.run(args, check=False, capture_output=True, text=True, timeout=20)
    assert result.returncode == 1 and reason in result.stderr, (args, result)
    return result


def main() -> None:
    with tempfile.TemporaryDirectory() as work:
        sample = Path(work) / "test.itch"
        run(sys.executable, str(ROOT / "scripts/generate.py"), str(sample), "--steps", "4000")
        expected = run(sys.executable, str(ROOT / "scripts/reference.py"), str(sample),
                       "--checkpoint", "101", "--require-day").stdout
        raw = sample.read_bytes()
        compressed = sample.with_suffix(".gz")
        compressed.write_bytes(gzip.compress(raw))
        for layout in ("--tree", "--array"):
            for path, flags in ((sample, []), (compressed, ["--threaded"])):
                result = run(ITCH, str(path), layout, "--require-day", "--checkpoint", "101",
                             "--orders", "8000", "--levels", "8000", "--flat-depth", "32",
                             "--ticker", "TEST1", *flags)
                assert result.stdout == expected, (layout, path)
                assert "strategy orders=" in result.stderr
        corrupt = sample.with_suffix(".bad")
        corrupt.write_bytes(raw[:-1])
        for flags in ([], ["--threaded"]):
            fails(ITCH, str(corrupt), *flags, reason="truncated ITCH frame")
            fails(ITCH, str(sample), "--orders", "1", *flags, reason="book error")
        corrupt.write_bytes(raw[:14])
        fails(ITCH, str(corrupt), "--require-day", reason="full-day")
        corrupt.write_bytes(raw + raw[:14])
        fails(ITCH, str(corrupt), reason="after End of Messages")
        corrupt.write_bytes(compressed.read_bytes()[:-6])
        fails(ITCH, str(corrupt), reason="unexpected end of file")
        result = fails(ITCH, str(sample), "--ticker", "NOPE", reason="ticker was not")
        assert not any(line.startswith("F,") for line in result.stdout.splitlines()), result
        log = ROOT / "examples/orders.log.txt"
        expected_match = (
            "order,1,1,0,80\norder,2,1,0,75\norder,3,2,0,200\n"
            "trade,1,4,1000100,80\ntrade,2,4,1000100,20\norder,4,0,100,0\n"
            "order,5,3,0,80\ntrade,2,6,1000100,55\norder,6,2,55,5\n"
            "cancel,2,2\nfinal,0,0,cbf29ce484222325\n"
        )
        assert run(MATCH, str(log)).stdout == expected_match
        assert run(MATCH, str(log)).stdout == expected_match
        corrupt.write_text("LIMIT 1 2 B 12 -1\n")
        fails(MATCH, str(corrupt), reason="invalid numeric field")


if __name__ == "__main__":
    main()
