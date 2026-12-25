/* Felhasznaloi program elrendezes: 0x40000000-tol.
   Ket betoltheto szegmens: R+X (fejlec, kod, csak olvashato adat) es R+W (adat, bss).
   A masodik szegmens ugyanazzal a lapon beluli eltolassal kezdodik, igy a fajl kompakt marad. */
ENTRY(_start)
PHDRS {
    text PT_LOAD FILEHDR PHDRS FLAGS(5);
    data PT_LOAD FLAGS(6);
}
SECTIONS {
    . = 0x40000000 + SIZEOF_HEADERS;
    .text   : { *(.text*) }   :text
    .rodata : { *(.rodata*) } :text
    . = ALIGN(4096) + (. & 4095);
    .data   : { *(.data*) }   :data
    .bss    : { *(.bss*) *(COMMON) } :data
    /DISCARD/ : { *(.eh_frame) *(.comment) *(.note*) }
}
