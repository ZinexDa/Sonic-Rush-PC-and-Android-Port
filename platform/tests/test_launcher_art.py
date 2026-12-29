"""Verify the menu against the ASCP rev 0 reference export without storing its pixels."""
from hashlib import sha256
from pathlib import Path
import subprocess
import sys
import tempfile


def decode(root):
    return subprocess.run([sys.argv[1], 'launcher-art'], cwd=root, capture_output=True, timeout=15)


result = decode(sys.argv[2])
assert result.returncode == 0 and len(result.stdout) == 82624
assert sha256(result.stdout).hexdigest() == 'b4e89cc1e9e42c231e48f949d1e5d9fac9d9f4f35474db2cb46ef64b871d823e'

with tempfile.TemporaryDirectory() as folder:
    for bad in (b'', b'SPAK', b'SPAK\1\0\0\0' + bytes([255]) * 8):
        Path(folder, 'data.pak').write_bytes(bad)
        result = decode(folder)
        assert result.returncode == 1 and result.stdout == b''
