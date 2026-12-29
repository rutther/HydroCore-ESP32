"""Prepare an HC7MAP.BIN without a firmware build. Registers use zero-based PDU addresses."""
import json, math, struct, sys, zlib, os, tempfile
import time
from pathlib import Path
root=Path(__file__).resolve().parents[1]
def require(ok,where):
    if not ok: raise ValueError(str(where))
def unique(pairs):
    result={}
    for k,v in pairs:
        require(k not in result,"重复字段 "+k)
        result[k]=v
    return result
import re
glyphs=bytes(map(int,re.findall(r'\d+', (root/'main/characters.hpp').read_text('ascii').split('bits[]={')[1].split('};')[0])))
def supported(c):
    k=ord(c)-0x4e00
    return 0<=k<8*len(glyphs) and glyphs[k//8]&(1<<(k%8))
def text(v,n,ascii_only=False,empty=False):
    require(type(v)==str and v==v.strip() and (empty or v) and len(v)<=n and
        all(c in ' /-._' or c.isascii() and c.isalnum() or not ascii_only and (supported(c) or empty and c in '%°Ω·μ³²℃') for c in v),v)
    if empty:require(len(v.encode())<=12,'单位超过 12 字节 '+v)
    return v.encode()
def number(v,minval,maxval):
    require(type(v)==int and minval<=v<=maxval,v)
    return v
def compile_models(doc):
    require(isinstance(doc,dict) and set(doc)=={'version','models'} and type(doc['version'])==int and doc['version']==1,'version / models')
    models=doc['models']
    require(isinstance(models,list) and 1<=len(models)<=60,'1–60 个型号')
    ids=set();names=set();result=b'HC7M'+bytes([1,len(models),0,0])
    for m in models:
        require(isinstance(m,dict) and set(m)=={'id','vendor','model','name','function','first','order','fields'},'型号字段')
        code=number(m['id'],4,63)
        name=(text(m['vendor'],12),text(m['model'],12))
        require(code not in ids and name not in names,'重复编号或厂牌型号')
        ids.add(code);names.add(name)
        fields=m['fields'];require(isinstance(fields,list) and 1<=len(fields)<=4,'每个型号 1–4 项')
        first=number(m['first'],0,65535)
        data=struct.pack('<BBBBH37s37s19s',code,number(m['function'],3,4),
            ['ABCD','CDAB','BADC','DCBA'].index(m['order']),len(fields),first,
            *name,text(m['name'],6))
        keys=set();used=set()
        for f in fields:
            require(isinstance(f,dict) and {'key','label','unit','type','register'}<=set(f)<=
                    {'key','label','unit','type','register','scale','offset'},'测点字段')
            require(isinstance(f['key'],str) and f['key'] not in keys and f['key'].isascii() and f['key'].isidentifier(),'测点 key')
            keys.add(f['key'])
            t=['u16','i16','float','u32','i32'].index(f['type'])
            reg=number(f['register'],first,min(first+9,65535))
            words=set(range(reg,reg+(2 if t>=2 else 1)))
            require(not used&words and max(words)<min(first+10,65536),'寄存器重复或跨度超过 10')
            used|=words
            a,b=f.get('scale',1),f.get('offset',0)
            require(all(type(v) in (int,float) and math.isfinite(v) for v in [a,b]) and a,'换算系数')
            require(struct.unpack('<f',struct.pack('<f',a))[0]!=0,'换算系数过小')
            data+=struct.pack('<BBff17s16s13s',reg-first,t,a,b,text(f['key'],16,True),text(f['label'],5),text(f['unit'],8,False,True))
        record=data.ljust(99+4*56,b'\0')
        require(zlib.crc32(record)!=0,f"编号 {code} 的校验值无效，请更换版本后缀")
        result+=record
    return result+struct.pack('<I',zlib.crc32(result))
# Read prior records through the same field validator used by the compiler.
# Refuse unknown formats and non-canonical padding instead of "fixing" them:
# all 323 bytes participate in the controller's persistent identity.
SIZE=323
LIMIT=12+60*SIZE
def models_in(blob):
    require(12<=len(blob)<=LIMIT and blob[:5]==b"HC7M\1" and
            len(blob)==12+SIZE*blob[5] and blob[-4:]==struct.pack('<I',zlib.crc32(blob[:-4])),
            "原协议库不完整或版本不支持，已保留原文件")
    def string(raw):
        return raw.split(b'\0')[0].decode('utf8')
    models=[]
    try:
        for i in range(blob[5]):
            start=8+SIZE*i
            code,fc,order,count,first,vendor,model,name=struct.unpack_from('<BBBBH37s37s19s',blob,start)
            fields=[]
            require(1<=count<=4,'测点数量')
            for k in range(count):
                delta,kind,a,b,key,label,unit=struct.unpack_from('<BBff17s16s13s',blob,start+99+k*56)
                fields.append(dict(register=first+delta,type=('u16','i16','float','u32','i32')[kind],
                                   scale=a,offset=b,key=string(key),label=string(label),unit=string(unit)))
            models.append(dict(id=code,function=fc,order=('ABCD','CDAB','BADC','DCBA')[order],
                               first=first,vendor=string(vendor),model=string(model),name=string(name),fields=fields))
        require(compile_models(dict(version=1,models=models))==blob,'协议内容')
    except (IndexError,ValueError,OverflowError) as error:
        raise ValueError("原协议库内容异常，已保留原文件") from error
    return models

def records(blob):
    return {blob[i]:blob[i:i+SIZE] for i in range(8,len(blob)-4,SIZE)}

def visible(s):
    return s.replace(' ','').upper()

def merge(original,incoming):
    prior=models_in(original) if original is not None else []
    known=records(original) if prior else {}
    additions=records(incoming)
    names={(visible('Lanchang'),visible('lanchang_'+kind)) for kind in ('ec','ph')}
    names.update((visible(m['vendor']),visible(m['model'])) for m in prior)
    for model in models_in(incoming):
        code=model['id']
        if code in known:
            require(known[code]==additions[code],
                    f"编号 {code} 已有不同定义。请为新版本使用新编号和型号后缀。")
            continue
        pair=visible(model['vendor']),visible(model['model'])
        require(pair not in names,f"厂牌和型号重复，请区分型号版本。编号 {code}")
        names.add(pair)
        labels=[visible(f['label']) for f in model['fields']]
        require(len(set(labels))==len(labels),f"编号 {code} 的测点名称重复")
        prior.append(model)
    return compile_models(dict(version=1,models=prior))

def read_map(path):
    require(not path.is_symlink(),'不支持链接文件，请选择原文件目录')
    try:
        with path.open('rb') as f:return f.read(LIMIT+1)
    except FileNotFoundError:
        return None

def sync_file(f,data):
    if f.write(data)!=len(data):raise OSError("写入不完整")
    f.flush()
    os.fsync(f.fileno())

def backup_dir(path):
    return path.parent/('HC7BAK' if path.name.upper()=='HC7MAP.BIN' else path.name+'.bak')

def check_history(path,active):
    folder=backup_dir(path)
    require(not folder.is_symlink(),'备份目录不能是链接')
    try:
        entries=os.scandir(folder)
    except FileNotFoundError:
        return
    present=records(active) if active is not None else {}
    with entries:
        for f in entries:
            if not re.fullmatch(r'[0-9a-f]{8}\.bin',f.name,re.I):continue
            require(active is not None,f"当前协议库缺失。请先从 {folder} 核对并恢复原库。")
            previous=read_map(Path(f.path))
            require(previous and 12<=len(previous)<=LIMIT and
                    previous[-4:]==struct.pack('<I',zlib.crc32(previous[:-4])) and
                    previous[-4:]==struct.pack('<I',int(f.name[:8],16)),
                    f"备份校验失败，请检查 {f.path}")
            models_in(previous)
            require(all(present.get(i)==b for i,b in records(previous).items()),
                    f"当前协议库与备份不一致，请先核对 {f.path}")

def backup_path(path,blob):
    return backup_dir(path)/f'{zlib.crc32(blob[:-4]):08X}.BIN'

def backed_up(path,blob):
    data=read_map(backup_path(path,blob))
    require(data is None or data==blob,"协议库备份内容冲突，请检查备份目录")
    return data is not None

def keep_backup(path,old):
    folder=backup_dir(path)
    folder.mkdir(exist_ok=True)
    require(not folder.is_symlink(),'备份目录不能是链接')
    backup=backup_path(path,old)
    if read_map(backup) is None:
        # A failed write must not occupy the recovery filename forever.
        tmp=None
        try:
            with tempfile.NamedTemporaryFile(dir=folder,delete=False) as f:
                tmp=Path(f.name)
                sync_file(f,old)
            require(read_map(tmp)==old,'备份文件回读失败')
            if read_map(backup) is None:
                os.rename(tmp,backup)
                tmp=None
        finally:
            if tmp:tmp.unlink(missing_ok=True)
    require(read_map(backup)==old,f"备份校验失败，请检查 {backup}")
    return backup

def lock_export(f):
    # Released by the OS even when the process crashes. Never unlink a lock
    # another process may already have opened.
    try:
        if os.name=='nt':
            import msvcrt
            f.seek(0)
            msvcrt.locking(f.fileno(),msvcrt.LK_NBLCK,1)
        else:
            import fcntl
            fcntl.flock(f,fcntl.LOCK_EX|fcntl.LOCK_NB)
    except OSError as e:
        raise OSError("无法锁定协议库，请检查是否有其他导入正在进行") from e

def read_source(src):
    with Path(src).open('rb') as f:
        source=f.read(1024*1024+1)
    require(len(source)<=1024*1024,'协议库 JSON 超过 1 MiB')
    return source

def prepare(src,dest):
    return prepare_bytes(read_source(src),dest)

def prepare_bytes(source,dest):
    doc=json.loads(source.decode('utf-8-sig'),object_pairs_hook=unique)
    incoming=compile_models(doc)
    out=Path(dest)
    old=read_map(out)
    data=merge(old,incoming)
    check_history(out,old)
    return out,old,data

def install(out,old,data):
    if data==old:
        require(read_map(out)==old,'协议库已变化，请重新打开')
        if backed_up(out,data):return
    out.parent.mkdir(parents=True,exist_ok=True)
    with (out.parent/'HC7MAP.LCK').open('a+b') as lock:
        lock_export(lock)
        require(read_map(out)==old,'协议库已变化，请重新打开')
        check_history(out,old)
        if data==old:
            keep_backup(out,data)
            require(read_map(out)==old,'备份时协议库已变化，请重新打开')
            return
        backup=keep_backup(out,old) if old else None
        tmp=None
        try:
            with tempfile.NamedTemporaryFile(dir=out.parent,delete=False) as f:
                tmp=Path(f.name)
                sync_file(f,data)
            # Windows may briefly deny rename while another reader closes.
            # Keep the existing writer lock, revalidate both files every time,
            # and never turn an I/O, removal or permission fault into success.
            for attempt,delay in enumerate((0,0.025,0.075,0.15)):
                if delay:
                    time.sleep(delay)
                    check_history(out,old)
                require(read_map(tmp)==data,'临时文件回读失败')
                require(read_map(out)==old,'写入前协议库已变化，请重新打开')
                try:
                    os.replace(tmp,out)
                    break
                except OSError as e:
                    if attempt==3 or getattr(e,'winerror',None) not in (5,32,33):
                        raise
            tmp=None
            require(read_map(out)==data,'新协议库回读失败')
        except (OSError,ValueError) as e:
            if backup:raise OSError(f"{e}\n原协议库备份在 {backup}") from e
            raise
        finally:
            if tmp:tmp.unlink(missing_ok=True)
        try:
            keep_backup(out,data)
        except (OSError,ValueError) as e:
            raise OSError(f"新协议库已写入，备份未完成。请保留 {out}。\n{e}") from e

def generate(src,dest):
    install(*prepare(src,dest))

if __name__=='__main__':
    generate(sys.argv[1] if len(sys.argv)>1 else root/'协议库.json',sys.argv[2] if len(sys.argv)>2 else root/'build-windows'/'HC7MAP.BIN')
