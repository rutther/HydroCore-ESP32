"""ESP-IDF 5.5.5 environment required. Builds only, never probes or flashes a port."""
from pathlib import Path
import os
import sys
import subprocess
import shutil
import hashlib
import json

root = Path(__file__).resolve().parents[1]
# esp_wifi_remote selects Kconfig.idf_v5.5.in by the IDF major.minor series.
os.environ['ESP_IDF_VERSION']='5.5'
idf = Path(os.environ["IDF_PATH"])/"tools"/"idf.py"
import argparse, re
cli=argparse.ArgumentParser()
cli.add_argument("work",type=Path)
cli.add_argument("--sign-key",type=Path)
cli.add_argument("--release-version")
cli.add_argument("--check-only",action="store_true",help="Keep test output in dedicated build directory")
cli.add_argument("--heap-study",action="store_true",help="Offline heap telemetry in a separate engineering build")
cli.add_argument("--display-study",choices="ABC",help="Offline engineering build in its own study work directory")
cli.add_argument("--study-components",type=Path,help="Read-only source of pinned BSP and RGB565 adapter")
args=cli.parse_args()
if not args.check_only or args.sign_key or args.release_version or args.display_study:
    cli.error("This is an isolated check-only display experiment")
work=args.work.resolve()
if args.heap_study and (not args.check_only or args.sign_key or args.release_version or args.display_study):
    cli.error("Heap sampling requires --check-only and a dedicated, unsigned build")
if bool(args.display_study)!=bool(args.study_components) or (args.display_study and
    (not args.check_only or args.sign_key or args.release_version)):
    cli.error("Display variants require --study-components and --check-only, never a release build")
key=args.sign_key.resolve() if args.sign_key else None
version=args.release_version or "0.1.0-dev"
if key:
    if not re.fullmatch(r"(?:0|[1-9]\d{0,3})(?:\.(?:0|[1-9]\d{0,3})){2}",version,re.ASCII) or version=="0.0.0":
        cli.error("Signed builds require --release-version major.minor.patch")
    if not key.is_file() or key.is_relative_to(root.parent) or key.is_relative_to(work) or not re.fullmatch(r"[-:./_A-Za-z0-9]+",key.as_posix()):
        cli.error("Supply a signing key outside the repository and build tree in a simple ASCII path")
elif args.release_version:
    cli.error("Engineering builds do not set a release version")
if not str(work).isascii() or work==root or work in root.parents:
    sys.exit("Choose a separate ASCII directory for IDF build files")
work.mkdir(parents=True,exist_ok=True)
marker=work/".hc7b-build"
study=work/".hc7b-display-study"
heap_marker=work/".hc7b-heap-study"
if marker.exists() and args.heap_study!=heap_marker.exists():
    sys.exit("Use a separate heap study directory")
if marker.exists() and bool(args.display_study)!=study.exists():
    sys.exit("Use separate display study and product work directories")
if not marker.exists() and any(work.iterdir()):
    sys.exit("Refusing to build in nonempty unmanaged directory")
signed_marker=work/".hc7b-signed"
if marker.exists() and bool(key)!=signed_marker.exists():
    sys.exit("Use separate dedicated build trees for signed and engineering images")
if key: signed_marker.touch()
if args.heap_study:heap_marker.touch()
def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()
subprocess.run([sys.executable,root/"tools/fonts.py"],check=True)
files=[root/n for n in ("CMakeLists.txt","dependencies.lock","partitions.csv","sdkconfig.defaults")]
files.extend(p for p in (root/"main").rglob("*") if p.is_file() and p.suffix in (".hpp",".inc",".cpp",".h",".c",".txt",".yml"))
manifest={p.relative_to(root).as_posix():sha(p) for p in files}
from font_manifest import verify_fonts
verify_fonts(root,manifest)
for rel,digest in manifest.items():
    dst=work/rel
    if not dst.is_file() or sha(dst)!=digest:
        dst.parent.mkdir(exist_ok=True,parents=True)
        shutil.copyfile(root/rel,dst)
verify_fonts(work,manifest)
marker.write_text(json.dumps(manifest,indent=2),encoding="utf8")
if args.display_study:
    from display_study import stage
    study.touch()
    stage(work,args.study_components,args.display_study)
defaults=work/"sdkconfig.defaults"
if key:
    common=defaults.read_text(encoding="utf8")
    defaults=work/"signed.defaults"
    defaults.write_text(common+"""
CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT=y
CONFIG_SECURE_SIGNED_APPS_RSA_SCHEME=y
CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT=y
CONFIG_SECURE_BOOT_BUILD_SIGNED_BINARIES=y
CONFIG_SECURE_BOOT_SIGNING_KEY=\""""+key.as_posix()+'"\n',encoding="utf8")
config=work/("sdkconfig."+sha(defaults)[:12])
def run(*args):
    subprocess.run([sys.executable,idf,"-DSDKCONFIG_DEFAULTS="+defaults.as_posix(),"-DPROJECT_VER="+version,"-DSDKCONFIG="+config.as_posix(),*args],cwd=work,check=True)
run("-DHC7_HEAP_STUDY="+("ON" if args.heap_study else "OFF"),"build")
if sha(work/"dependencies.lock")!=manifest["dependencies.lock"]:
    sys.exit("Component lock changed. Review before packaging.")
build=work/"build"
if (b"HC7_MEM phase=" in (build/"hydrocore_7b.bin").read_bytes())!=args.heap_study:
    sys.exit("Heap study flag did not match the compiled image")
link=(build/"hydrocore_7b.map").read_text(encoding="utf8",errors="replace")
if "esp_hosted_host_init.c.obj" in link:
    sys.exit("Unexpected radio constructor before app_main")
import re
if not re.search(r"^hc7b_release_hosted_slot +[^\n]+\n +.*sdio_wrapper[.]c[.]obj",link,re.M):
    sys.exit("C6 cleanup path is not isolated to SDMMC slot 1")
for symbol, caller in (("hc_sd_register","diskio_sdmmc"),("hc_sd_mutex_take","ff")):
    if not re.search(rf"^{symbol} +[^\n]*sd_gate[.]c[.]obj[)]\n +.*[(]{caller}[.]c[.]obj[)]",link,re.M):
        sys.exit("Missing SD isolation path: "+symbol)
if not re.search(r"^hc_export_head +[^\n]*\(ff[.]c[.]obj\)\n +.*\(archive[.]cpp[.]obj\)",link,re.M):
    sys.exit("Missing CSV first-cluster check")
settings=set(config.read_text(encoding="utf8").splitlines())
from display_profile import verify_display
verify_display(root,settings)
if "CONFIG_SECURE_BOOT=y" in settings or "CONFIG_SECURE_FLASH_ENC_ENABLED=y" in settings:
    sys.exit("Unexpected hardware provisioning configuration")
if key:
    if not {"CONFIG_SECURE_SIGNED_ON_UPDATE=y","CONFIG_SECURE_SIGNED_APPS_RSA_SCHEME=y",
            "CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT=y","CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y"} <= settings:
        sys.exit("Missing signed software update configuration")
    binary=build/"hydrocore_7b.bin"
    if binary.read_bytes()[48:80].split(b"\0")[0]!=version.encode("ascii"):
        sys.exit("Unexpected application version")
    subprocess.run([sys.executable,"-m","espsecure","verify_signature","--version","2","--keyfile",key,binary],check=True)
elif "CONFIG_SECURE_SIGNED_ON_UPDATE=y" in settings:
    sys.exit("Signed build unexpected")
dest=work/"verified" if args.check_only else root/("build-signed" if key else "build-release")
if args.display_study:
    from display_study import verify
    dest=dest/args.display_study
    verify(work,config,link,args.display_study)
dest.mkdir(parents=True,exist_ok=True)
subprocess.run([sys.executable,root/"tools/stack_report.py",work,dest],check=True)
paths=["flash_args","flasher_args.json","project_description.json","bootloader/bootloader.bin",
       "partition_table/partition-table.bin","hydrocore_7b.bin","ota_data_initial.bin"]
if key:
    shutil.copyfile(build/"hydrocore_7b.bin",build/"HC7B.BIN")
    paths.append("HC7B.BIN")
hashes=[]
for name in paths:
    target=dest/name
    target.parent.mkdir(exist_ok=True,parents=True)
    shutil.copyfile(build/name,target)
    hashes.append(sha(target)+"  "+name)
(dest/"SHA256SUMS").write_text("\n".join(hashes)+"\n",encoding="ascii")
shutil.copyfile(marker,dest/"sources.json")
shutil.copyfile(config,dest/"sdkconfig")
if args.display_study:
    shutil.copyfile(work/"display.json",dest/"display.json")
print("Verified signed images:" if key else "Local engineering images only:",dest)
print("Desktop component directory:",work/"managed_components")
