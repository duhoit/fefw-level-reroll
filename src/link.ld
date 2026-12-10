OUTPUT_ARCH(aarch64)
ENTRY(__module_start)

PHDRS
{
    code   PT_LOAD FLAGS(5);
    rodata PT_LOAD FLAGS(4);
    data   PT_LOAD FLAGS(6);
    dyn    PT_DYNAMIC;
}

/* The plugin needs text, ro and data exactly 0x2000 / 0x3000 apart, so the
   rodata segment holds only the plugin's ro page. Our own read-only data
   (MOD0, dynsym, strings) lives in the code segment instead. */
SECTIONS
{
    . = 0;
    .text :
    {
        KEEP (*(.text.crt0))
        *(.text .text.*)
        . = ALIGN(8);
        KEEP (*(.rodata.mod0))
        KEEP (*(.nx-module-name))
        *(.rodata .rodata.*)
        . = ALIGN(8);
    } :code
    .rela.dyn : { *(.rela.*) } :code
    .hash     : { *(.hash) } :code
    .gnu.hash : { *(.gnu.hash) } :code
    .dynsym   : { *(.dynsym) } :code
    .dynstr   : { *(.dynstr) } :code
    .note.gnu.build-id : { *(.note.gnu.build-id) } :code
    __eh_frame_hdr_start__ = .;
    __eh_frame_hdr_end__ = .;

    . = ALIGN(0x1000);
    .plugin_text : { KEEP (*(.plugin_text)) } :code

    . = ALIGN(0x1000);
    .plugin_ro : { KEEP (*(.plugin_ro)) } :rodata

    . = ALIGN(0x1000);
    .plugin_data : { KEEP (*(.plugin_data)) } :data
    .dynamic : { *(.dynamic) } :data :dyn
    .init_array : { KEEP (*(.init_array .init_array.*)) } :data
    .got : { *(.got.plt) *(.got) } :data
    .data : { *(.data .data.*) } :data

    . = ALIGN(8);
    __bss_start__ = .;
    .bss (NOLOAD) : { *(.bss .bss.*) *(COMMON) . = ALIGN(8); } :data
    __bss_end__ = .;


    /DISCARD/ : { *(.eh_frame*) *(.comment) *(.interp) *(.note.GNU-stack) }
}
