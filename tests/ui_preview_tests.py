"""Exercise the preview converter as a CLI with and without Python assertions."""
from pathlib import Path
import subprocess
import sys
import tempfile


CONVERTER = Path(__file__).resolve().parents[1] / 'tools' / 'ui_preview.py'


def check_gallery(root, options):
    daylight = root / 'daylight'
    daylight.mkdir(parents=True)
    still = daylight / 'survey.ppm'
    still.write_bytes(b'P6\n2 1\n255\n' + bytes(range(6)))
    reel = daylight / 'reel-test.idx'
    header = b'WARHOGREEL 2 1 2 40 2\n' + bytes(range(6))
    reel.write_bytes(header + bytes([0, 1, 1, 0]))
    command = [sys.executable, *options, str(CONVERTER), str(root)]
    subprocess.run(command, check=True, capture_output=True)
    gallery = (root / 'index.html').read_text(encoding='utf-8')
    assert 'daylight/survey.png' in gallery and 'daylight/reel-test.png' in gallery
    still_png = still.with_suffix('.png').read_bytes()
    reel_png = reel.with_suffix('.png').read_bytes()
    assert not reel.exists() and b'IDAT' in still_png and b'fdAT' in reel_png

    for damaged in (header + b'\x00', header + bytes([0, 1, 1, 2])):
        reel.write_bytes(damaged)
        result = subprocess.run(command, capture_output=True, text=True)
        assert result.returncode != 0 and str(reel) in result.stderr
        assert reel.read_bytes() == damaged and reel.with_suffix('.png').read_bytes() == reel_png
    return still_png, reel_png, gallery


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as temporary:
        root = Path(temporary)
        normal = check_gallery(root / 'normal', [])
        optimized = check_gallery(root / 'optimized', ['-O'])
        assert optimized == normal
