/*
 * * key_task.c
 * This file handles our user input. It checks the serial port every 100 milliseconds
 * to see if someone pressed a key. It does this without blocking the rest of the system.
 * If it sees a 't' or 'T', it tells the NTP task to get the time.
 */

#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include <stdint.h>
#include <stdio.h>

extern SemaphoreHandle_t time_request_sem;

/* Memory addresses for the UART hardware on our specific board */
#define UART0_BASE       0x40004000UL
#define UART0_DATA       ( *(volatile uint32_t *)(UART0_BASE + 0x00) )
#define UART0_STATE      ( *(volatile uint32_t *)(UART0_BASE + 0x04) )
#define UART0_CTRL       ( *(volatile uint32_t *)(UART0_BASE + 0x08) )

/* Bit masks to turn on the transmitter/receiver and check if data is ready */
#define UART_CTRL_TX_EN  (1u << 0)
#define UART_CTRL_RX_EN  (1u << 1)
#define UART_STATE_TX_BF (1u << 0)   
#define UART_STATE_RX_BF (1u << 1)   

/* Turn on the serial port so we can send and receive characters */
static void uart_init(void)
{
    UART0_CTRL = UART_CTRL_TX_EN | UART_CTRL_RX_EN;
}

/* Try to grab a character from the serial port, return -1 if it's empty */
static int uart_getchar_nb(void)
{
    if (UART0_STATE & UART_STATE_RX_BF)
        return (int)(UART0_DATA & 0xFFu);
    return -1;
}

/* Main loop for checking keyboard presses */
void key_task(void *param)
{
    (void)param;
    uart_init();
    printf("[KEY] Task started – press 't' to get current IST time\r\n");

    /* Keep checking forever */
    while (1)
    {
        int c = uart_getchar_nb();
        
        /* If the user hit 't', wake up the NTP task by giving it the semaphore */
        if (c == 't' || c == 'T')
        {
            printf("[KEY] Time request received\r\n");
            xSemaphoreGive(time_request_sem);
        }
        
        /* Take a quick 100ms nap so other tasks can run. This prevents us from hogging the CPU. */
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}