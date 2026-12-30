"""Create the offline fixtures and include all native notices."""
from pathlib import Path
import fixtures
root = Path(__file__).resolve().parents[1]
fixtures.build(root)
for name in ("native/NOTICE.txt", "LICENSE"):
    (root/"build/assets"/Path(name).name).write_bytes((root/name).read_bytes())
