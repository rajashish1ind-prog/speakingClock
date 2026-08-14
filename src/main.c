
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include "../include/time_msg.h"
#include <stdio.h>

/* These are our communication tools that let the different tasks talk to each other */
SemaphoreHandle_t time_request_sem;
QueueHandle_t     time_queue;

/* A quick list of the tasks we are going to create later */
void key_task(void *param);
void ntp_task(void *param);
void speech_task(void *param);

/* We borrow this function from our network setup file to get the internet ready */
extern void network_init(void);

/* ---- System Startup -------------------------------------------------- */
/* This just prints a friendly welcome message to the screen so we know it turned on. */
static void system_init(void)
{
    /* Because we are using an emulator, printing text to the screen works right out of the box */
    printf("\r\n=== Speaking Clock (QEMU mps2-an500) ===\r\n");
    printf("[MAIN] FreeRTOS %s\r\n", tskKERNEL_VERSION_NUMBER);
}

/* ---- Main Program ---------------------------------------------------- */
int main(void)
{
    system_init();

    /* Start setting up the internet connection. It is completely safe to do this 
     * now because it doesn't pause or freeze the system. */
    network_init();

    /* Set up our signaling flag (semaphore) and our mailbox (queue) */
    time_request_sem = xSemaphoreCreateBinary();
    configASSERT(time_request_sem != NULL);

    time_queue = xQueueCreate(1, sizeof(time_msg));
    configASSERT(time_queue != NULL);

    /* Hire our three main workers: the keyboard listener, the time fetcher, and the speaker */
    xTaskCreate(key_task,    "KEY",    256,  NULL, 1, NULL);
    xTaskCreate(ntp_task,    "NTP",    1024, NULL, 2, NULL);
    xTaskCreate(speech_task, "SPEECH", 512,  NULL, 1, NULL);

    printf("[MAIN] Starting FreeRTOS scheduler\r\n");
    vTaskStartScheduler();

    /* The system should run forever. If it ever reaches this line, something went horribly wrong! */
    printf("[MAIN] ERROR: scheduler returned!\r\n");
    while (1);
}

/* ---- Safety Net ------------------------------------------------------ */
/* This is a built-in alarm. If any of our tasks accidentally try to use 
 * more memory than they were assigned (a stack overflow), this catches it and stops the system safely. */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;
    printf("[PANIC] Stack overflow in task: %s\r\n", pcTaskName);
    taskDISABLE_INTERRUPTS();
    for (;;);
}
