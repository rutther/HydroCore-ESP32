"""Synthetic waveforms only. Run through test_host.py to include the C++ truth table."""
import csv
from hashlib import sha256
from pathlib import Path
import re
from tempfile import TemporaryDirectory
from check_idle import PINS, analyze, inspect, ns

HEAD="time_ns,EN_N,K1_N,K2_N,K3_N,K4_N,PWM1,PWM2"
IDLE="1,1,1,1,1,0,0"

def check(pins):
    rows=pins.read_text("ascii").splitlines()
    assert len(rows)==135 and [tuple(map(int,line.split())) for line in rows[:7]]==list(PINS.values())
    assignment=Path(__file__).resolve().parents[1]/"tests/fixtures/b22-signals.csv"
    if assignment.exists():
        with assignment.open(encoding="utf-8-sig",newline="") as f:
            board=list(csv.reader(f))
        for name,(gpio,_) in PINS.items():
            matches=[r for r in board if r[0].startswith("J2.") and r[1]==name]
            assert len(matches)==1 and re.search(rf"\bGPIO{gpio}\b",matches[0][2]),name
    for bits in range(128):
        values=','.join(str(bits>>i&1) for i in range(7))
        sample=inspect([HEAD,"-100,"+IDLE,"0,"+values,"100,"+IDLE],sample_ns=100,marker_ns=0)
        mask=int(rows[7+bits])
        assert mask==sample["mask"]==bits^31
        assert sample["signals"]["EN_N+K_N"]["intervals"]==int(not bits&1 and bits&30!=30)
        for i,k in enumerate(PINS):
            item=sample["signals"][k]
            assert item["span_to_next_ns"]==(100 if mask>>i&1 else 0)
    print("PASS: compiled B22 polarity vs all 128 simultaneous observations")
    examples()

def examples():
    assert ns("-0.0000000020",9)==-2 and ns("12.56",3)==12560
    with TemporaryDirectory() as work:
        path=Path(work)/"reset.csv"
        path.write_text("Time [s],PWM2,PWM1,GPIO28,K3_N,K2_N,K1_N,GPIO36\n"
                        "-0.5,0,0,1,1,1,1,1\n0,0,0,1,1,1,1,0\n"
                        "0.0000001,0,0,1,1,1,0,0\n0.0000002,0,0,1,1,1,0,1\n"
                        "0.0000003,0,0,1,1,1,1,1\n1,1,0,1,1,1,1,0\n",encoding="utf-8-sig")
        result=analyze(path,edges=True,marker_ns=0)
        signals=result["signals"]
        assert sha256(path.read_bytes()).hexdigest()==result["sha256"]
        assert result["mask"]==67 and signals["EN_N+K_N"]["longest_ns"]==100
        assert signals["EN_N"]["intervals"]==2 and signals["EN_N"]["span_to_next_ns"]==200
        assert signals["PWM2"]["open_at_end"] and signals["PWM2"]["first_ns"]==10**9
        path.write_bytes(b"x"*1025)
        try: analyze(path,edges=True)
        except ValueError: pass
        else: raise AssertionError("oversize line")
    clean=[HEAD,"-10,"+IDLE,"0,"+IDLE,"10,"+IDLE]
    assert not inspect(clean,sample_ns=10)["mask"]
    for bad in ([],clean[:1],clean[:2],[HEAD]*2,
                [HEAD.replace("K1_N","GPIO30"),*clean[1:]],
                [HEAD.replace("time_ns","t"),*clean[1:]],
                [*clean,"20,"+IDLE[:-1]+"?"],
                [*clean,"30,"+IDLE],[*clean,clean[-1]],[*clean,clean[1]],
                [*clean,"20.001,"+IDLE],[*clean,"NaN,"+IDLE],
                [*clean,"20,1"],[*clean,"20,"+IDLE+",0"]):
        try: inspect(bad,sample_ns=10)
        except ValueError: pass
        else: raise AssertionError(bad)
    for args in ({},dict(sample_ns=10,edges=True),dict(sample_ns=0),dict(edges=True,marker_ns=10)):
        try: inspect(clean,**args)
        except ValueError: pass
        else: raise AssertionError(args)
    print("PASS: idle captures, overlap, end deviations, shuffled aliases, exact ns and refusal of invalid evidence")

if __name__=="__main__":
    examples()
