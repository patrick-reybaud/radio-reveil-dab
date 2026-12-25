/* Radio-réveil — Cortex-M7, STM32H747XIH6
 *
 * Le M4 ne démarre pas (option BCM4 = 0) : le M7 dispose de la flash jusqu'aux deux
 * derniers secteurs de la banque 2, réservés au stockage des réglages (App/storage).
 * Le premier secteur (128 Kio) est celui du chargeur de démarrage (boot/), qui installe les
 * mises à jour reçues sans fil : l'application commence à 0x08020000 (App/bt/fw_stage.h).
 */
ENTRY(Reset_Handler)

_Min_Heap_Size  = 0x4000;   /* malloc de newlib (peu utilisé) */
_Min_Stack_Size = 0x2000;   /* pile principale (init + interruptions) */

MEMORY
{
  FLASH   (rx)  : ORIGIN = 0x08020000, LENGTH = 1664K
  STORAGE (r)   : ORIGIN = 0x081C0000, LENGTH = 256K
  DTCM    (xrw) : ORIGIN = 0x20000000, LENGTH = 128K
  ITCM    (xrw) : ORIGIN = 0x00000000, LENGTH = 64K
  RAM     (xrw) : ORIGIN = 0x24000000, LENGTH = 512K   /* AXI SRAM (D1) */
  RAM_D2  (xrw) : ORIGIN = 0x30000000, LENGTH = 288K   /* SRAM1-3, non cachable (MPU) : tampons DMA */
  RAM_D3  (xrw) : ORIGIN = 0x38000000, LENGTH = 64K
  BKPSRAM (rw)  : ORIGIN = 0x38800000, LENGTH = 4K
  SDRAM   (rw)  : ORIGIN = 0xD0000000, LENGTH = 32M
}

_estack = ORIGIN(DTCM) + LENGTH(DTCM);
__storage_start = ORIGIN(STORAGE);
__storage_size = LENGTH(STORAGE);

SECTIONS
{
  .isr_vector :
  {
    . = ALIGN(4);
    KEEP(*(.isr_vector))
    . = 0x400;            /* FW_INFO_OFFSET : carte d'identité de l'image */
    KEEP(*(.fw_info))
    . = ALIGN(4);
  } >FLASH

  .text :
  {
    . = ALIGN(4);
    *(.text)
    *(.text*)
    *(.glue_7)
    *(.glue_7t)
    *(.eh_frame)
    KEEP (*(.init))
    KEEP (*(.fini))
    . = ALIGN(4);
    _etext = .;
  } >FLASH

  .rodata :
  {
    . = ALIGN(4);
    *(.rodata)
    *(.rodata*)
    . = ALIGN(4);
  } >FLASH

  .ARM.extab (READONLY) : { *(.ARM.extab* .gnu.linkonce.armextab.*) } >FLASH
  .ARM (READONLY) :
  {
    __exidx_start = .;
    *(.ARM.exidx*)
    __exidx_end = .;
  } >FLASH

  .preinit_array (READONLY) :
  {
    PROVIDE_HIDDEN (__preinit_array_start = .);
    KEEP (*(.preinit_array*))
    PROVIDE_HIDDEN (__preinit_array_end = .);
  } >FLASH
  .init_array (READONLY) :
  {
    PROVIDE_HIDDEN (__init_array_start = .);
    KEEP (*(SORT(.init_array.*)))
    KEEP (*(.init_array*))
    PROVIDE_HIDDEN (__init_array_end = .);
  } >FLASH
  .fini_array (READONLY) :
  {
    PROVIDE_HIDDEN (__fini_array_start = .);
    KEEP (*(SORT(.fini_array.*)))
    KEEP (*(.fini_array*))
    PROVIDE_HIDDEN (__fini_array_end = .);
  } >FLASH

  /* Code critique copié en ITCM au démarrage (attribut __attribute__((section(".itcm")))) */
  _siitcm = LOADADDR(.itcm);
  .itcm :
  {
    . = ALIGN(4);
    _sitcm = .;
    *(.itcm)
    *(.itcm*)
    . = ALIGN(4);
    _eitcm = .;
  } >ITCM AT> FLASH

  /* Données rapides initialisées en DTCM (non accessibles aux DMA) */
  _sidtcm = LOADADDR(.dtcm_data);
  .dtcm_data :
  {
    . = ALIGN(4);
    _sdtcm = .;
    *(.dtcm_data)
    *(.dtcm_data*)
    . = ALIGN(4);
    _edtcm = .;
  } >DTCM AT> FLASH

  .dtcm_bss (NOLOAD) :
  {
    . = ALIGN(4);
    _sdtcm_bss = .;
    *(.dtcm)
    *(.dtcm*)
    . = ALIGN(4);
    _edtcm_bss = .;
  } >DTCM

  /* Tampon du journal (storage/journal.c) : ni chargé ni mis à zéro au démarrage, il garde d'un
   * redémarrage à l'autre les dernières traces, celles d'avant un arrêt sur erreur. En DTCM : le
   * chargeur de démarrage n'y touche pas, et ce qui s'y écrit n'attend pas dans le cache. */
  .journal_noinit (NOLOAD) :
  {
    . = ALIGN(4);
    *(.journal_noinit)
    *(.journal_noinit*)
    . = ALIGN(4);
  } >DTCM

  _sidata = LOADADDR(.data);
  .data :
  {
    . = ALIGN(4);
    _sdata = .;
    *(.data)
    *(.data*)
    . = ALIGN(4);
    _edata = .;
  } >RAM AT> FLASH
  /* Fin de l'image en flash : .data est la dernière section chargée. fwupdate.c s'en sert pour
   * sauvegarder la version en place. */
  __image_end = LOADADDR(.data) + SIZEOF(.data);

  . = ALIGN(4);
  .bss :
  {
    _sbss = .;
    __bss_start__ = _sbss;
    *(.bss)
    *(.bss*)
    *(COMMON)
    . = ALIGN(4);
    _ebss = .;
    __bss_end__ = _ebss;
  } >RAM

  ._user_heap :
  {
    . = ALIGN(8);
    PROVIDE ( end = . );
    PROVIDE ( _end = . );
    . = . + _Min_Heap_Size;
    . = ALIGN(8);
  } >RAM

  ._stack_check (NOLOAD) :
  {
    . = ALIGN(8);
    . = . + _Min_Stack_Size;
  } >DTCM

  /* Tampons DMA (SAI, USB) : SRAM D2, région non cachable */
  .dma_buffers (NOLOAD) :
  {
    . = ALIGN(32);
    *(.dma_buffers)
    *(.dma_buffers*)
    . = ALIGN(32);
  } >RAM_D2

  /* Grandes zones en SDRAM (écran, tas LVGL, différé), initialisées par le code */
  .sdram (NOLOAD) :
  {
    . = ALIGN(32);
    *(.sdram)
    *(.sdram*)
    . = ALIGN(32);
  } >SDRAM

  .bkpsram (NOLOAD) : { *(.bkpsram) } >BKPSRAM

  /DISCARD/ :
  {
    libc.a ( * )
    libm.a ( * )
    libgcc.a ( * )
  }

  .ARM.attributes 0 : { *(.ARM.attributes) }
}
