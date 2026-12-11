"""Parse the Linux driver's tables (reg2 PHY/RF tables, RFK tables) and the fuse map."""
import re,os
L=os.path.join(os.path.dirname(os.path.abspath(__file__)),'l')
def _src(f): return open(os.path.join(L,f),encoding='utf-8',errors='replace').read()
def efuse(phy):
    log=bytearray(b'\xff'*1536); i=4
    while i<1216-4:
        h1,h2=phy[i],phy[i+1]
        if h1==0xff or h2==0xff: break
        blk=((h2>>4)&0xf)|((h1&0xf)<<4); en=h2&0xf; i+=2
        for w in range(4):
            if (en>>w)&1: continue
            a=(blk<<3)+(w<<1); log[a:a+2]=phy[i:i+2]; i+=2
    return log
def reg2(name):
    t=_src('rtw8852a_table.c'); m=re.search(r'rtw89_8852a_phy_%s_regs\[\] = \{(.*?)\n\};'%name,t,re.S)
    return [(int(a,16),int(b,16)) for a,b in re.findall(r'\{(0x[0-9A-Fa-f]+),\s*(0x[0-9A-Fa-f]+)\}',m.group(1))]
def select(regs,rfe,cv):
    """rtw89_phy_init_reg(): the rows for this board (rfe) and chip cut (cv)."""
    n=0
    while regs[n][0]>>28==0xf: n+=1
    hl=[a&0xfffffff for a,_ in regs[:n]]; tgt=None
    if n:
        for c in ((rfe<<16)|cv,(rfe<<16)|0xff):
            if c in hl: tgt=c; break
        if tgt is None:
            best=-1
            for h in hl:
                if (h>>16)&0xff==rfe and h&0xff>=best: best=h&0xff; tgt=h
        if tgt is None:
            best=-1
            for h in hl:
                if (h>>16)&0xff==0xff and h&0xff>=best: best=h&0xff; tgt=h
        if tgt is None: raise ValueError('no headline for rfe %d cv %d'%(rfe,cv))
    out=[]; match=True; found=False; cur=0
    for a,d in regs[n:]:
        c=a>>28
        if c in (8,9): cur=a&0xfffffff
        elif c==0xa:
            match=False
            if not found: raise ValueError('else reached without match at %x'%a)
        elif c==0xb: match=True; found=False
        elif c==4:
            if found: match=False
            elif cur==tgt: match=found=True
            else: match=found=False
        elif match: out.append((a,d))
    return out,tgt
_rfk=None
def rfk(name):
    global _rfk
    if _rfk is None:
        _rfk={}
        for m in re.finditer(r'rtw89_reg5_def (\w+)\[\] = \{(.*?)\n\};',_src('rtw8852a_rfk_table.c'),re.S):
            rows=[]
            for k,a in re.findall(r'RTW89_DECL_RFK_(\w+)\(([^)]*)\)',m.group(2)):
                rows.append((k,tuple(0 if x.strip()=='RF_PATH_A' else 1 if x.strip()=='RF_PATH_B' else int(x,0) for x in a.split(','))))
            _rfk[m.group(1)]=rows
    return _rfk[name]
if __name__=='__main__':
    p=open(os.path.join(os.path.dirname(os.path.abspath(__file__)),'efuse.bin'),'rb').read()
    e=efuse(p)
    print('rfe offset', [hex(i) for i in range(0,0x300,16) if any(b!=0xff for b in e[i:i+16])][:60])
    for i in range(0x2a0,0x300,16): print('%03x'%i,e[i:i+16].hex(' '))
