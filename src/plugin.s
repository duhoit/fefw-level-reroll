// The unmodified reroll_plugin.nro (MIT, kybconnor), split into its three
// segments. The linker script keeps them at the same distances as in the NRO
// (text +0x0000, ro +0x2000, data +0x3000), so the plugin's PC-relative code
// works as-is. The plugin has no relocations and no imports.
.section ".plugin_text","ax"
.global __plugin_base
__plugin_base:
    .incbin "src/reroll_plugin.nro", 0x0000, 0x2000

.section ".plugin_ro","a"
    .incbin "src/reroll_plugin.nro", 0x2000, 0x1000

.section ".plugin_data","aw"
    .incbin "src/reroll_plugin.nro", 0x3000, 0x1000
