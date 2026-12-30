/* The emitter appends .text on a 4096-byte boundary to preserve ADRP
 * distances. Leave a spare 64 KiB between code and data so that rounding
 * the writable segment down to a 64 KiB page can never map code writable. */
ENTRY(cx_init)
SECTIONS
{
    . = 0;
    .text : { *(.text .text.*) *(.rodata .rodata.*) }
    . = ALIGN(65536) + 65536;
    cox_rw_start = .;
    .bss (NOLOAD) : { *(.bss .bss.*) *(COMMON) }
    cox_rw_end = .;
    .data : { *(.data .data.*) *(.got .got.*) }
    .rela.dyn : { *(.rela.*) }
    ASSERT(ALIGNOF(.text) <= 4096, "excessive text alignment")
    ASSERT(ALIGNOF(.bss) <= 4096, "excessive BSS alignment")
    ASSERT(SIZEOF(.data) == 0, "runtime globals must be zero-initialized")
    ASSERT(SIZEOF(.rela.dyn) == 0, "runtime may not need relocations")
    /DISCARD/ : {
        *(.comment .note.* .gnu.hash .hash .dynsym .dynstr .dynamic)
        *(.interp .eh_frame .eh_frame_hdr .gnu_debuglink .gnu.version*)
    }
}
