"""Verify current and legacy network bearing reports through the console replay."""
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.vision_model import replay


def main():
    prefix = "spectrum: Vision network bearing fit=1 lock=1 deg=45 spread=15 arc=0 bins=8"
    lines = [
        "I (1) " + prefix,
        "I (20) trace: b 20 -65 0 0",
        "I (30) " + prefix + " source=turn elev=-- swing=1.0",
        "I (40) " + prefix + " source=walk elev=-25 swing=4.0",
        "I (50) " + prefix + " source=walk elev=-- swing=4.0",
        "I (60) " + prefix + " source=walk swing=4.0",
    ]
    with TemporaryDirectory() as folder:
        log = Path(folder) / "vision.log"
        log.write_text("\n".join(lines), encoding="utf-8")
        output = StringIO()
        with redirect_stdout(output):
            assert replay.main([str(log), "--truth", "50"]) == 0
    result = output.getvalue().splitlines()
    assert sum(" | firmware: fit=1" in line for line in result) == 1
    assert sum(" | firmware turn: fit=1" in line for line in result) == 1
    walks = [line for line in result if "firmware walk:" in line]
    assert len(walks) == 3
    assert "elevation -25 deg" in walks[0]
    assert "elevation --" in walks[1]
    assert "elevation" not in walks[2]
    assert all("-5 from the truth" in line for line in walks)


if __name__ == "__main__":
    main()
