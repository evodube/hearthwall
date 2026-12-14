"""Build both outputs from preview/wordwall.html (the spec):
  out/preview/index.html + app.js   the browser preview (the artifact)
  assets/magelight/Hearthwall/views/wall/index.html + wall.js   the page the game shows through Magelight UI
The page is the same code; window.magelight tells it it's in the game (src/WebUi.cpp sends it the wall)."""
import os, re, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
src = open(os.path.join(ROOT, 'preview/wordwall.html'), encoding='utf-8').read()
runes = open(os.path.join(ROOT, 'data/runes.min.json')).read().strip()
voxmap = open(os.path.join(ROOT, 'data/voxmap.json')).read().strip()
a = src.index('<script>\n'); b = src.index('</script>', a)
js = src[a + len('<script>\n'):b].replace('/*RUNES*/', runes).replace('/*VOXMAP*/', voxmap)
html = src[:a] + '<script src="@@JS@@"></script>' + src[b + 9:]

def write(path, text):
    path = os.path.join(ROOT, path); os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, 'w', encoding='utf-8', newline='\n').write(text)

write('out/preview/app.js', js)
write('out/preview/index.html', html.replace('@@JS@@', 'app.js'))

# the game page: local fonts instead of Google's, no preview voice sprites
FONTS = """<style>
@font-face{font-family:"Barlow Condensed";font-weight:300;src:url("../../fonts/BarlowCondensed-Light.ttf")}
@font-face{font-family:"Barlow Condensed";font-weight:400;src:url("../../fonts/BarlowCondensed-Regular.ttf")}
@font-face{font-family:"Barlow Condensed";font-weight:500;src:url("../../fonts/BarlowCondensed-Medium.ttf")}
@font-face{font-family:"Barlow Condensed";font-weight:600;src:url("../../fonts/BarlowCondensed-SemiBold.ttf")}
</style>"""
g = html.replace('@@JS@@', 'wall.js')
g = re.sub(r'<link rel="preconnect"[^>]*>\n', '', g)
g = re.sub(r'<link href="https://fonts.googleapis.com[^>]*>', FONTS, g)
g = re.sub(r'<meta name="claude:search"[^>]*>\n', '', g)
g = g.replace('<title>Word wall preview</title>', '<title>Hearthwall</title>\n<!-- Hearthwall - the word wall, drawn by Magelight UI. GPL-3.0 (LICENSE.txt). Built from preview/wordwall.html by tools/build.py: edit that, not this. -->')
gjs = js.replace(voxmap, '{"words":[],"t":{}}')
write('assets/magelight/Hearthwall/views/wall/index.html', g)
write('assets/magelight/Hearthwall/views/wall/wall.js', '/* Hearthwall - the word wall page. GPL-3.0 (LICENSE.txt). Built from preview/wordwall.html by tools/build.py. */\n' + gjs)
print('built preview and game page', len(js), len(gjs))

# the translation file translators start from (lang/english.json)
import subprocess as _sp, sys as _sys
_sp.run([_sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'strings.py')], check=True)
