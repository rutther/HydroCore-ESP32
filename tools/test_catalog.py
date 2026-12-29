"""Exercise the JSON compiler against fixtures, never the user's editable file."""
from copy import deepcopy
from pathlib import Path
from tempfile import TemporaryDirectory
import json
from catalog import compile_models, generate, root

source=root/'tests/fixtures/协议库.json'
base=json.loads(source.read_text('utf8'))
def check():
    full={'version':1,'models':[]}
    for i in range(60):
        m=deepcopy(base['models'][0])
        m.update(id=i+4, vendor=f'厂牌{i//6}',model=f'T-{i}')
        m['fields'][0]['unit']=['°C','μS/cm','Ω·cm','m³/h','%'][i%5]
        full['models'].append(m)
    assert len(compile_models(full))==12+60*323
    bad=0
    for key,value in [('id',3),('id',64),('id',9),('function',6),('order','AAAA'),
                      ('first',-1),('first',65535),('model','FM-02'),('vendor','A"'),('fields',[]),
                      ('fields',base['models'][0]['fields']*3)]:
        d=deepcopy(base)
        d['models'][0][key]=value
        try:compile_models(d)
        except ValueError:bad+=1
        else:raise AssertionError(key)
    for key,value in [('unit','千帕千帕千'),('unit','abc,xyz'),('scale',0),('scale',1e-100),
                      ('offset',float('inf')),('key','temp'),('key','7x'),('register',301),
                      ('register',310),('type','i32'),('type','invalid'),('write',True)]:
        d=deepcopy(base)
        d['models'][0]['fields'][0][key]=value
        try:compile_models(d)
        except ValueError:bad+=1
        else:raise AssertionError(key)
    with TemporaryDirectory() as t:
        f=Path(t)/'demo.json';out=Path(t)/'HC7MAP.BIN'
        generate(source,out)
        before=out.read_bytes()
        f.write_text('{"version":1,"version":1}',encoding='utf8')
        try:generate(f,out)
        except ValueError:bad+=1
        else:raise AssertionError("duplicate")
        assert before==out.read_bytes()
    print(f"PASS: 60 models across 10 brands, {bad} invalid mappings rejected, previous file intact")

def revisions():
    import catalog, os, struct, zlib, subprocess, sys
    from unittest.mock import patch
    with TemporaryDirectory() as tmp:
        folder=Path(tmp)
        out=folder/'HC7MAP.BIN'
        src=folder/'next.json'
        generate(source,out)
        old=out.read_bytes()
        assert catalog.models_in(old)[0]['fields'][1]['unit']=='°C'
        def send(models):
            src.write_text(json.dumps(dict(version=1,models=models)),encoding='utf8')
            generate(src,out)
        def refuse(models):
            before=out.read_bytes()
            try:send(models)
            except (ValueError,OSError):pass
            else:raise AssertionError('conflicting protocol allowed')
            assert out.read_bytes()==before
        a,b=base['models']
        extra=dict(a,id=10,model='PT-02')
        send([b])
        send([b,a])
        assert out.read_bytes()==old
        for key,value in [('order','CDAB'),('name','flow'),('function',3),('model','PT-02')]:
            refuse([dict(a,**{key:value})])
        for key,value in [('scale',10),('offset',1),('label','flow'),('type','i16'),('key','temp2'),('unit','Pa')]:
            changed=deepcopy(a)
            changed['fields'][0][key]=value
            refuse([extra,changed])
        refuse([dict(extra,model='pt- 01')])
        refuse([dict(extra,vendor='LANCHANG',model='Lanchang_ph')])
        repeated=deepcopy(extra)
        repeated['fields'][1]['label']=repeated['fields'][0]['label']
        refuse([repeated])
        # Invalid record with a valid file checksum and a stale tail both block updates.
        for offset in (0,6,8,9,10,11,79,8+99+2,8+322):
            data=bytearray(old[:-4])
            data[offset]=255
            if offset==8+99+2:data[offset:offset+4]=struct.pack('<f',float('nan'))
            out.write_bytes(data+struct.pack('<I',zlib.crc32(data)))
            refuse([extra])
        for n in range(len(old)):
            out.write_bytes(old[:n])
            refuse([extra])
        out.write_bytes(old)
        with (folder/'HC7MAP.LCK').open('a+b') as lock:
            catalog.lock_export(lock)
            src.write_text(json.dumps(dict(version=1,models=[extra])),encoding='utf8')
            other=subprocess.run([sys.executable,'-X','utf8',catalog.__file__,str(src),str(out)],
                                 capture_output=True,timeout=10)
            assert other.returncode and '锁定'.encode() in other.stderr and out.read_bytes()==old
        # Simulate an old-format installation made before backup support.
        (only,)=(folder/'HC7BAK').glob('*.BIN')
        only.unlink()
        with patch.object(os,'fsync',side_effect=OSError('backup full')):
            refuse([extra])
        assert not list((folder/'HC7BAK').iterdir())
        pending=catalog.prepare(src,out)
        out.write_bytes(compile_models(dict(version=1,models=[a])))
        try:catalog.install(*pending)
        except ValueError:pass
        else:raise AssertionError('expired import preview')
        out.write_bytes(old)
        with patch.object(os,'replace',side_effect=OSError('device removed')):
            refuse([extra])
        backup,=(folder/'HC7BAK').glob('*.BIN')
        assert backup.read_bytes()==old
        # A brief Windows sharing denial must not force a new operator action.
        # Never retry an interrupted swap if either side was changed meanwhile.
        with TemporaryDirectory() as probe:
            busy=PermissionError('sharing violation')
            busy.winerror=5
            replacement=compile_models(dict(version=1,models=[a,b,extra]))
            original_replace=os.replace
            for change in ('none','dest','temp','permanent'):
                dst=Path(probe)/change/'HC7MAP.BIN'
                dst.parent.mkdir()
                dst.write_bytes(old)
                attempts=[]
                def share(tmp,path):
                    attempts.append(1)
                    if change=='permanent' or len(attempts)==1:
                        if change=='dest':path.write_bytes(replacement)
                        if change=='temp':Path(tmp).write_bytes(old)
                        raise busy
                    original_replace(tmp,path)
                with patch.object(os,'replace',side_effect=share):
                    try:catalog.install(dst,old,replacement)
                    except (ValueError,OSError):
                        if change=='none':raise
                    else:assert change=='none'
                assert dst.read_bytes()==(replacement if change in ('none','dest') else old)
                assert len(attempts)=={'none':2,'dest':1,'temp':1,'permanent':4}[change]
                assert not list(dst.parent.glob('tmp*'))
                assert catalog.backup_path(dst,old).read_bytes()==old
            print('PASS: bounded sharing retry, changed destination, changed staging and persistent denial')
        with patch.object(os,'fsync',side_effect=OSError('disk full')):
            refuse([extra])
        actual=catalog.read_map
        def bad_temp(path):
            if path.parent==folder and path!=out:return b'incomplete'
            return actual(path)
        with patch.object(catalog,'read_map',side_effect=bad_temp):
            refuse([extra])
        # An external writer between preview and replace must not be overwritten.
        changed=compile_models(dict(version=1,models=[b]))
        def concurrent(path):
            if path.parent==folder and path!=out:out.write_bytes(changed)
            return actual(path)
        with patch.object(catalog,'read_map',side_effect=concurrent):
            try:send([extra])
            except OSError:pass
            else:raise AssertionError('concurrent update lost')
        assert out.read_bytes()==changed
        out.write_bytes(old)
        def bad_after(path):
            result=actual(path)
            if path==out and result!=old:return b'short'
            return result
        with patch.object(catalog,'read_map',side_effect=bad_after):
            try:send([extra])
            except OSError as e:assert str(backup) in str(e)
            else:raise AssertionError('unverified update')
        assert backup.read_bytes()==old
        # Replace really did land, but the target on the medium was torn.
        replace=os.replace
        def torn(temp,path):
            replace(temp,path)
            path.write_bytes(path.read_bytes()[:-4])
        out.write_bytes(old)
        with patch.object(os,'replace',side_effect=torn):
            try:send([extra])
            except OSError as e:assert str(backup) in str(e)
            else:raise AssertionError('damaged update reported as success')
        assert backup.read_bytes()==old and out.read_bytes()==compile_models(dict(version=1,models=[a,b,extra]))[:-4]
        refuse([extra])
        out.unlink()
        try:send([extra])
        except ValueError as e:assert '恢复' in str(e)
        else:raise AssertionError('treated lost map as empty media')
        assert not out.exists()
        out.write_bytes(backup.read_bytes())
        keep=catalog.keep_backup
        def fail_new(path,blob):
            if blob!=old:raise OSError('backup full after replacement')
            return keep(path,blob)
        with patch.object(catalog,'keep_backup',side_effect=fail_new):
            try:send([extra])
            except OSError as e:assert '备份未完成' in str(e)
            else:raise AssertionError('missing post-install backup silently accepted')
        latest=out.read_bytes()
        assert latest!=old and [p.read_bytes() for p in backup.parent.glob('*.BIN')]==[old]
        with patch.object(os,'replace',side_effect=AssertionError('retry rewrote active map')):
            send([extra])
        assert {p.read_bytes() for p in backup.parent.glob('*.BIN')}=={old,latest}, 'retry failed to restore missing backup'
        assert out.read_bytes()==latest
        merged=out.read_bytes()
        assert merged==compile_models(dict(version=1,models=[a,b,extra]))
        assert merged[8:8+646]==old[8:-4]
        out.write_bytes(old)
        refuse([a,b])
        out.write_bytes(merged)
        send([a,b])
        assert out.read_bytes()==merged
        assert not list(folder.glob('tmp*'))
        print(f"PASS: catalog 8,9 + 10 preserved; {len(old)} interrupted prefixes, competing process, fsync, replace and readback faults")

if __name__=='__main__':
    check()
    revisions()
