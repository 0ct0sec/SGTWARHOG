"""Exercise the preview converter as a CLI with and without Python assertions."""
from html.parser import HTMLParser
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from urllib.parse import unquote, urlsplit
import zlib


CONVERTER = Path(__file__).resolve().parents[1] / 'tools' / 'ui_preview.py'


class GalleryLinks(HTMLParser):
    def __init__(self):
        super().__init__()
        self.ids = []
        self.links = []

    def handle_starttag(self, tag, attrs):
        for key, value in attrs:
            if key == 'id':
                self.ids.append(value)
            elif key in ('src', 'srcset', 'href'):
                self.links.append(value)


def check_links(root, gallery, expected_images):
    parsed = GalleryLinks()
    parsed.feed(gallery)
    assert len(set(parsed.ids)) == len(parsed.ids)
    assert all(not any(ch.isspace() for ch in anchor) for anchor in parsed.ids)
    linked_images = set()
    for link in parsed.links:
        url = urlsplit(link)
        if link.startswith('#'):
            assert unquote(url.fragment) in parsed.ids, link
        else:
            assert not url.fragment and not url.query and not any(ch in link for ch in ' ,'), link
            image = root / unquote(url.path)
            assert image.is_file(), link
            linked_images.add(image)
    assert linked_images == expected_images


def check_reel(data):
    assert data.startswith(b'\x89PNG\r\n\x1a\n')
    offset = 8
    chunks = []
    while offset < len(data):
        size, kind = struct.unpack_from('>I4s', data, offset)
        payload = data[offset + 8:offset + 8 + size]
        checksum, = struct.unpack_from('>I', data, offset + 8 + size)
        assert checksum == zlib.crc32(kind + payload)
        chunks.append((kind, payload))
        offset += size + 12
    assert [kind for kind, _ in chunks] == [b'IHDR', b'PLTE', b'acTL', b'fcTL', b'IDAT', b'fcTL', b'fdAT', b'IEND']
    assert chunks[2][1] == struct.pack('>II', 2, 0)
    for sequence, index in enumerate((3, 5)):
        assert struct.unpack('>IIIIIHHBB', chunks[index][1]) == (sequence, 2, 1, 0, 0, 40, 1000, 0, 0)
    assert zlib.decompress(chunks[4][1]) == bytes([0, 0, 1])
    assert chunks[6][1][:4] == struct.pack('>I', 2)
    assert zlib.decompress(chunks[6][1][4:]) == bytes([0, 1, 0])


def check_gallery(root, options):
    daylight = root / 'daylight'
    daylight.mkdir(parents=True)
    still = daylight / 'survey.ppm'
    still.write_bytes(b'P6\n2 1\n255\n' + bytes(range(6)))
    reel = daylight / 'reel-test.idx'
    header = b'WARHOGREEL 2 1 2 40 2\n' + bytes(range(6))
    reel.write_bytes(header + bytes([0, 1, 1, 0]))
    special = 'boot-café #1%20, &'
    stills = [still, root / f'{special}.ppm', root / f'{special.replace("%20", " ")}.ppm']
    for frame in stills[1:]:
        frame.write_bytes(still.read_bytes())
    replay = root / f'reel-{special}.idx'
    replay.write_bytes(reel.read_bytes())
    # Both daylight reels lack a daylight still. One has a complete Classic pair.
    orphan = daylight / f'reel-{special.replace("%20", " ")}.idx'
    orphan.write_bytes(reel.read_bytes())
    daylight_replay = daylight / replay.name
    daylight_replay.write_bytes(reel.read_bytes())
    command = [sys.executable, *options, str(CONVERTER), str(root)]
    subprocess.run(command, check=True, capture_output=True)
    gallery = (root / 'index.html').read_text(encoding='utf-8')
    assert 'daylight/survey.png' in gallery and 'daylight/reel-test.png' in gallery
    expected = [*stills, reel, replay, orphan, daylight_replay]
    check_links(root, gallery, {path.with_suffix('.png') for path in expected})
    still_png = still.with_suffix('.png').read_bytes()
    reel_png = reel.with_suffix('.png').read_bytes()
    assert not reel.exists() and b'IDAT' in still_png
    check_reel(reel_png)

    for damaged in (header + b'\x00', header + bytes(5), header + bytes([0, 1, 1, 2])):
        reel.write_bytes(damaged)
        before = set(daylight.iterdir())
        result = subprocess.run(command, capture_output=True, text=True)
        assert result.returncode != 0 and str(reel) in result.stderr
        assert reel.read_bytes() == damaged and reel.with_suffix('.png').read_bytes() == reel_png
        assert set(daylight.iterdir()) == before
    return still_png, reel_png, gallery


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as temporary:
        root = Path(temporary)
        normal = check_gallery(root / 'normal', [])
        optimized = check_gallery(root / 'optimized', ['-O'])
        assert optimized == normal
