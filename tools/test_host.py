"""Run the same bounded logic as the P4, with no GPIO or network."""
import os
from pathlib import Path
import tempfile
import time
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
os.chdir(root)
out = root / "build-host"
out.mkdir(exist_ok=True)
zig = Path("zig")
if os.environ.get("HC_ZIG"):
    zig=Path(os.environ["HC_ZIG"])
    if not zig.is_file():raise SystemExit("Missing HC_ZIG compiler")
compiler = [str(zig), "cc", "-x", "c++"] if zig.exists() else [os.environ.get("CXX", "c++")]
binary = out / ("verify.exe" if os.name=="nt" else "verify")
# Stress every simulated tick with assertions enabled. The debug variant
# is useful for tracing; normal runs retain the 10-second watchdog.
debug_verify = os.getenv("HC_VERIFY_DEBUG")=="1"
cmd = compiler + ["-O0" if debug_verify else "-O1","-UNDEBUG","-std=c++17","-fno-exceptions","-fno-rtti","-Wall","-Wextra","-Werror",
                  "-Imain","main/core.cpp","main/control.cpp","tests/control_test.cpp","main/journal.cpp","main/archive.cpp","main/trend.cpp","main/probe.cpp","tests/journal_test.cpp","main/app.cpp","main/storage.cpp","tests/storage_test.cpp","tests/inspection_test.cpp","tests/core_test.cpp","-o",str(binary)]
subprocess.run(cmd,check=True)
with tempfile.TemporaryDirectory() as work:
    dense=Path(work)/"trend_dense.exe"
    subprocess.run(compiler+["-std=c++17","-O2","-UNDEBUG","-fno-exceptions","-fno-rtti",
                   "-Wall","-Wextra","-Werror","-Imain","tests/trend_dense.cpp",
                   "main/trend.cpp","-o",str(dense)],check=True)
    subprocess.run([dense],cwd=work,check=True,timeout=10)
    for mode in (0,1,2):
        chart=Path(work)/f"chart_batch{mode}.exe"
        subprocess.run(compiler+["-std=c++17","-O2","-UNDEBUG","-fno-exceptions","-fno-rtti",
                       "-Wall","-Wextra","-Werror","-Imain",f"-DLV_USE_OS={min(1,mode)}",*(["-DHC_TEST_PIN"] if mode==2 else []),
                       "tests/chart_batch.cpp","-o",str(chart)],check=True)
        subprocess.run([chart],cwd=work,check=True,timeout=10)
    sample=Path(work)/"summary297.exe"
    subprocess.run(compiler+["-std=c++17","-O2","-UNDEBUG","-fno-exceptions","-fno-rtti",
                   "-Wall","-Wextra","-Werror","-Imain","tests/summary297.cpp","main/core.cpp",
                   "main/control.cpp","main/archive.cpp","main/journal.cpp","main/storage.cpp",
                   "main/trend.cpp","-o",str(sample)],check=True)
    summary=Path(work)/"summary"
    (summary/"HC7LOG").mkdir(parents=True)
    subprocess.run([sample],cwd=summary,check=True,timeout=90)
    aligned=Path(work)/"psram_block.exe"
    subprocess.run(compiler+["-std=c++17","-O2","-UNDEBUG","-fno-exceptions","-fno-rtti",
                   "-Wall","-Wextra","-Werror","-Imain","tests/psram_block.cpp","-o",str(aligned)],check=True)
    subprocess.run([aligned],cwd=work,check=True,timeout=10)
    lifetime=Path(work)/"page_lifetime.exe"
    subprocess.run(compiler+["-std=c++17","-O2","-UNDEBUG","-fno-exceptions","-fno-rtti",
                   "-Wall","-Wextra","-Werror","-Imain","tests/page_lifetime.cpp",
                   "main/trend.cpp","-o",str(lifetime)],check=True)
    subprocess.run([lifetime],cwd=work,check=True,timeout=45)
    maptest=Path(work)/"map297.exe"
    subprocess.run(compiler+["-std=c++17","-O2","-UNDEBUG","-fno-exceptions","-fno-rtti",
                   "-Wall","-Wextra","-Werror","-Imain","tests/map297.cpp",
                   "-o",str(maptest)],check=True)
    subprocess.run([maptest],cwd=work,check=True,timeout=45)
    dir_case=Path(work)/"directory297.exe"
    subprocess.run(compiler+["-std=c++17","-O2","-UNDEBUG","-fno-exceptions","-fno-rtti",
                   "-Wall","-Wextra","-Werror","-Imain","main/journal.cpp","main/core.cpp",
                   "main/control.cpp","main/storage.cpp","main/trend.cpp","tests/directory297.cpp",
                   "-o",str(dir_case)],check=True)
    with tempfile.TemporaryDirectory(dir=work) as d:
        subprocess.run([dir_case],cwd=d,check=True,timeout=120)
    index_case=Path(work)/"index297.exe"
    subprocess.run(compiler+["-std=c++17","-O2","-UNDEBUG","-fno-exceptions","-fno-rtti",
                   "-Wall","-Wextra","-Werror","-Imain","main/archive.cpp","main/journal.cpp",
                   "main/storage.cpp","main/core.cpp","main/control.cpp","main/trend.cpp",
                   "tests/index297.cpp","-o",str(index_case)],check=True)
    for dataset in ("ordinary","overflow","mixed"):
        with tempfile.TemporaryDirectory(dir=work) as d:
            (Path(d)/"HC7LOG").mkdir()
            subprocess.run([index_case,dataset],cwd=d,check=True,timeout=90)
    retention=Path(work)/"retention297.exe"
    subprocess.run(compiler+["-std=c++17","-O2","-UNDEBUG","-fno-exceptions","-fno-rtti",
                   "-Wall","-Wextra","-Werror","-Imain","tests/retention297.cpp",
                   "main/trend.cpp","-o",str(retention)],check=True)
    subprocess.run([retention],cwd=work,check=True,timeout=45)
    if os.name=="nt":
        retry=Path(work)/"retry297.exe"
        subprocess.run(compiler+["-std=c++17","-O1","-UNDEBUG","-fno-exceptions","-fno-rtti",
                       "-Wall","-Wextra","-Werror","-Imain","main/archive.cpp","main/journal.cpp",
                       "main/storage.cpp","main/core.cpp","main/control.cpp","main/trend.cpp",
                       "tests/retry297.cpp","-o",str(retry)],check=True)
        for mode,n in enumerate((12,4,4,1,1)):
            with tempfile.TemporaryDirectory(dir=work) as d:
                subprocess.run([retry,str(mode),str(n)],cwd=d,check=True,timeout=25)
        fields=Path(work)/"export_fields.exe"
        subprocess.run(compiler+["-std=c++17","-O2","-UNDEBUG","-fno-exceptions","-fno-rtti",
                       "-Wall","-Wextra","-Werror","-Imain","tests/export_fields297.cpp","main/core.cpp",
                       "main/control.cpp","main/archive.cpp","main/journal.cpp","main/storage.cpp",
                       "main/trend.cpp","-o",str(fields)],check=True)
        field_dir=Path(work)/"long-fields"
        (field_dir/"HC7LOG").mkdir(parents=True)
        subprocess.run([fields],cwd=field_dir,check=True,timeout=90)
        assert not list(field_dir.rglob("*.TMP"))
        assert len(list(field_dir.rglob("*.CSV")))==39
        print("PASS extended fields, mount changes, cancellation and retry")
        overlap=Path(work)/"trend_overlap.exe"
        subprocess.run(compiler+["-std=c++17","-O2","-UNDEBUG","-fno-exceptions","-fno-rtti",
                       "-Wall","-Wextra","-Werror","-Imain","tests/trend_overlap.cpp",
                       "main/trend.cpp","-o",str(overlap)],check=True)
        subprocess.run([overlap],cwd=work,check=True,timeout=90)
    from test_chart_server import check as check_chart_server
    print(check_chart_server(compiler,root,work).decode("utf-8").strip())
    iso=out/("isolation.exe" if os.name=="nt" else "isolation")
    subprocess.run(compiler+["-std=c++17","-DHC_TEST_VOLUME","-fno-exceptions","-fno-rtti","-Wall","-Wextra","-Werror",
                   "-Imain","main/core.cpp","main/control.cpp","main/journal.cpp","main/archive.cpp","main/trend.cpp",
                   "main/app.cpp","main/storage.cpp","main/probe.cpp","tests/isolation.cpp","-o",str(iso)],check=True)
    with tempfile.TemporaryDirectory(dir=work) as target:
        subprocess.run([iso],cwd=target,check=True,timeout=30)
    short=out/("archive_failure.exe" if os.name=="nt" else "archive_failure")
    subprocess.run(compiler+["-std=c++17","-fno-exceptions","-fno-rtti","-Wall","-Wextra","-Werror",
                   "-Imain","main/core.cpp","main/control.cpp","main/journal.cpp","main/trend.cpp",
                   "main/storage.cpp","tests/archive_failure.cpp","-o",str(short)],check=True)
    old=Path(work)/"archive-shorts"
    (old/"HC7LOG").mkdir(parents=True)
    subprocess.run([short],cwd=old,check=True,timeout=30)
    receipt=out/("publication.exe" if os.name=="nt" else "publication")
    subprocess.run(compiler+["-DHC_TEST_VOLUME","-DHC_TEST_SD_DISPATCH","-std=c++17","-fno-exceptions","-fno-rtti","-Wall","-Wextra","-Werror",
                   "-Imain","main/core.cpp","main/control.cpp","main/journal.cpp","main/trend.cpp",
                   "main/storage.cpp","tests/publication.cpp","-o",str(receipt)],check=True)
    published=Path(work)/"publication"
    (published/"HC7LOG").mkdir(parents=True)
    subprocess.run([receipt],cwd=published,check=True,timeout=60)
    retry=out/("append_failure.exe" if os.name=="nt" else "append_failure")
    subprocess.run(compiler+["-std=c++17","-fno-exceptions","-fno-rtti","-Wall","-Wextra","-Werror",
                   "-Imain","main/core.cpp","main/control.cpp","main/archive.cpp","main/storage.cpp",
                   "tests/append_failure.cpp","-o",str(retry)],check=True)
    faults=Path(work)/"append"
    (faults/"HC7LOG").mkdir(parents=True)
    for directory in ("torn","landed","close","changed","readclose","readfailed","syncfailed"):
        (faults/directory).mkdir(parents=True)
    subprocess.run([retry],cwd=faults,check=True,timeout=60)
    changes=out/("media_change.exe" if os.name=="nt" else "media_change")
    subprocess.run(compiler+["-std=c++17","-fno-exceptions","-fno-rtti","-Wall","-Wextra","-Werror",
                   "-Imain","main/core.cpp","main/control.cpp","main/archive.cpp","main/storage.cpp",
                   "main/journal.cpp","main/trend.cpp","tests/media_change.cpp","-o",str(changes)],check=True)
    media=Path(work)/"media"
    media.mkdir()
    subprocess.run([changes],cwd=media,check=True,timeout=45)
    audit=out/("audit_failure.exe" if os.name=="nt" else "audit_failure")
    subprocess.run(compiler+["-std=c++17","-fno-exceptions","-fno-rtti","-Wall","-Wextra","-Werror",
                   "-Imain","main/core.cpp","main/control.cpp","main/archive.cpp","main/storage.cpp",
                   "tests/audit_failure.cpp","-o",str(audit)],check=True)
    audit_root=Path(work)/"audit"
    (audit_root/"HC7LOG").mkdir(parents=True)
    exhaustive=os.getenv("HC_ALL_AUDIT_CUTS")=="1"
    subprocess.run([audit]+(["--all"] if exhaustive else []),cwd=audit_root,check=True,timeout=1200 if exhaustive else 60)
    from catalog import generate
    fixture=root/"tests/fixtures/协议库.json"
    generate(fixture,Path(work)/"HC7MAP.BIN")
    # Install all other IDs incrementally, keeping the original two untouched.
    import json
    full=Path(work)/"FULL.BIN"
    generate(fixture,full)
    proto=json.loads(fixture.read_text('utf8'))["models"][0]
    delta=Path(work)/"extra.json"
    delta.write_text(json.dumps({"version":1,"models":[dict(proto,id=i,model=f"T-{i}",vendor=f"B{i//6}")
                       for i in range(4,64) if i not in (8,9)]}),encoding='utf8')
    generate(delta,full)
    card=Path(work)/"mixed"
    card.mkdir()
    (Path(work)/"leap").mkdir()
    (Path(work)/"cutover").mkdir()
    (Path(work)/"badinput").mkdir()
    (Path(work)/"ranges/HC7LOG").mkdir(parents=True)
    (Path(work)/"restore/HC7LOG").mkdir(parents=True)
    start=time.monotonic()
    subprocess.run([binary],cwd=work,check=True,timeout=60 if debug_verify else 10)
    print("verify", "debug" if debug_verify else "optimized", f"{time.monotonic()-start:.3f}s")
    if os.name=="nt":
        readers=out/"catalog_readers.exe"
        subprocess.run(compiler+["-std=c++17","-fno-exceptions","-fno-rtti","-Wall","-Wextra","-Werror",
                       "-Imain","main/core.cpp","main/control.cpp","main/archive.cpp","main/journal.cpp",
                       "main/storage.cpp","tests/catalog_readers.cpp","-o",str(readers)],check=True)
        subprocess.run([readers],cwd=work,check=True,timeout=15)
    from test_idle import check
    check(Path(work)/'pins.txt')
    import csv
    cut=Path(work)/"cutover"
    assert (cut/"stream.csv").read_bytes()==(cut/"local.csv").read_bytes()
    with (cut/"local.csv").open(encoding="utf-8-sig",newline="") as stream:
        cut_rows=list(csv.DictReader(stream))
    assert len(cut_rows)==50
    assert all(len(r)==17 and r["protocol_id"]=="2" and r["model_stamp"]=="" and
               r["row_kind"]==("measurement" if r["metric"]=="measurement" else "alarm") for r in cut_rows)
    for index in range(20):
        block=cut_rows[index//2*5:(index//2+1)*5]
        rows=block[3:] if index%2 else block[:3]
        assert [r["metric"] for r in rows]==(["measurement","warning"] if index%2 else ["measurement","warning","warning_nonzero"])
        assert all(r["time_basis"]==("estimated" if index%2 else "network") for r in rows)
        assert rows[0]["last"]==("" if index%2 else "7.25")
        if not index%2:assert rows[2]["last"]=="516"
        assert all(int(r["duration_ms"])==[0,1,9999,10000,10000][index//2%5] for r in rows)
    print("PASS: local and streamed CSV preserve 20 cutovers, 50 readings and alarm rows")
    parts=sorted((card/"00000009").glob("*.CSV"))
    raw=[p.read_bytes().splitlines(True) for p in parts]
    assert [len(chunk)-1 for chunk in raw]==[2,4,4]
    assert all(chunk[0]==raw[0][0] for chunk in raw)
    assert raw[0][0]+b"".join(b"".join(chunk[1:]) for chunk in raw)==(card/"stream.csv").read_bytes()
    with (card/"stream.csv").open(encoding="utf-8-sig",newline="") as f:
        codes=[(r["metric"],r["samples"],r["errors"],r["last"]) for r in csv.DictReader(f) if r["metric"].startswith("warning")]
    assert codes==[("warning","2","0","0"),("warning_nonzero","1","0","516"),
                   ("warning","1","2",""),("warning_nonzero","1","2","65535")],codes
    print("PASS: mixed pH generations, atomic split retry and byte parity with streamed CSV")
    import json
    data=json.loads((Path(work)/"inspection.json").read_bytes())
    assert data["di"]==["open","closed"] and data["output"]=="locked"
    for scope in ("past","current"):
        report=json.loads((Path(work)/(scope+".json")).read_bytes())
        assert report["scope"]==scope and report["simulated"]
        events=report["events"]
        if scope=="past":
            assert len(events)==1 and events[0]["boot"]==12 and events[0]["blocked"]==4
        else:
            assert [v["state"] for v in events]==["stopped","interlock","running"] and events[1]["channels"]==17
        (out/(scope+".json")).write_text(json.dumps(report),encoding="utf8")
    averaged=json.loads((Path(work)/"averaged.json").read_bytes())
    proof=averaged["events"][-1]["trigger"]
    assert proof["aggregation"]=="mean" and proof["count"]==3
    assert proof["readings"][0]["samples"]==[7.25,8.25,9.25] and proof["readings"][0]["last"]==9.25
    decimal_blob=(Path(work)/"decimal-events.json").read_bytes()
    exact=json.loads(decimal_blob)["events"][-1]["trigger"]
    assert exact["aggregation"]=="decimal_mean"
    hi,lo=exact["readings"]
    assert hi["trip_side"]==1 and hi["mean_approx"]>hi["trip"] and hi["value"]==hi["trip"]
    assert lo["trip_side"]==0 and lo["samples"]==[7.5039062,7.4960938,7.5]
    (out/"decimal-events.json").write_bytes(decimal_blob)
    (out/"averaged.json").write_text(json.dumps(averaged),encoding="utf8")
    (out/"inspection.json").write_text(json.dumps(data),encoding="utf8")
