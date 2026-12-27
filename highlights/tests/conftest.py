import sys
from pathlib import Path

HIGHLIGHTS_DIR = Path(__file__).resolve().parents[1]
if str(HIGHLIGHTS_DIR) not in sys.path:
    sys.path.insert(0, str(HIGHLIGHTS_DIR))
