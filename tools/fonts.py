"""Create only the glyphs used by the 7B. Reuse the project's pinned Noto SC font."""
import hashlib
from pathlib import Path
import subprocess
import os
import sys

if not __debug__:
    raise RuntimeError("Font source checks require assertions")
base = Path(__file__).resolve().parents[1]
os.chdir(base)
out=Path("main/generated")
out.mkdir(exist_ok=True)
# Serialize both IDF and native builds until all generated sizes are consistent.
import tempfile
lock = open(Path(tempfile.gettempdir())/("hc7-font-"+hashlib.sha256(str(out.resolve()).encode()).hexdigest()[:16]+".lock"),"a+b")
if os.name=="nt":
    import msvcrt
    lock.seek(0)
    import errno,time
    deadline=time.monotonic()+300
    while True:
        try:
            msvcrt.locking(lock.fileno(),msvcrt.LK_NBLCK,1)
            break
        except OSError as exc:
            if exc.errno not in (errno.EACCES,errno.EAGAIN,errno.EDEADLK) or time.monotonic()>=deadline:
                raise
            time.sleep(.1)
else:
    import fcntl
    fcntl.flock(lock,fcntl.LOCK_EX)
panel = base / "assets"
file=panel/"NotoSansSC-Medium.otf"
if hashlib.sha256(file.read_bytes()).hexdigest()!="7633f5a016d4dd95e685a69633d818aabc4644c4b08e26bd35b1b30c45ed5dda":
    raise RuntimeError("unexpected source font")
tool=Path("build-host/font-tool/node_modules/lv_font_conv/lv_font_conv.js")
if not tool.exists():
    subprocess.run(["npm.cmd" if os.name=="nt" else "npm","install","--ignore-scripts","--prefix","build-host/font-tool","lv_font_conv@1.5.3"],check=True)
chars="".join(p.read_text("utf8") for p in Path("main").glob("*.*") if p.suffix in (".hpp",".cpp",".inc"))
symbols="".join(sorted(set(c for c in chars if ord(c)>127)))
import json
lookup=json.loads((panel/"pinyin.json").read_text("utf-8-sig"))
from character_set import table
assert Path("main/characters.hpp").read_text("ascii")==table(lookup), "run tools/character_set.py"
assert len(lookup)==413 and all(a.isascii() and a.isalpha() for a in lookup)
assert all(0x4e00<=ord(i)<=0x9fff for s in lookup.values() for i in s)
# Keep the keypad stable while bringing common field terms to the first candidate page.
priority="倾倒开关一二三四五六七八九十号泵阀水塔加药循环补排污阻垢缓蚀杀菌剂酸碱清洗冷热却电机风消毒入口出口备用主池罐箱流量换向开关进回液位温度压"
primary=json.loads((base/"tools/primary_readings.json").read_text("utf-8"))
assert set(primary)==set(lookup)
for sound,words in lookup.items():
    common=primary[sound]
    assert set(common)<=set(words)
    lookup[sound]="".join(dict.fromkeys("".join(c for c in priority if c in common)+common+words))
    assert set(words)==set(lookup[sound])
for sound,glyph in (("yi","一"),("beng","泵"),("yao","药"),("shui","水")):
    assert lookup[sound].startswith(glyph)
assert all(k.islower() and len(k)<=6 and 1<=len(v)<=255 for k,v in lookup.items())
mapping="".join('    {"'+k+'",'+str(len(v))+',u"'+v+'"},\n' for k,v in sorted(lookup.items()))
inc=out/"dictionary.inc"
import font_metrics
symbols="".join(sorted(set(symbols+"".join(lookup.values()))))
sizes=(16,18,20)
stamp=out/"metrics.txt"
version=json.loads(tool.with_name("package.json").read_text("utf8"))["version"]
if version!="1.5.3":
    raise RuntimeError("lv_font_conv 1.5.3 required")


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


direct=''.join(sorted(set(''.join(c for c in chars if ord(c)>127)+priority)))
recipe=dict(format=5,direct=hashlib.sha256(direct.encode()).hexdigest(),dictionary=hashlib.sha256(mapping.encode()).hexdigest(),noto=sha(file),converter=version,script=sha(Path(__file__)),
            metrics=sha(Path(font_metrics.__file__)),symbols=hashlib.sha256(symbols.encode()).hexdigest())


def valid():
    try:
        expected=json.loads(stamp.read_text("utf8"))
        files={f"hc{size}.c":sha(out/f"hc{size}.c") for size in sizes}
        return expected==dict(recipe,files=files) and inc.read_bytes()==mapping.encode() and all(
            (out/f"hc{size}.txt").read_text("utf8")==symbols for size in sizes)
    except (OSError,ValueError):
        return False


if not valid():
    # Stage every size before replacing anything. Publish the manifest last,
    # so interrupted builds and stale converters cannot leave a valid stamp.
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        folder=Path(tmp)
        files={}
        for size in sizes:
            path=folder/f"hc{size}.c"
            subprocess.run(["node",tool,"--font",file,"--size",str(size),"--bpp","4","--format","lvgl",
                            "--no-compress","--no-kerning","--force-fast-kern-format","-r","0x20-0x7e",
                            "--symbols",symbols,"-o",path],check=True)
            packed=font_metrics.pack(path.read_text("utf8"),size,symbols,direct)
            path.write_bytes(packed.encode())
            files[path.name]=sha(path)
            path.with_suffix(".txt").write_bytes(symbols.encode())
        (folder/inc.name).write_bytes(mapping.encode())
        for path in sorted(folder.iterdir()):
            target=out/path.name
            if not target.exists() or sha(target)!=sha(path):
                os.replace(path,target)
        manifest=folder/stamp.name
        manifest.write_bytes(json.dumps(dict(recipe,files=files),sort_keys=True).encode())
        os.replace(manifest,stamp)
    if not valid():
        raise RuntimeError("Inconsistent packed fonts")
print("Noto SC",len(symbols),"non-ASCII glyphs at 16/18/20px")
