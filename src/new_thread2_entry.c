#include "new_thread2.h"
#include "w800_wifi.h"
#include <string.h>

#define WIFI_TASK_STACK_WORDS   1024U   /* 1024 words = 4096 bytes */

/* 与 cloud_server server.js 中 TCP 监听端口一致（默认 8080） */
#define SERVER_IP   "47.95.179.158"
#define SERVER_PORT 8080

/* 保存连接参数，断线后重连 TCP 使用 */
static wifi_connect_info_t s_server_conn;
/* 每约 15s 额外发 HEARTBEAT，刷新云端 lastSeen（防止仅 VITALS 未到达时被判离线） */
static uint8_t s_cloud_hb_counter;

/* ------------------------------------------------------------------ */
/*  WiFi task stack and TCB (static allocation)                       */
/* ------------------------------------------------------------------ */
static StackType_t  s_wifi_stack[WIFI_TASK_STACK_WORDS];
static StaticTask_t s_wifi_tcb;

/* ------------------------------------------------------------------ */
/*  WiFi task entry                                                  */
/* ------------------------------------------------------------------ */
static void wifi_task_entry(void *pvParameters)
{
    (void)pvParameters;
    
    /* Get WiFi device instance */
    W800Device_t *pW800 = w800_get_device();
    if (pW800 == NULL)
    {
        printf("[WiFi] Failed to get device!\r\n");
        vTaskDelete(NULL);
        return;
    }
    
    /* Initialize WiFi module */
    printf("[WiFi] Initializing W800 module...\r\n");
    if (pW800->init(pW800) != W800_OK)
    {
        printf("[WiFi] Init failed!\r\n");
        vTaskDelete(NULL);
        return;
    }
    printf("[WiFi] W800 initialized successfully!\r\n");
    
    /* Set STA mode */
    printf("[WiFi] Setting STA mode...\r\n");
    if (pW800->set_mode(pW800, WIFI_MODE_STA) != W800_OK)
    {
        printf("[WiFi] Set mode failed!\r\n");
    }

    /* Clear residual data after setting mode */
    vTaskDelay(pdMS_TO_TICKS(200));
    uart6_rx_flush();

    /* Enable DHCP */
    printf("[WiFi] Enabling DHCP...\r\n");
    if (pW800->enable_dhcp(pW800) != W800_OK)
    {
        printf("[WiFi] Enable DHCP failed!\r\n");
    }

    /* Clear residual data after enabling DHCP */
    vTaskDelay(pdMS_TO_TICKS(200));
    uart6_rx_flush();
    
    /* Connect to WiFi hotspot (with retry) */
    const char *ssid = "jiang";
    const char *password = "1123456789";
    printf("[WiFi] Connecting to WiFi: %s\r\n", ssid);

    int wifi_connected = 0;
    for (int retry = 0; retry < 3 && !wifi_connected; retry++)
    {
        if (retry > 0)
        {
            printf("[WiFi] WiFi connect retry %d/3, waiting 3s...\r\n", retry);
            vTaskDelay(pdMS_TO_TICKS(3000));
        }

        if (pW800->connect_ap(pW800, ssid, password) == W800_OK)
        {
            wifi_connected = 1;
        }
    }

    memset(&s_server_conn, 0, sizeof(s_server_conn));
    s_server_conn.protocol = PROTOCOL_TCP;
    s_server_conn.role = ROLE_CLIENT;
    s_server_conn.ip = (char *)SERVER_IP;
    s_server_conn.remote_port = SERVER_PORT;
    s_server_conn.local_port = 0;
    s_server_conn.socket_id = 0;

    if (!wifi_connected)
    {
        printf("[WiFi] Connect WiFi failed!\r\n");
    }
    else
    {
        printf("[WiFi] WiFi connected!\r\n");

        char ip_buf[32];
        pW800->get_local_ip(pW800, ip_buf, sizeof(ip_buf));
        printf("[WiFi] Local IP: %s\r\n", ip_buf);

        printf("[WiFi] Connecting to server %s:%d (TCP)...\r\n", s_server_conn.ip, (int)s_server_conn.remote_port);

        vTaskDelay(pdMS_TO_TICKS(2000));
        uart6_rx_flush();

        int sock_ok = 0;
        for (int sr = 0; sr < 3 && !sock_ok; sr++)
        {
            if (sr > 0)
            {
                printf("[WiFi] Socket retry %d/3, wait 2s...\r\n", sr);
                vTaskDelay(pdMS_TO_TICKS(2000));
            }
            if (pW800->socket_connect(pW800, &s_server_conn) == W800_OK)
                sock_ok = 1;
        }
        if (sock_ok)
        {
            printf("[WiFi] Socket connected! socket_id=%d\r\n", s_server_conn.socket_id);

            const char *test_msg = "HEARTBEAT,RA6M5_001,1\r\n";
            pW800->send_data(pW800, (const uint8_t *)test_msg, strlen(test_msg));
            /* 短超时排空 ACK，避免长时间阻塞；主循环中 VITALS 也会 drain */
            w800_drain_tcp_rx();
        }
        else
        {
            printf("[WiFi] Socket connection failed!\r\n");
        }
    }

    /* Main loop: 每 1 秒上报；TCP 断开后自动重连 */
    while (1)
    {
        if (wifi_connected && !w800_is_cloud_connected())
        {
            printf("[WiFi] TCP not ready, reconnecting...\r\n");
            uart6_rx_flush();
            w800_clear_socket_state();
            for (int r = 0; r < 3; r++)
            {
                if (r > 0)
                    vTaskDelay(pdMS_TO_TICKS(2000));
                if (pW800->socket_connect(pW800, &s_server_conn) == W800_OK)
                {
                    printf("[WiFi] TCP reconnected, socket_id=%d\r\n", s_server_conn.socket_id);
                    s_cloud_hb_counter = 0;
                    break;
                }
            }
        }

        if (w800_is_cloud_connected())
        {
            w800_report_vitals();
            if (++s_cloud_hb_counter >= 15)
            {
                s_cloud_hb_counter = 0;
                w800_report_heartbeat();
            }
        }

        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

/* ------------------------------------------------------------------ */
/*  new_thread2_entry                                                 */
/*  WiFi task creation entry (refer to new_thread1_entry.c structure)*/
/* ------------------------------------------------------------------ */
void new_thread2_entry(void *pvParameters)
{
    FSP_PARAMETER_NOT_USED(pvParameters);

    /* UART7 由 Thread1 初始化；UART6 在 wifi_task_entry -> w800_init() 中初始化 */
    printf("\r\n[WiFi] Thread2 started, creating WiFi task...\r\n");

    /* Create WiFi task, priority 2 (same as Parser) */
    xTaskCreateStatic(
        wifi_task_entry,
        "WiFiTask",
        WIFI_TASK_STACK_WORDS,
        NULL,
        2,
        s_wifi_stack,
        &s_wifi_tcb
    );

    printf("[WiFi] WiFi task created, Thread2 will delete itself\r\n");

    /* Self delete */
    vTaskDelete(NULL);
}
