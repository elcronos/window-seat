"""Where things live. Everything generated goes under work/, which git ignores."""

import os
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
WORK = Path(os.environ.get("WINDOW_SEAT_WORK", ROOT / "work"))
WORK.mkdir(parents=True, exist_ok=True)
