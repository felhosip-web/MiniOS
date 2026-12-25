SECTIONS {
    . = 0x8200;
    kernel_start = .;
    .text   : { *(.text.entry) *(.text*) }
    .rodata : { *(.rodata*) }
    .modules  : { modules_start = .;  KEEP(*(SORT(.modules.*))) modules_end = .; }
    .commands : { commands_start = .; KEEP(*(.commands)) commands_end = .; }
    .tasks    : { tasks_start = .;    KEEP(*(.tasks))    tasks_end = .; }
    .data   : { *(.data*) }
    .bss    : { bss_begin = .; *(.bss*) *(COMMON) bss_end = .; }
    kernel_end = .;
    /DISCARD/ : { *(.eh_frame) *(.comment) *(.note*) }
}
