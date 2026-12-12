"""Check shared settings bytes in the built device image and distributable companion."""
from html.parser import HTMLParser
from pathlib import Path
import sys
from zipfile import ZipFile


class Dependencies(HTMLParser):
    def __init__(self):
        super().__init__()
        self.names = {'settings.html', 'tiles.webp'}

    def handle_starttag(self, tag, attrs):
        a = dict(attrs)
        url = a.get('src') if tag == 'script' else a.get('href') if tag == 'link' else None
        if url:
            assert url.startswith('/') and not url.startswith('//'), url
            self.names.add(url[1:])


public = Path(__file__).resolve().parents[1] / 'public'
image = Path(sys.argv[1]).read_bytes()
assets = Dependencies()
assets.feed((public / 'settings.html').read_text(encoding='utf-8'))
with ZipFile(sys.argv[2]) as companion:
    for name in sorted(assets.names):
        data = (public / name).read_bytes()
        assert data and companion.read(f'public/{name}') == data, f'companion differs: {name}'
        if name == 'tiles.webp':
            assert len(data) <= 256 * 1024 and b'\0' in data, 'binary fixture must include NUL'
            assert data in image, f'not embedded unchanged: {name}'
        else:
            assert data + b'\0' in image, f'not embedded unchanged: {name}'
        print(f'PASS: identical {name} in companion and firmware')
