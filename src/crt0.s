// Module header for a subsdk NSO: word 1 points rtld to the MOD0 block.
.section ".text.crt0","ax"
.global __module_start
__module_start:
    .word 0
    .word __nx_mod0 - __module_start

.section ".rodata.mod0","a"
.align 2
.global __nx_mod0
__nx_mod0:
    .ascii "MOD0"
    .word  _DYNAMIC                - __nx_mod0
    .word  __bss_start__           - __nx_mod0
    .word  __bss_end__             - __nx_mod0
    .word  __eh_frame_hdr_start__  - __nx_mod0
    .word  __eh_frame_hdr_end__    - __nx_mod0
    .word  __nx_module_runtime     - __nx_mod0

// rtld stores its module object here.
.section ".bss.module_runtime","aw",%nobits
.align 3
.global __nx_module_runtime
__nx_module_runtime:
    .space 0x200

.section ".nx-module-name","a"
    .word 0
    .word 13
    .ascii "reroll_loader"
    .byte 0
