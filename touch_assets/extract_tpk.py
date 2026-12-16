import struct, sys, zlib, os, re

def jdlz(d):
    assert d[:4]==b'JDLZ'
    outsize=struct.unpack_from('<I',d,8)[0]
    out=bytearray(); p=18
    ca=d[16]; na=8; fbv=d[17]; nb=8
    while len(out)<outsize:
        bit=ca&1; ca>>=1; na-=1
        usedb=False
        if not bit:
            out.append(d[p]); p+=1
        else:
            f=d[p]; s=d[p+1]; p+=2
            near=fbv&1; fbv>>=1; nb-=1; usedb=True
            if near:
                cnt=(((f&0xF0)<<4)|s)+3; dist=(f&0x0F)+1
            else:
                cnt=(f&0x1F)+3; dist=(((f&0xE0)<<3)|s)+17
            for _ in range(cnt):
                out.append(out[-dist])
        if len(out)>=outsize: break
        if na==0:
            ca=d[p]; p+=1; na=8
        if usedb and nb==0:
            fbv=d[p]; p+=1; nb=8
    return bytes(out[:outsize])

def chunks(d,s,e):
    p=s
    while p+8<=e:
        cid,sz=struct.unpack_from('<II',d,p)
        if p+8+sz>e: return
        yield cid,p+8,sz
        p+=8+sz

def rgb565(c):
    r=(c>>11)&31; g=(c>>5)&63; b=c&31
    return ((r<<3)|(r>>2),(g<<2)|(g>>4),(b<<3)|(b>>2))

def dxt(data,off,w,h,kind):
    out=bytearray(w*h*4)
    bw=(w+3)//4; bh=(h+3)//4
    bs=8 if kind==1 else 16
    for by in range(bh):
        for bx in range(bw):
            o=off+(by*bw+bx)*bs
            alpha=[255]*16
            co=o
            if kind==3:
                a=struct.unpack_from('<Q',data,o)[0]
                alpha=[((a>>(4*i))&15)*17 for i in range(16)]
                co=o+8
            elif kind==5:
                a0,a1=data[o],data[o+1]
                bits=int.from_bytes(data[o+2:o+8],'little')
                tab=[a0,a1]
                if a0>a1: tab+=[((7-i)*a0+i*a1)//7 for i in range(1,7)]
                else: tab+=[((5-i)*a0+i*a1)//5 for i in range(1,5)]+[0,255]
                alpha=[tab[(bits>>(3*i))&7] for i in range(16)]
                co=o+8
            c0,c1,idx=struct.unpack_from('<HHI',data,co)
            p0=rgb565(c0);p1=rgb565(c1)
            if c0>c1 or kind!=1:
                cols=[p0,p1,tuple((2*a+b)//3 for a,b in zip(p0,p1)),tuple((a+2*b)//3 for a,b in zip(p0,p1))]
                ca=[255]*4
            else:
                cols=[p0,p1,tuple((a+b)//2 for a,b in zip(p0,p1)),(0,0,0)]
                ca=[255,255,255,0]
            for i in range(16):
                x=bx*4+(i&3); y=by*4+(i>>2)
                if x<w and y<h:
                    k=(idx>>(2*i))&3
                    r,g,b=cols[k]
                    a=alpha[i] if kind!=1 else ca[k]
                    q=(y*w+x)*4
                    out[q:q+4]=bytes((r,g,b,a))
    return bytes(out)

def png(path,w,h,rgba):
    raw=b''.join(b'\0'+rgba[y*w*4:(y+1)*w*4] for y in range(h))
    def ck(t,dd): 
        c=struct.pack('>I',len(dd))+t+dd
        return c+struct.pack('>I',zlib.crc32(t+dd)&0xffffffff)
    with open(path,'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n'+ck(b'IHDR',struct.pack('>IIBBBBB',w,h,8,6,0,0,0))+ck(b'IDAT',zlib.compress(raw,6))+ck(b'IEND',b''))

def main(src,outdir):
    d=open(src,'rb').read()
    if d[:4]==b'JDLZ': d=jdlz(d)
    os.makedirs(outdir,exist_ok=True)
    open(os.path.join(outdir,'_decoded.bun'),'wb').write(d) if False else None
    n=0; packs=0
    def walk(s,e):
        nonlocal n,packs
        for cid,ps,sz in chunks(d,s,e):
            if cid==0xB3300000:
                packs+=1; pack(ps,ps+sz)
            elif cid&0x80000000:
                walk(ps,ps+sz)
    def pack(s,e):
        nonlocal n
        recs=None;pname='pack';base=None;pal_pool=None;datap=None
        def find(s,e,lvl=0):
            nonlocal recs,pname,datap
            for cid,ps,sz in chunks(d,s,e):
                if cid==0x33310001: pname=d[ps+4:ps+0x20].split(b'\0')[0].decode('latin1')
                elif cid==0x33310004: recs=(ps,sz)
                elif cid==0x33320002: datap=(ps,sz)
                elif cid&0x80000000: find(ps,ps+sz)
        find(s,e)
        if not recs or not datap: return
        ps,sz=recs; dp,dsz=datap
        base=(dp+127)//128*128  # file offset base
        pdir=os.path.join(outdir,'%02d_'%packs+re.sub(r'[^\w.-]','_',pname)); os.makedirs(pdir,exist_ok=True)
        for i in range(sz//0x7C):
            r=ps+i*0x7C
            name=d[r+0x0C:r+0x24].split(b'\0')[0].decode('latin1')
            imgp,palp,imgs,pals,l0=struct.unpack_from('<IIIII',d,r+0x30)
            w,h=struct.unpack_from('<HH',d,r+0x44)
            ct=d[r+0x4A]; mips=d[r+0x4E]
            # palette pool sits at base; image offset from base
            o=base+imgp
            try:
                if ct==0x22: px=dxt(d,o,w,h,1)
                elif ct==0x24: px=dxt(d,o,w,h,3)
                elif ct==0x26: px=dxt(d,o,w,h,5)
                elif ct==0x20:
                    b=d[o:o+w*h*4]; px=bytearray(b)
                    px[0::4]=b[2::4]; px[2::4]=b[0::4]; px=bytes(px)
                elif ct==0x08:
                    pal=d[base+palp:base+palp+1024]; idx=d[o:o+w*h]
                    px=bytearray()
                    for v in idx:
                        bb,gg,rr,aa=pal[v*4:v*4+4]; px+=bytes((rr,gg,bb,aa))
                    px=bytes(px)
                else:
                    print('skip',pname,name,hex(ct)); continue
                png(os.path.join(pdir,re.sub(r'[^\w.-]','_',name)+'.png'),w,h,px); n+=1
            except Exception as ex:
                print('fail',pname,name,hex(ct),ex)
    walk(0,len(d))
    print('packs',packs,'textures',n)
main(sys.argv[1],sys.argv[2])
