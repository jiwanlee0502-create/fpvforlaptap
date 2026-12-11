"""Register names from the Linux driver's reg.h / mac.h etc, as Python ints."""
import re,os
def BIT(n): return 1<<n
def GENMASK(h,l): return ((1<<(h-l+1))-1)<<l
def load(paths):
    ns={}
    for p in paths:
        t=open(p,encoding='utf-8',errors='replace').read().replace('\\\n',' ')
        for m in re.finditer(r'^#define\s+([A-Za-z_]\w*)\s+(.+)$',t,re.M):
            k,v=m.groups(); v=re.sub(r'/\*.*?\*/','',v); v=v.split('//')[0].strip()
            if '(' in k: continue
            v=re.sub(r'\b(0x[0-9a-fA-F]+|\d+)[uUlL]+\b',r'\1',v)
            ns[k]=v
    out={}
    env={'BIT':BIT,'GENMASK':GENMASK,'__builtins__':{}}
    for _ in range(4):
        for k,v in ns.items():
            if k in out: continue
            try:
                x=eval(v,env,out)
                if isinstance(x,int): out[k]=x
            except Exception: pass
    return out
class NS:
    def __init__(s,d): s.__dict__.update(d)
L=os.path.join(os.path.dirname(os.path.abspath(__file__)),'l')
R=NS(load([os.path.join(L,f) for f in ('reg.h','mac.h','usb.h','core.h','fw.h','phy.h','txrx.h')]))
