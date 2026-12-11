"""RTL8852A bring-up from user space (register sequences follow the Linux rtw89 driver)."""
import time, struct
from usb import Dev
class Chip(Dev):
    # ---- power
    def _seq(s,seq):
        for a,m,v,poll in seq:
            if poll:
                t=time.time()+2
                while (s.r8(a)^v)&m:
                    if time.time()>t: raise TimeoutError('pwr poll %04x mask %02x want %02x got %02x'%(a,m,v,s.r8(a)))
                    time.sleep(.001)
            else: s.w8(a,(s.r8(a)&~m)|(v&m))
    def power_off(s):
        s.boot_mode()
        s._seq([(0x2F0,0xFF,0,0),(0x2F1,0xFF,0,0),(6,1,1,0),(2,3,0,0),(0x82,3,0,0),(0x106D,0x40,0x40,0),(5,2,2,0),(5,2,0,1),(7,0x10,0,0),(5,0x18,0x08,0)])
    def power_on(s):
        s.boot_mode()
        s._seq([(5,0x18,0,0),(5,0x80,0,0),(5,4,0,0),(6,2,2,1),(6,1,1,0),(5,1,1,0),(5,1,0,1),(0x106D,0x40,0,0),
                (0x88,1,1,0),(0x88,1,0,0),(0x88,1,1,0),(0x88,1,0,0),(0x88,1,1,0),(0x83,0x40,0,0),(0x80,0x20,0x20,0),(0x24,0x1F,0,0),(0x2A0,2,2,0),(0x2A2,0xE0,0,0)])
    def boot_mode(s):
        if s.r32(0x40)&(1<<19):
            s.clr32(4,1<<8); s.clr32(0xF4,1<<10); s.clr32(0x40,1<<19); s.clr32(0x1C,1<<6)
    def cpu_off(s):
        s.clr32(0x88,2); s.clr32(0x1E0,7); s.clr32(8,1<<14)
        s.clr32(0x88,1); s.set32(0x88,1)
    # ---- fuses
    def efuse(s,addr,n):
        s.m32(0x38,0x300,0)
        out=bytearray()
        for a in range(addr,addr+n):
            s.w32(0x30,a<<16); t=time.time()+1
            while True:
                v=s.r32(0x30)
                if v&(1<<29): break
                if time.time()>t: raise TimeoutError('efuse %x'%a)
            out.append(v&0xff)
        return bytes(out)
    # ---- MAC
    DMAC_ALL=0x80000000|0x40000000|0x20000000|(1<<28)|(1<<27)|(1<<25)|(1<<24)|(1<<22)|(1<<21)|(1<<20)|(1<<19)|(1<<18)|(1<<17)|(1<<16)
    def mac_pre(s):
        s.w32(0x8400,(1<<30)|(1<<29)|(1<<18)|(1<<22)); s.w32(0x8404,1<<18)
    def usb_pre(s):
        s.set32(0x1078,1<<4); s.clr32(0x1174,0x300)
        v=s.r32(0x8380)&~3; s.w32(0x8380,v); s.w32(0x8380,v|3)
    def sys_init(s):
        s.w32(0x8400,s.DMAC_ALL)
        s.w32(0x8404,(1<<27)|(1<<25)|(1<<24)|(1<<20)|(1<<19)|(1<<18)|(1<<17)|(1<<16))
        s.set32(0xC004,(1<<30)|0x3F)
        s.set32(0xC000,(1<<31)|(1<<30)|(1<<29)|(1<<28)|0x3F)
        s.set32(0x200,7<<13)
    def dle_init(s,wde_pg,wde_un,ple_pg,ple_un,wqt,pmin,pmax,ple_sz=128):
        s.clr32(0x8400,(1<<26)|(1<<23)); s.set32(0x8404,(1<<26)|(1<<23))
        v=s.r32(0x8C08); v=(v&~3&~0x3F00&~0x1FFF0000)|(wde_pg<<16); s.w32(0x8C08,v)
        bound=(wde_pg+wde_un)*64//0x2000
        v=s.r32(0x9008); v=(v&~3&~0x3F00&~0x1FFF0000)|(1 if ple_sz==128 else 2)|(bound<<8)|(ple_pg<<16); s.w32(0x9008,v)
        s.ple_base=bound*0x2000; s.ple_sz=ple_sz
        for i,q in zip((0,1,3,4),wqt): s.w32(0x8C40+4*i,q|(q<<16))
        for i,(a,b) in enumerate(zip(pmin,pmax)): s.w32(0x9040+4*i,a|(b<<16))
        s.set32(0x8400,(1<<26)|(1<<23))
        s.poll32(0x8D00,3,3); s.poll32(0x9100,3,3)
    def usb_post(s):
        s.clr32(0x1114,1<<31)
        s.w8(0x8908,0 if s.ss else 1)
        for ep in (5,6,7,9,10,11,12):
            s.w8(0x1060,(s.r8(0x1060)&~0xF)|ep); s.w8(0x1069,1)
    # ---- memory through the indirect window (256 KB pages at 0x40000)
    def mem_sel(s,a):
        p=a&~0x3FFFF
        if getattr(s,'_page',None)!=p: s.w32(0xC04,p); s._page=p
        return 0x40000+(a&0x3FFFF)
    def mr32(s,a): return s.r32(s.mem_sel(a))
    def mw32(s,a,v): s.w32(s.mem_sel(a),v)
    # ---- packet engine
    def pl_req(s,n,q=0):
        s.w32(0x9820,0x80000000|(q<<16)|n); v=s.poll32(0x9824,0x80000000,0x80000000)&0xfff
        if v==0xfff: raise MemoryError('no packet buffer for %d bytes'%n)
        return v
    def pl_op(s,cmd,start,end,num,spid=0,sqid=0,dpid=0,dqid=0,macid=0):
        assert start<0xfff and end<0xfff      # 0xfff hangs the chip's register bus until a replug
        s.w32(0x9838,(start<<16)|end); s.w32(0x9834,(spid<<22)|(sqid<<16)|(dpid<<6)|dqid)
        s.w32(0x9830,0x80000000|(cmd<<24)|(macid<<16)|num); return s.poll32(0x983C,0x80000000,0x80000000)
    WQ=(512,196,0,60)
    PMIN=PMAX=(0,)*10+(3200,0)      # every PLE page for the CPU's own requests (only the minimum counts for them)
    def up(s):
        try: s.power_off()
        except Exception: pass
        s.power_on(); s.cpu_off()
        s.mac_pre(); s.usb_pre(); s.sys_init()
        s._page=None; s.dle_init(768,0,3200,0,s.WQ,s.PMIN,s.PMAX); s.usb_post()
