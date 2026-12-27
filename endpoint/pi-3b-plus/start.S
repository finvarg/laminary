.section .text.boot,"ax"
.global _start
_start:
    msr daifset,#0xf
    mrs x0,mpidr_el1
    and x0,x0,#3
    cbnz x0, secondary
    // Prove execution before any stack or exception-level transition.
    mov x2,#0x3f200000
    ldr w3,[x2,#8]
    bic w3,w3,#0x38000000
    orr w3,w3,#0x08000000
    str w3,[x2,#8]
    mov w3,#0x20000000
    mov w4,#3
early_flash:
    str w3,[x2,#0x1c]
    dsb sy
    bl early_delay
    str w3,[x2,#0x28]
    dsb sy
    bl early_delay
    subs w4,w4,#1
    b.ne early_flash
    ldr x0,=__stack_top
    bl enter_el1
    ldr x0,=__bss_start
    ldr x1,=__bss_end
1:  cmp x0,x1
    b.hs 2f
    str xzr,[x0],#8
    b 1b
2:  bl vectors
    bl native_main
park:
    wfe
    b park
.global native_start_audio
native_start_audio:
    adr x0,secondary
    mov x1,#0xe0
    str x0,[x1]
    dsb sy
    sev
    ret
 .global native_start_web
native_start_web:
    adr x0,secondary
    mov x1,#0xe8
    str x0,[x1]
    dsb sy
    sev
    ret
secondary:
    mrs x0,mpidr_el1
    and x0,x0,#3
    cmp x0,#1
    b.eq secondary_wait
    cmp x0,#2
    b.ne park
secondary_wait:
    ldr x1,=boot_gate
3:  ldar w2,[x1]
    cbz w2,4f
    mrs x0,mpidr_el1
    and x0,x0,#3
    cmp x0,#2
    b.eq secondary_web
    ldr x0,=__web_stack_top
    bl enter_el1
    bl vectors
    bl kernel_main
    b park
secondary_web:
    ldr x0,=__network_stack_top
    bl enter_el1
    bl vectors
    bl web_main
    b park
4:  wfe
    b 3b
// A quarter-second pause, stackless, using the SoC system timer.
early_delay:
    movz x5,#0x3000
    movk x5,#0x3f00,lsl#16
    ldr w6,[x5,#4]
    ldr w8,=250000
delay_loop:
    ldr w7,[x5,#4]
    sub w7,w7,w6
    cmp w7,w8
    b.lo delay_loop
    ret

// Input x0 = aligned stack top. Firmware normally enters the Pi 3B+
// in EL2. Run the application in EL1h explicitly, without MMU/cache.
enter_el1:
    msr daifset,#0xf
    mrs x1,CurrentEL
    cmp x1,#8
    b.ne already_el1
    msr sp_el1,x0
    adr x9,exception_vectors
    msr vbar_el2,x9
    msr vbar_el1,x9
    mrs x1,cnthctl_el2
    orr x1,x1,#3
    msr cnthctl_el2,x1
    msr cntvoff_el2,xzr
    mrs x1,midr_el1
    msr vpidr_el2,x1
    mrs x1,mpidr_el1
    msr vmpidr_el2,x1
    mov x1,#0x33ff
    msr cptr_el2,x1
    msr hstr_el2,xzr
    mov x1,#0x80000000
    msr hcr_el2,x1
    movz x1,#0x0800
    movk x1,#0x30d0,lsl#16
    msr sctlr_el1,x1
    mov x1,#0x3c5
    msr spsr_el2,x1
    adr x1,el1_arrival
    msr elr_el2,x1
    isb
    eret
el1_arrival:
    isb
    ret
already_el1:
    msr spsel,#1
    mov sp,x0
    ret

vectors:
    msr daifset,#0xf
    adr x0,exception_vectors
    mrs x1,CurrentEL
    cmp x1,#8
    b.eq 5f
    cmp x1,#12
    b.eq 6f
    msr vbar_el1,x0
    b 7f
5:  msr vbar_el2,x0
    b 7f
6:  msr vbar_el3,x0
7:  isb
    ret
    .balign 2048
exception_vectors:
    .rept 16
    b fault
    .balign 128
    .endr
fault:
    msr daifset,#0xf
    mrs x0,mpidr_el1
    and x0,x0,#3
    ldr x1,=__stack_top
    cbz x0,8f
    ldr x1,=__web_stack_top
    cmp x0,#2
    b.ne 8f
    ldr x1,=__network_stack_top
8:  mov sp,x1
    b endpoint_exception
