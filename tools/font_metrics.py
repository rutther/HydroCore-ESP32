"""Lossless LVGL font representation for the pinned lv_font_conv 1.5.3 output."""
import re


def require(ok, reason):
    if not ok:
        raise ValueError('Unsupported LVGL font: '+reason)


def read_cmap(src):
    # Recover actual glyph IDs from the converter's lookup tables. The order
    # of comments in the bitmap alone cannot prove which codepoint LVGL reads.
    arrays={}
    for name, data in re.findall(r'static const uint(?:8|16)_t ((?:unicode_list|glyph_id_ofs_list)_\d+)\[\] = \{([^}]*)}',src):
        arrays[name]=[int(n.strip(),0) for n in data.split(',') if n.strip()]
    maps=src.split('cmaps[] =')[1].split('\n};')[0]
    ranges=re.findall(r'\.range_start = (\d+), \.range_length = (\d+), \.glyph_id_start = (\d+),\s*'
                      r'\.unicode_list = (\w+), \.glyph_id_ofs_list = (\w+), \.list_length = (\d+), '
                      r'\.type = LV_FONT_FMT_TXT_CMAP_(\w+)',maps)
    require(len(ranges)==int(re.search(r'\.cmap_num = (\d+),',src)[1]),'cmap count')
    codes=[]
    end=0
    for start, length, first, unicode, ids, count, kind in ranges:
        start,length,first,count=map(int,(start,length,first,count))
        require(start>=end and 0<length<=65536-start and first==len(codes)+1,'cmap range')
        end=start+length
        if kind=='FORMAT0_TINY':
            require(unicode==ids=='NULL' and count==0,'dense cmap')
            codes.extend(range(start,end))
        elif kind=='SPARSE_TINY':
            indexes=arrays[unicode]
            require(ids=='NULL' and len(indexes)==count and min(indexes)>=0 and max(indexes)<length,'sparse cmap')
            codes.extend(start+i for i in indexes)
        elif kind=='FORMAT0_FULL':
            offsets=arrays[ids]
            require(unicode=='NULL' and len(offsets)==count==length,'offset cmap')
            for i, offset in enumerate(offsets):
                if i and not offset:
                    continue
                require(first+offset==len(codes)+1 and 0<=offset<256,'nonsequential glyph')
                codes.append(start+i)
        else:
            raise ValueError('Unsupported cmap '+kind)
    return codes


def lines(data,cols):
    return '\n'.join('    '+','.join(map(str,data[i:i+cols]))+',' for i in range(0,len(data),cols))


def compress(g,n):
    out=bytearray()
    for i in range(0,n//4,8):
        tags=0
        a=bytearray()
        for j in range(min(8,n//4-i)):
            x,y=g[(i+j)*2:(i+j)*2+2]
            if x==y==0:k=0
            elif x==y==255:k=1
            elif y==0:k=2;a.append(x)
            elif x==0:k=3;a.append(y)
            elif y==255:k=4;a.append(x)
            elif x==255:k=5;a.append(y)
            elif x==y:k=6;a.append(x)
            else:k=7;a.extend((x,y))
            tags|=k<<(3*j)
        out.extend(tags.to_bytes((3*(j+1)+7)//8,'little'))
        out+=a
    out+=g[n//4*2:]
    return out
def encode_a4(raw,dimensions,size):
    out=bytearray()
    offsets=[]
    for g,(w,h) in zip(raw,dimensions):
        n=w*h
        require(len(g)==(n+1)//2,'size mismatch')
        offsets.append(len(out))
        block=compress(g,n)
        require(restore(block,n)==g,'A4 round trip')
        out+=block
    # Up to two lookahead bytes are read by the final decoder group.
    out.extend((0,0))
    return out,offsets,''

def restore(data,n):
    out=bytearray()
    k=0
    for i in range(0,n//4,8):
        count=min(8,n//4-i)
        width=(count*3+7)//8
        tags=int.from_bytes(data[k:k+width],'little')
        k+=width
        for j in range(count):
            code=tags&7
            tags>>=3
            if code<2:out+=bytes([255*code]*2)
            elif code==7:
                out+=data[k:k+2]
                k+=2
            else:
                v=data[k]
                k+=1
                out+=bytes([(v,0),(0,v),(v,255),(255,v),(v,v)][code-2])
        require(tags==0,'unexpected padding')
    require(len(data)-k==(n%4+1)//2,'A4 tail')
    return out+data[k:]


def split_a4(raw,dimensions,size,letters,direct):
    # The frequent set is derived from product sources, not recorded tests.
    # Keep the 22-bit slot, reserving its top bit for a direct glyph.
    fast=[i for i,c in enumerate(letters) if c in direct]
    slow=[i for i,c in enumerate(letters) if c not in direct]
    require(len(fast)+len(slow)==len(raw)==len(dimensions),'partition')
    stream,pos,book=encode_a4([raw[i] for i in slow],[dimensions[i] for i in slow],size)
    offsets=[None]*len(raw)
    out=bytearray()
    for i in fast:
        out+=bytes((-len(out))%4)
        offsets[i]=len(out)|(1<<21)
        a=raw[i]
        w,h=dimensions[i]
        require(len(a)==(w*h+1)//2,'A4 byte count')
        full=w*h//8*4
        check=bytearray()
        for start in range(0,full,4):
            p,q,r,s=a[start:start+4]
            out.extend([(p>>4)|(r&240),(p&15)|((r&15)<<4),(q>>4)|(s&240),(q&15)|((s&15)<<4)])
            b,c,d,e=out[-4:]
            check.extend([((b&15)<<4)|(c&15),((d&15)<<4)|(e&15),(b&240)|(c>>4),(d&240)|(e>>4)])
        out+=a[full:]
        check+=a[full:]
        require(check==a,'direct glyph mismatch')
    for j,i in enumerate(slow):
        offsets[i]=len(out)+pos[j]
    out+=stream
    require(len(out)<1<<21,'glyph stream too large')
    return out,offsets,book


def pack(src, size, symbols, direct):
    fast=set(range(32,127))|set(map(ord,direct))
    for required in ('.kern_dsc = NULL,','.bpp = 4,','.bitmap_format = 0,'):
        require(src.count(required)==1,required)
    require('.stride =' not in src,'padded bitmap')
    letters=list(range(32,127))+list(map(ord,symbols))
    require(letters==sorted(set(letters)) and letters[-1]<65536 and len(letters)<65536,'codepoint range')
    require(read_cmap(src)==letters,'font coverage or glyph ID mismatch')
    data=src.split('glyph_bitmap[] = {')[1].split('\n};')[0]
    require([int(c,16) for c in re.findall(r'/\* U\+([0-9a-fA-F]+) ',data)]==letters,'bitmap order')
    pixels=re.sub(r'/\*.*?\*/','',data,flags=re.S)
    rest,byte_count=re.subn(r'0x[0-9a-fA-F]{1,2}\s*,','',pixels+',')
    require(not rest.strip(),'bitmap format')
    items=src.split('glyph_dsc[] = {')[1].split('\n};')[0]
    entries=re.findall(r'{\.bitmap_index = (\d+), \.adv_w = (\d+), \.box_w = (\d+), \.box_h = (\d+), \.ofs_x = (-?\d+), \.ofs_y = (-?\d+)}',items)
    require(len(entries)==len(letters)+1 and entries[0]==('0',)*6,'glyph count')
    offsets=[]
    dimensions=[]
    position=0
    metrics={}
    for row in entries[1:]:
        start,advance,w,h,x,y=map(int,row)
        require(start==position,'bitmap offset')
        require(0<=advance<=65535 and 0<=w<=255 and 0<=h<=255 and -128<=x<=127 and -128<=y<=127,'packed font limit')
        key=(advance,w,h,x,y)
        index=metrics.setdefault(key,len(metrics))
        require(index<1024 and position<2**22,'packed font limit')
        offsets.append((index<<22)|position)
        dimensions.append((w,h))
        position+=(w*h+1)//2
    require(position==byte_count,'bitmap length')
    stream=bytes(int(v,16) for v in re.findall(r'0x[0-9a-fA-F]{1,2}',pixels))
    boundaries=[v&0x3fffff for v in offsets]+[byte_count]
    packed,positions,book=split_a4([stream[a:b] for a,b in zip(boundaries,boundaries[1:])],dimensions,size,letters,fast)
    offsets=[(old&~0x3fffff)|pos for old,pos in zip(offsets,positions)]
    result='#include "metric_font.h"\nstatic LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] __attribute__((aligned(4))) = {\n'
    result+=lines(packed,24)+'\n};\n'
    result+=book
    result+='static const hc_metric_t metrics[]={\n'+lines(['{'+','.join(map(str,k))+'}' for k in metrics],5)+'\n};\n'
    result+='static const uint32_t index_table[]={\n'+lines([hex(i) for i in offsets],10)+'\n};\n'
    result+='static const hc_a4_v5_t font_dsc={index_table,metrics,glyph_bitmap,'+str(len(letters))+'};\n'
    if size==16:
        pages=[0]*256
        groups=[]
        for page in sorted(set(c>>8 for c in letters)):
            pages[page]=len(groups)//16+1
            require(pages[page]<256,'packed font limit')
            groups.extend([0]*16)
        for gid,c in enumerate(letters,1):
            group=(pages[c>>8]-1)*16+((c>>4)&15)
            if not groups[group]:groups[group]=gid<<16
            groups[group]|=1<<(c&15)
        result+='const uint8_t hc_page[256]={\n'+lines(pages,16)+'\n};\n'
        result+='const uint32_t hc_group[]={\n'+lines([hex(v) for v in groups],10)+'\n};\n'
    public=src.split('/*Initialize a public general font descriptor*/')[1].split('#endif /*#if HC')[0]
    public=public.replace('lv_font_get_glyph_dsc_fmt_txt','hc_lookup_v5').replace('lv_font_get_bitmap_fmt_txt','hc_bitmap_v5')
    require(public.count(f'lv_font_t hc{size} =')==2 and 'hc_lookup_v5' in public and 'hc_bitmap_v5' in public,'font callbacks')
    require('.static_bitmap' not in public,'packed bitmap must be non-static')
    return result+public

