/*
 * * sys_arch.c
 * This file acts as a translator between our internet software (lwIP) and our 
 * operating system (FreeRTOS). Since lwIP doesn't know what OS it is running on,
 * it asks for generic things like "create a lock" or "start a task." This file
 * translates those generic requests into the specific FreeRTOS commands.
 */

#include "lwip/sys.h"
#include "lwip/opt.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "queue.h"

/* ---- Random Number Generator ----------------------------------------- */
/* The network uses random numbers to pick internet ports securely. 
 * This is a simple mathematical formula to generate a random-looking number. */
unsigned int lwip_rand_func(void)
{
    static unsigned int seed = 123456789u;
    seed = seed * 1664525u + 1013904223u;   /* Numerical Recipes LCG */
    return seed;
}

/* ---- System Time ----------------------------------------------------- */
/* Tells the network stack exactly what time it is in milliseconds. 
 * It figures this out by counting how many system "ticks" have happened. */
u32_t sys_now(void)
{
    return (u32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

/* ---- Setup ----------------------------------------------------------- */
/* We don't need any special setup for this translator file, so it's left empty. */
void sys_init(void) { /* nothing */ }

/* ---- Mutexes (Locks) ------------------------------------------------- */
/* A mutex is like a key to a room. If two tasks try to use the same network
 * resource at the exact same time, things will crash. A mutex ensures only
 * one task can use it at a time. */

/* Creates a new lock */
err_t sys_mutex_new(sys_mutex_t *m)
{
    *m = xSemaphoreCreateMutex();
    return (*m != NULL) ? ERR_OK : ERR_MEM;
}

/* Waits patiently to grab the lock. Blocks other tasks until it gets it. */
void sys_mutex_lock(sys_mutex_t *m)
{
    xSemaphoreTake(*m, portMAX_DELAY);
}

/* Gives the lock back so other tasks can use the room. */
void sys_mutex_unlock(sys_mutex_t *m)
{
    xSemaphoreGive(*m);
}

/* Destroys the lock when we are completely done with it. */
void sys_mutex_free(sys_mutex_t *m)
{
    vSemaphoreDelete(*m);
}

/* Checks if the lock actually exists right now. */
int sys_mutex_valid(sys_mutex_t *m)        { return (*m != NULL); }

/* Wipes the lock reference. */
void sys_mutex_set_invalid(sys_mutex_t *m) { *m = NULL; }

/* ---- Semaphores (Signals) -------------------------------------------- */
/* Semaphores are used for signaling. It's like one task waving a flag 
 * to tell another sleeping task, "Hey, wake up! New network data arrived!" */

/* Creates a new signaling flag */
err_t sys_sem_new(sys_sem_t *s, u8_t count)
{
    *s = xSemaphoreCreateCounting(0x7FFFFFFF, (UBaseType_t)count);
    if (*s == NULL)
    {
        *s = xSemaphoreCreateBinary();
        if (*s == NULL) return ERR_MEM;
        if (count > 0) xSemaphoreGive(*s);
    }
    return ERR_OK;
}

/* Waits for another task to wave the flag. If it takes too long (timeout), 
 * it gives up and returns an error. */
u32_t sys_arch_sem_wait(sys_sem_t *s, u32_t timeout_ms)
{
    TickType_t t0 = xTaskGetTickCount();
    TickType_t ticks = (timeout_ms == 0)
                       ? portMAX_DELAY
                       : pdMS_TO_TICKS(timeout_ms);

    if (xSemaphoreTake(*s, ticks) == pdTRUE)
    {
        /* Calculate exactly how long we waited in milliseconds */
        u32_t elapsed = (u32_t)((xTaskGetTickCount() - t0) * portTICK_PERIOD_MS);
        return elapsed;
    }
    return SYS_ARCH_TIMEOUT;
}

/* Waves the flag to signal that an event has happened. */
void sys_sem_signal(sys_sem_t *s)          { xSemaphoreGive(*s); }
void sys_sem_free(sys_sem_t *s)            { vSemaphoreDelete(*s); }
int  sys_sem_valid(sys_sem_t *s)           { return (*s != NULL); }
void sys_sem_set_invalid(sys_sem_t *s)     { *s = NULL; }

/* ---- Mailboxes (Message Queues) -------------------------------------- */
/* Mailboxes act like a post office. One task can package up some network 
 * data and drop it in the mailbox, and another task can come pick it up later. */

/* Builds a new mailbox that can hold a specific number of messages. */
err_t sys_mbox_new(sys_mbox_t *mb, int size)
{
    *mb = xQueueCreate((UBaseType_t)size, sizeof(void *));
    return (*mb != NULL) ? ERR_OK : ERR_MEM;
}

/* Drops a message in the mailbox. If the box is full, it waits until there is space. */
void sys_mbox_post(sys_mbox_t *mb, void *msg)
{
    xQueueSend(*mb, &msg, portMAX_DELAY);
}

/* Tries to drop a message, but if the box is full, it immediately walks away (no waiting). */
err_t sys_mbox_trypost(sys_mbox_t *mb, void *msg)
{
    return (xQueueSend(*mb, &msg, 0) == pdTRUE) ? ERR_OK : ERR_MEM;
}

/* A special, ultra-fast version of drop-off used only during hardware interrupts. */
err_t sys_mbox_trypost_fromisr(sys_mbox_t *mb, void *msg)
{
    BaseType_t woken = pdFALSE;
    err_t e = (xQueueSendFromISR(*mb, &msg, &woken) == pdTRUE)
              ? ERR_OK : ERR_MEM;
    portYIELD_FROM_ISR(woken);
    return e;
}

/* Checks the mailbox for new messages. Will wait patiently if it's currently empty. */
u32_t sys_arch_mbox_fetch(sys_mbox_t *mb, void **msg, u32_t timeout_ms)
{
    void *dummy;
    if (!msg) msg = &dummy;

    TickType_t t0    = xTaskGetTickCount();
    TickType_t ticks = (timeout_ms == 0)
                       ? portMAX_DELAY
                       : pdMS_TO_TICKS(timeout_ms);

    if (xQueueReceive(*mb, msg, ticks) == pdTRUE)
    {
        /* Tell the system how many milliseconds we spent waiting for mail */
        u32_t elapsed = (u32_t)((xTaskGetTickCount() - t0) * portTICK_PERIOD_MS);
        return elapsed;
    }
    return SYS_ARCH_TIMEOUT;
}

/* Quickly peeks into the mailbox. If there's no mail, it returns an empty status immediately. */
u32_t sys_arch_mbox_tryfetch(sys_mbox_t *mb, void **msg)
{
    void *dummy;
    if (!msg) msg = &dummy;
    return (xQueueReceive(*mb, msg, 0) == pdTRUE) ? 0 : SYS_MBOX_EMPTY;
}

void sys_mbox_free(sys_mbox_t *mb)            { vQueueDelete(*mb); }
int  sys_mbox_valid(sys_mbox_t *mb)           { return (*mb != NULL); }
void sys_mbox_set_invalid(sys_mbox_t *mb)     { *mb = NULL; }

/* ---- Threads (Tasks) ------------------------------------------------- */
/* Translates a generic request to "start a thread" into the FreeRTOS 
 * command to spawn a new background task. */
sys_thread_t sys_thread_new(const char *name, lwip_thread_fn fn,
                             void *arg, int stacksize, int prio)
{
    TaskHandle_t h = NULL;
    xTaskCreate(fn, name, (uint16_t)stacksize, arg, (UBaseType_t)prio, &h);
    return h;
}

/* ---- Critical Sections ----------------------------------------------- */
/* Sometimes the network stack needs to do math or move data that is so important 
 * it cannot be interrupted. This puts up a "Do Not Disturb" sign for the whole processor. */
sys_prot_t sys_arch_protect(void)
{
    taskENTER_CRITICAL();
    return 0;
}

/* Takes down the "Do Not Disturb" sign so the system can go back to normal. */
void sys_arch_unprotect(sys_prot_t p)
{
    (void)p;
    taskEXIT_CRITICAL();
}