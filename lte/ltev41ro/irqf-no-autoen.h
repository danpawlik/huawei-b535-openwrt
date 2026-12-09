/* Isolated stand-in for the v41 header gap. Same value as
 * root-nand-packet86 include/linux/interrupt.h. v41 request_irq does not
 * honor this bit until kernel/irq/manage.c is patched. See
 * isolated-irqf-no-autoen.patch.
 */
#ifndef IRQF_NO_AUTOEN
#define IRQF_NO_AUTOEN 0x00080000
#endif
