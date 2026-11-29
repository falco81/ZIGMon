/* ZIGMon radio - linker script for an EFR32MG26 application behind the Gecko bootloader.
 * Modelled on the Simplicity SDK's platform/common/toolchain/cortexm/gcc/s2/linkerfile.ld.jinja
 * as SLC renders it for an xG26 with bootloader_interface:
 *   - the bootloader owns the first 24 KB of flash (bootloader_size 24576 for Series 2,
 *     platform/bootloader/component/bootloader_interface_s2.slcc): the application starts at 0x08006000;
 *   - the first 4 bytes of RAM are the bootloader's reset-cause word (BOOTLOADER_RESET_REGION);
 *   - nothing is placed in the top of flash (the Zigbee firmware's NVM3 lives there and is left alone).
 * We use at most 512 KB of flash: a size check, far below the 3200 KB part. */
MEMORY
{
  FLASH (rx)  : ORIGIN = 0x08006000, LENGTH = 0x80000
  RAM   (rwx) : ORIGIN = 0x20000004, LENGTH = 0x7FFFC
}

ENTRY(Reset_Handler)

SECTIONS
{
  .vectors :
  {
    KEEP(*(.vectors))
    __Vectors_End = .;
    __Vectors_Size = __Vectors_End - __Vectors;
  } > FLASH

  .text :
  {
    *(.text*)
    *(text_*)
    KEEP(*(.init))
    KEEP(*(.fini))
    *(.rodata*)
    *(.eh_frame*)
    . = ALIGN(4);
  } > FLASH

  .ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) } > FLASH
  __exidx_start = .;
  .ARM.exidx : { *(.ARM.exidx* .gnu.linkonce.armexidx.*) } > FLASH
  __exidx_end = .;

  .stack (NOLOAD) :
  {
    . = ALIGN(8);
    __StackLimit = .;
    . = . + 0x2000;
    . = ALIGN(8);
    __StackTop = .;
    PROVIDE(__stack = __StackTop);
  } > RAM

  .bss (NOLOAD) :
  {
    . = ALIGN(4);
    __bss_start__ = .;
    *(.bss*)
    *(COMMON)
    . = ALIGN(4);
    __bss_end__ = .;
  } > RAM

  text_application_ram : ALIGN(4)
  {
    __vma_ramfuncs_start__ = .;
    __ramfuncs_start__ = .;
    *(text_application_ram)
    . = ALIGN(4);
    __vma_ramfuncs_end__ = .;
    __ramfuncs_end__ = .;
  } > RAM AT > FLASH
  __lma_ramfuncs_start__ = LOADADDR(text_application_ram);
  __lma_ramfuncs_end__ = LOADADDR(text_application_ram) + SIZEOF(text_application_ram);

  .data : ALIGN(4)
  {
    __etext = LOADADDR(.data);
    __data_start__ = .;
    *(vtable)
    *(.data*)
    . = ALIGN(4);
    PROVIDE_HIDDEN(__preinit_array_start = .);
    KEEP(*(.preinit_array))
    PROVIDE_HIDDEN(__preinit_array_end = .);
    PROVIDE_HIDDEN(__init_array_start = .);
    KEEP(*(SORT(.init_array.*)))
    KEEP(*(.init_array))
    PROVIDE_HIDDEN(__init_array_end = .);
    PROVIDE_HIDDEN(__fini_array_start = .);
    KEEP(*(.fini_array))
    PROVIDE_HIDDEN(__fini_array_end = .);
    . = ALIGN(4);
    __data_end__ = .;
  } > RAM AT > FLASH

  .heap (NOLOAD) :
  {
    . = ALIGN(8);
    __HeapBase = .;
    __end__ = .;
    end = __end__;
    _end = __end__;
    . = ORIGIN(RAM) + LENGTH(RAM);
    __HeapLimit = .;
  } > RAM

  __image_end__ = LOADADDR(.data) + SIZEOF(.data);
  ASSERT(__image_end__ <= ORIGIN(FLASH) + LENGTH(FLASH), "the image does not fit the flash region")
}
