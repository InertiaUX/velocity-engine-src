/* Velocity-owned linker script for the home-screen launch stub.
 * Segment types follow the process layout a home-screen executable needs,
 * including a PT_SCE_PROCPARAM segment. This file is not an SDK sample.
 */

ENTRY(_start)

PHDRS {
    ph_text      PT_LOAD       FLAGS(5);
    ph_rodata    PT_LOAD       FLAGS(4);
    ph_data      PT_LOAD       FLAGS(6);
    ph_procparam 0x61000001    FLAGS(4);
}

SECTIONS {
    . = 0x4000;

    .text : {
        *(.text .text.*)
    } : ph_text

    .rodata : {
        *(.rodata .rodata.*)
    } : ph_rodata

    .data : {
        *(.data .data.*)
        *(.bss .bss.*)
        *(COMMON)
    } : ph_data

    .sce_process_param : ALIGN(32) {
        KEEP(*(.sce_process_param))
    } : ph_procparam
}
