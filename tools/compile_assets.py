#!/usr/bin/env python3
"""Compile the supplied art to immutable, palette-indexed RGB565 game data.

This is an offline build tool. The device has no Pillow, PNG decoder, allocator,
sprite extraction, or font engine. Checked-in ink_assets.c is sufficient to build.
"""
from __future__ import annotations
import argparse
from collections import deque
import hashlib
import json
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / 'assets' / 'source'
OUT = ROOT / 'assets' / 'compiled'
TITLES = ['墨径', '渡雨', '竹关', '荒寺', '霜桥', '破阵', '息雨', '墨势']
THEMES = ['rain-ferry', 'bamboo-pass', 'ruined-temple', 'winter-bridge']
PROP_NAMES = ['PLUM OLD', 'PLUM LEAN', 'PLUM LOW', 'PLUM ARCH',
              'STUMP PAIR', 'FALLEN LOG', 'ROOT STUMP', 'BROKEN LOG',
              'ROCK CLUSTER', 'ROCK SLATE', 'ROCK MOSS', 'ROCK SLAB', 'ROCK VEIN', 'ROCK PALE PAIR',
              'GRASS', 'REEDS', 'FLOWERS', 'FERNS', 'PLUM SWAY A', 'PLUM SWAY B']


def rgb565(rgb):
    r, g, b = rgb
    return ((r & 248) << 8) | ((g & 252) << 3) | (b >> 3)


def split(image, cols, rows):
    w, h = image.size
    return [[image.crop((x*w//cols, y*h//rows, (x+1)*w//cols, (y+1)*h//rows))
             for x in range(cols)] for y in range(rows)]


def sprite(cell, size=40, scale_factor=1.0, ground=None, root_x=0.5):
    """Keep a fixed camera scale across animation frames and put feet at baseline.

    Generated cells use a central body pivot. Do not independently fit each pose's
    bounding box: a sword extension must not shrink the character's body.
    """
    cell = cell.convert('RGBA')
    alpha = cell.getchannel('A').point(lambda a: 255 if a >= 112 else 0)
    # Ignore small disconnected tips belonging to the adjacent atlas cell.
    # This is extraction, not redrawing: retain the largest connected silhouette.
    w, h = cell.size
    mask = bytearray(alpha.tobytes())
    components = []
    for seed in range(w*h):
        if not mask[seed]:
            continue
        todo = deque([seed]); mask[seed] = 0; component = []
        while todo:
            p = todo.popleft(); component.append(p)
            x, y = p % w, p // w
            for q in ([p-1] if x else []) + ([p+1] if x+1<w else []) + ([p-w] if y else []) + ([p+w] if y+1<h else []):
                if mask[q]:
                    mask[q] = 0; todo.append(q)
        components.append(component)
    if not components:
        raise ValueError('Empty actor cell')
    keep = bytearray(w*h)
    for p in max(components, key=len):
        keep[p] = 255
    alpha = Image.frombytes('L', (w, h), bytes(keep))
    cell.putalpha(alpha)
    box = alpha.getbbox()
    if not box:
        raise ValueError('Empty actor cell')
    # Frame-specific foot baseline, fixed horizontal center and geometric scale.
    # A locomotion cycle uses one authored ground/root reference for ALL frames.
    # Per-frame bounding-box normalization would erase weight shifts and foot lift.
    feet = box[3] if ground is None else h * ground
    scale = size / w * scale_factor
    ytop = feet - size / scale
    return cell.transform((size, size), Image.Transform.AFFINE,
                          (1/scale, 0, w*root_x-size/(2*scale), 0, 1/scale, ytop),
                          Image.Resampling.BICUBIC)


def environment_sprite(cell, size, ground=1.0, scale_factor=1.0):
    """Extract a whole authored cell without fitting its opaque bounds.

    A low stump must remain low; a sparse branch must retain its detached leaves.
    All animation frames share the same authored scale, root and ground line.
    Runtime contact metadata is derived from their final indexed alpha.
    """
    cell = cell.convert('RGBA')
    w, h = cell.size
    scale = size / w * scale_factor
    return cell.transform((size, size), Image.Transform.AFFINE,
                          (1/scale, 0, w/2-size/(2*scale),
                           0, 1/scale, h*ground-size/scale),
                          Image.Resampling.BICUBIC)


def ground_base(image):
    """Contact and support measured from exactly the pixels sent to the device."""
    alpha = image.getchannel('A')
    bounds = alpha.getbbox()
    if not bounds:
        raise ValueError('Empty compiled environment sprite')
    contact = bounds[3]-1
    support = [x for x in range(alpha.width)
               if any(alpha.getpixel((x, y)) for y in range(max(0, contact-3), contact+1))]
    return {'contact_y': contact, 'left': min(support), 'right': max(support)}


def indexed(im, transparent=False, darken=1.0):
    rgba = im.convert('RGBA')
    rgb = rgba.convert('RGB')
    if transparent:
        # Fully transparent RGB must not spend the limited actor palette on a matte.
        masked = Image.new('RGB', rgba.size)
        masked.paste(rgb, mask=rgba.getchannel('A').point(lambda a: 255 if a >= 112 else 0))
        rgb = masked
    q = rgb.quantize(colors=63 if transparent else 128,
                     method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    raw = q.tobytes()
    colors = q.getpalette()
    # Only unused tail entries are omitted. Existing pixel indices and their
    # RGB565 colors stay identical; lookup is still a direct constant-time load.
    pal = [0] * (64 if transparent else 128)
    offset = int(transparent)
    for i in range(min(len(colors)//3, 63 if transparent else 128)):
        color = tuple(round(v * darken) for v in colors[3*i:3*i+3])
        pal[i+offset] = rgb565(color)
    if transparent:
        a = rgba.getchannel('A').tobytes()
        raw = bytes(p+1 if alpha >= 112 else 0 for p, alpha in zip(raw, a))
    assert len(raw) == im.width*im.height and max(raw) < len(pal)
    return raw, pal


def decode(raw, pal, size, transparent=False):
    colors = []
    for v in pal:
        colors.append(((v >> 11)*255//31, ((v >> 5)&63)*255//63, (v&31)*255//31))
    im = Image.new('RGBA', size)
    im.putdata([(*colors[p], 0 if transparent and p == 0 else 255) for p in raw])
    return im


def make_titles(font_path):
    for i, text in enumerate(TITLES):
        p = SRC / f'title-{i}.png'
        if p.exists() and not font_path:
            continue
        if not font_path:
            raise ValueError('Missing title bitmap; pass --font /path/to/NotoSerifCJK-Regular.ttc')
        font = ImageFont.truetype(font_path, 16 if i == 0 else 14, index=2)
        mask = Image.new('L', (60, 26))
        d = ImageDraw.Draw(mask)
        d.text((2, 0), text, font=font, fill=255, stroke_width=0)
        box = mask.getbbox()
        mask = mask.crop(box)
        im = Image.new('RGBA', mask.size, (216, 211, 190, 0))
        im.putalpha(mask)
        im.save(p)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--font', help='Only needed to re-rasterize the bundled Chinese title glyphs')
    args = ap.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    make_titles(args.font)
    blocks = ['/* Generated by tools/compile_assets.py; do not hand edit. */', '#include "ink_assets.h"', '']
    manifest = {'format': '8-bit indices / RGB565 palettes; index 0 transparent for sprites',
                'background_light': 0.80, 'assets': [], 'sources': {}}
    payload_bytes = 0
    views = {}

    def emit(name, im, transparent=False, darken=1.0):
        nonlocal payload_bytes
        raw, pal = indexed(im, transparent, darken)
        blocks.append(f'static const uint8_t {name}_pixels[{len(raw)}] = {{')
        for i in range(0, len(raw), 40):
            blocks.append('    '+','.join(map(str, raw[i:i+40]))+',')
        blocks.append('};')
        blocks.append(f'static const uint16_t {name}_palette[{len(pal)}] = {{')
        for i in range(0, len(pal), 16):
            blocks.append('    '+','.join(f'0x{v:04x}' for v in pal[i:i+16])+',')
        blocks.append('};\n')
        size_bytes = len(raw) + 2*len(pal)
        payload_bytes += size_bytes
        item = {'name': name, 'width': im.width, 'height': im.height,
                'bytes': size_bytes, 'transparent': transparent,
                'palette_entries': len(pal), 'maximum_index': max(raw)}
        manifest['assets'].append(item)
        preview = decode(raw, pal, im.size, transparent)
        preview.save(OUT / (name + '.png'))
        views[name] = preview
        return f'{{{im.width},{im.height},{name}_pixels,{name}_palette}}'

    def table(name, dims, refs):
        blocks.append(f'const InkBitmap {name}{dims} = {{')
        if refs and isinstance(refs[0], list):
            for row in refs:
                blocks.append('    {'+','.join(row)+'},')
        else:
            blocks.extend('    '+ref+',' for ref in refs)
        blocks.append('};\n')

    backgrounds = split(Image.open(SRC/'environment-atlas.png'), 2, 2)
    bg_refs = []
    for i, name in enumerate(THEMES):
        im = backgrounds[i//2][i%2].convert('RGB').resize((384, 192), Image.Resampling.LANCZOS)
        bg_refs.append(emit('bg_'+name.replace('-', '_'), im, darken=0.80))
    table('ink_backgrounds', '[4]', bg_refs)

    landmark_cells = split(Image.open(SRC/'landmark-atlas.png').convert('RGBA'), 4, 2)
    landmark_refs = []
    for i in range(8):
        landmark_refs.append(emit(f'landmark_{i}', sprite(landmark_cells[i//4][i%4], 64), True))
    table('ink_landmarks', '[8]', landmark_refs)
    # Ground anchors come from the exact quantized alpha used by the renderer.
    # A sprite's bottom edge is not the y coordinate passed to a top-left blit.
    bases=[]
    for i in range(8):
        bases.append(ground_base(views[f'landmark_{i}']))
    blocks.append('const InkLandmarkBase ink_landmark_bases[8] = {')
    for base in bases:
        blocks.append('    {'+','.join(str(base[k]) for k in ('contact_y','left','right'))+'},')
    blocks.append('};\n')
    manifest['landmark_bases']=bases

    # All environmental cells preserve their authored scale, including the low
    # obstacle silhouettes. IDs are the fixed gameplay contract in ink_game.h.
    flora = split(Image.open(SRC/'flora-atlas.png').convert('RGBA'), 4, 2)
    obstacles = split(Image.open(SRC/'obstacles-atlas.png').convert('RGBA'), 5, 2)
    sway = split(Image.open(SRC/'plum-sway-atlas.png').convert('RGBA'), 4, 2)
    prop_refs = [None]*20
    prop_bases = [None]*20
    for i in range(18):
        if i < 4:
            cell, size = flora[0][i], 64
        elif i < 14:
            j=i-4
            cell, size = obstacles[j//5][j%5], 48 if i < 8 else 32
        else:
            cell, size = flora[1][i-14], 32
        prop_refs[i] = emit(f'prop_{i}', environment_sprite(cell, size), True)
        prop_bases[i] = ground_base(views[f'prop_{i}'])
    sway_refs, sway_bases = [], []
    for row in range(2):
        refs, row_bases = [], []
        for col in range(4):
            name=f'prop_sway_{row}_{col}'
            refs.append(emit(name, environment_sprite(sway[row][col], 64), True))
            row_bases.append(ground_base(views[name]))
        sway_refs.append(refs); sway_bases.append(row_bases)
        prop_refs[18+row]=refs[0]; prop_bases[18+row]=row_bases[0]
        views[f'prop_{18+row}']=views[f'prop_sway_{row}_0']
    table('ink_props', '[20]', prop_refs)
    table('ink_prop_sway', '[2][4]', sway_refs)
    blocks.append('const InkLandmarkBase ink_prop_bases[20] = {')
    for base in prop_bases:
        blocks.append('    {'+','.join(str(base[k]) for k in ('contact_y','left','right'))+'},')
    blocks.append('};\n')
    blocks.append('const InkLandmarkBase ink_prop_sway_bases[2][4] = {')
    for row in sway_bases:
        blocks.append('    {'+','.join('{'+','.join(str(base[k]) for k in ('contact_y','left','right'))+'}' for base in row)+'},')
    blocks.append('};\n')
    manifest['prop_bases']=prop_bases
    manifest['prop_sway_bases']=sway_bases
    manifest['prop_names']=PROP_NAMES

    characters = split(Image.open(SRC/'character-atlas.png').convert('RGBA'), 6, 4)
    char_refs = []
    row_names = ['hero', 'blade', 'spear', 'heavy']
    for row, name in enumerate(row_names):
        row_refs = []
        for col in range(6):
            im = sprite(characters[row][col], 44 if row == 3 else 40)
            row_refs.append(emit(f'{name}_{col}', im, transparent=True))
        char_refs.append(row_refs)
    hero = char_refs[0]
    hero_extra = [hero[3], hero[5]]
    defense = [hero[3], hero[5], hero[5], hero[5], hero[0], hero[5]]
    skirmisher = [char_refs[1][i] for i in [0, 3, 4, 5]]
    skirmisher_walk = [char_refs[1][i] for i in [1, 2]]
    detail = SRC / 'defense-skirmisher-atlas.png'
    if detail.exists():
        extra = split(Image.open(detail).convert('RGBA'), 6, 2)
        # Supplemental sheet's standing silhouettes occupy more of each cell.
        # Keep costume/body height consistent with the first sheet's idle poses.
        defense = [emit(f'hero_defense_{i}', sprite(extra[0][i], scale_factor=0.932), True) for i in range(6)]
        light = [emit(f'skirmisher_{i}', sprite(extra[1][i], scale_factor=0.946), True) for i in range(6)]
        hero_extra = [defense[0], defense[2]]
        skirmisher = [light[i] for i in [0, 3, 4, 5]]
        skirmisher_walk = [light[i] for i in [1, 2]]
    table('ink_hero_frames', '[8]', hero + hero_extra)
    walk_cells = split(Image.open(SRC/'hero-walk-atlas.png').convert('RGBA'), 4, 2)
    walk_refs = []
    for i in range(8):
        im = sprite(walk_cells[i//4][i%4], 40, scale_factor=0.932,
                    ground=416/443, root_x=0.53)
        walk_refs.append(emit(f'hero_walk_{i}', im, True))
    table('ink_hero_walk', '[8]', walk_refs)
    hop_cells = split(Image.open(SRC/'hero-hop-atlas.png').convert('RGBA'), 3, 2)
    hop_refs = []
    for i in range(6):
        # The authored atlas uses a different ground line for its second row.
        # Correct once per row, retaining the lifted feet of the airborne poses.
        im = sprite(hop_cells[i//3][i%3], 40, scale_factor=0.932,
                    ground=(478 if i < 3 else 463)/512, root_x=0.5)
        hop_refs.append(emit(f'hero_hop_{i}', im, True))
    table('ink_hero_hop', '[6]', hop_refs)
    table('ink_hero_detail', '[6]', defense)
    enemy = [[char_refs[row][i] for i in [0, 3, 4, 5]] for row in [1, 2]]
    enemy += [skirmisher, [char_refs[3][i] for i in [0, 3, 4, 5]]]
    table('ink_enemy_frames', '[4][4]', enemy)
    walks = [[char_refs[row][i] for i in [1, 2]] for row in [1, 2]]
    walks += [skirmisher_walk, [char_refs[3][i] for i in [1, 2]]]
    table('ink_enemy_walk', '[4][2]', walks)
    title_refs = [emit(f'title_{i}', Image.open(SRC/f'title-{i}.png'), True) for i in range(8)]
    table('ink_titles', '[8]', title_refs)
    blocks.append(f'const uint32_t ink_asset_bytes = {payload_bytes}u;')
    (ROOT/'main'/'ink_assets.c').write_text('\n'.join(blocks)+'\n')
    for p in sorted(SRC.glob('*.png')):
        manifest['sources'][p.name] = hashlib.sha256(p.read_bytes()).hexdigest()
    manifest['pixel_palette_bytes'] = payload_bytes
    manifest['descriptor_bytes_esp32'] = (4+8+8+8+6+16+8+8+20+8+6)*12+4+(8+20+8)*3
    manifest['walk_cycle'] = {'frames':8, 'distance_pixels':32,
                              'root_x_fraction':0.53, 'ground_y_fraction':416/443,
                              'scale_factor':0.932, 'frame_alignment':'shared ground and pelvis root; no per-frame bounding-box alignment'}
    manifest['hop_cycle'] = {'frames':6, 'atlas_grid':[3,2],
                            'poses':['anticipate','liftoff','tuck','extend','contact','settle'],
                            'root_x_fraction':0.5, 'ground_y_fraction_by_row':[478/512,463/512],
                            'scale_factor':0.932,
                            'frame_alignment':'one authored scale/root/ground across all six frames'}
    (OUT/'manifest.json').write_text(json.dumps(manifest, ensure_ascii=False, indent=2)+'\n')
    # Exact compile outputs, enlarged by integer nearest-neighbor for review.
    sheet_rows = row_names + (['hero_defense', 'skirmisher'] if detail.exists() else [])
    canvas = Image.new('RGB', (6*160, len(sheet_rows)*176), '#292d30')
    for row, name in enumerate(sheet_rows):
        for col in range(6):
            tile = views[f'{name}_{col}']
            tile = tile.resize((tile.width*3, tile.height*3), Image.Resampling.NEAREST)
            canvas.paste(tile, (col*160+(160-tile.width)//2, row*176+20), tile)
    canvas.save(OUT/'character-contact-sheet.png')
    walk_sheet=Image.new('RGB',(8*160,190),'#20292d')
    labels=['CONTACT R','DOWN R','PASS L','UP R','CONTACT L','DOWN L','PASS R','UP L']
    wd=ImageDraw.Draw(walk_sheet)
    for i in range(8):
        tile=views[f'hero_walk_{i}'].resize((160,160),Image.Resampling.NEAREST)
        walk_sheet.paste(tile,(i*160,5),tile)
        wd.line((i*160+8,165,(i+1)*160-8,165),fill='#8d9691')
        wd.text((i*160+20,175),labels[i],fill='#c5cbbf')
    walk_sheet.save(OUT/'walk-contact-sheet.png')
    prop_sheet=Image.new('RGB',(4*256,2*280),'#20292d')
    pd=ImageDraw.Draw(prop_sheet)
    prop_names=['FERRY','WILLOW','SHRINE','STONES','PAIFANG','BELL','SNOW ROOF','LANTERNS']
    for i in range(8):
        tile=views[f'landmark_{i}'].resize((256,256),Image.Resampling.NEAREST)
        x,y=(i%4)*256,(i//4)*280
        prop_sheet.paste(tile,(x,y),tile)
        pd.text((x+16,y+260),prop_names[i],fill='#c5cbbf')
    prop_sheet.save(OUT/'landmark-contact-sheet.png')
    environment_sheet=Image.new('RGB',(5*192,4*218),'#20292d')
    ed=ImageDraw.Draw(environment_sheet)
    for i in range(20):
        tile=views[f'prop_{i}']
        scale=3
        tile=tile.resize((tile.width*scale,tile.height*scale),Image.Resampling.NEAREST)
        x,y=(i%5)*192,(i//5)*218
        left=x+(192-tile.width)//2
        top=y+190-prop_bases[i]['contact_y']*scale
        environment_sheet.paste(tile,(left,top),tile)
        ed.line((x+6,y+190,x+186,y+190),fill='#596e6a')
        ed.text((x+8,y+198),f'{i:02d} {PROP_NAMES[i]}',fill='#c5cbbf')
    environment_sheet.save(OUT/'environment-props-contact-sheet.png')
    hop_sheet=Image.new('RGB',(6*160,192),'#20292d')
    hd=ImageDraw.Draw(hop_sheet)
    for i,name in enumerate(manifest['hop_cycle']['poses']):
        tile=views[f'hero_hop_{i}'].resize((160,160),Image.Resampling.NEAREST)
        hop_sheet.paste(tile,(i*160,5),tile)
        hd.line((i*160+8,165,(i+1)*160-8,165),fill='#8d9691')
        hd.text((i*160+20,175),name.upper(),fill='#c5cbbf')
    hop_sheet.save(OUT/'hop-contact-sheet.png')
    print(json.dumps({'pixel_palette_bytes': payload_bytes, 'c_source': str(ROOT/'main'/'ink_assets.c'),
                      'assets': len(manifest['assets'])}, ensure_ascii=False))


if __name__ == '__main__':
    main()
