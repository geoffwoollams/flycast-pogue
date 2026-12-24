SECTIONS { . = 0x8c010000; .all : { *(.start) *(.text*) *(.rodata*) *(.data*) *(.bss*) *(COMMON) } /DISCARD/ : { *(.*) } }
