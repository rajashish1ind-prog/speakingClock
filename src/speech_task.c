/*
 * speech_task.c
 * This task waits for a time message, converts it into English words,
 * and prints it in the required assignment format for TTS.
 */

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "../include/time_msg.h"
#include <stdio.h>
#include <string.h>

extern QueueHandle_t time_queue;

/* Arrays holding the English words for numbers */
static const char *ones[] = {
    "zero","one","two","three","four","five","six","seven","eight","nine",
    "ten","eleven","twelve","thirteen","fourteen","fifteen","sixteen",
    "seventeen","eighteen","nineteen"
};

static const char *tens_words[] = {
    "","","twenty","thirty","forty","fifty"
};

/* Convert number (0–59) to words */
static void num_to_words(int n, char *buf, int buflen)
{
    if (n < 0 || n > 59) {
        snprintf(buf, (size_t)buflen, "unknown");
        return;
    }

    if (n < 20) {
        snprintf(buf, (size_t)buflen, "%s", ones[n]);
    } else {
        int t = n / 10;
        int o = n % 10;

        if (o == 0)
            snprintf(buf, (size_t)buflen, "%s", tens_words[t]);
        else
            snprintf(buf, (size_t)buflen, "%s %s", tens_words[t], ones[o]);
    }
}

/* Build FINAL REQUIRED sentence (24-hour format WITH seconds) */
static void build_speech(const time_msg *msg, char *out, int outlen)
{
    char h_str[32], m_str[32], s_str[32];

    /* Convert all fields */
    num_to_words(msg->hour, h_str, sizeof(h_str));
    num_to_words(msg->minute, m_str, sizeof(m_str));
    num_to_words(msg->second, s_str, sizeof(s_str));

    /* REQUIRED FORMAT (as per assignment) */
    snprintf(out, (size_t)outlen,
        "the time is %s hours %s minutes and %s seconds",
        h_str, m_str, s_str);
}

/* Speech task */
void speech_task(void *param)
{
    (void)param;
    time_msg msg;
    char spoken[128];

    printf("[SPEECH] Task started - waiting for time\r\n");

    while (1)
    {
        if (xQueueReceive(time_queue, &msg, portMAX_DELAY) == pdTRUE)
        {
            build_speech(&msg, spoken, sizeof(spoken));

            printf("[TTS] %s\r\n", spoken);
            printf("[SPEECH] Done\r\n");
        }
    }
}
