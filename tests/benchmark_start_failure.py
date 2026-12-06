"""Force the benchmark's worker launch to fail and require orderly termination."""

import os
import subprocess
import sys

benchmark, interposer = sys.argv[1:]
result = subprocess.run(
    [benchmark], env={**os.environ, "DYLD_INSERT_LIBRARIES": interposer, "LC_ALL": "C"},
    capture_output=True, text=True, timeout=15,
)
assert result.returncode == 1 and "Resource temporarily unavailable" in result.stderr, result
assert "parse_apply,tree,4096," in result.stdout and "queue_hop," not in result.stdout, result
