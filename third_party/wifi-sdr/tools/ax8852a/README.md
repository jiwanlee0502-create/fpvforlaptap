# The RTL8852AU (Archer TX20U Plus) as a receiver: how src/ax8852a_tables.h was made

- `strm.S`: the program the chip's CPU runs in place of a firmware (assembled by `asm.sh strm 0xb8970000` with a MIPS
  binutils: `strm.bin`).
- `mkax.py DIR`: brings the dongle up (`radio.py`: Linux rtw89's sequence) while recording every register operation, and
  writes `ax8852a_tables.h`. DIR has these files, `strm.bin`, the dongle's efuse read out (`efuse.bin`) and the drivers'
  sources its tables are read from: `l` (Linux rtw89) and `v` (lwfinger/rtl8852au). Windows, the dongle on WinUSB, USB 3
  (`u3.py` switches it).
- The other .py files are what those two stand on. No script writes the efuse.

What was found on the way (the t*.py tests named are not here):

- t4.py: host-only test: PLE buffer request (0x9820) + write 16-byte RX descriptor (len | 10<<24) + payload at 0x18700000+ple_base(0xC000)+pktid*128
  + CPUIO op 4 (enq tail) dst pid 0 (DISPATCH), any qid -> packet arrives on bulk-IN 0x84. WORKS (2026-12-11). Free list is FIFO (pktids 0,2,4,6).
- ROM 0x18900000 (240 KB) readable through window 0xC04; rom.bin/rom.dis (mips16, base 0xb8900000). Reset code 0xb8900200: if halfword 0x1E6 != 0 jumps to *(0xB8E0BFB4)
  -> own code: write to RAM by window, set *(0x18E0BFB4), 0x1E6!=0, start CPU (0x88[1]).
- ROM data copied 0x18969800.. -> 0x18E08000 (len 0x6800) by simple DMA at 0xB8008000: [0]=src [4]=dst [8]=len|1<<31, busy bit0 at +0xE8 (MIPS side).
- CPU window to a PLE packet: 0x88000000 | pktid<<15 | offset.
- RAM firmware fn table 0xB8E10000+i is copied to 0xB8E0BED0+i.
- radio.py: BB/RF bring-up port WORKS (t5.py): RF regs readable, ADDCK ok, ch161 bw40 in 0.5 s. rfe_type=1, cut C (cv 2).
- la.py: LA capture WORKS. Free running = and0 disabled (0x2098[13]=1), AND1 mask 0xffffffff val 0xdeadbeef, dbgport (1,0x0205) -> FSM stays 1, ring wraps (32768 words = 256 KB), no data loss at 20 MS/s x 8 B.
  Word: I_A[11:0] Q_A[23:12] I_B[35:24] Q_B[47:36] (type 1), top bits = hdr.
- LA word rate = 80M>>rate for types 0..11 (8 B/sample always). MPHS types 12-15 run at fixed 80 MS/s (40/26.7/20/40 Mword/s) and read 0 with src=3 -> no packing at 20 MS/s. => need USB 3 (160 MB/s at 20 MS/s).
- USB 3 switch WORKS (u3.py: 0xC4 = 000b0f10 -> back as SuperSpeed on WinUSB in 3.7 s; volatile, replug = USB 2).
- USB 3: control transfers of more than 256 bytes FAIL (err 31/121); 256 B read = 66 us, register read 53 us.
- cpu.py/asm.sh/cnt.S: OUR OWN MIPS32 PROGRAM RUNS on the chip CPU (load 0x18970000 via window, *(0x18E0BFB4)=0xB8970000, 0x08[14]=1, 0x1E6=1, 0x88[1]=1). ~240 M instr/s. Reset code is MIPS32 (not MIPS16). State RAM 0xB8E20000 free to use.
- !! An enqueue op (0x9830) with pktid 0xfff (failed buffer request) HANGS the chip's register bus -> every read times out, only a replug helps. Always check pktid first.
- With PMIN cpu_io=8 / PMAX=3200: 1024-byte request OK, 2048 and 32768 -> 0xfff (so far: only the MIN quota counts? try PMIN=PMAX=all).
- t12: PLE 3200+0 pages with cpu_io quota MIN=MAX=3200: requests give contiguous pages in order (0,8,24,..), packets up to 16384 bytes arrive intact (dword1 of the descriptor is free for our own data); a 16384-byte packet ends its transfer (ZLP) -> read size 17408.
- !! The chip CPU has a LOAD DELAY SLOT with no interlock (MIPS-I / Lexra style): the instruction after a lw sees the ADDRESS, not the data. Put a nop after every load.
- strm.S/stream.py/t16.py: STREAMING WORKS. Synthetic (no LA) 362 MB/s sustained at USB 3, 16384-byte packets, no gaps (Python reader, RAW_IO, 64 x 17408).
- t16.py 0 2 / 0 1: LIVE RADIO STREAM WORKS: 20 MS/s (160 MB/s) and 40 MS/s (320 MB/s), no gaps over 2 s (one planned gap at the start: overflow guard stopped/restarted the LA because the reader slept 20 ms). Label in dword 1 = running chunk number (mod 16 = place in ring).
- LA src_sel: 1,3 = raw ADC (analog filter only); 0,2 = after the channel filter (bw 20: +-10 MHz, 35 dB stop, images above +-30 MHz only exist in the 80 MS/s view; bw 40: soft +-20..25 MHz). => use src 0; 20 MS/s with bw 20, 40 MS/s with bw 40.
- Idle RF reg 0x00 = 0x377e1: mode 3 (RX), [13:11] LNA 6, [10] TIA 1, [9:5] RXBB 31 = MAX gain; noise ~27-40 counts rms (like the T3U at 15 dB = app's kHigh). LNA ~8 dB/step, TIA 8 dB, RXBB 1 dB/step.
- I/Q order checked with the home Wi-Fi (ch 8) from channels 5 and 12: I low bits, Q high bits, + = higher RF. Same layout as the app's la_i/la_q.
- Manual fixed gain: RF 0x05[0]=0 on both paths, RF 0x00 = 0x34001|lna<<11|tia<<10|rxb<<5 (6,1,31 = idle max).
- PLL locks (RF 0xC5[15]) at every 5 MHz channel 5180..6000+; noise 30-40 counts at 40 MS/s everywhere. CCA off = BB 0x0C3C bit 9 (+ bb reset).
- APP PLAN: Receiver gets an Ax8852a (src/ax8852a.cpp): init script recorded from radio.py (ax8852a_tables.h: kInit, kDck, kProgram), native tune/gain/run. gain: igi 0x40 (15 dB) = chip max, 0x50 = 16 dB less. caps.gain_max 15.2.
- src 0 saturates at the 12-bit rails (+-2047) like the 8812BU. Raw ADC DC after RX DCK <= ~80 counts (480 without, after a big retune): DCK at every retune (7 ms), and the rest (src 0 keeps up to ~80 counts, changes with gain) is taken off on the PC.
- Path B comes some 5 samples (at 40 MS/s; 3 to 7, another number after each RX DC calibration) after path A; the app measures it (combine.h).
- The chip's own 160 MHz clock is in its samples: 5760 MHz 12 dB (A) / 19 dB (B) over the noise of a 312 kHz bin. It and the DC
  are taken off on the PC (OwnNoise in src/ax8852a.h).
- About two pieces of 1.5 to 2 ms a minute are lost at 40 MS/s; the transfers posted (256 or 1000) make no difference.
- The noise at 20 MS/s by how far the gain is down (LNA steps): 24 counts rms at the highest, 15 at -8 dB, 12 at -16 dB and all
  below. A drone held a step away from the dongle: 800 counts at -32 dB, clipped at -24 dB and up (hence Agc in src/ax8852a.h).
