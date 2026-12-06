"""Reject the second worker launch, which used to leave the first worker blocked."""

import os
import subprocess
import sys

benchmark, interposer = sys.argv[1:]
result = subprocess.run(
    [benchmark], env={**os.environ, "DYLD_INSERT_LIBRARIES": interposer, "LC_ALL": "C"},
    capture_output=True, text=True, timeout=15,
)
assert result.returncode == 1 and "Resource temporarily unavailable" in result.stderr, result
assert "queue_hop,padded," in result.stdout and "queue_hop,packed," not in result.stdout, result
