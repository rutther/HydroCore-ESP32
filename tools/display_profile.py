"""Fail the 7B build on unreviewed asset paths, before a silent SW blend fallback."""
from pathlib import Path
import re

# lv_draw_sw_transform needs RGB565A8 even for RGB565 transforms.
# The board adapter links RGB888 software fallback even with PPA disabled.
# The QR canvas is I1 and the line decoder produces ARGB8888.
required=set("RGB565 RGB565A8 RGB888 I1 ARGB8888 A8".split())
omitted=set("RGB565_SWAPPED XRGB8888 L8 AL88 ARGB8888_PREMULTIPLIED".split())
approved=set("""lv_canvas_create lv_canvas_set_buffer lv_draw_buf_flush_cache
lv_draw_buf_width_to_stride lv_qrcode_create lv_qrcode_set_dark_color
lv_qrcode_set_light_color lv_qrcode_set_size lv_qrcode_update""".split())

def check_source(text, origin):
    # This only guards explicit format references and entry points. Decode
    # paths implemented by dependencies also need the native replay tests.
    unknown=set(re.findall(r'\bLV_COLOR_FORMAT_([A-Z0-9_]+)\b',text))-required
    calls=set(re.findall(r'\b(lv_(?:\w+_)?(?:image|img|canvas|qrcode|draw_buf|decoder|snapshot)(?:_\w+)?)\s*\(',text))
    if unknown or calls-approved:
        raise ValueError(f"Review 7B pixel formats in {origin}: {sorted(unknown | (calls-approved))}")

def check_settings(settings, desktop):
    for k in required:
        if ('CONFIG_LV_DRAW_SW_SUPPORT_'+k+'=y' not in settings or
            re.search(r'(?m)^\s*#\s*define\s+LV_DRAW_SW_SUPPORT_'+k+r'\s+0\b',desktop)):
            raise ValueError('Missing required SW path '+k)
    for k in omitted:
        if ('# CONFIG_LV_DRAW_SW_SUPPORT_'+k+' is not set' not in settings or
            '#define LV_DRAW_SW_SUPPORT_'+k+' 0' not in desktop.splitlines()):
            raise ValueError('Recheck 7B SW profile '+k)
    for key in ['COLOR_DEPTH=16','USE_DRAW_SW=y','USE_LABEL=y','USE_CANVAS=y','USE_IMAGE=y','USE_QRCODE=y']:
        if 'CONFIG_LV_'+key not in settings:raise ValueError('Missing LVGL '+key)

def verify_display(root,settings):
    root=Path(root)
    check_settings(settings,(root/'tests/lv_conf.h').read_text('utf8'))
    for p in [root/'tests/windows.cpp',*(root/'main').rglob('*')]:
        if p.suffix in ('.h','.c','.cpp','.inc','.hpp') and p.is_file():
            check_source(p.read_text('utf8'),p)
    print("PASS 7B RGB565 paths, QR decoder, adapter fallback and desktop profile")
