SECTIONS { . = 0x8C00B900; .all : { *(.start) *(.text*) *(.rodata*) *(.data*) *(.bss*) } /DISCARD/ : { *(.*) } }
ASSERT(SIZEOF(.all) <= 0x700, "too large for its place")
