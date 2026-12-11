"""RTL8852A logic-analyser (LA) capture: raw ADC samples into the packet memory."""
import struct,time
from radio import Radio
class LA(Radio):
    BASE=0x30000; SIZE=0x40000
    def la_cfg(s,rate=2,dtype=1,path=(0,1,2,3),src=(3,3,3,3),hdr=(1,4,8,13),stop=False):
        """rate: 80 MS/s >> rate. stop=False: the trigger never fires (free running)."""
        s.set32(0x8400,1<<17); s.set32(0x8404,1<<17)                     # BBRPT function and clock
        s.w32(0x9660,0)
        s.pm(0x2090,1<<30,0); s.pm(0x2090,1<<29,1 if dtype==13 else 0); s.pm(0x2090,7<<26,rate)
        s.pm(0x2098,0xff<<5,0); s.pm(0x0014,1,1)
        s.pm(0x2090,1,1); s.pm(0x2090,0x1f<<1,0)
        for i,(a,b) in enumerate(zip(path,src)): s.pm(0x2090,3<<(6+2*i),a); s.pm(0x2090,7<<(14+3*i),b)
        for i,h in enumerate(hdr): s.pm(0x2094,0xf<<(4*i),h)
        s.pm(0x2094,3<<16,0); s.pm(0x2094,1<<18,0); s.pm(0x2094,0x3f<<19,dtype); s.pm(0x2094,3<<25,0)
        # trigger: AND0 on a debug-port bit; port 0xf never changes -> runs until told to stop
        s.dbgport(0,0xf) if not stop else s.dbgport(1,0x0205)
        s.pm(0x2098,1<<13,1 if stop else 0); s.pm(0x2098,0x1f,0)
        s.pw(0x209C,0); s.pclr(0x2098,(1<<15)|(1<<17)|(1<<19)); s.pclr(0x20B4,0xF|(0xF<<10)|(0xF<<20))
        s.pm(0x20C8,0xF<<13,0); s.pm(0x20C8,1<<22,1)                     # re-trigger off
        s.pclr(0x20B8,1<<26); s.pclr(0x20B4,(1<<30)|(1<<31))            # MAC triggers off
    def dbgport(s,ip,port):
        s.pset(0x20FC,0x1111); s.pset(0x20F8,1<<31); s.pm(0x20F0,0xFFFFFF,(ip<<16)|port)
    def la_start(s,buf=3,restart=False,tu=0,tv=0,toen=0,toval=0):
        bndy={3:0x18,2:0x20}[buf]; s.BASE=bndy*0x2000; s.SIZE=0x70000-s.BASE
        v=1|(0x10 if restart else 0)|(toen<<5)|(toval<<6)|(bndy<<8)|(buf<<16)|(tu<<20)|(tv<<24)
        s.w32(0x9660,v); s.w8(0x966C,1)
        s.w8(0x9660,s.r8(0x9660)|8)
    def la_stat(s):
        v=s.r32(0x9664); return v&0xffff,(v>>16)&1,(v>>17)&7,s.r32(0x966C)
    def grab(s,off=0,n=None):
        n=n or s.SIZE; return b''.join(s.rd(s.mem_sel(0x18700000+s.BASE+o),min(256,off+n-o)) for o in range(off,off+n,256))
