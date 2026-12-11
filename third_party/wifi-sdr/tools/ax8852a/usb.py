"""Minimal WinUSB access to the RTL8852AU (Archer TX20U Plus)."""
import ctypes as C, struct, time, winreg
from ctypes import wintypes as W
k=C.WinDLL('kernel32',use_last_error=True); u=C.WinDLL('winusb',use_last_error=True)
k.CreateFileW.restype=C.c_void_p; k.CloseHandle.argtypes=[C.c_void_p]
VP=C.c_void_p
class SETUP(C.Structure):
    _pack_=1
    _fields_=[('t',C.c_ubyte),('r',C.c_ubyte),('v',C.c_ushort),('i',C.c_ushort),('l',C.c_ushort)]
class PIPE(C.Structure):
    _fields_=[('type',C.c_int),('id',C.c_ubyte),('mps',C.c_ushort),('intv',C.c_ubyte)]
u.WinUsb_Initialize.argtypes=[VP,C.POINTER(VP)]
u.WinUsb_ControlTransfer.argtypes=[VP,SETUP,VP,C.c_ulong,C.POINTER(C.c_ulong),VP]
u.WinUsb_ReadPipe.argtypes=u.WinUsb_WritePipe.argtypes=[VP,C.c_ubyte,VP,C.c_ulong,C.POINTER(C.c_ulong),VP]
u.WinUsb_SetPipePolicy.argtypes=[VP,C.c_ubyte,C.c_ulong,C.c_ulong,VP]
u.WinUsb_QueryPipe.argtypes=[VP,C.c_ubyte,C.c_ubyte,VP]
u.WinUsb_GetDescriptor.argtypes=[VP,C.c_ubyte,C.c_ubyte,C.c_ushort,VP,C.c_ulong,C.POINTER(C.c_ulong)]
u.WinUsb_QueryDeviceInformation.argtypes=[VP,C.c_ulong,C.POINTER(C.c_ulong),VP]
u.WinUsb_Free.argtypes=[VP]; u.WinUsb_ResetPipe.argtypes=u.WinUsb_AbortPipe.argtypes=[VP,C.c_ubyte]
BASE=r'SYSTEM\CurrentControlSet\Enum\USB\VID_2357&PID_013F'
def paths():
    out=[]
    with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,BASE) as a:
        i=0
        while True:
            try: s=winreg.EnumKey(a,i)
            except OSError: break
            i+=1
            try:
                with winreg.OpenKey(a,s+r'\Device Parameters') as b:
                    for g in winreg.QueryValueEx(b,'DeviceInterfaceGUIDs')[0]:
                        out.append('\\\\?\\usb#vid_2357&pid_013f#%s#%s'%(s.lower(),g.lower()))
            except OSError: pass
    return out
class Dev:
    def __init__(s):
        for p in paths():
            h=k.CreateFileW(p,0xC0000000,3,None,3,0x40000000,None)
            if h in (None,0xffffffffffffffff): s.err=C.get_last_error(); continue
            s.h=VP(h); s.w=VP()
            if u.WinUsb_Initialize(s.h,C.byref(s.w)): break
            s.err=C.get_last_error(); k.CloseHandle(s.h)
        else: raise OSError('cannot open dongle, error %s'%getattr(s,'err','not found'))
        s.pipes=[]
        for i in range(16):
            q=PIPE()
            if not u.WinUsb_QueryPipe(s.w,0,i,C.byref(q)): break
            s.pipes.append((q.type,q.id,q.mps))
        s.ins=[p for t,p,m in s.pipes if t==2 and p&0x80]; s.outs=[p for t,p,m in s.pipes if t==2 and not p&0x80]
        s.ss=any(m==1024 for t,p,m in s.pipes if t==2)
        s.timeout(0,500)
        for p in s.ins: s.timeout(p,500)
    def timeout(s,pipe,ms):
        v=C.c_ulong(ms); u.WinUsb_SetPipePolicy(s.w,pipe,3,4,C.byref(v))
    def close(s):
        u.WinUsb_Free(s.w); k.CloseHandle(s.h)
    def ctl(s,rt,addr,buf):
        n=C.c_ulong(); p=SETUP(rt,5,addr&0xffff,(addr>>16)&0xff,len(buf))
        if not u.WinUsb_ControlTransfer(s.w,p,buf,len(buf),C.byref(n),None):
            raise OSError('ctl %02x %06x err %d'%(rt,addr,C.get_last_error()))
        return n.value
    def rd(s,a,n):
        b=C.create_string_buffer(n); s.ctl(0xC0,a,b); return b.raw
    def wr(s,a,d): 
        b=C.create_string_buffer(bytes(d),len(d)); s.ctl(0x40,a,b)
    def r8(s,a):
        if 0xC000<=a<=0xFFFF: return (s.r32(a&~3)>>(8*(a&3)))&0xff
        return s.rd(a,1)[0]
    def r16(s,a):
        if 0xC000<=a<=0xFFFF: return (s.r32(a&~3)>>(8*(a&3)))&0xffff
        return struct.unpack('<H',s.rd(a,2))[0]
    def r32(s,a): return struct.unpack('<I',s.rd(a,4))[0]
    def w8(s,a,v): s.wr(a,bytes([v&0xff]))
    def w16(s,a,v): s.wr(a,struct.pack('<H',v&0xffff))
    def w32(s,a,v): s.wr(a,struct.pack('<I',v&0xffffffff))
    def set32(s,a,b): s.w32(a,s.r32(a)|b)
    def clr32(s,a,b): s.w32(a,s.r32(a)&~b)
    def m32(s,a,mask,v):
        sh=(mask&-mask).bit_length()-1; s.w32(a,(s.r32(a)&~mask)|((v<<sh)&mask))
    def g32(s,a,mask): return (s.r32(a)&mask)>>((mask&-mask).bit_length()-1)
    def poll32(s,a,mask,val,ms=200):
        t=time.time()+ms/1000
        while True:
            v=s.r32(a)
            if v&mask==val: return v
            if time.time()>t: raise TimeoutError('poll %06x mask %x want %x got %x'%(a,mask,val,v))
    def read(s,pipe,n):
        b=C.create_string_buffer(n); r=C.c_ulong()
        if not u.WinUsb_ReadPipe(s.w,pipe,b,n,C.byref(r),None):
            e=C.get_last_error()
            if e==121: return b''      # timeout
            raise OSError('read pipe %02x err %d'%(pipe,e))
        return b.raw[:r.value]
    def write(s,pipe,d):
        b=C.create_string_buffer(bytes(d),len(d)); r=C.c_ulong()
        if not u.WinUsb_WritePipe(s.w,pipe,b,len(d),C.byref(r),None): raise OSError('write pipe %02x err %d'%(pipe,C.get_last_error()))
        return r.value
