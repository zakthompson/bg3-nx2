SECTIONS { . = 0x700000000; .table : { KEEP(*(.table)) } .text : { *(.text*) } .rodata : { *(.rodata*) }
 . = ALIGN(0x10000); .data : { *(.data*) *(.got*) }
 .init_array : { __init_array_start = .; KEEP(*(SORT(.init_array.*))) KEEP(*(.init_array)) __init_array_end = .; }
 . = ALIGN(16); .tdata : { __tdata_start = .; *(.tdata*) __tdata_end = .; } .tbss : { *(.tbss*) }
 .bss : { *(.bss*) *(COMMON) } . = ALIGN(0x10000); _end = .; /DISCARD/ : { *(.fini_array*) *(.eh_frame*) *(.comment) } }
