"""Recompile only project C++ TUs in a private scratch directory. No serial port."""
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
import hashlib,json,re,subprocess,sys,tempfile,os,shlex
from collections import defaultdict
base=Path(__file__).resolve().parents[1]
if len(sys.argv) not in (2,3):sys.exit("python tools/stack_report.py <trusted IDF build project>")
root=Path(sys.argv[1]).resolve()
out=root/"build"
commands=json.loads((out/"compile_commands.json").read_bytes())
manifest=json.loads((root/".hc7b-build").read_bytes())
overlay={}
if (root/".hc7b-display-study").exists():
    if len(sys.argv)!=3 or Path(sys.argv[2]).resolve().parent!=root/"verified":
        sys.exit("Refuse display study outside its isolated build")
    study=json.loads((root/"display.json").read_bytes())
    overlay=study["inputs"]
    if (study["variant"]!=Path(sys.argv[2]).name or
        study["overlay"]!=hashlib.sha256((base/"tools/display_study.py").read_bytes()).hexdigest() or
        set(overlay)!={"main/CMakeLists.txt","main/bench.inc","sdkconfig.defaults","main/study_board.c","main/study_ppa.c"}):
        sys.exit("Unexpected display overlay")
for location,files in ((root,manifest|overlay),(base,manifest)):
    for path,digest in files.items():
        if hashlib.sha256((location/path).read_bytes()).hexdigest()!=digest:sys.exit("stale source "+path)
# GCC emits only an indirect-call placeholder at the LVGL submit callback.
# Check the binding and each source location, including inlined editor paths.
submit_sites={(p.name,n) for p in (root/"main").iterdir() if p.suffix in (".cpp",".inc")
              for n,line in enumerate(p.read_text(encoding="utf8").splitlines(),1)
              if re.search(r"\bsubmit_bank\s*\(",line)}
submit_calls=defaultdict(set)
def compile_one(item):
    target=scratch/(Path(item["file"]).stem+".o")
    prefix=item["command"].rsplit(" -o ",1)[0]
    cmd=prefix+' -fstack-usage -fcallgraph-info=su -o "'+str(target)+'" -c "'+item["file"]+'"'
    result=subprocess.run(cmd if os.name=="nt" else shlex.split(cmd),cwd=out,capture_output=True)
    if result.returncode:raise RuntimeError(result.stderr.decode(errors="replace"))
    return target.with_suffix(".ci").read_text(encoding="utf8")
sizes={};names={};edges=defaultdict(set)
with tempfile.TemporaryDirectory(dir=out) as folder, ThreadPoolExecutor(max_workers=4) as pool:
    scratch=Path(folder)
    selected=[i for i in commands if Path(i["file"]).parent==root/"main" and i["file"].endswith(".cpp")]
    if not selected or {Path(i['file']).name for i in selected}!={p.name for p in (base/'main').glob('*.cpp')}:sys.exit("missing translation units")
    for graph in pool.map(compile_one,selected):
        for caller,file,line in re.findall(r'edge: . sourcename: "([^"]+)" targetname: "__indirect_call" label: "([^"]+):(\d+):\d+"',graph):
            site=(Path(file).name,int(line))
            if site in submit_sites:
                submit_calls[site].add(caller)
        for a,b in re.findall('edge: . sourcename: "([^"]+)" targetname: "([^"]+)"',graph):edges[a].add(b)
        for k,title in re.findall('node: . title: "([^"]+)" label: "([^"]+)"',graph):
            parts=title.split(r'\n')
            if len(parts)<3:continue
            if not parts[2].endswith(("(static)","(dynamic,bounded)")):sys.exit("check dynamic frame "+title)
            names[k]=parts[0].split("(")[0].split()[-1].replace("{anonymous}::","")
            sizes[k]=max(sizes.get(k,0),int(parts[2].split()[0]))
submit=[k for k,v in names.items() if v=="submit" and any(names.get(d)=="hc::App::submit_config" for d in edges[k])]
if (len(submit)!=1 or not submit_sites or submit_calls.keys()!=submit_sites or
    not re.search(r'\bview_start\(submit,',(root/"main/main.cpp").read_text(encoding="utf8"))):
    sys.exit(f"Check configuration callback binding {submit} or unresolved calls {submit_sites-submit_calls.keys()}")
for callers in submit_calls.values():
    for caller in callers:
        if caller not in sizes:sys.exit("Unknown submit caller "+caller)
        edges[caller].add(submit[0])
print("Resolved LVGL configuration callback:",len(submit_sites),"sites,",sum(map(len,submit_calls.values())),"edges")
repeated=set()
def path(k,seen):
    if k in seen:
        repeated.add(names[k]);return (0,[])
    weight,trail=max((path(dep,seen|{k}) for dep in edges[k] if dep in sizes),default=(0,[]))
    return weight+sizes[k],[f"{names[k]}({sizes[k]})"]+trail
code="\n".join((root/"main"/n).read_text(encoding='utf8') for n in ("main.cpp","lan.inc"))
limits={key:int(v) for key,v in re.findall(r'xTaskCreate\((\w+),"[^"]+",(\d+)',code)}
info=(out/"config/sdkconfig.h").read_text()
limits["app_main"]=int(re.search(r'CONFIG_ESP_MAIN_TASK_STACK_SIZE (\d+)',info)[1])
limits["live_http"]=int(re.search(r'cfg.stack_size=(\d+)',code)[1])
limits["refresh"]=int(re.search(r'task_stack_size=(\d+)',code)[1])
groups={"refresh":["refresh","action","plot","chart_event","key_event","hc::action","hc::plot","hc::chart_event","hc::key_event","hc::text_key_event","hc::dispatch_id","hc::readout_event","hc::adjust_brightness","adjust_brightness","touch_read"],"live_http":["live_http","decisions_http","async_http","dashboard_http","download_http","chart_state_http"]}
report={}
for task,allowed in limits.items():
    choices=[k for k,v in names.items() if v in groups.get(task,[task])]
    if not choices:sys.exit("missing root "+task)
    used,chain=max(path(k,set()) for k in choices)
    report[task]=dict(bytes=used,assigned=allowed,chain=chain)
    if task=="refresh":
        covered={names[k]:path(k,set())[0] for k in choices}
        for name in ["hc::text_key_event","hc::action","hc::chart_event","hc::readout_event"]:
            if name not in covered:sys.exit("Check UI callback coverage "+name+" "+str(sorted(covered)))
        report[task]["roots"]=covered
        print("UI application roots:",covered)
    print(f"{task:14} {used:5} / {allowed:5}  "+" > ".join(chain))
print("Top individual frames:",sorted([(v,names[k]) for k,v in sizes.items()],reverse=True)[:6])
print("Recursive paths excluded:",sorted(repeated))
print("Direct application calls and the submit callback. Other callbacks, SDK, libc and interrupt costs require bench measurements.")
report["source"]=hashlib.sha256((root/".hc7b-build").read_bytes()).hexdigest()
if overlay:report["overlay"]=hashlib.sha256((root/"display.json").read_bytes()).hexdigest()
report["application"]=hashlib.sha256((out/"hydrocore_7b.bin").read_bytes()).hexdigest()
report["tool"]=hashlib.sha256(Path(__file__).read_bytes()).hexdigest()
((Path(sys.argv[2]) if len(sys.argv)==3 else base/"build-release")/"stack.json").write_text(json.dumps(report,indent=2),encoding="utf8")
if any(report[k]["bytes"]+2048>v for k,v in limits.items()):sys.exit("Insufficient reserve for external calls")
