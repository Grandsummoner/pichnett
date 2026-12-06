	.syntax unified
	.cpu cortex-m7
	.fpu fpv5-d16
	.thumb
	.section .harness_start, "ax"
	.global _start
	.thumb_func
_start:
	bl main
	b .
