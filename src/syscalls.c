/*
 * * syscalls.c
 * This file acts as a bridge between standard C library functions and our raw hardware.
 * Since we are running on a bare microcontroller (no Windows or Linux), standard 
 * functions don't know how to work by default. This file tells functions like printf() 
 * exactly how to send text out to our specific serial port so we can read it on the screen.
 */

#include <sys/stat.h>
#include <sys/types.h>
#include <stdint.h>
#include <errno.h>

/* These are the specific memory addresses where our microcontroller's 
 * serial communication (UART) hardware lives. */
#define UART0_BASE   0x40004000UL
#define UART0_DATA   (*(volatile uint32_t *)(UART0_BASE + 0x000U))
#define UART0_STATE  (*(volatile uint32_t *)(UART0_BASE + 0x004U))
#define UART0_CTRL   (*(volatile uint32_t *)(UART0_BASE + 0x008U))

/* Switches to tell us if the hardware is busy or if we can send data */
#define UART_TXBF    (1u << 0)   
#define UART_TXEN    (1u << 0)   

/* Simply turns on the transmitting (sending) part of our serial port. */
static void uart_tx_enable(void)
{
    UART0_CTRL |= UART_TXEN;
}

/* This function takes exactly one letter and pushes it out to the console.
 * It waits patiently in a loop if the hardware is currently busy sending something else. */
static void uart_putchar(char c)
{
    while (UART0_STATE & UART_TXBF);   
    UART0_DATA = (uint32_t)(uint8_t)c;
}

/* The magic behind printf(). Whenever we use printf in our project, the C library 
 * bundles up the text and sends it here. We then push it letter by letter to the screen. */
int _write(int fd, const char *buf, int len)
{
    (void)fd;
    uart_tx_enable();
    for (int i = 0; i < len; i++) {
        uart_putchar(buf[i]);
    }
    return len;
}

/* We don't use standard scanf() or read() in this project because our 
 * key_task.c file handles keyboard inputs directly. So, we just leave this empty. */
int _read(int fd, char *buf, int len)
{
    (void)fd; (void)buf; (void)len;
    return -1;
}

/* ---- Dummy Functions ---------------------------------------------------- */
/* The standard C library expects a bunch of operating system features to exist 
 * (like closing files, checking processes, etc.). Since we don't have an OS, 
 * we just provide these empty "dummy" functions to keep the compiler happy and prevent errors. */
int _close(int fd)   { (void)fd; return -1; }

int _fstat(int fd, struct stat *st)
{
    (void)fd;
    st->st_mode = S_IFCHR;
    return 0;
}

int _isatty(int fd)  { (void)fd; return 1; }
int _lseek(int fd, int ptr, int dir) { (void)fd; (void)ptr; (void)dir; return 0; }
void _exit(int code) { (void)code; while (1); }
int _getpid(void)    { return 1; }
int _kill(int pid, int sig) { (void)pid; (void)sig; errno = EINVAL; return -1; }

/* This function helps standard C functions grab chunks of RAM (like when using malloc).
 * Even though FreeRTOS handles most of our memory behind the scenes, the compiler 
 * still needs this here just in case. */
void *_sbrk(int incr)
{
    extern char __HeapBase;
    extern char __HeapLimit;
    static char *heap_end = &__HeapBase;
    char *prev = heap_end;
    
    /* Make sure we don't accidentally ask for more memory than the board actually has */
    if (heap_end + incr > &__HeapLimit) {
        errno = ENOMEM;
        return (void *)-1;
    }
    heap_end += incr;
    return prev;
}