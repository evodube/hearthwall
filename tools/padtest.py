"""The game page played with a controller only: hwPad() for the stick, trigger, X and Y; arrow keys and Enter for the
d-pad and A (as Magelight types them). Usage: padtest.py <url of views/wall/index.html> <out dir> [chromium|webkit]"""
import json, math, sys, time
from playwright.sync_api import sync_playwright
url, out = sys.argv[1], sys.argv[2]; eng = sys.argv[3] if len(sys.argv) > 3 else 'chromium'
with sync_playwright() as p:
    b = getattr(p, eng).launch(); pg = b.new_page(viewport={'width': 1920, 'height': 1080})
    errs = []; pg.on('pageerror', lambda e: errs.append(str(e)))
    pg.add_init_script("window.__m=[]; window.magelight={send:(n,a)=>window.__m.push(JSON.parse(a))};")
    pg.goto(url + '?hwtest'); pg.wait_for_timeout(400)
    pg.evaluate("""hwStart({wall:{loc:'Northwind Summit',w:'LAAS',m:'Life',s:'Aura Whisper',n:1,voice:true},codex:[],
        opts:{guides:true,fill:true,amb:'whisper',trace:'glow',sound:true,shout:'on',vol:{master:.8,amb:.22,fx:.75,ui:.55,voice:1}}})""")
    pad = lambda **k: pg.evaluate(f"hwPad({json.dumps(k)})")
    pad(lx=.6); pg.wait_for_timeout(60); pad(lx=0); pg.wait_for_timeout(400)
    st = lambda: pg.evaluate("(() => { const S = __wall.S(), P = __wall.PAD; const r = S.runes.find(r => !r.done); const s = r && r.strokes.find(s => !s.done);"
                             "return {phase:S.phase, px:P.x, py:P.y, act:!!S.act, s: s ? {t:s.t, pts:s.t==='d'?[s.c]:s.pts, prog:s.prog||0, L:s.L} : null} })()")
    strokes = 0
    for _ in range(80):
        d = st()
        if d['phase'] != 'trace' or not d['s']: break
        s = d['s']; pg.wait_for_timeout(250); d = st()
        if s['t'] == 'd':
            pad(rt=1); pg.wait_for_timeout(50); pad(rt=0); pg.wait_for_timeout(80); strokes += 1; continue
        pad(rt=1); pg.wait_for_timeout(40)
        pts = s['pts']; i = 1
        for _ in range(400):
            d = st()
            if not d['act']: break
            # steer the stick at a point a little ahead on the mark
            prog = d['s']['prog'] if d['s'] else s['L']
            tgt = pts[-1]
            acc = 0
            for k in range(1, len(pts)):
                acc += math.dist(pts[k-1], pts[k])
                if acc > prog + 40: tgt = pts[k]; break
            dx, dy = tgt[0] - d['px'], tgt[1] - d['py']; m = math.hypot(dx, dy) or 1
            pad(rt=1, lx=dx/m*.8, ly=-dy/m*.8); pg.wait_for_timeout(30)
        pad(rt=0, lx=0, ly=0); pg.wait_for_timeout(120); strokes += 1
    print('strokes', strokes, 'phase', st()['phase'])
    pg.screenshot(path=f'{out}/pad_traced.png')
    pg.wait_for_timeout(1500)
    print('phase', pg.evaluate("__wall.S().phase"))
    import os
    if os.environ.get('NAVDBG'):
        f = lambda: pg.evaluate("(()=>{const e=document.querySelector('.padfocus');if(!e)return null;const r=e.getBoundingClientRect();return e.textContent+'@'+Math.round(r.x)+','+Math.round(r.y)})()")
        print('start', f())
        for k in ['ArrowRight'] * 3 + ['ArrowLeft'] * 4 + ['ArrowUp', 'ArrowDown', 'ArrowDown', 'ArrowLeft', 'ArrowRight']:
            pg.keyboard.press(k); pg.wait_for_timeout(60); print(k, f())
    # read with the d-pad: the right tiles into the slots
    answer = pg.evaluate("__wall.S().runes.filter(r => !r.named).map(r => r.id)")
    for rid in answer:
        foc = lambda: pg.evaluate("(() => { const e = document.querySelector('.padfocus'); return e ? e.textContent : null })()")
        # steer the focus toward the tile: the d-pad way it lies
        for _ in range(20):
            if foc() == rid: break
            k = pg.evaluate('''rid => { const f = document.querySelector('.padfocus'); const t = [...document.querySelectorAll('#tray .tile:not([disabled])')].find(e => e.textContent === rid);
                const a = f.getBoundingClientRect(), b = t.getBoundingClientRect(), dx = b.x - a.x, dy = b.y - a.y;
                return Math.abs(dy) > 20 ? (dy > 0 ? 'ArrowDown' : 'ArrowUp') : (dx > 0 ? 'ArrowRight' : 'ArrowLeft') }''', rid)
            pg.keyboard.press(k); pg.wait_for_timeout(40)
        print("  focus", foc(), "for", rid, pg.evaluate("[...document.querySelectorAll('#tray .tile')].map(e=>e.textContent+(e.disabled?'-':'')).join(' ')"))
        if foc() == rid: pg.keyboard.press('Enter'); pg.wait_for_timeout(120)
    pg.screenshot(path=f'{out}/pad_read.png')
    pad(y=True); pg.wait_for_timeout(60); pad(y=False)
    pg.wait_for_timeout(6500)
    print('phase', pg.evaluate("__wall.S().phase"), 'focus', pg.evaluate("(() => { const e = document.querySelector('.padfocus'); return e ? e.textContent : null })()"))
    pg.screenshot(path=f'{out}/pad_result.png')
    print('messages', [m['a'] for m in pg.evaluate('window.__m') if m['a'] not in ('traceMove', 'play', 'ambLevel')])
    print('errors', errs)
    b.close()
