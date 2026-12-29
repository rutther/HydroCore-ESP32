"""Build the Windows simulator against the P4 component manager's LVGL sources."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
os.chdir(root)
if "--library" not in sys.argv:
    subprocess.run([sys.executable,"tools/fonts.py"],check=True)

profile="--profile" in sys.argv
control="--profile-control" in sys.argv
if control and not profile:sys.exit("Use --profile-control with --profile")
out = Path("build-host")/("profile" if profile else "")
if control:out=out/"control"
out.mkdir(exist_ok=True,parents=True)
# Only one writer may publish the object cache and binary for this profile.
writer = open(out/".desktop.lock","a+b")
try:
    if os.name=="nt":
        import msvcrt
        writer.seek(0)
        msvcrt.locking(writer.fileno(),msvcrt.LK_NBLCK,1)
    else:
        import fcntl
        fcntl.flock(writer,fcntl.LOCK_EX|fcntl.LOCK_NB)
except OSError:
    sys.exit("Cannot lock desktop build output: "+str(out))
zig = Path(os.environ.get("HC_ZIG", "zig"))
lv = (Path(os.environ.get("HC_COMPONENTS", "managed_components"))/"lvgl__lvgl").resolve()
src = lv/"src"
if not src.exists():
    sys.exit("Configure the ESP-IDF project first")
tool = str(zig) if zig.is_file() else "zig"
args = [tool,"cc","-target","x86-windows-gnu","-Os","-I"+str(lv/"src/draw"),"-Itests","-Imain","-I"+str(lv),"-DLV_CONF_INCLUDE_SIMPLE",
        "-DLV_LVGL_H_INCLUDE_SIMPLE","-ffunction-sections","-fdata-sections"]
if profile:args.append("-DHC_LCD_PROFILE=1")
if control:args.append("-DHC_PROFILE_REBUILD=1")
files = [src/"lv_init.c"]
for part in ("core","display","draw","draw/convert","draw/sw","draw/sw/blend","indev","layouts",
             "libs/bin_decoder","libs/qrcode","misc","misc/cache","misc/cache/class","misc/cache/instance",
             "stdlib","stdlib/clib","themes","tick","widgets/label","widgets/image","widgets/canvas"):
    files.extend(sorted((src/part).glob("*.c")))
files.extend(src/(name+".c") for name in (
    "osal/lv_os","osal/lv_windows","font/lv_font","font/fmt_txt/lv_font_fmt_txt","font/lv_font_montserrat_14",
    "font/lv_font_montserrat_16","font/lv_font_montserrat_28"))
if "--library" not in sys.argv:
    files.extend([Path("main/core.cpp"),Path("main/control.cpp"),Path("main/archive.cpp"),Path("main/trend.cpp"),Path("main/probe.cpp"),Path("main/journal.cpp"), Path("main/storage.cpp"), Path("main/app.cpp"), Path("main/view.cpp"), Path("tests/windows.cpp")])
    files.append(Path("main/metric_font.c"))
    files.extend(Path("main/generated").glob("*.c"))
args.append("-I"+str(src/"draw/sw"))
files.append(Path("hc_curve.c"))
assert len(set(files))==len(files)
stamp = max(Path(p).stat().st_mtime_ns for p in [__file__,"tests/lv_conf.h","dependencies.lock"])
headers=sorted(f for f in Path("main").rglob("*") if f.suffix in (".hpp",".inc",".h"))+sorted(Path("tests").rglob("*.hpp"))
if profile:headers.append(Path("bench/lcd_profile.inc"))
inputs={p:hashlib.sha256(p.read_bytes()).digest() for p in files+headers}
# LVGL configuration changes widget layouts in every translation unit.
# Restored snapshots can carry an older mtime even when the ABI changed.
build_inputs=[Path("tests/lv_conf.h"),Path("dependencies.lock"),Path("tools/desktop.py")]
inputs.update({p:hashlib.sha256(p.read_bytes()).digest() for p in build_inputs})
sdk_headers=sorted(lv.glob("*.h"))+sorted(src.rglob("*.h"))
inputs.update({p:hashlib.sha256(p.read_bytes()).digest() for p in sdk_headers})
fingerprint_seed=hashlib.sha256(subprocess.check_output([tool,"version"]))
for arg in args:
    fingerprint_seed.update(arg.encode("utf8")+b"\0")
for p in build_inputs+sdk_headers:
    fingerprint_seed.update(p.as_posix().encode("utf8")+b"\0"+inputs[p])
build_signature=fingerprint_seed.digest()
if "--library" not in sys.argv:
    from font_manifest import verify_fonts
    manifest=Path("main/generated/metrics.txt")
    inputs[manifest]=hashlib.sha256(manifest.read_bytes()).digest()
    for p in [Path("tools/font_manifest.py"),*Path("main").glob("*.cpp")]:
        if p not in inputs:inputs[p]=hashlib.sha256(p.read_bytes()).digest()
    verify_fonts(root,{p.as_posix():v.hex() for p,v in inputs.items()})
cpp_deps=hashlib.sha256(b"".join(inputs[p] for p in headers)).digest()
def compile_one(p):
    o = out/(p.stem+"_"+hashlib.sha1(p.as_posix().encode()).hexdigest()[:8]+".o")
    cpp = p.suffix==".cpp"
    changed = max(stamp,p.stat().st_mtime_ns)
    local=cpp or p.name=="lv_event.c" or Path("main") in p.parents
    signature=inputs[p]+build_signature+(cpp_deps if local else b"")
    fingerprint=o.with_suffix(".src")
    if not o.exists() or o.stat().st_mtime_ns < changed or not fingerprint.exists() or fingerprint.read_bytes()!=signature:
        ext = ["-std=c++17","-fno-exceptions","-fno-rtti","-Wall","-Wextra","-Werror"] if cpp else ["-std=gnu11"]
        if p.name=="lv_event.c":
            if inputs[p].hex()!="1714669d9c090e997ee1ba6fb9d119781fb90b2d23af14cfc8b8691c16fd3012":
                sys.exit("Recheck LVGL event list cleanup before updating LVGL")
            ext.extend(["-include","main/hc_lv_events.h"])
        pending=snapshot/o.name
        subprocess.run([*args,*ext,"-c",p,"-o",pending],check=True,cwd=snapshot)
        # Invalidate the previous marker before publishing the replacement.
        fingerprint.unlink(missing_ok=True)
        os.replace(pending,o)
        fingerprint.write_bytes(signature)
    return o

with tempfile.TemporaryDirectory(dir=out) as tmp:
    snapshot=Path(tmp).resolve()
    for p,digest in inputs.items():
        if p.is_absolute():continue  # pinned SDK sources live outside this project
        data=p.read_bytes()
        if hashlib.sha256(data).digest()!=digest:
            sys.exit("Source changed before compilation: "+str(p))
        target=snapshot/p
        target.parent.mkdir(parents=True,exist_ok=True)
        target.write_bytes(data)
    with ThreadPoolExecutor(max_workers=6) as pool:
        objs = list(pool.map(compile_one, files))
print("Compiled",len(objs),"objects")
if "--library" not in sys.argv:
    binary = out/"HydroCore-7B.exe"
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        pending=Path(tmp)/binary.name
        subprocess.run([tool,"cc","-target","x86-windows-gnu",*objs,"-luser32","-lgdi32","-lshell32","-Wl,--subsystem,windows","-s","-o",pending], check=True)
        if any(hashlib.sha256(p.read_bytes()).digest()!=v for p,v in inputs.items()):
            sys.exit("Sources changed while compiling desktop objects")
        os.replace(pending,binary)
    import json
    sha=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
    sources=[p for p in files if p.parts[0] in ("main","tests")]
    sources.extend(headers)
    sources.extend(build_inputs)
    sources.extend([manifest,Path("tools/font_manifest.py")])
    (out/"desktop.json").write_text(json.dumps({"exe":sha(binary),"sources":{p.as_posix():inputs[p].hex() for p in sources}},indent=2),encoding="utf8")
    print(binary,binary.stat().st_size)
