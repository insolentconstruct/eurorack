/* BOOT: vectors and the boot code, in sector 0 with the results above it
 * (0x08010000). FLASH: as the app's, so the blob services and their tables
 * sit at their fixed addresses; the region follows the code. */
ENTRY(Reset_Handler)
INCLUDE beads/blob/services_v2.ld
_estack = 0x20020000;
MEMORY {
  BOOT  (rx)  : ORIGIN = 0x08000000, LENGTH = 64K
  FLASH (rx)  : ORIGIN = 0x08020000, LENGTH = 896K
  ITCM  (rwx) : ORIGIN = 0x00000000, LENGTH = 64K
  DTCM  (rwx) : ORIGIN = 0x20000000, LENGTH = 128K
  AXI   (rwx) : ORIGIN = 0x24000000, LENGTH = 512K
  D2    (rwx) : ORIGIN = 0x30000000, LENGTH = 256K
  D2S3  (rwx) : ORIGIN = 0x30040000, LENGTH = 32K
  D3    (rwx) : ORIGIN = 0x38000000, LENGTH = 64K
}
SECTIONS {
  .isr_vector : { KEEP(*(.isr_vector)) } > BOOT
  .boot       : { *(.boot*) } > BOOT
  INCLUDE beads/blob/services_section.ld
  .text       : { *(.text*) *(.rodata*) . = ALIGN(4); } > FLASH
  .blob_random PLAITS_BLOB_RANDOM_STATE (NOLOAD) :
    { KEEP(*(.data._ZN6stmlib6Random10rng_state_E)) } > DTCM
  .data       : { _sdata = .; *(.data*) . = ALIGN(4); _edata = .; } > DTCM AT > FLASH
  _sidata = LOADADDR(.data);
  .region ALIGN(LOADADDR(.data) + SIZEOF(.data), 4096) :
    { plaits_region_begin = .; KEEP(*(.region)) } > FLASH
  .bss (NOLOAD) : { _sbss = .; *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; } > DTCM
  .itcm_arena 0x20 (NOLOAD) : { *(.itcm_arena) } > ITCM
  .ramd1 (NOLOAD) : { *(.ramd1*) } > AXI
  .ramd2 (NOLOAD) : { *(.ramd2*) } > D2
  .cycles (NOLOAD) : { *(.cycles) } > D2S3
  .ramd3 (NOLOAD) : { *(.ramd3*) } > D3
  /DISCARD/   : { *(.init_array*) *(.fini_array*) *(.ctors*) *(.dtors*)
                  *(.ARM.exidx*) *(.ARM.extab*) *(.init) *(.fini) }
}
