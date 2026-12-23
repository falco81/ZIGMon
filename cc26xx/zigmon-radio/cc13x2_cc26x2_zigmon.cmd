/*
 * ZIGMon radio (TI CC2652P): the TI Arm Clang linker command file - the SDK's cc13x2r1f3.cmd (352 KB flash, 80 KB
 * SRAM) with the NoRTOS start-up's entry and vector table, a stack and a small heap. The CCFG goes to the flash's last
 * 88 bytes (.ccfg, HIGH: 0x57FA8), where the ROM bootloader reads it.
 */
--retain=g_pfnVectors
--entry_point resetISR
--stack_size=2048
--heap_size=1024
--diag_suppress=10063,16011,16012

#define FLASH_BASE              0x0
#define FLASH_SIZE              0x58000
#define RAM_BASE                0x20000000
#define RAM_SIZE                0x14000
#define GPRAM_BASE              0x11000000
#define GPRAM_SIZE              0x2000

MEMORY
{
    FLASH (RX) : origin = FLASH_BASE, length = FLASH_SIZE
    SRAM (RWX) : origin = RAM_BASE, length = RAM_SIZE
    GPRAM (RWX): origin = GPRAM_BASE, length = GPRAM_SIZE
}

SECTIONS
{
    .resetVecs      :   > FLASH_BASE
    .text           :   > FLASH, END(zr_text_end)
    .const          :   > FLASH, END(zr_const_end)
    .constdata      :   > FLASH
    .rodata         :   > FLASH
    .binit          :   > FLASH
    .cinit          :   > FLASH, END(zr_cinit_end)
    .pinit          :   > FLASH
    .init_array     :   > FLASH
    .emb_text       :   > FLASH
    .ccfg           :   > FLASH (HIGH)

    .ramVecs        :   > SRAM, type = NOLOAD, ALIGN(256)
    .data           :   > SRAM
    .bss            :   > SRAM, END(zr_bss_end)
    .sysmem         :   > SRAM, END(zr_sysmem_end)
    .nonretenvar    :   > SRAM
    .TI.noinit      :   > SRAM
    .stack          :   > SRAM (HIGH)
}
