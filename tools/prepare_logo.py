"""Prepare a square HC7B mark, preserving aspect and compositing over the LCD background."""
import sys
from pathlib import Path
def prepare(source, destination):
    from PIL import Image, ImageOps
    with Image.open(source) as original:
        if original.width * original.height > 24_000_000:
            raise ValueError("图片超过 2400 万像素")
        icon=ImageOps.contain(ImageOps.exif_transpose(original).convert("RGBA"),(32,32),Image.Resampling.LANCZOS)
        result=Image.new("RGB",(32,32),"black")
        result.paste(icon,((32-icon.width)//2,(32-icon.height)//2),icon)
        with Path(destination).open("xb") as output:
            result.save(output,"BMP")
if __name__=="__main__":
    if len(sys.argv)!=3:
        sys.exit("python prepare_logo.py 图片路径 LOGO.BMP")
    prepare(sys.argv[1],sys.argv[2])
