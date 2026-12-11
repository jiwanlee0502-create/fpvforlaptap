# RTL8852A LA streamer (MIPS32, our own). The LA ring (packet memory 0x30000..0x70000, 16 chunks of 16 KB) lies on
# PLE pages 1152..3199; the host has taken every other page, so each 16 KB buffer request returns the next chunk.
# A chunk the LA has finished gets its descriptor written over its first 8 bytes and is queued to USB; the hardware
# frees its pages after sending, and we ask for them again.
# If the PC stops reading, the LA is stopped before it could overwrite a queued chunk (a broken descriptor could hang
# the chip), and started again when all chunks are back.
        .set    noreorder
        .set    noat
        .globl  _start
        .equ ALIVE,0
        .equ SEQ,4
        .equ NOBUF,8
        .equ LASTPID,12
        .equ BAD,16
        .equ HELD,20
        .equ ABS,24
        .equ STOPS,28
        .equ LOOPS,32
        .equ DESC0,64            # host: descriptor dword 0
        .equ CFG,68              # host: LA_CFG value (no start bit)
        .equ SYNTH,72            # host: 1 = send without the LA (speed test)
        .equ RUN,76              # host: 1 = stream, 0 = pause (the LA off, nothing sent)
        .equ LASTAT,-0x699c      # 0x9664 from 0xb8610000
        .equ LACFG,-0x69a0
        .equ BREQ,-0x67e0
        .equ BST,-0x67dc
        .equ OP0,-0x67d0
        .equ OP1,-0x67cc
        .equ OP2,-0x67c8
        .equ OPST,-0x67c4
_start: lui     $16,0xb8e2
        lui     $17,0xb861
        lui     $18,0xb873       # ring
        li      $19,0            # a request is out
        li      $20,0            # oldest chunk we hold
        li      $21,0            # chunks held
        li      $22,0            # running number of the chunk the LA writes
        li      $23,0            # its place in the ring
        li      $24,0            # wait for the LA to come to our chunk
        li      $25,0            # loops to wait before the next request
        li      $30,0            # LA runs
        li      $8,1
        sw      $8,ALIVE($16)
loop:   lw      $8,LOOPS($16)
        nop
        addiu   $8,$8,1
        sw      $8,LOOPS($16)
        # where the LA is
        beqz    $30,1f
        lw      $8,LASTAT($17)
        nop
        andi    $8,$8,0x7fff
        srl     $8,$8,11
        subu    $9,$8,$23
        andi    $9,$9,15
        addu    $22,$22,$9
        move    $23,$8
        sw      $22,ABS($16)
        # ask for buffers
1:      bnez    $19,2f
        sltiu   $9,$21,16
        beqz    $9,4f
        nop
        beqz    $25,3f
        nop
        b       4f
        addiu   $25,$25,-1
3:      lui     $9,0x8000
        ori     $9,$9,0x4000
        sw      $9,BREQ($17)
        lw      $9,BREQ($17)
        li      $19,1
2:      lw      $9,BST($17)
        nop
        bgez    $9,4f
        nop
        li      $19,0
        andi    $9,$9,0xfff
        li      $10,0xfff
        beq     $9,$10,nobuf
        sw      $9,LASTPID($16)
        addiu   $10,$9,-1152
        srl     $11,$10,7
        andi    $10,$10,127
        bnez    $10,bad
        addu    $12,$20,$21
        andi    $12,$12,15
        bne     $11,$12,bad
        nop
        b       4f
        addiu   $21,$21,1
nobuf:  lw      $9,NOBUF($16)
        nop
        addiu   $9,$9,1
        sw      $9,NOBUF($16)
        li      $25,20
4:      sw      $21,HELD($16)
        lw      $9,SYNTH($16)
        nop
        bnez    $9,synth
        lw      $11,RUN($16)
        # guard: never let the LA run into a chunk still queued
        beqz    $30,off
        sltiu   $9,$21,3
        beqz    $11,stopla
        nop
        beqz    $9,send
        nop
        lw      $9,STOPS($16)
        nop
        addiu   $9,$9,1
        sw      $9,STOPS($16)
stopla: lw      $10,CFG($16)
        nop
        xori    $10,$10,1
        sw      $10,LACFG($17)   # LA off
        b       loop
        li      $30,0
off:    beqz    $11,loop         # paused
        sltiu   $9,$21,16
        bnez    $9,loop          # wait until all chunks are back
        lw      $10,CFG($16)
        nop
        sw      $10,LACFG($17)
        ori     $10,$10,8
        sw      $10,LACFG($17)   # LA on, from the start of the ring
        lw      $9,LASTAT($17)
        nop
5:      lw      $9,LASTAT($17)
        nop
        andi    $9,$9,0x7800
        bnez    $9,5b
        li      $30,1
        li      $23,0
        addiu   $22,$22,64       # a jump in the numbers: the host sees the gap
        addiu   $9,$0,-16
        and     $22,$22,$9
        b       loop
        li      $24,1
send:   beqz    $21,loop
        nop
        beqz    $24,6f
        nop
        bne     $23,$20,loop     # after a start: until the LA is at our chunk
        nop
        li      $24,0
6:      subu    $9,$23,$20
        addiu   $9,$9,-1
        andi    $9,$9,15         # finished chunks after ours
        sltiu   $10,$9,8
        beqz    $10,loop         # ours is not finished
        subu    $14,$22,$9
        b       ship
        addiu   $14,$14,-1       # its running number
synth:  beqz    $21,loop
        lw      $14,SEQ($16)
ship:   sll     $11,$20,14
        addu    $11,$18,$11      # the chunk
        lw      $12,DESC0($16)
        nop
        sw      $12,0($11)
        sw      $14,4($11)
        lw      $12,0($11)
        sll     $10,$20,7
        addiu   $10,$10,1152     # its first page
        sll     $12,$10,16
        or      $12,$12,$10
        sw      $12,OP2($17)
        sw      $0,OP1($17)
        lui     $12,0x8400
        sw      $12,OP0($17)
        lw      $12,OP0($17)
        nop
7:      lw      $12,OPST($17)
        nop
        bgez    $12,7b
        nop
        addiu   $20,$20,1
        andi    $20,$20,15
        addiu   $21,$21,-1
        lw      $9,SEQ($16)
        nop
        addiu   $9,$9,1
        b       loop
        sw      $9,SEQ($16)
bad:    li      $8,2
        sw      $8,ALIVE($16)
        sw      $12,BAD($16)
8:      b       8b
        nop
