/*
 * * netif_qemu.c
 * This file acts as the "driver" for our virtual network card inside the QEMU emulator.
 * Without this, our microcontroller wouldn't know how to physically send or receive 
 * internet data. It handles the raw, low-level communication with the emulated network chip.
 */

#include "lwip/netif.h"
#include "lwip/etharp.h"
#include "lwip/pbuf.h"
#include "netif/ethernet.h"
#include "FreeRTOS.h"
#include "task.h"
#include <string.h>
#include <stdint.h>
#include <stdio.h>

/* This is the exact memory location where our virtual network chip lives. 
 * If we get this wrong, the whole system will immediately crash. */
#define LAN9118_BASE        0xA0000000UL   

/* ---- Memory Map ------------------------------------------------------ */
/* These are the specific "buttons and dials" (registers) inside the network 
 * chip that we can read from or write to in order to control it. */
#define RX_DATA_FIFO        (LAN9118_BASE + 0x00)
#define TX_DATA_FIFO        (LAN9118_BASE + 0x20)
#define RX_STATUS_FIFO      (LAN9118_BASE + 0x40)
#define RX_STATUS_FIFO_PEEK (LAN9118_BASE + 0x44)
#define TX_STATUS_FIFO      (LAN9118_BASE + 0x48)
#define TX_STATUS_FIFO_PEEK (LAN9118_BASE + 0x4C)
#define ID_REV              (LAN9118_BASE + 0x50)
#define IRQ_CFG             (LAN9118_BASE + 0x54)
#define INT_STS             (LAN9118_BASE + 0x58)
#define INT_EN              (LAN9118_BASE + 0x5C)
#define BYTE_TEST           (LAN9118_BASE + 0x64)
#define FIFO_INT            (LAN9118_BASE + 0x68)
#define RX_CFG              (LAN9118_BASE + 0x6C)
#define TX_CFG              (LAN9118_BASE + 0x70)
#define HW_CFG              (LAN9118_BASE + 0x74)
#define RX_DP_CTRL          (LAN9118_BASE + 0x78)
#define RX_FIFO_INF         (LAN9118_BASE + 0x7C)
#define TX_FIFO_INF         (LAN9118_BASE + 0x80)
#define PMT_CTRL            (LAN9118_BASE + 0x84)
#define GPIO_CFG            (LAN9118_BASE + 0x88)
#define FREE_RUN            (LAN9118_BASE + 0x9C)
#define MAC_CSR_CMD         (LAN9118_BASE + 0xA4)
#define MAC_CSR_DATA        (LAN9118_BASE + 0xA8)

/* Sub-settings for the MAC (Media Access Control) part of the chip */
#define MAC_CR              1
#define MAC_ADDRH           2
#define MAC_ADDRL           3

/* Specific switches (bits) to turn on features like resetting or enabling data lines */
#define HW_CFG_SRST         (1u << 0)
#define HW_CFG_MBO          (1u << 20)
#define TX_CFG_ON           (1u << 1)
#define MAC_CSR_BUSY        (1u << 31)
#define MAC_CSR_READ        (1u << 30)
#define MAC_CR_RXEN         (1u << 2)
#define MAC_CR_TXEN         (1u << 3)
#define TX_CMD_A_FIRST_SEG  (1u << 13)
#define TX_CMD_A_LAST_SEG   (1u << 12)
#define RX_STS_PKT_LEN_MASK  0x3FFF0000u
#define RX_STS_PKT_LEN_SHIFT 16
#define RX_STS_ES           (1u << 15)

/* A helper macro to make reading and writing to memory addresses easier */
#define REG32(addr)  ( *((volatile uint32_t *)(addr)) )

/* We assign a fake physical "MAC" address for our virtual network card. 
 * This acts like a unique phone number for the device on the local network. */
static uint8_t mac_addr[6] = { 0x52, 0x54, 0x00, 0x12, 0x34, 0x56 };

/* ---- Internal Settings Handlers -------------------------------------- */

/* The network chip has some hidden settings that take time to update. 
 * This function waits patiently until the chip is ready, then saves our setting. */
static void mac_csr_write(uint8_t reg, uint32_t val)
{
    int t;
    for (t = 10000; (REG32(MAC_CSR_CMD) & MAC_CSR_BUSY) && t > 0; t--);

    REG32(MAC_CSR_DATA) = val;
    REG32(MAC_CSR_CMD)  = MAC_CSR_BUSY | (uint32_t)reg;

    for (t = 10000; (REG32(MAC_CSR_CMD) & MAC_CSR_BUSY) && t > 0; t--);
}

/* Same as above, but for reading a hidden setting out of the chip. */
static uint32_t mac_csr_read(uint8_t reg)
{
    int t;
    for (t = 10000; (REG32(MAC_CSR_CMD) & MAC_CSR_BUSY) && t > 0; t--);

    REG32(MAC_CSR_CMD) = MAC_CSR_BUSY | MAC_CSR_READ | (uint32_t)reg;

    for (t = 10000; (REG32(MAC_CSR_CMD) & MAC_CSR_BUSY) && t > 0; t--);

    return REG32(MAC_CSR_DATA);
}

/* ---- Booting up the Hardware ----------------------------------------- */

/* This function completely resets the virtual network card and prepares it for work. */
static void lan9118_hw_init(void)
{
    uint32_t id = REG32(ID_REV);
    printf("[NIC] LAN9118 ID_REV = 0x%08lX\r\n", (unsigned long)id);

    /* Push the software reset button and wait for it to finish */
    REG32(HW_CFG) = HW_CFG_SRST;
    int t;
    for (t = 100000; (REG32(HW_CFG) & HW_CFG_SRST) && t > 0; t--);
    if (t <= 0)
        printf("[NIC] WARNING: soft reset timed out\r\n");

    /* This bit literally means "Must Be One" according to the datasheet */
    REG32(HW_CFG) = HW_CFG_MBO;

    /* Tell the chip what its MAC address (physical phone number) is */
    uint32_t mac_lo = ((uint32_t)mac_addr[0])        |
                      ((uint32_t)mac_addr[1] <<  8)   |
                      ((uint32_t)mac_addr[2] << 16)   |
                      ((uint32_t)mac_addr[3] << 24);
    uint32_t mac_hi = ((uint32_t)mac_addr[4])        |
                      ((uint32_t)mac_addr[5] <<  8);

    mac_csr_write(MAC_ADDRL, mac_lo);
    mac_csr_write(MAC_ADDRH, mac_hi);

    /* Open the gates so the chip is allowed to send and receive data */
    uint32_t cr = mac_csr_read(MAC_CR);
    cr |= MAC_CR_TXEN | MAC_CR_RXEN;
    mac_csr_write(MAC_CR, cr);

    /* Turn on the specific pathway for outgoing data */
    REG32(TX_CFG) = TX_CFG_ON;

    /* We don't use hardware alarms (interrupts) in this project.
     * Instead, we just manually check if data has arrived. */
    REG32(INT_STS) = 0xFFFFFFFFu;
    REG32(INT_EN)  = 0;

    printf("[NIC] LAN9118 ready, MAC %02X:%02X:%02X:%02X:%02X:%02X\r\n",
           mac_addr[0], mac_addr[1], mac_addr[2],
           mac_addr[3], mac_addr[4], mac_addr[5]);
}

/* ---- Sending Data (Transmitting) ------------------------------------- */

/* Whenever our system wants to send something to the internet (like asking for the time),
 * it hands the data to this function. This function pushes the data into the chip. */
static err_t low_level_output(struct netif *netif, struct pbuf *p)
{
    (void)netif;
    uint16_t total = p->tot_len;

    /* Make sure the chip's internal bucket isn't full before we pour data into it */
    uint32_t inf  = REG32(TX_FIFO_INF);
    uint32_t free_bytes = inf & 0xFFFFu;
    if (free_bytes < (uint32_t)(total + 16)) {
        printf("[NIC] TX FIFO full (%lu free, need %u)\r\n",
               (unsigned long)free_bytes, total + 16);
        return ERR_MEM;
    }

    /* Tell the chip we are starting a new package of data */
    REG32(TX_DATA_FIFO) = TX_CMD_A_FIRST_SEG | TX_CMD_A_LAST_SEG | total;
    REG32(TX_DATA_FIFO) = (uint32_t)total;

    /* Shovel the data into the chip, 4 bytes at a time */
    for (struct pbuf *q = p; q != NULL; q = q->next) {
        const uint8_t *ptr = (const uint8_t *)q->payload;
        uint16_t len = q->len;
        uint16_t i;
        for (i = 0; i + 3 < len; i += 4) {
            uint32_t w = (uint32_t)ptr[i]
                       | ((uint32_t)ptr[i+1] << 8)
                       | ((uint32_t)ptr[i+2] << 16)
                       | ((uint32_t)ptr[i+3] << 24);
            REG32(TX_DATA_FIFO) = w;
        }
        /* Handle any leftover pieces that didn't divide perfectly by 4 */
        if (i < len) {
            uint32_t w = 0;
            for (uint16_t j = 0; i + j < len; j++)
                w |= (uint32_t)ptr[i + j] << (j * 8);
            REG32(TX_DATA_FIFO) = w;
        }
    }
    return ERR_OK;
}

/* ---- Receiving Data -------------------------------------------------- */

/* This function peeks into the chip to see if the internet sent anything back.
 * If data is waiting, it scoops it up and brings it into our system. */
static struct pbuf *low_level_input(struct netif *netif)
{
    (void)netif;

    /* Check if there are any pending packages waiting for us */
    uint32_t inf = REG32(RX_FIFO_INF);
    if (((inf >> 16) & 0xFFu) == 0)
        return NULL;   /* Nope, nothing here */

    uint32_t rx_status = REG32(RX_STATUS_FIFO);

    /* If the package got damaged on the way, throw it away and flush the system */
    if (rx_status & RX_STS_ES) {
        REG32(RX_DP_CTRL) = 0x80000000u;
        int t;
        for (t = 10000; (REG32(RX_DP_CTRL) & 0x80000000u) && t > 0; t--);
        return NULL;
    }

    /* Figure out exactly how big the incoming package is */
    uint16_t pkt_len = (uint16_t)((rx_status & RX_STS_PKT_LEN_MASK)
                                  >> RX_STS_PKT_LEN_SHIFT);

    /* If the package is impossibly small or way too big, trash it */
    if (pkt_len < 14 || pkt_len > 1522) {
        REG32(RX_DP_CTRL) = 0x80000000u;
        int t;
        for (t = 10000; (REG32(RX_DP_CTRL) & 0x80000000u) && t > 0; t--);
        return NULL;
    }

    /* We chop off the last 4 bytes because it's just an error-checking code (CRC) */
    uint16_t data_len = pkt_len - 4;  

    /* Ask the system for some empty memory to store our new package */
    struct pbuf *p = pbuf_alloc(PBUF_RAW, data_len, PBUF_POOL);
    if (p == NULL) {
        REG32(RX_DP_CTRL) = 0x80000000u;
        int t;
        for (t = 10000; (REG32(RX_DP_CTRL) & 0x80000000u) && t > 0; t--);
        return NULL;
    }

    /* Carefully extract the data from the chip's memory into our own system memory */
    uint32_t words = (pkt_len + 3) / 4;
    uint32_t word_idx = 0;
    uint32_t cur_word = 0;
    uint8_t  byte_pos = 4;   

    for (struct pbuf *q = p; q != NULL; q = q->next) {
        uint8_t *ptr = (uint8_t *)q->payload;
        for (uint16_t i = 0; i < q->len; i++) {
            if (byte_pos >= 4) {
                if (word_idx < words) {
                    cur_word = REG32(RX_DATA_FIFO);
                    word_idx++;
                }
                byte_pos = 0;
            }
            ptr[i] = (uint8_t)(cur_word >> (byte_pos * 8));
            byte_pos++;
        }
    }
    /* Clean up any leftover bits sitting in the chip */
    while (word_idx < words) {
        (void)REG32(RX_DATA_FIFO);
        word_idx++;
    }

    return p;
}

/* ---- Background Listening Task --------------------------------------- */

/* This is a background worker whose only job is to ask the network chip 
 * "Did we get mail?" every 10 milliseconds. */
static void netif_rx_task(void *arg)
{
    struct netif *netif = (struct netif *)arg;
    while (1) {
        struct pbuf *p = low_level_input(netif);
        if (p != NULL) {
            /* Hand the mail over to the main system. If the system rejects it, delete it. */
            if (netif->input(p, netif) != ERR_OK)
                pbuf_free(p);
        }
        /* Nap for 10ms so we don't freeze the whole computer while waiting */
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

/* ---- Setup Connections ----------------------------------------------- */

/* This function acts as the bridge connecting our raw hardware to the 
 * higher-level internet software (lwIP). */
err_t qemu_netif_init(struct netif *netif)
{
    netif->hwaddr_len = 6;
    memcpy(netif->hwaddr, mac_addr, 6);
    netif->mtu        = 1500;
    netif->name[0]    = 'e';
    netif->name[1]    = '0';
    
    /* Tell the system that this network card is capable of broadcasting 
     * and is actively plugged in. */
    netif->flags      = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP
                      | NETIF_FLAG_LINK_UP;
    
    netif->output     = etharp_output;
    netif->linkoutput = low_level_output;

    /* Wake up the physical hardware */
    lan9118_hw_init();

    /* Create the background worker that listens for incoming messages */
    xTaskCreate(netif_rx_task, "NICRX", 512, (void *)netif, 4, NULL);

    return ERR_OK;
}