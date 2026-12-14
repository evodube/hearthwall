"""Writes the translation file translators start from: assets/magelight/Hearthwall/lang/english.json.

Every piece of text a player can read in game: the page's T('...') strings, its fixed text (labels, buttons, hints) and
Hearthwall.dll's (the prompt). Each key is the English; its value is the translation ({0}, {1}: where numbers and names
go). Run by tools/build.py; CI checks it's current."""
import html.parser, json, re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / 'preview' / 'wordwall.html'
OUT = ROOT / 'assets' / 'magelight' / 'Hearthwall' / 'lang' / 'english.json'

# shown by the plugin
PLUGIN = ['Read the wall']
# only in the browser preview (its top bar, its Sound choices, its wall list): never shown in game
PREVIEW_ONLY = {'Wall {0} of {1} · its word sleeps in the stone', 'Bonus: {0} recovers 5% faster.',
                'A perfect reading would make this shout recover 5% faster.'}


class Text(html.parser.HTMLParser):
    """The fixed text of the page's body, skipping scripts, styles and what only the preview shows."""
    SKIP_IDS = {'oGuides', 'oFill'}

    def __init__(self):
        super().__init__(); self.stack = []; self.out = []

    def handle_starttag(self, tag, attrs):
        a = dict(attrs); cls = (a.get('class') or '').split()
        skip = tag in ('script', 'style') or 'ponly' in cls or bool(self.stack and self.stack[-1][1])
        # the preview's top bar: only its Sound button is in game
        if a.get('id') == 'bar': skip = 'bar'
        if self.stack and self.stack[-1][1] == 'bar' and a.get('id') != 'sndBtn': skip = 'bar'
        elif self.stack and self.stack[-1][1] == 'bar': skip = False
        if tag in ('br', 'img', 'input', 'meta', 'link', 'source', 'path', 'circle', 'rect', 'line', 'polyline', 'use'):
            if not skip:
                for k in ('title', 'aria-label', 'placeholder'):
                    if a.get(k): self.out.append(a[k])
            return
        if not skip:
            for k in ('title', 'aria-label', 'placeholder'):
                if a.get(k): self.out.append(a[k])
        self.stack.append((tag, skip))

    def handle_endtag(self, tag):
        while self.stack:
            t, _ = self.stack.pop()
            if t == tag: break

    def handle_data(self, data):
        t = ' '.join(data.split())
        if t and not (self.stack and self.stack[-1][1]) and re.search('[A-Za-z]', t): self.out.append(t)


def main():
    src = SRC.read_text(encoding='utf-8')
    body = src[src.index('<body'):src.index('<script>', src.index('<body'))]
    p = Text(); p.feed(body)
    script = src[src.index('<script>', src.index('<body')):]
    calls = re.findall(r"""\bT\(\s*(?:'((?:[^'\\]|\\.)*)'|"((?:[^"\\]|\\.)*)")""", script)
    keys = []
    for k in p.out + [a or b for a, b in calls] + PLUGIN:
        k = k.replace("\\'", "'").replace('\\"', '"')
        if k and k not in keys and k not in PREVIEW_ONLY: keys.append(k)
    data = {'_about': 'Hearthwall translation. Copy this file to <language>.json (the game\'s language: german, french, spanish, '
                      'italian, polish, russian, japanese, chinese...) and replace each value with its translation, keeping '
                      '{0}, {1} where they are. Keys starting with _ are not shown. Empty values show the English.'}
    data.update({k: k for k in keys})
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(json.dumps(data, ensure_ascii=False, indent=1) + '\n', encoding='utf-8')
    print(f'{OUT.relative_to(ROOT)}: {len(keys)} strings')


if __name__ == '__main__':
    main()
