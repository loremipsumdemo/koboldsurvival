"""Paints the game's emote pictures with a local ComfyUI: data/emote/<file>.png, 48 x 48, see-through, shown in the bubble.

Needs: Python 3 with Pillow, and ComfyUI running at http://127.0.0.1:8188 (or --start), as tools/make_items_ai.py does; its
functions (run, the cut-out, contact_sheet, wait_for_no_game, start_server) are used from there, not copied.

  python tools/make_emotes_ai.py --tries 4 --start     paint every emote 4 times (seeds 1000 x number + 0..3) and write
                                                      out/art_preview/emotes_ai_tries.png, each try in its bubble, to pick from;
                                                      nothing goes into data/ (the cut-outs are kept in out/art_preview/emotes_big/)
  python tools/make_emotes_ai.py --write              the picked tries (PICKS) made into data/emote/ from those cut-outs, with
                                                      no painting; then run tools/make_emotes.py for the bubble and the rest
  python tools/make_emotes_ai.py --ids 21,32 --tries 4 --start   only those emotes

Each prompt says what the emote means, not what the old symbol looked like (Playing: two dice and a playing card). The bubble no
longer carries the type's colour, so a warning or an alarm is yellow or red in the picture itself. An emote not in PICKS keeps
make_emotes.py's code-drawn symbol. It waits while koboldsurvival.exe is open, so the GPU runs one job at a time.
"""
import argparse
import os
import sys

from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_items_ai as ai  # noqa: E402
from asset_names import numbered_files  # noqa: E402

BIG = os.path.join(ai.PREVIEW, 'emotes_big')
OUT = os.path.join(ai.REPO, 'data', 'emote')

STYLE = ('masterpiece, best quality, flat cartoon game icon, {subject}, bold simple shapes, thick dark outlines, bright clear '
         'colors, single object, isolated object, centered, whole object in view, plain flat green background')
NEGATIVE = ai.NEGATIVE + ', speech bubble, frame, border, many objects, scene, landscape, background details, photo, realistic'

# What each emote means, by its number (src/emotes.h)
PROMPTS = {
    1: 'an iron pickaxe striking a grey rock with sparks',
    2: 'a steel axe stuck in a wooden log with flying wood chips',
    3: 'a black cooking pot with steam over a small fire',
    4: 'a heavy overstuffed yellow sack with a yellow weight',
    5: 'a pale yellow crescent moon resting on a white pillow',
    6: 'an empty yellow bowl with a spoon',
    7: 'a brass padlock with a thin lockpick in its keyhole',
    8: 'a red padlock hanging on black iron prison bars',
    9: 'a sprig of green herb leaves beside a small red mushroom',
    10: 'three big yellow five-pointed stars in a circle',
    12: 'a cute grey cartoon mouse lying on its back, four legs up in the air, eyes shut',
    13: 'one big thick solid green arrow pointing down',
    14: 'three big round black dots in a row',
    15: 'an empty yellow bowl beside a white bone',
    16: 'a crumbling cracked grey stone block with red cracks',
    17: 'a bundle of wooden logs tied with rope',
    18: 'one big wooden mallet hammer, brown handle',
    19: 'two wooden beer mugs with white foam clinking together',
    20: 'a small wooden stool',
    21: 'two white dice and a playing card',
    22: 'two black musical notes',
    23: 'a wooden crate',
    24: 'a grey blacksmith anvil with a hammer on it',
    25: 'glowing orange molten metal pouring from a crucible',
    26: 'a wooden training dummy with a wooden sword',
    27: 'one big red dumbbell weight',
    28: 'a pile of broken stone rubble and a shovel',
    29: 'two crossed red swords',
    30: 'one big red sneaker shoe',
    31: 'a round wooden shield with an iron rim',
    32: 'two big brown paw prints',
    33: 'an open laughing cartoon mouth with white teeth and a pink tongue',
    34: 'an open sack with gold coins spilling out',
    35: 'a small market stall with a striped awning',
    36: 'a red skull',
    37: 'a yellow stretcher with a white cross on it',
    38: 'a hand offering a loaf of bread',
    39: 'a big red X mark',
    40: 'a spear crossed with a lit lantern',
    41: 'a big iron key in front of a wooden gate',
    42: 'a straw broom and a bucket with soap bubbles',
    43: 'a red hand bell ringing with sound lines',
    44: 'a red X over a tree stump',
}

# The try kept for each emote (its seed is 1000 x number + try), picked from the tries sheet; filled in after a --tries run
PICKS = {1: 3, 2: 3, 3: 1, 4: 1, 5: 1, 6: 1, 7: 1, 8: 1, 9: 0, 15: 0, 16: 0, 17: 2, 20: 2, 21: 2, 23: 3, 25: 1, 26: 2, 28: 0,
         29: 0, 31: 0, 34: 0, 35: 1, 36: 0, 38: 1, 39: 1, 42: 0, 44: 1,
         # the second round (--first 4), with the prompts made plainer; the rest keep make_emotes.py's symbols
         19: 5, 22: 5, 24: 6, 37: 5, 40: 7, 41: 5, 43: 7,
         # the third round (--first 8), each a single plain object; the hover cues (13, 14) and Following (32) keep symbols
         10: 11, 12: 8, 18: 9, 27: 9, 30: 9, 33: 10}


def seed_of(n, t):
    return 1000 * n + t


def stem_of(files, n):
    return os.path.splitext(files[n])[0]


def bubble():
    import make_emotes
    return make_emotes.bubble_image()


def paint(ids, tries, first=0):
    files = numbered_files('emotes.txt', 'EMOTE_KEYS')
    import make_emotes
    bub = bubble()
    rows = []
    for n in ids:
        for t in range(first, first + tries):
            # A chat icon may look like a speech bubble, which every other emote is told not to paint
            neg = NEGATIVE.replace(', speech bubble', '') if n in (14, 33) else NEGATIVE
            rgb, mask = ai.run(STYLE.format(subject=PROMPTS[n]), neg, seed_of(n, t), ai.MODEL)
            big = rgb.copy()
            big.putalpha(mask)
            big.save(os.path.join(BIG, '%s_try%d.png' % (stem_of(files, n), t)))
            pic = make_emotes.fit_picture(big)
            rows.append((n, '%s %d' % (stem_of(files, n), t), make_emotes.compose(bub, pic)))
            print(n, stem_of(files, n), 'try', t, flush=True)
    return rows


def write_picks(ids):
    files = numbered_files('emotes.txt', 'EMOTE_KEYS')
    import make_emotes
    bub = bubble()
    rows = []
    for n in ids:
        if n not in PICKS:
            continue
        src = os.path.join(BIG, '%s_try%d.png' % (stem_of(files, n), PICKS[n]))
        if not os.path.exists(src):
            raise SystemExit('no cut-out ' + src + ': paint it with --tries first')
        pic = make_emotes.fit_picture(Image.open(src).convert('RGBA'))
        pic.save(os.path.join(OUT, files[n]))
        rows.append((n, stem_of(files, n), make_emotes.compose(bub, pic)))
    return rows


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--ids', default='', help='emote numbers or ranges, e.g. 1-10,21; every emote when left out')
    ap.add_argument('--tries', type=int, default=0, help='paint each this many times onto a sheet to pick from')
    ap.add_argument('--first', type=int, default=0, help='the first try''s number (a second round after a first: --first 4)')
    ap.add_argument('--write', action='store_true', help='make data/emote/ from the picked tries (PICKS), no painting')
    ap.add_argument('--start', action='store_true', help='start ComfyUI if it is not running, and stop it at the end')
    ap.add_argument('--comfy', default=r'C:\CPP\CustomComfyUI')
    args = ap.parse_args()
    ids = sorted(ai.parse_ids(args.ids)) if args.ids else sorted(PROMPTS)
    ids = [n for n in ids if n in PROMPTS]
    os.makedirs(BIG, exist_ok=True)
    if args.write:
        rows = write_picks(ids)
        ai.contact_sheet(rows, os.path.join(ai.PREVIEW, 'emotes_ai.png'))
        print(len(rows), 'emotes written to data/emote')
        return
    if args.tries <= 0:
        raise SystemExit('give --tries N to paint, or --write to use the picks')
    ai.wait_for_no_game()
    proc = None
    if not ai.server_up():
        if not args.start:
            raise SystemExit('ComfyUI is not running at ' + ai.SERVER + ' (or pass --start)')
        proc = ai.start_server(args.comfy)
    try:
        rows = paint(ids, args.tries, args.first)
    finally:
        if proc:
            proc.terminate()
    ai.contact_sheet(rows, os.path.join(ai.PREVIEW, 'emotes_ai_tries.png'))
    print('sheet: out/art_preview/emotes_ai_tries.png')


if __name__ == '__main__':
    main()
