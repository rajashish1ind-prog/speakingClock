/*
 * * lwip_init.c
 * This file handles setting up the internet connection for our project.
 * It prepares the network and asks the router for an IP address automatically (DHCP).
 * * Note: We set this up BEFORE the main FreeRTOS system starts running. 
 * Because the system isn't fully awake yet, we cannot use any delay or sleep 
 * commands here, otherwise the program will crash.
 */

#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/dhcp.h"
#include "lwip/tcpip.h"
#include "lwip/ip_addr.h"
#include "netif/etharp.h"
#include <stdio.h>

/* This is our global network interface (like a virtual network card) */
struct netif gnetif;

/* A special function to connect our network to the QEMU emulator */
extern err_t qemu_netif_init(struct netif *netif);

/* This function prepares the network settings when the device turns on */
void network_init(void)
{
    ip4_addr_t ipaddr, netmask, gw;

    /* We start with 0.0.0.0 for our IP details because we want the 
     * router to assign us real ones automatically later. */
    IP4_ADDR(&ipaddr,  0, 0, 0, 0);
    IP4_ADDR(&netmask, 0, 0, 0, 0);
    IP4_ADDR(&gw,      0, 0, 0, 0);

    /* Start the background internet task. This is safe to run early because 
     * it just prepares things without stopping or pausing the system. */
    tcpip_init(NULL, NULL);

    /* Add our virtual network card to the system and link it up */
    netif_add(&gnetif, &ipaddr, &netmask, &gw,
              NULL, qemu_netif_init, tcpip_input);

    /* Tell the system to use this as our main internet connection and turn it on */
    netif_set_default(&gnetif);
    netif_set_up(&gnetif);
    
    /* Start asking the router for an IP address in the background */
    dhcp_start(&gnetif);   

    printf("[LWIP] DHCP started – NTP task will wait for IP after scheduler\r\n");
}