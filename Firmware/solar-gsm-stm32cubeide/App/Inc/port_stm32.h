#ifndef PORT_STM32_H
#define PORT_STM32_H
void port_init(void);           /* once, after the clocks are up */
void port_gsm_uart_irq(void);   /* from USART2_IRQHandler        */
#endif
