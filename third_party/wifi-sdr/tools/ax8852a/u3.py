import sys,time; sys.path.insert(0,sys.argv[1])
from usb import Dev
d=Dev(); print('ss',d.ss,'pad_ctrl2 %08x  sys_status 0xf0 %08x'%(d.r32(0xC4),d.r32(0xF0)))
if not d.ss:
    v=d.r32(0xC4); v=(v&~0xff00)|0xf00; v&=~(0xf<<20); v=(v&~(3<<18))|(2<<18)|(3<<16)
    print('write %08x'%v)
    try: d.w32(0xC4,v)
    except OSError as e: print(e)
    d.close(); t=time.time(); time.sleep(.5)
    while time.time()-t<12:
        try: d=Dev(); print('%.1f s: ss'%(time.time()-t),d.ss,d.pipes); break
        except OSError as e: last=e; time.sleep(.2)
    else: print('not back',last)
