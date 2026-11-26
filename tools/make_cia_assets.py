#!/usr/bin/env python3
"""Genera el icono, el banner de 256x128 y el balido del menú HOME para bannertool.
Uso: python tools/make_cia_assets.py [RUTA/CrazyCattle3Decomp-main]   (la ruta solo se usa para la fuente)
Usa las imágenes de build/tex y romfs/audio/baa.snd generadas por build_assets.py.
Necesita ffmpeg para preparar el audio del menú HOME."""
import os
import struct
import subprocess
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont, ImageOps

os.makedirs('cia', exist_ok=True)
sheep = Image.open(os.path.join('build', 'tex', 'sheep.png')).convert('RGBA')

menu_art = Image.open('build/tex/ui_menu.png').convert('RGBA')
icon = Image.new('RGBA', (48, 48), (30, 60, 120, 255))
logo = ImageOps.contain(menu_art.crop((44, 113, 470, 254)), (44, 16), Image.LANCZOS)
mascot = ImageOps.contain(menu_art.crop((387, 126, 467, 248)), (24, 28), Image.LANCZOS)
icon.paste(mascot, ((48 - mascot.width) // 2, 2))
icon.paste(logo, ((48 - logo.width) // 2, 31))
icon.save('cia/icon.png')

banner = Image.new('RGBA', (256, 128), (30, 60, 120, 255))
draw = ImageDraw.Draw(banner)
banner.paste(sheep.resize((76, 76), Image.LANCZOS), (16, 26))
font = ImageFont.load_default(size=24)
if len(sys.argv) > 1:
    p = os.path.join(sys.argv[1], 'ariblk.ttf')
    if os.path.exists(p):
        font = ImageFont.truetype(p, 24)
title = "Crazy\nCattle 3D"
left, top, right, bottom = draw.multiline_textbbox((0, 0), title, font=font, spacing=4)
title_width, title_height = right - left, bottom - top
# Centrar el título en el espacio de la derecha, con margen para el menú HOME.
if title_width > 128 or title_height > 96:
    raise ValueError("El título no cabe dentro del margen del banner")
draw.multiline_text((112 + (128 - title_width) // 2 - left,
                     (128 - title_height) // 2 - top),
                    title, font=font, spacing=4, align='center', fill=(255, 255, 255, 255))
banner.save('cia/banner.png')

data = Path('romfs/audio/baa.snd').read_bytes()
magic, rate, samples = struct.unpack_from('<4sII', data)
pcm = data[12:]
if magic != b'CSN1' or not rate or not samples or len(pcm) != samples * 2:
    raise ValueError("Formato de audio inesperado en romfs/audio/baa.snd")
subprocess.run([
    'ffmpeg', '-y', '-loglevel', 'error',
    '-f', 's16le', '-ar', str(rate), '-ac', '1', '-i', '-',
    '-af', 'pan=stereo|c0=c0|c1=c0,apad=whole_dur=2',
    '-ar', '44100', '-c:a', 'pcm_s16le', 'cia/banner.wav',
], input=pcm, check=True)
print('cia/icon.png, cia/banner.png, cia/banner.wav listos')
