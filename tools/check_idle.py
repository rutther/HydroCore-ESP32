"""Offline analysis of an already captured, logic-valid B22 interval. No hardware I/O."""
import argparse
import csv
from hashlib import sha256
import json
from pathlib import Path
import re
import sys

# Independent field contract from hardware/HC7B-B22/assign.csv. Order is the
# diagnostic mask order. test_idle.py compares it to compiled board.hpp.
PINS = {"EN_N": (36,1), "K1_N": (31,1), "K2_N": (30,1), "K3_N": (29,1),
        "K4_N": (28,1), "PWM1": (4,0), "PWM2": (3,0)}
HEADERS = {"Time [s]": 9, "time_s": 9, "time_us": 3, "time_ns": 0}
NUMBER = re.compile(r"([+-]?)([0-9]{1,19})(?:\.([0-9]{1,18}))?")

def ns(text, scale):
    value = NUMBER.fullmatch(text)
    if not value:
        raise ValueError("时间须为十进制数字")
    sign, integer, fraction = value.groups("")
    if fraction[scale:].strip("0"):
        raise ValueError("时间精度超出纳秒，不能舍入")
    count = int(integer + fraction[:scale].ljust(scale, "0"))
    if count >= 1 << 63:
        raise ValueError("时间超出范围")
    return -count if sign == "-" else count

def header(columns):
    fields = [s.strip() for s in columns]
    times = [name for name in fields if name in HEADERS]
    if len(times)!=1 or len(fields)!=8:
        raise ValueError("需要一个时间列和七个 B22 信号列")
    indices=[]
    for key, (gpio, _) in PINS.items():
        found=[i for i, s in enumerate(fields) if s in (key,"GPIO"+str(gpio))]
        if len(found)!=1:
            raise ValueError(f"{key} 列缺少或重复")
        indices.append(found[0])
    return fields.index(times[0]), HEADERS[times[0]], indices

def inspect(lines, *, sample_ns=None, edges=False, marker_ns=None):
    if edges == (sample_ns is not None) or (not edges and
            (type(sample_ns) is not int or not 0 < sample_ns < 1<<63)):
        raise ValueError("注明边沿记录或连续采样的实际周期")
    rows=csv.reader(lines, strict=True)
    time, scale, mapping=header(next(rows,[]))
    levels=[str(idle) for _,idle in PINS.values()]
    keys=list(PINS)
    combined="EN_N+K_N"
    stats={name:dict(intervals=0,first_ns=None,end_ns=None,
                     span_to_next_ns=0,longest_ns=0,open_at_end=False)
           for name in keys+[combined]}
    starts=[None]*8
    first=last=None
    max_gap=count=mask=0
    previous=0
    for row in rows:
        n=rows.line_num
        if len(row)!=8:
            raise ValueError(f"第 {n} 行列数异常")
        try:
            t=ns(row[time].strip(),scale)
        except ValueError as error:
            raise ValueError(f"第 {n} 行 {error}") from error
        if last is not None:
            gap=t-last
            if gap<=0 or (not edges and gap!=sample_ns):
                raise ValueError(f"第 {n} 行时间回退、重复或采样不连续，间隔 {gap} ns")
            max_gap=max(max_gap,gap)
        else:
            first=t
        last=t
        count+=1
        current=0
        for j,col in enumerate(mapping):
            v=row[col].strip()
            if v not in ("0","1"):
                raise ValueError(f"第 {n} 行 {keys[j]} 电平未知")
            if v!=levels[j]:
                current|=1<<j
        mask |= current
        if current&1 and current&30:
            current|=128
        if current==previous:
            continue
        changed=current^previous
        previous=current
        for i,key in enumerate(stats):
            if not changed&(1<<i): continue
            info=stats[key]
            if current&(1<<i):
                if starts[i] is None:
                    starts[i]=t
                    info["intervals"]+=1
                    if info["first_ns"] is None:
                        info["first_ns"]=t
            elif starts[i] is not None:
                info["end_ns"]=t
                duration=t-starts[i]
                info["longest_ns"]=max(info["longest_ns"],duration)
                info["span_to_next_ns"]+=duration
                starts[i]=None
    if count<2:
        raise ValueError("缺少首尾记录")
    if marker_ns is not None and not first < marker_ns < last:
        raise ValueError("事件标记必须在记录内且前后都有观测")
    for start,key in zip(starts,stats):
        if start is not None:
            stats[key]["end_ns"]=last
            stats[key]["open_at_end"]=True
            stats[key]["longest_ns"]=max(stats[key]["longest_ns"],last-start)
            stats[key]["span_to_next_ns"]+=last-start
    return dict(observation="deviation" if mask else "no_deviation_observed",
                mode="edges" if edges else "samples",rows=count,first_ns=first,last_ns=last,
                max_record_gap_ns=max_gap,sample_ns=sample_ns,marker_ns=marker_ns,mask=mask,
                signals=stats)

def analyze(path, **options):
    digest=sha256()
    with path.open("rb") as source:
        def lines():
            for n,line in enumerate(iter(lambda:source.readline(1025),b''),1):
                if len(line)>1024:
                    raise ValueError(f"第 {n} 行过长")
                digest.update(line)
                yield line.decode("utf-8-sig" if n==1 else "utf-8")
        result=inspect(lines(),**options)
    result["sha256"]=digest.hexdigest()
    return result

def main():
    cli=argparse.ArgumentParser(description="离线检查 7B/B22 禁用电平记录，仅判读文件中可观察的状态")
    cli.add_argument("wave",type=Path)
    mode=cli.add_mutually_exclusive_group(required=True)
    mode.add_argument("--edges",action="store_true",help="按跳变导出，含首尾两行，不检查采样连续性")
    mode.add_argument("--sample-ns",type=int,help="固定采样间隔，整数纳秒")
    cli.add_argument("--marker-ns",type=int,help="外部事件时间，纳秒，须落在文件首末时刻之间")
    try:
        args=cli.parse_args()
        result=analyze(args.wave,edges=args.edges,sample_ns=args.sample_ns,marker_ns=args.marker_ns)
    except (ValueError,csv.Error,OSError) as error:
        cli.error(str(error))
    print(json.dumps(result,indent=2))
    return int(result["mask"]!=0)

if __name__=="__main__":
    sys.exit(main())
