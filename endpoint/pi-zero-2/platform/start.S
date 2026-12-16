.section .text.boot,"ax"
.global _start
_start:
    mrs x0, mpidr_el1
    and x0,x0,#3
#ifdef ENDPOINT_MULTICORE
    cbnz x0, secondary_entry
#else
    cbnz x0, park
#endif
    ldr x0, =__stack_top
    mov sp,x0
    ldr x0, =__bss_start
    ldr x1, =__bss_end
1:  cmp x0,x1
    b.hs 2f
    str xzr,[x0],#8
    b 1b
2:
#ifdef ENDPOINT_EXCEPTION_VECTORS
    bl install_vectors
#endif
    bl kernel_main
park:
    wfe
    b park

#ifdef ENDPOINT_MULTICORE
.global release_secondary_cores
release_secondary_cores:
    adr x0, secondary_entry
    mov x1, #0xe8
    str x0, [x1]
    str x0, [x1, #8]
    dsb sy
    sev
    ret

secondary_entry:
    mrs x0, mpidr_el1
    and x0,x0,#3
    cmp x0,#2
    b.lo park
    ldr x1, =boot_gate
3:  ldar w2,[x1]
    cbnz w2,4f
    wfe
    b 3b
4:  cmp x0,#2
    b.eq web_entry
    ldr x1,=__network_stack_top
    mov sp,x1
    bl install_vectors
    bl network_main
    b park
web_entry:
    ldr x1,=__web_stack_top
    mov sp,x1
    bl install_vectors
    bl web_main
    b park
#endif

#ifdef ENDPOINT_EXCEPTION_VECTORS
install_vectors:
    msr daifset, #0xf
    adr x0, exception_vectors
    mrs x1, CurrentEL
    cmp x1, #8
    b.eq 5f
    cmp x1, #12
    b.eq 6f
    msr vbar_el1, x0
    b 7f
5:  msr vbar_el2, x0
    b 7f
6:  msr vbar_el3, x0
7:  isb
    ret

    .balign 2048
exception_vectors:
    .rept 16
    b exception_entry
    .balign 128
    .endr
exception_entry:
    msr daifset, #0xf
    mrs x0,mpidr_el1
    and x0,x0,#3
    ldr x1,=__stack_top
#ifdef ENDPOINT_MULTICORE
    cmp x0,#2
    b.ne 8f
    ldr x1,=__web_stack_top
8:  cmp x0,#3
    b.ne 9f
    ldr x1,=__network_stack_top
9:
#endif
    mov sp,x1
    b endpoint_exception
#endif