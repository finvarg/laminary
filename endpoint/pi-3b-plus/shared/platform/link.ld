ENTRY(_start)
SECTIONS {
 . = 0x80000;
 .text : { KEEP(*(.text.boot)) *(.text*) }
 .rodata : { *(.rodata*) }
 .data : { *(.data*) }
 . = ALIGN(16);
 __bss_start = .;
 .bss (NOLOAD) : { *(.bss*) *(COMMON) }
 . = ALIGN(16);
 __bss_end = .;
 . += 0x10000;
 __stack_top = .;
 . += 0x10000;
 __web_stack_top = .;
 . += 0x10000;
 __network_stack_top = .;
 /DISCARD/ : { *(.comment*) *(.eh_frame*) *(.note*) }
}
