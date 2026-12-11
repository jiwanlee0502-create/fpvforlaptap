# asm.sh NAME ADDR : assemble NAME.S (MIPS32r2 little endian) -> NAME.bin linked at ADDR
set -e
B=${MIPS:-~/fpvdroid-mips/root}; export LD_LIBRARY_PATH=$B/usr/lib/x86_64-linux-gnu; cd "$(dirname "$0")"
$B/usr/bin/mipsel-linux-gnu-as -EL -march=mips32r2 -O0 -G0 -o $1.o $1.S
$B/usr/bin/mipsel-linux-gnu-ld -EL -Ttext=$2 -e _start -o $1.elf $1.o
$B/usr/bin/mipsel-linux-gnu-objcopy -O binary -j .text $1.elf $1.bin
$B/usr/bin/mipsel-linux-gnu-objdump -d $1.elf | tail -n +7 | head -${3:-40}; ls -la $1.bin | awk '{print $5}'
