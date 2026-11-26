#!/usr/bin/env python3
"""
build_assets.py - convierte el proyecto Godot descompilado (CrazyCattle3Decomp) en
los assets que lee el port de 3DS (carpeta romfs/).

Uso:
    python3 tools/build_assets.py RUTA/A/CrazyCattle3Decomp-main [--out romfs]

Necesita: Python 3 + numpy + Pillow, ffmpeg (audio) y tex3ds (devkitPro, texturas).
Si falta tex3ds se dejan los PNG ya preparados en build/tex/ y se avisa.

Genera:
    romfs/models/*.mdl      mallas (sheep con 3 LOD, fence, rock, house, pyramid)
    romfs/levels/*.lvl      ovejas, jugador, decorado, billboards
    romfs/gfx/*.t3x         texturas
    romfs/audio/*.snd       PCM16 mono (cabecera: magic, rate, nsamples)
    romfs/font/font.t3x + font.fnt   atlas de la fuente original (Arial Black)
"""
import argparse, io, os, re, shutil, struct, subprocess, sys, math
import numpy as np
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, os.path.dirname(__file__))
from glb import load_glb

LEVELS = [("ireland", "environment2"), ("egypt", "egypt"), ("sweden", "sweden")]


# ------------------------------------------------------------------ utilidades
def ensure(p):
    os.makedirs(p, exist_ok=True)
    return p


def pot(n, lo=8):
    v = lo
    while v < n:
        v *= 2
    return v


# ------------------------------------------------------------------ mallas
def write_mdl(path, pos, nrm, uv, idx):
    """Formato .mdl: 'CCM1', nverts(u32), nidx(u32), verts(8 float: pos3 uv2 nrm3), idx(u16)"""
    assert len(pos) < 65536
    v = np.concatenate([pos, uv, nrm], axis=1).astype('<f4')
    with open(path, 'wb') as f:
        f.write(b'CCM1' + struct.pack('<II', len(pos), len(idx)))
        f.write(v.tobytes())
        f.write(np.asarray(idx, dtype='<u2').tobytes())


def merge_prims(prims):
    pos = np.concatenate([p['pos'] for p in prims])
    nrm = np.concatenate([p['nrm'] for p in prims])
    uv = np.concatenate([p['uv'] for p in prims])
    idx, base = [], 0
    for p in prims:
        idx.append(p['idx'] + base)
        base += len(p['pos'])
    return pos, nrm, uv, np.concatenate(idx).astype(np.uint32)


def decimate(pos, nrm, uv, idx, cell):
    """Agrupación por celdas (vertex clustering) para generar LODs baratos."""
    keys = np.floor(pos / cell).astype(np.int64)
    uniq, inv = np.unique(keys, axis=0, return_inverse=True)
    inv = inv.reshape(-1)
    n = len(uniq)
    cnt = np.bincount(inv, minlength=n).astype(np.float32)[:, None]
    npos = np.zeros((n, 3), np.float32); nn = np.zeros((n, 3), np.float32); nuv = np.zeros((n, 2), np.float32)
    np.add.at(npos, inv, pos); np.add.at(nn, inv, nrm); np.add.at(nuv, inv, uv)
    npos /= cnt; nuv /= cnt
    nn /= np.maximum(np.linalg.norm(nn, axis=1, keepdims=True), 1e-6)
    tri = inv[idx].reshape(-1, 3)
    ok = (tri[:, 0] != tri[:, 1]) & (tri[:, 1] != tri[:, 2]) & (tri[:, 0] != tri[:, 2])
    tri = tri[ok]
    return npos, nn, nuv, tri.reshape(-1).astype(np.uint32)


def export_model(src, name, outdir, texdir, texsize, lods=None, tex_alpha=False):
    prims = load_glb(src)
    pos, nrm, uv, idx = merge_prims(prims)
    if prims[0]['image'] is not None:
        im = Image.open(io.BytesIO(prims[0]['image'])).convert('RGBA')
        im = im.resize((texsize, texsize), Image.LANCZOS)
        im.save(os.path.join(texdir, name + '.png'))
    if lods is None:
        write_mdl(os.path.join(outdir, name + '.mdl'), pos, nrm, uv, idx)
        print('  modelo %-10s %5d verts %5d tris' % (name, len(pos), len(idx) // 3))
    else:
        bb = pos.max(0) - pos.min(0)
        diag = float(np.linalg.norm(bb))
        for i, frac in enumerate(lods):
            if frac == 0:
                p2, n2, u2, i2 = pos, nrm, uv, idx
            else:
                p2, n2, u2, i2 = decimate(pos, nrm, uv, idx, diag * frac)
            write_mdl(os.path.join(outdir, '%s_lod%d.mdl' % (name, i)), p2, n2, u2, i2)
            print('  modelo %-10s lod%d %5d verts %5d tris' % (name, i, len(p2), len(i2) // 3))
    return pos


# ------------------------------------------------------------------ niveles (.tscn)
def parse_tscn(path):
    t = open(path, encoding='utf8').read()
    ids = {}
    for m in re.finditer(r'\[ext_resource[^\]]*path="([^"]*)"[^\]]*id="([^"]*)"', t):
        ids[m.group(2)] = m.group(1).replace('res://', '')
    subs = {}
    for b in re.split(r'\n(?=\[sub_resource )', t):
        m = re.match(r'\[sub_resource type="([^"]*)" id="([^"]*)"', b)
        if m:
            subs[m.group(2)] = (m.group(1), b)
    nodes = []
    for b in re.split(r'\n(?=\[node )', t):
        if not b.startswith('[node'):
            continue
        h = b.split('\n')[0]
        m = re.match(r'\[node name="([^"]*)"(?: type="([^"]*)")?(?: parent="([^"]*)")?(?: instance=ExtResource\("([^"]*)"\))?', h)
        tr = re.search(r'transform = Transform3D\(([^)]*)\)', b)
        tex = re.search(r'texture = ExtResource\("([^"]*)"\)', b)
        rng = re.search(r'visibility_range_end = ([-0-9.e]+)', b)
        px = re.search(r'pixel_size = ([-0-9.e]+)', b)
        nodes.append(dict(name=m.group(1), type=m.group(2), inst=ids.get(m.group(4)),
                          tr=[float(x) for x in tr.group(1).split(',')] if tr else None,
                          tex=ids.get(tex.group(1)) if tex else None,
                          vis=float(rng.group(1)) if rng else 0.0,
                          px=float(px.group(1)) if px else 0.01, raw=b))
    return t, ids, subs, nodes


def yaw_of(tr):
    # Transform3D(b00,b01,b02, b10,b11,b12, b20,b21,b22, ox,oy,oz): el eje +z local (adelante)
    # en el mundo es la 3a columna (b02,b12,b22) -> yaw = atan2(fx, fz)
    return math.atan2(tr[2], tr[8])


def export_level(src, tscn, name, outdir, texnames):
    text, ids, subs, nodes = parse_tscn(os.path.join(src, tscn + '.tscn'))
    # suelo y cielo
    floor_tex = sky_tex = None
    for sid, (typ, body) in subs.items():
        if typ == 'StandardMaterial3D':
            m = re.search(r'albedo_texture = ExtResource\("([^"]*)"\)', body)
            if m:
                floor_tex = ids[m.group(1)]
        if typ == 'PanoramaSkyMaterial':
            m = re.search(r'panorama = ExtResource\("([^"]*)"\)', body)
            sky_tex = ids[m.group(1)]
    music = None
    for n in nodes:
        if n['type'] == 'AudioStreamPlayer':
            m = re.search(r'stream = ExtResource\("([^"]*)"\)', n['raw'])
            if m:
                music = ids[m.group(1)]
    floor_name = os.path.splitext(os.path.basename(floor_tex))[0]
    sky_name = os.path.splitext(os.path.basename(sky_tex))[0]
    music_name = os.path.splitext(os.path.basename(music))[0]
    texnames.update([floor_name, sky_name])

    sheep, player, props, sprites = [], None, [], []
    model_ids = {'fencircular.glb': 0, 'stonehouse.glb': 1, 'rock.glb': 2, 'pyramid.glb': 3}
    sprite_tex = {}
    for n in nodes:
        if n['inst'] == 'characternode.tscn':
            tr = n['tr']
            sheep.append((tr[9], tr[11], yaw_of(tr)))
        elif n['inst'] == 'playernode.tscn':
            tr = n['tr']
            player = (tr[9], tr[11], yaw_of(tr))
        elif n['inst'] in model_ids:
            props.append((model_ids[n['inst']], n['tr']))
        elif n['type'] == 'Sprite3D' and n['tex']:
            stem = os.path.splitext(os.path.basename(n['tex']))[0]
            texnames.add(stem)
            sprite_tex.setdefault(stem, len(sprite_tex))
            tr = n['tr'] or [1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0]
            sx = math.sqrt(tr[0] ** 2 + tr[3] ** 2 + tr[6] ** 2)
            sy = math.sqrt(tr[1] ** 2 + tr[4] ** 2 + tr[7] ** 2)
            sprites.append((tr[9], tr[10], tr[11], sx, sy, n['px'], n['vis'], stem))
    if player is None:
        raise SystemExit('nivel %s sin jugador' % name)
    stems = list(sprite_tex.keys())

    def s32(s):
        return s.encode('ascii')[:31].ljust(32, b'\0')

    with open(os.path.join(outdir, name + '.lvl'), 'wb') as f:
        f.write(b'CCL1')
        f.write(s32(floor_name) + s32(sky_name) + s32(music_name))
        f.write(struct.pack('<3f', *player))
        f.write(struct.pack('<I', len(sheep)))
        for s in sheep:
            f.write(struct.pack('<3f', *s))
        f.write(struct.pack('<I', len(props)))
        for mid, tr in props:
            f.write(struct.pack('<I12f', mid, *tr))
        f.write(struct.pack('<I', len(stems)))
        for st in stems:
            f.write(s32(st))
        f.write(struct.pack('<I', len(sprites)))
        for sp in sprites:
            f.write(struct.pack('<7fI', *sp[:7], stems.index(sp[7])))
    print('  nivel %-8s ovejas=%d props=%d sprites=%d floor=%s sky=%s music=%s' %
          (name, len(sheep), len(props), len(sprites), floor_name, sky_name, music_name))
    return floor_name


# ------------------------------------------------------------------ texturas
def tex_png(src_path, dst_png, w, h, keep_alpha=False, crop=None):
    im = Image.open(src_path).convert('RGBA')
    if crop:
        im = im.crop(crop)
    im = im.resize((w, h), Image.LANCZOS)
    im.save(dst_png)


def run_tex3ds(png_dir, gfx_dir, fmt_for, mipmapped):
    exe = shutil.which('tex3ds')
    if not exe:
        print('\n!! tex3ds no encontrado: los PNG listos estan en', png_dir)
        print('   Ejecuta de nuevo este script con devkitPro instalado (dkp-pacman -S 3ds-dev).')
        return False
    for fn in sorted(os.listdir(png_dir)):
        if not fn.endswith('.png'):
            continue
        stem = fn[:-4]
        fmt = fmt_for(stem)
        mip_args = ['-m', 'box'] if stem in mipmapped else []
        subprocess.check_call([exe, '-f', fmt, '-z', 'auto', *mip_args, '-o', os.path.join(gfx_dir, stem + '.t3x'),
                               os.path.join(png_dir, fn)])
    return True


# ------------------------------------------------------------------ audio
def wav_to_snd(src, dst, rate, max_seconds=None):
    cmd = ['ffmpeg', '-y', '-loglevel', 'error', '-i', src, '-ac', '1', '-ar', str(rate), '-f', 's16le']
    if max_seconds:
        cmd += ['-t', str(max_seconds)]
    cmd += ['-']
    raw = subprocess.check_output(cmd)
    with open(dst, 'wb') as f:
        f.write(b'CSN1' + struct.pack('<II', rate, len(raw) // 2))
        f.write(raw)
    return len(raw)


# ------------------------------------------------------------------ fuente
def build_font(src, pngdir, outdir, size=22):
    ttf = os.path.join(src, 'ariblk.ttf')
    font = ImageFont.truetype(ttf, size)
    cell = 32
    cols = 16
    img = Image.new('RGBA', (512, 256), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    adv = []
    for c in range(32, 127):
        i = c - 32
        cx, cy = (i % cols) * cell, (i // cols) * cell
        # El margen transparente evita que un glifo invada la celda siguiente.
        d.text((cx + 3, cy + 1), chr(c), font=font, fill=(255, 255, 255, 255))
        adv.append(max(4, int(round(font.getlength(chr(c)))) + 1))
    d.rectangle((480, 224, 511, 255), fill=(255, 255, 255, 255))   # bloque blanco: rectangulos solidos de la UI
    img.save(os.path.join(pngdir, 'font.png'))
    with open(os.path.join(outdir, 'font.fnt'), 'wb') as f:
        f.write(b'CFN1' + struct.pack('<4H', cell, cols, 512, 256))
        f.write(bytes(adv))


# ------------------------------------------------------------------ main
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('src', help='carpeta CrazyCattle3Decomp-main')
    ap.add_argument('--out', default='romfs')
    ap.add_argument('--skip-audio', action='store_true')
    a = ap.parse_args()
    src, out = a.src, a.out
    assets = os.path.join(src, '.assets')
    if not os.path.isdir(assets):
        assets = src  # por si los .glb estan en la raiz
    models, levels, gfx, audio, fontd = [ensure(os.path.join(out, d)) for d in ('models', 'levels', 'gfx', 'audio', 'font')]
    png = ensure(os.path.join('build', 'tex'))

    print('[modelos]')
    export_model(os.path.join(assets, 'sheep.glb'), 'sheep', models, png, 256, lods=[0, 0.05, 0.14])
    export_model(os.path.join(assets, 'fencircular.glb'), 'fence', models, png, 128)
    export_model(os.path.join(assets, 'stonehouse.glb'), 'house', models, png, 256)
    export_model(os.path.join(assets, 'rock.glb'), 'rock', models, png, 128)
    export_model(os.path.join(assets, 'pyramid.glb'), 'pyramid', models, png, 256)

    print('[niveles]')
    texnames = set()
    floor_textures = set()
    for lvl, tscn in LEVELS:
        floor_textures.add(export_level(src, tscn, lvl, levels, texnames))

    print('[texturas]')
    for stem in sorted(texnames):
        p = os.path.join(src, stem + '.png')
        if not os.path.exists(p):
            p = os.path.join(src, stem + '.jpg')
        im = Image.open(p)
        if im.size[0] == 2048:            # cielo panoramico
            tex_png(p, os.path.join(png, stem + '.png'), 512, 256)
        elif stem in ('palmtree', 'crazy_tuft'):   # billboards: se conserva el tamano original
            tex_png(p, os.path.join(png, stem + '.png'), im.size[0], im.size[1])
        else:                              # suelos (se repiten)
            tex_png(p, os.path.join(png, stem + '.png'), 256, 256)
    # arte de menus 640x480 -> 512x512 (se muestra recortado a 400x240)
    for stem in ('menu', 'options', 'worldmap', 'credits', '0', '1', '2', '3'):
        tex_png(os.path.join(src, stem + '.png'), os.path.join(png, 'ui_' + stem + '.png'), 512, 512)
    for stem in ('yes', 'no', 'cursor'):
        tex_png(os.path.join(src, stem + '.png'), os.path.join(png, 'ui_' + stem + '.png'), 32, 32)
    # explosion: 17 frames de 200x282 (x = 200*i) -> atlas 512x256 con celdas de 56x80 (9 columnas)
    sheet = Image.open(os.path.join(src, 'explosion-Sheet.png')).convert('RGBA')
    atlas = Image.new('RGBA', (512, 256), (0, 0, 0, 0))
    for i in range(17):
        fr = sheet.crop((200 * i, 0, 200 * (i + 1), 282)).resize((56, 80), Image.LANCZOS)
        atlas.paste(fr, ((i % 9) * 56, (i // 9) * 80))
    atlas.save(os.path.join(png, 'explosion.png'))
    build_font(src, png, fontd)

    def fmt_for(stem):
        if stem in ('palmtree', 'crazy_tuft', 'explosion', 'font') or stem.startswith('ui_y') or stem.startswith('ui_n') or stem.startswith('ui_c'):
            return 'rgba5551' if stem not in ('font', 'explosion') else 'rgba4444'
        return 'rgb565'
    if run_tex3ds(png, gfx, fmt_for, floor_textures):
        shutil.move(os.path.join(gfx, 'font.t3x'), os.path.join(fontd, 'font.t3x'))

    if not a.skip_audio:
        print('[audio]')
        for n in ('baa', 'explode', 'crowd', 'uihover', 'uipress', 'uirelease'):
            print('  ', n, wav_to_snd(os.path.join(src, n + '.wav'), os.path.join(audio, n + '.snd'), 22050 if n != 'crowd' else 16000))
        for n in set(music_of.values()) | {'credits'}:
            print('  ', n, wav_to_snd(os.path.join(src, n + '.wav'), os.path.join(audio, n + '.snd'), 16000))
        print('  options_volumetest', wav_to_snd(os.path.join(src, 'options_volumetest.wav'), os.path.join(audio, 'volumetest.snd'), 16000, 4))
    print('\nListo ->', out)


if __name__ == '__main__':
    main()
