"""Run our own MIPS32 program on the chip's CPU (no firmware): ROM reset code jumps to *(0xB8E0BFB4) when 0x1E6 != 0."""
from la import LA
class Cpu(LA):
    def put(s,addr,code):
        code+=bytes(-len(code)%4)
        for o in range(0,len(code),256): s.wr(s.mem_sel(addr+o),code[o:o+256])
        for o in range(0,len(code),256): assert s.rd(s.mem_sel(addr+o),len(code[o:o+256]))==code[o:o+256],'verify %x'%(addr+o)
    def cpu_stop(s): s.clr32(0x88,2)
    def cpu_start(s,phys):
        s.cpu_stop(); s.mw32(0x18E0BFB4,phys|0xA0000000)
        s.set32(0x08,1<<14)
        s.clr32(0x1E0,7)
        s.w16(0x1E6,(s.r16(0x1E6)&~7)|1)
        s.set32(0x88,2)
