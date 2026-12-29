"""Compile actual LAN handlers with in-memory transport and a fresh sample log."""
from pathlib import Path
import os, subprocess, tempfile

def check(compiler, root, work, extra=(), env=None, downloads=None):
    main = root / "main"
    raw = (main / "lan.inc").read_text("utf-8")
    def between(a,b):
        assert raw.count(a)==raw.count(b)==1
        return raw[raw.index(a):raw.index(b,raw.index(a))]
    source = between("static void response_headers(", "static esp_err_t dashboard_http(")
    source += between("static bool authorized(", "static esp_err_t decisions_http(")
    source += between("static esp_err_t download_http(", "static bool http_start(")
    with tempfile.TemporaryDirectory(dir=work) as tmp:
        d = Path(tmp).resolve()
        (d / "HC7LOG").mkdir()
        (d / "handlers.inc").write_text(source, encoding="utf-8")
        exe = d / ("chart_server.exe" if os.name=="nt" else "chart_server")
        args = ["-std=c++17","-O1","-UNDEBUG","-DHC_TEST_VOLUME","-fno-exceptions","-fno-rtti","-Wall","-Wextra","-Werror",
                "-I",str(d),"-I",str(main),*extra]
        args += [str(main / (n+".cpp")) for n in ("core","control","journal","storage","trend")]
        args += [str(root/"tests/chart_server.cpp"),"-o",str(exe)]
        subprocess.run([*compiler,*args],cwd=d,env=env,check=True,timeout=180)
        result = subprocess.run([str(exe)],cwd=d,env=env,timeout=30,stdout=subprocess.PIPE)
        if result.returncode:
            print(result.stdout.decode("utf-8","replace"))
            result.check_returncode()
        if downloads is not None:
            import csv,io
            for v in (1,2):
                raw=(d/f"browser{v}.csv").read_bytes()
                assert raw.startswith(b"\xef\xbb\xbf") and raw.count(b"\r\n")==73
                downloads[v]=raw
            a,b=([*csv.reader(io.StringIO(downloads[i].decode("utf-8-sig")))] for i in (1,2))
            assert all(len(r)==14 for r in a) and a==[r[:14] for r in b]
            assert b[0][14:]==["protocol_id","model_stamp","row_kind"]
            assert all(r[14:]==["2","","measurement"] for r in b[1:])
            downloads["offset"]=(d/"offset.csv").read_bytes()
            local=list(csv.DictReader(io.StringIO(downloads["offset"].decode("utf-8-sig"))))
            assert len(local)==72 and local[0]["window_end_utc"]=="2028-02-29T16:00:00Z"
            assert local[-1]["window_end_utc"]=="2028-03-01T15:59:59.999Z"
            assert [float(r["last"]) for r in local if r["metric"]=="temperature"]==list(range(1,25))
        return result.stdout

def browser_downloads():
    root=Path(__file__).resolve().parents[1]
    zig=Path(os.environ.get("HC_ZIG","zig"))
    compiler=[str(zig),"cc","-x","c++"] if zig.exists() else [os.environ.get("CXX","c++")]
    files={}
    check(compiler,root,None,downloads=files)
    return files

if __name__=="__main__":
    root=Path(__file__).resolve().parents[1]
    zig=Path(os.environ.get("HC_ZIG","zig"))
    compiler=[str(zig),"cc","-x","c++"] if zig.exists() else [os.environ.get("CXX","c++")]
    print(check(compiler,root,None).decode())
