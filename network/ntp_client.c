/*
 * * ntp_client.c
 * This file handles the internet connection to Google's time server using a protocol called UDP.
 * We keep the connection open so our emulator (QEMU) doesn't get confused, and we add our 
 * system's tick count into the messages so campus firewalls don't block us for sending the 
 * exact same request twice (which they might think is a "replay attack").
 */

#include "lwip/api.h"
#include "lwip/ip_addr.h"
#include "lwip/netbuf.h"
#include "FreeRTOS.h"
#include "task.h"
#include "../include/time_msg.h"
#include <string.h>
#include <stdio.h>

/* We use the direct IP address for time4.google.com to keep things simple 
 * and avoid needing to translate a web address into an IP (DNS lookup) */
#define NTP_SERVER_IP0  216
#define NTP_SERVER_IP1  239
#define NTP_SERVER_IP2  35
#define NTP_SERVER_IP3  4

/* Standard settings for the Network Time Protocol */
#define NTP_PORT        123
#define NTP_PACKET_SIZE 48

/* Math constants needed to convert the network's time format into standard UNIX time, 
 * and then shift it to match Indian Standard Time (IST) */
#define NTP_TO_UNIX_OFFSET  2208988800UL
#define IST_OFFSET_SEC      19800UL
#define NTP_RECV_TIMEOUT_MS 5000

/* We keep this network connection open globally so our virtual router doesn't drop us */
static struct netconn *ntp_conn = NULL;

int ntp_get_time(time_msg *msg)
{
    struct netbuf  *send_buf;
    struct netbuf  *recv_buf;
    err_t           err;

    /* Create the 48-byte request package required to ask for the time */
    uint8_t pkt[NTP_PACKET_SIZE];
    memset(pkt, 0, sizeof(pkt));
    pkt[0] = 0x23;

    /* Add a unique timestamp (our system ticks) into the package.
     * This makes every single request look slightly different, preventing
     * strict network firewalls from dropping our messages. */
    uint32_t ticks = xTaskGetTickCount();
    pkt[40] = (uint8_t)((ticks >> 24) & 0xFF);
    pkt[41] = (uint8_t)((ticks >> 16) & 0xFF);
    pkt[42] = (uint8_t)((ticks >> 8)  & 0xFF);
    pkt[43] = (uint8_t)(ticks & 0xFF);

    /* Only set up the network connection if we haven't created it yet */
    if (ntp_conn == NULL) {
        ntp_conn = netconn_new(NETCONN_UDP);
        if (ntp_conn == NULL) {
            printf("[NTP_CLIENT] Failed to create netconn\r\n");
            return 0;
        }

        ip_addr_t server;
        IP4_ADDR(&server, NTP_SERVER_IP0, NTP_SERVER_IP1, NTP_SERVER_IP2, NTP_SERVER_IP3);

        err = netconn_connect(ntp_conn, &server, NTP_PORT);
        if (err != ERR_OK) {
            printf("[NTP_CLIENT] netconn_connect failed: %d\r\n", err);
            netconn_delete(ntp_conn);
            ntp_conn = NULL;
            return 0;
        }
        /* Tell the system to give up if the server doesn't reply within 5 seconds */
        netconn_set_recvtimeout(ntp_conn, NTP_RECV_TIMEOUT_MS);
    }

    /* Prepare our data package to be sent out over the internet */
    send_buf = netbuf_new();
    if (send_buf == NULL) {
        printf("[NTP_CLIENT] netbuf_new failed\r\n");
        return 0;
    }

    err = netbuf_ref(send_buf, pkt, NTP_PACKET_SIZE);
    if (err != ERR_OK) {
        netbuf_delete(send_buf);
        return 0;
    }

    err = netconn_send(ntp_conn, send_buf);
    netbuf_delete(send_buf);

    if (err != ERR_OK) {
        printf("[NTP_CLIENT] send failed: %d\r\n", err);
        return 0;
    }

    /* Sit patiently and wait for the server to reply with the time */
    err = netconn_recv(ntp_conn, &recv_buf);

    if (err != ERR_OK) {
        printf("[NTP_CLIENT] recv failed: %d (timeout or unreachable)\r\n", err);
        /* If the connection totally breaks, we delete it so we can start fresh next time */
        netconn_delete(ntp_conn);
        ntp_conn = NULL;
        return 0;
    }

    /* Open up the response and read the timestamp from the specific spot inside the package */
    int success = 0;
    uint8_t *data = (uint8_t *)recv_buf->ptr->payload;
    uint16_t len  = recv_buf->ptr->len;

    /* Make sure the server didn't send us a broken or incomplete package */
    if (len >= NTP_PACKET_SIZE) {
        uint32_t secs = ((uint32_t)data[40] << 24)
                      | ((uint32_t)data[41] << 16)
                      | ((uint32_t)data[42] <<  8)
                      |  (uint32_t)data[43];

        if (secs < NTP_TO_UNIX_OFFSET) {
            printf("[NTP_CLIENT] Invalid timestamp (too small)\r\n");
        } else {
            /* Do the math to turn the raw network time into standard hours, minutes, and seconds */
            uint32_t unix_secs = secs - NTP_TO_UNIX_OFFSET;
            uint32_t ist_secs  = unix_secs + IST_OFFSET_SEC;

            msg->second = (int)(ist_secs % 60);
            ist_secs   /= 60;
            msg->minute = (int)(ist_secs % 60);
            ist_secs   /= 60;
            msg->hour   = (int)(ist_secs % 24);

            success = 1;
        }
    } else {
        printf("[NTP_CLIENT] Response too short: %u bytes\r\n", len);
    }

    netbuf_delete(recv_buf);
    return success;
}