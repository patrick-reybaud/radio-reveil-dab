/* Gestionnaires d'exceptions et d'interruptions */
#include <stdio.h>

#include "log.h"
#include "main.h"


void storage_fault(void);    /* App/storage/storage_flash.c */

void NMI_Handler(void)
{
    storage_fault();    /* ne revient pas si la faute vient de la lecture des réglages */
}

/* Note le contexte de la faute, sur la console et dans le journal, puis redémarre (Error_Handler).
 * `pc` est l'adresse de l'instruction fautive, `lr` celle d'où venait l'appel : à chercher dans le
 * fichier .map ou .elf de cette version. */
void hard_fault_report(uint32_t *sp)
{
    /* Mot de flash à moitié écrit dans le journal des réglages : noté, puis redémarrage. À faire
     * avant tout le reste, sans quoi la carte redémarrerait sans fin sur la même lecture. */
    storage_fault();
    LOGE("faute", "arrêt sur faute : pc=%08lx lr=%08lx psr=%08lx cfsr=%08lx hfsr=%08lx mmfar=%08lx bfar=%08lx",
         (unsigned long)sp[6], (unsigned long)sp[5], (unsigned long)sp[7], (unsigned long)SCB->CFSR,
         (unsigned long)SCB->HFSR, (unsigned long)SCB->MMFAR, (unsigned long)SCB->BFAR);
    Error_Handler();
}

__attribute__((naked)) void HardFault_Handler(void)
{
    __asm volatile("tst lr, #4\n"
                   "ite eq\n"
                   "mrseq r0, msp\n"
                   "mrsne r0, psp\n"
                   "b hard_fault_report\n");
}

void MemManage_Handler(void) __attribute__((alias("HardFault_Handler")));
void BusFault_Handler(void) __attribute__((alias("HardFault_Handler")));
void UsageFault_Handler(void) __attribute__((alias("HardFault_Handler")));

void DebugMon_Handler(void)
{
}
