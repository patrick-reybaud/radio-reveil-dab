/* Gestionnaires d'exceptions et d'interruptions */
#include <stdio.h>

#include "main.h"


void NMI_Handler(void)
{
}

/* Affiche le contexte de la faute sur la console puis s'arrête (LED rouge). */
void hard_fault_report(uint32_t *sp)
{
    printf("\nHARDFAULT pc=%08lx lr=%08lx psr=%08lx cfsr=%08lx hfsr=%08lx mmfar=%08lx bfar=%08lx\n",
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
