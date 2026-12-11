"""Run strm.S on the chip and read the stream."""
import ctypes as C,os,struct,sys,time
from usb import u,k,VP
from cpu import Cpu
class OV(C.Structure): _fields_=[('a',C.c_size_t),('b',C.c_size_t),('c',C.c_ulong),('d',C.c_ulong),('ev',VP)]
k.CreateEventW.restype=VP; k.CreateEventW.argtypes=[VP,C.c_int,C.c_int,VP]; k.WaitForSingleObject.argtypes=[VP,C.c_ulong]
u.WinUsb_GetOverlappedResult.argtypes=[VP,VP,VP,C.c_int]
class Reader:
    def __init__(s,d,n=64,size=17408):
        s.d=d; s.size=size; d.timeout(0x84,0); v=C.c_ubyte(1); s.raw=u.WinUsb_SetPipePolicy(d.w,0x84,7,1,C.byref(v))
        s.slots=[]; s.i=0
        for _ in range(n):
            b=C.create_string_buffer(size); o=OV(); o.ev=k.CreateEventW(None,1,0,None); s.slots.append((b,o)); s.post(b,o)
    def post(s,b,o):
        if not u.WinUsb_ReadPipe(s.d.w,0x84,b,s.size,None,C.byref(o)):
            e=C.get_last_error()
            if e!=997: raise OSError('post err %d'%e)
    def next(s,ms=500):
        b,o=s.slots[s.i]; n=C.c_ulong()
        if k.WaitForSingleObject(o.ev,ms): return None
        if not u.WinUsb_GetOverlappedResult(s.d.w,C.byref(o),C.byref(n),0): raise OSError('read err %d'%C.get_last_error())
        return b,n.value
    def done(s):
        b,o=s.slots[s.i]; s.post(b,o); s.i=(s.i+1)%len(s.slots)
    def stop(s): u.WinUsb_AbortPipe(s.d.w,0x84)
ST=0x18E20000; DESC=(16368)|(10<<24)
class Strm(Cpu):
    def status(s): 
        v=[s.mr32(ST+4*i) for i in range(9)]
        return dict(zip('alive seq nobuf lastpid bad held abs stops loops'.split(),v))
    def strm_start(s,synth=0):
        """after radio_up() and la_cfg()"""
        s.cpu_stop()
        for n in (65535,65535,16384): s.pl_req(n)            # every page below the ring
        for i in range(0,96,4): s.mw32(ST+i,0)
        s.mw32(ST+64,DESC); s.mw32(ST+68,1|(0x18<<8)|(3<<16)); s.mw32(ST+72,synth); s.mw32(ST+76,1); s.w8(0x966C,1)
        s.put(0x18970000,open(os.path.join(os.path.dirname(os.path.abspath(__file__)),'strm.bin'),'rb').read())
        s.cpu_start(0x18970000)
