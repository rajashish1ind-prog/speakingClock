/*
 * * ntp_task.c
 * This acts as our smart local clock. Instead of hitting the network every single time
 * we press the button, it fetches the real time from the internet just once.
 * After that, it uses the system's own FreeRTOS tick counter to keep track of the time.
 */

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include "lwip/netif.h"
#include "lwip/ip_addr.h"
#include "../include/time_msg.h"
#include <stdio.h>

extern SemaphoreHandle_t time_request_sem;
extern QueueHandle_t     time_queue;
extern struct netif      gnetif;          
extern int ntp_get_time(time_msg *msg);   

void ntp_task(void *param)
{
    (void)param;
    time_msg base_time;
    uint32_t last_sync_tick = 0;
    int has_synced = 0;

    /* Give the network some time to get an IP address from the router */
    printf("[NTP] Waiting for DHCP...\r\n");
    int waited = 0;
    while (ip4_addr_isany_val(*netif_ip4_addr(&gnetif)))
    {
        vTaskDelay(pdMS_TO_TICKS(500));
        if (++waited > 20)
        {
            printf("[NTP] DHCP timeout – continuing without IP\r\n");
            break;
        }
    }

    if (!ip4_addr_isany_val(*netif_ip4_addr(&gnetif)))
        printf("[NTP] Network ready: %s\r\n", ip4addr_ntoa(netif_ip4_addr(&gnetif)));

    printf("[NTP] Ready – waiting for time requests\r\n");

    while (1)
    {
        /* Go to sleep until someone presses the 't' key */
        xSemaphoreTake(time_request_sem, portMAX_DELAY);

        /* Step 1: If we don't have the time yet, go ask Google's server for it */
        if (!has_synced)
        {
            printf("[NTP] Fetching time from NTP server...\r\n");
            if (ntp_get_time(&base_time))
            {
                /* Remember exactly when we got the time so we can count forward from here */
                last_sync_tick = xTaskGetTickCount();
                has_synced = 1;
                printf("[NTP] Network Sync Successful!\r\n");
            }
            else
            {
                printf("[NTP] NTP request failed – check network\r\n");
                continue; /* If the network is down, skip trying to speak */
            }
        }

        /* Step 2: Figure out the current time using our internal clock */
        if (has_synced)
        {
            /* Calculate how many real seconds have passed since our last internet sync */
            uint32_t current_tick = xTaskGetTickCount();
            uint32_t elapsed_secs = (current_tick - last_sync_tick) / configTICK_RATE_HZ;

            time_msg current_msg = base_time;

            /* Add the passed seconds to our base time and carry over the minutes and hours */
            uint32_t total_secs = current_msg.second + elapsed_secs;
            current_msg.second = total_secs % 60;
            
            uint32_t total_mins = current_msg.minute + (total_secs / 60);
            current_msg.minute = total_mins % 60;
            
            uint32_t total_hours = current_msg.hour + (total_mins / 60);
            current_msg.hour = total_hours % 24;

            printf("[NTP] Current Time: %02d:%02d:%02d IST\r\n",
                   current_msg.hour, current_msg.minute, current_msg.second);

            /* Pass the calculated time over to the speech task */
            if (xQueueSend(time_queue, &current_msg, pdMS_TO_TICKS(1000)) != pdTRUE)
                printf("[NTP] Queue full – speech task busy, try again\r\n");
        }
    }
}