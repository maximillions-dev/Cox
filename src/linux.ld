/* The compiler appends this position-independent runtime after the generated
 * code, preserving the offsets of functions and globals. Space for an extra
 * page keeps BSS separate from the executable mapping at any file offset.
 * The compiler writes neither this gap nor the zero-filled segment to disk. */
SECTIONS
{
    . = 0;
    .text : { *(.text .text.*) *(.rodata .rodata.*) }
    . = ALIGN(4096) + 4096;
    cox_rw_start = .;
    .bss (NOLOAD) : { *(.bss .bss.*) *(COMMON) }
    cox_rw_end = .;
    .data : { *(.data .data.*) }
    .rela.dyn : { *(.rela.*) }
    ASSERT(ALIGNOF(.text) <= 64, "runtime needs a larger text alignment")
    ASSERT(ALIGNOF(.bss) <= 64, "runtime needs a larger BSS alignment")
    ASSERT(SIZEOF(.data) == 0, "runtime globals must be zero-initialized")
    ASSERT(SIZEOF(.rela.dyn) == 0, "runtime may not use static pointers")
    /DISCARD/ : {
        *(.comment .note.* .gnu.hash .hash .dynsym .dynstr .dynamic)
        *(.interp .eh_frame .eh_frame_hdr .gnu_debuglink)
    }
}
