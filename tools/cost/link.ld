ENTRY(_start)
MEMORY { FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 1M  RAM (rwx) : ORIGIN = 0x20000000, LENGTH = 1M }
SECTIONS
{
	.harness : { *(.harness_start) *(.harness) } > FLASH
	.text : { *(.text*) *(.rodata*) *(.init*) *(.fini*) } > FLASH
	.data : { *(.data*) } > RAM
	.bss  : { *(.bss*) *(COMMON) } > RAM
	/DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) }
}
