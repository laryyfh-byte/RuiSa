#include "w800_wifi.h"
#include "uart6.h"
#include "hal_data.h"
#include "shared_data.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/*  内部变量                                                           */
/* ------------------------------------------------------------------ */
static wifi_state_t   g_w800_state = WIFI_STATE_IDLE;
static uint8_t        g_w800_rx_buf[256];
static uint8_t        g_w800_socket_id = 0;  /* 当前socket ID */
static int            g_transparent_mode = 0; /* 1=透传模式已激活 */

/* WiFi 驱动仅由 WiFi 任务调用，不存在多任务并发竞争，无需互斥 */

/** 透传异常或重连前调用，强制下次走 AT+SKSND */
void w800_reset_transparent_mode(void)
{
    g_transparent_mode = 0;
}

/** 清除 socket 状态（TCP 断开后重连用） */
void w800_clear_socket_state(void)
{
    g_w800_socket_id = 0;
    g_transparent_mode = 0;
    if (g_w800_state == WIFI_STATE_SOCKET_CONNECTED)
        g_w800_state = WIFI_STATE_CONNECTED;
}

/* ------------------------------------------------------------------ */
/*  内部函数声明                                                       */
/* ------------------------------------------------------------------ */
static int w800_device_init(W800Device_t *dev);
static int w800_device_send_cmd(W800Device_t *dev, const char *cmd);
static int w800_device_wait_response(W800Device_t *dev, const char *expected, uint32_t timeout_ms);
static int w800_device_set_mode(W800Device_t *dev, wifi_mode_t mode);
static int w800_device_enable_dhcp(W800Device_t *dev);
static int w800_device_disable_dhcp(W800Device_t *dev, const char *ip, const char *netmask, const char *gateway);
static int w800_device_connect_ap(W800Device_t *dev, const char *ssid, const char *password);
static int w800_device_disconnect_ap(W800Device_t *dev);
static int w800_device_get_local_ip(W800Device_t *dev, char *ip_buf, uint16_t buf_len);
static int w800_device_ping(W800Device_t *dev, const char *ip);
static int w800_device_socket_connect(W800Device_t *dev, wifi_connect_info_t *info);
static int w800_device_socket_disconnect(W800Device_t *dev, wifi_connect_info_t *info);
static int w800_device_send_data(W800Device_t *dev, const uint8_t *data, uint32_t len);
static int w800_device_recv_data(W800Device_t *dev, uint8_t *buf, uint32_t len, uint32_t timeout_ms);

/* ------------------------------------------------------------------ */
/*  设备方法表                                                         */
/* ------------------------------------------------------------------ */
static W800Device_t g_w800 = {
    .name = "W800 WiFi",
    .state = WIFI_STATE_IDLE,
    .init           = w800_device_init,
    .send_cmd       = w800_device_send_cmd,
    .wait_response  = w800_device_wait_response,
    .set_mode       = w800_device_set_mode,
    .enable_dhcp    = w800_device_enable_dhcp,
    .disable_dhcp   = w800_device_disable_dhcp,
    .connect_ap     = w800_device_connect_ap,
    .disconnect_ap  = w800_device_disconnect_ap,
    .get_local_ip  = w800_device_get_local_ip,
    .ping           = w800_device_ping,
    .socket_connect = w800_device_socket_connect,
    .socket_disconnect = w800_device_socket_disconnect,
    .send_data      = w800_device_send_data,
    .recv_data      = w800_device_recv_data,
};

/* ------------------------------------------------------------------ */
/*  w800_get_device                                                   */
/* ------------------------------------------------------------------ */
W800Device_t *w800_get_device(void)
{
    return &g_w800;
}

/* ------------------------------------------------------------------ */
/*  w800_init                                                         */
/* ------------------------------------------------------------------ */
int w800_init(void)
{
    /* 初始化 UART6（WiFi 模块用） */
    uart6_wifi_init();

    /* 清除W800上电/复位启动的乱码数据 */
    uart6_rx_flush();

    /* 等待W800模块稳定启动 (复位后需要更长时间) */
    vTaskDelay(pdMS_TO_TICKS(2000));

    /* 再次清除启动过程的残留数据 */
    uart6_rx_flush();

    /* 再等待一段时间确保模块完全就绪 */
    vTaskDelay(pdMS_TO_TICKS(500));

    g_w800_state = WIFI_STATE_INIT;

    return W800_OK;
}

/* ------------------------------------------------------------------ */
/*  w800_send_command - 发送AT指令并等待响应（非阻塞延时）              */
/* ------------------------------------------------------------------ */
int w800_send_command(const char *cmd, const char *expected, uint32_t timeout_ms)
{
    if (uart6_send((const uint8_t *)cmd, strlen(cmd)) < 0)
    {
        return W800_ERROR;
    }
    int r = w800_device_wait_response(&g_w800, expected, timeout_ms);
    return r;
}

/* ------------------------------------------------------------------ */
/*  w800_set_work_mode                                                */
/* ------------------------------------------------------------------ */
int w800_set_work_mode(wifi_mode_t mode)
{
    char cmd[64];
    sprintf(cmd, "AT+WPRT=%d\r\n", mode);

    if (uart6_send((const uint8_t *)cmd, strlen(cmd)) < 0)
    {
        return W800_ERROR;
    }
    vTaskDelay(pdMS_TO_TICKS(100));
    int r = w800_device_wait_response(&g_w800, "+OK", 3000);
    return r;
}

/* ------------------------------------------------------------------ */
/*  w800_enable_dhcp                                                  */
/* ------------------------------------------------------------------ */
int w800_enable_dhcp(void)
{
    const char *cmd = "AT+NIP=0\r\n";

    if (uart6_send((const uint8_t *)cmd, strlen(cmd)) < 0)
    {
        return W800_ERROR;
    }
    vTaskDelay(pdMS_TO_TICKS(100));
    int r = w800_device_wait_response(&g_w800, "+OK", 3000);
    return r;
}

/* ------------------------------------------------------------------ */
/*  w800_disable_dhcp                                                 */
/* ------------------------------------------------------------------ */
int w800_disable_dhcp(const char *ip, const char *netmask, const char *gateway)
{
    char cmd[64];
    sprintf(cmd, "AT+NIP=1,%s,%s,%s\r\n", ip, netmask, gateway);

    if (uart6_send((const uint8_t *)cmd, strlen(cmd)) < 0)
    {
        return W800_ERROR;
    }
    vTaskDelay(pdMS_TO_TICKS(100));
    int r = w800_device_wait_response(&g_w800, "+OK", 3000);
    return r;
}

/* ------------------------------------------------------------------ */
/*  w800_connect_wifi                                                 */
/* ------------------------------------------------------------------ */
int w800_connect_wifi(const char *ssid, const char *password)
{
    int ret = W800_ERROR;
    char cmd[64];


    /* 设置SSID */
    sprintf(cmd, "AT+SSID=%s\r\n", ssid);
    if (uart6_send((const uint8_t *)cmd, strlen(cmd)) < 0)
        goto out;
    vTaskDelay(pdMS_TO_TICKS(200));
    ret = w800_device_wait_response(&g_w800, "+OK", 3000);
    if (ret != W800_OK)
        goto out;

    /* 设置密码 */
    sprintf(cmd, "AT+KEY=1,0,%s\r\n", password);
    if (uart6_send((const uint8_t *)cmd, strlen(cmd)) < 0)
        goto out;
    vTaskDelay(pdMS_TO_TICKS(200));
    ret = w800_device_wait_response(&g_w800, "+OK", 3000);
    if (ret != W800_OK)
        goto out;

    /* 连接热点 */
    const char *join = "AT+WJOIN\r\n";
    if (uart6_send((const uint8_t *)join, strlen(join)) < 0)
        goto out;
    vTaskDelay(pdMS_TO_TICKS(200));
    ret = w800_device_wait_response(&g_w800, "+OK", 8000);

    if (ret == W800_OK)
    {
        w800_device_wait_response(&g_w800, "\r\n\r\n", 2000);
        vTaskDelay(pdMS_TO_TICKS(1000));

        char lkstt_buf[128];
        int dhcp_ok = 0;
        for (int i = 0; i < 20 && !dhcp_ok; i++)
        {
            uart6_rx_flush();
            uart6_send((const uint8_t *)"AT+LKSTT\r\n", 10);
            vTaskDelay(pdMS_TO_TICKS(500));

            uint16_t idx = 0;
            memset(lkstt_buf, 0, sizeof(lkstt_buf));
            uint32_t t = 600;
            while (t-- > 0)
            {
                if (uart6_rx_available() > 0)
                {
                    uint8_t ch;
                    if (uart6_rx_read(&ch) == 0 && idx < sizeof(lkstt_buf) - 1)
                        lkstt_buf[idx++] = ch;
                }
                else
                    vTaskDelay(pdMS_TO_TICKS(1));
            }

            if (strstr(lkstt_buf, "+OK=1,") != NULL)
            {
                printf("[WiFi] DHCP OK: %s\r\n", lkstt_buf);
                dhcp_ok = 1;
            }
            else
            {
                printf("[WiFi] Waiting DHCP... (%d/20)\r\n", i + 1);
            }
        }

        if (!dhcp_ok)
            printf("[WiFi] DHCP timeout, proceeding anyway\r\n");

        g_w800_state = WIFI_STATE_CONNECTED;
    }

out:
    return ret;
}

/* ------------------------------------------------------------------ */
/*  w800_disconnect_wifi                                              */
/* ------------------------------------------------------------------ */
int w800_disconnect_wifi(void)
{
    const char *cmd = "AT+WLEAV\r\n";

    if (uart6_send((const uint8_t *)cmd, strlen(cmd)) < 0)
    {
        return W800_ERROR;
    }

    vTaskDelay(pdMS_TO_TICKS(100));

    int ret = w800_device_wait_response(&g_w800, "+OK", 3000);

    if (ret == W800_OK)
        g_w800_state = WIFI_STATE_DISCONNECTED;

    return ret;
}

/* ------------------------------------------------------------------ */
/*  w800_get_local_ip                                                 */
/* ------------------------------------------------------------------ */
int w800_get_local_ip(char *ip_buf, uint16_t buf_len)
{
    char response[128];
    uint16_t idx = 0;
    int result = W800_ERROR;


    memset(response, 0, sizeof(response));
    uart6_rx_flush();
    vTaskDelay(pdMS_TO_TICKS(50));

    const char *cmd = "AT+LKSTT\r\n";
    printf("[WiFi] Query local IP: %s", cmd);

    if (uart6_send((const uint8_t *)cmd, strlen(cmd)) < 0)
        goto ip_out;

    vTaskDelay(pdMS_TO_TICKS(200));

    uint32_t timeout = 500;
    while (timeout > 0)
    {
        if (uart6_rx_available() > 0)
        {
            uint8_t ch;
            if (uart6_rx_read(&ch) == 0)
            {
                printf("%c", ch);
                if (idx < sizeof(response) - 1)
                    response[idx++] = ch;
            }
        }
        else
        {
            vTaskDelay(pdMS_TO_TICKS(1));
            timeout--;
        }
    }

    char *okp = strstr(response, "+OK=");
    if (okp)
    {
        okp += 4;
        while (*okp && *okp != ',') okp++;
        if (*okp == ',') okp++;
        uint16_t ip_idx = 0;
        while (*okp && *okp != ',' && *okp != '\r' && *okp != '\n' && ip_idx < buf_len - 1)
        {
            ip_buf[ip_idx++] = *okp++;
        }
        ip_buf[ip_idx] = '\0';
        result = W800_OK;
        goto ip_out;
    }

    if (buf_len > 0) ip_buf[0] = '\0';

ip_out:
    return result;
}

/* ------------------------------------------------------------------ */
/*  w800_ping                                                         */
/* ------------------------------------------------------------------ */
int w800_ping(const char *ip)
{
    char cmd[64];
    int out = W800_TIMEOUT;

    sprintf(cmd, "AT+PING=%s\r\n", ip);
    printf("[WiFi] Ping: %s\r\n", cmd);


    if (uart6_send((const uint8_t *)cmd, strlen(cmd)) < 0)
    {
        return W800_ERROR;
    }

    uint32_t timeout = 5000;
    uint16_t idx = 0;
    memset(g_w800_rx_buf, 0, sizeof(g_w800_rx_buf));

    while (timeout > 0)
    {
        if (uart6_rx_available() > 0)
        {
            uint8_t ch;
            if (uart6_rx_read(&ch) == 0)
            {
                printf("%c", ch);
                if (idx < sizeof(g_w800_rx_buf) - 1)
                    g_w800_rx_buf[idx++] = ch;
            }
        }
        else
        {
            vTaskDelay(pdMS_TO_TICKS(1));
            timeout--;
        }

        /* 必须先判断失败，避免 +ERR 行里仍含 "+OK" 子串误判成功 */
        if (strstr((char *)g_w800_rx_buf, "+ERR") != NULL)
        {
            printf("[WiFi] Ping failed\r\n");
            out = W800_ERROR;
            goto ping_done;
        }
        if (strstr((char *)g_w800_rx_buf, "+OK") != NULL)
        {
            printf("[WiFi] Ping OK\r\n");
            out = W800_OK;
            goto ping_done;
        }
    }

    printf("[WiFi] Ping timeout\r\n");
    out = W800_TIMEOUT;

ping_done:
    return out;
}

/* ------------------------------------------------------------------ */
/*  w800_socket_connect                                               */
/* ------------------------------------------------------------------ */
int w800_socket_connect(wifi_connect_info_t *info)
{
    char cmd[128];
    int ret = W800_ERROR;
    uint32_t timeout;
    uint16_t idx;
    int connected = 0;


    vTaskDelay(pdMS_TO_TICKS(300));
    uart6_rx_flush();

    sprintf(cmd, "AT+SKCLS=0\r\n");
    printf("[WiFi] AT cmd: %s", cmd);
    uart6_send((const uint8_t *)cmd, strlen(cmd));
    vTaskDelay(pdMS_TO_TICKS(200));
    while (uart6_rx_available() > 0) {
        uint8_t ch;
        uart6_rx_read(&ch);
    }

    sprintf(cmd, "AT+SKCT=%d,%d,%s,%d\r\n",
            info->protocol, info->role, info->ip,
            info->remote_port);
    printf("[WiFi] AT cmd: %s", cmd);

    if (uart6_send((const uint8_t *)cmd, strlen(cmd)) < 0)
    {
        ret = W800_ERROR;
        goto sk_out;
    }

    timeout = 10000;
    idx = 0;
    connected = 0;
    memset(g_w800_rx_buf, 0, sizeof(g_w800_rx_buf));

    while (timeout > 0)
    {
        if (strstr((char *)g_w800_rx_buf, "CONNECT") != NULL ||
            strstr((char *)g_w800_rx_buf, "\r\nOK\r\n") != NULL ||
            strstr((char *)g_w800_rx_buf, "+OK=") != NULL)
        {
            connected = 1;
            break;
        }

        char *errp = strstr((char *)g_w800_rx_buf, "+ERR");
        if (errp != NULL)
        {
            int errcode = -1;
            char *eq = strchr(errp, '=');
            if (eq)
            {
                sscanf(eq + 1, "%d", &errcode);
                printf("[WiFi] Socket error: +ERR=%d\r\n", errcode);
            }
            else
            {
                printf("[WiFi] Socket connection error\r\n");
            }
            ret = W800_ERROR;
            goto sk_out;
        }

        if (uart6_rx_available() > 0)
        {
            uint8_t ch;
            if (uart6_rx_read(&ch) == 0)
            {
                printf("%c", ch);
                if (idx < sizeof(g_w800_rx_buf) - 1)
                    g_w800_rx_buf[idx++] = ch;
            }
        }
        else
        {
            vTaskDelay(pdMS_TO_TICKS(1));
            timeout--;
        }
    }

    if (!connected)
    {
        printf("[WiFi] Socket connect timeout\r\n");
        ret = W800_TIMEOUT;
        goto sk_out;
    }

    timeout = 1000;
    while (timeout > 0)
    {
        if (strstr((char *)g_w800_rx_buf, "\r\n") != NULL)
            break;
        if (uart6_rx_available() > 0)
        {
            uint8_t ch;
            if (uart6_rx_read(&ch) == 0)
            {
                printf("%c", ch);
                if (idx < sizeof(g_w800_rx_buf) - 1)
                    g_w800_rx_buf[idx++] = ch;
            }
        }
        else
        {
            vTaskDelay(pdMS_TO_TICKS(1));
            timeout--;
        }
    }

    info->socket_id = 0;
    char *p = strchr((char *)g_w800_rx_buf, '=');
    if (p)
    {
        p++;
        while (*p && *p != '\r' && *p != '\n')
        {
            if (*p >= '0' && *p <= '9')
                info->socket_id = (uint8_t)(info->socket_id * 10 + (unsigned)(*p - '0'));
            p++;
        }
    }

    printf("[WiFi] Connected to %s:%d, socket_id=%d\r\n",
           info->ip, info->remote_port, info->socket_id);

    g_w800_socket_id = info->socket_id;
    g_w800_state = WIFI_STATE_SOCKET_CONNECTED;
    g_transparent_mode = 0;
    ret = W800_OK;

sk_out:
    return ret;
}

/* ------------------------------------------------------------------ */
/*  w800_socket_disconnect                                            */
/* ------------------------------------------------------------------ */
int w800_socket_disconnect(wifi_connect_info_t *info)
{
    char cmd[32];
    int ret;

    sprintf(cmd, "AT+SKCLS=%d\r\n", info->socket_id);

    if (uart6_send((const uint8_t *)cmd, strlen(cmd)) < 0)
    {
        return W800_ERROR;
    }

    vTaskDelay(pdMS_TO_TICKS(100));

    ret = w800_device_wait_response(&g_w800, "+OK", 3000);

    if (ret == W800_OK)
    {
        g_w800_socket_id = 0;
        g_w800_state = WIFI_STATE_CONNECTED;
    }

    return ret;
}

/* ------------------------------------------------------------------ */
/*  w800_escape_tcp_transparent                                       */
/*  AT+SKSND 发完负载后模组进入透传；透传下再 uart6_send 仅写串口，      */
/*  实测第二包起未出公网（云端只收到首包 HEARTBEAT）。                   */
/*  Hayes 约定：静默 guard → 发 "+++"（无 CR/LF）→ 再静默 → 回到 AT 模式 */
/* ------------------------------------------------------------------ */
#define W800_ESC_GUARD_MS_BEFORE  400U
#define W800_ESC_GUARD_MS_AFTER   400U

static int w800_escape_tcp_transparent(void)
{
    vTaskDelay(pdMS_TO_TICKS(W800_ESC_GUARD_MS_BEFORE));
    uart6_rx_flush();
    if (uart6_send((const uint8_t *) "+++", 3) < 0)
        return W800_ERROR;
    vTaskDelay(pdMS_TO_TICKS(W800_ESC_GUARD_MS_AFTER));

    memset(g_w800_rx_buf, 0, sizeof(g_w800_rx_buf));
    uint16_t idx = 0;
    uint32_t timeout = 800;
    while (timeout > 0)
    {
        if (strstr((char *) g_w800_rx_buf, "OK") != NULL)
            return W800_OK;
        if (strstr((char *) g_w800_rx_buf, "+ERR") != NULL)
            return W800_ERROR;
        if (uart6_rx_available() > 0)
        {
            uint8_t ch;
            if (uart6_rx_read(&ch) == 0 && idx < sizeof(g_w800_rx_buf) - 1)
                g_w800_rx_buf[idx++] = ch;
        }
        else
        {
            vTaskDelay(pdMS_TO_TICKS(1));
            timeout--;
        }
    }
    /* 未读到 OK 仍返回成功：可能已在 AT 模式或 URC 格式不同，后续 AT+SKSND 再判 */
    return W800_OK;
}

/* ------------------------------------------------------------------ */
/*  w800_send_data                                                    */
/*  每帧负载均经 AT+SKSND；若当前在透传则先 +++ 退出再发 AT              */
/* ------------------------------------------------------------------ */
int w800_send_data(const uint8_t *data, uint32_t len)
{
    int out = W800_ERROR;

    if (g_w800_state != WIFI_STATE_SOCKET_CONNECTED)
    {
        printf("[WiFi] Error: No socket connected\r\n");
        return W800_ERROR;
    }

    if (len == 0)
        return 0;

    if (g_transparent_mode)
    {
        printf("[WiFi] Exit TCP transparent (+++) before AT+SKSND\r\n");
        if (w800_escape_tcp_transparent() != W800_OK)
            printf("[WiFi] Warn: +++ escape may have failed, try SKSND anyway\r\n");
        g_transparent_mode = 0;
        uart6_rx_flush();
    }

    char cmd[32];
    sprintf(cmd, "AT+SKSND=%d,%lu\r\n", g_w800_socket_id, (unsigned long) len);
    if (uart6_send((const uint8_t *) cmd, strlen(cmd)) < 0)
    {
        g_transparent_mode = 0;
        goto send_done;
    }

    uint32_t timeout = 1000;
    memset(g_w800_rx_buf, 0, sizeof(g_w800_rx_buf));
    uint16_t idx = 0;
    while (timeout > 0)
    {
        if (strstr((char *) g_w800_rx_buf, "+OK=") != NULL)
            break;
        if (strstr((char *) g_w800_rx_buf, "+ERR") != NULL)
        {
            g_transparent_mode = 0;
            out = W800_ERROR;
            goto send_done;
        }
        if (uart6_rx_available() > 0)
        {
            uint8_t ch;
            if (uart6_rx_read(&ch) == 0 && idx < sizeof(g_w800_rx_buf) - 1)
                g_w800_rx_buf[idx++] = ch;
        }
        else
        {
            vTaskDelay(pdMS_TO_TICKS(1));
            timeout--;
        }
    }
    if (timeout == 0)
    {
        g_transparent_mode = 0;
        out = W800_TIMEOUT;
        goto send_done;
    }

    if (uart6_send(data, len) < 0)
    {
        g_transparent_mode = 0;
        goto send_done;
    }
    vTaskDelay(pdMS_TO_TICKS(50));
    /* 发完后模组再次进入透传，下行 ACK 仍可从 UART 读出（w800_drain_tcp_rx） */
    g_transparent_mode = 1;

    printf("[WiFi] Sent %lu bytes\r\n", (unsigned long) len);
    out = (int) len;

send_done:
    return out;
}

/* ------------------------------------------------------------------ */
/*  w800_recv_from_buffer - 从接收缓冲区读取数据（透传模式）             */
/* ------------------------------------------------------------------ */
static int w800_recv_from_buffer(uint8_t *buf, uint32_t len, uint32_t timeout_ms)
{
    uint32_t timeout = timeout_ms;
    uint32_t received = 0;
    
    while (timeout > 0 && received < len)
    {
        if (uart6_rx_available() > 0)
        {
            if (uart6_rx_read(&buf[received]) == 0)
            {
                received++;
            }
        }
        else
        {
            vTaskDelay(pdMS_TO_TICKS(1));
            timeout--;
        }
    }
    
    return (int)received;
}

/* ------------------------------------------------------------------ */
/*  w800_recv_data - 从socket接收数据                                    */
/* ------------------------------------------------------------------ */
int w800_recv_data(uint8_t *buf, uint32_t len, uint32_t timeout_ms)
{
    /* 透传模式：直接从 UART6 读取，W800 自动转发 TCP 收到的数据 */
    return w800_recv_from_buffer(buf, len, timeout_ms);
}

/* ------------------------------------------------------------------ */
/*  w800_get_state                                                    */
/* ------------------------------------------------------------------ */
wifi_state_t w800_get_state(void)
{
    return g_w800_state;
}

/* ------------------------------------------------------------------ */
/*  w800_get_socket_id - 获取当前socket ID                              */
/* ------------------------------------------------------------------ */
uint8_t w800_get_socket_id(void)
{
    return g_w800_socket_id;
}

/* ------------------------------------------------------------------ */
/*  w800_check_connection - 检查socket连接状态                           */
/*  返回: 0=已断开, 1=已连接                                            */
/* ------------------------------------------------------------------ */
int w800_check_connection(void)
{
    int connected = 0;

    if (g_w800_state != WIFI_STATE_SOCKET_CONNECTED)
        return 0;


    const char *cmd = "AT+SKSTT=0\r\n";
    if (uart6_send((const uint8_t *)cmd, strlen(cmd)) < 0)
    {
        return 0;
    }

    vTaskDelay(pdMS_TO_TICKS(100));

    uint32_t timeout = 500;
    memset(g_w800_rx_buf, 0, sizeof(g_w800_rx_buf));
    uint16_t idx = 0;

    while (timeout > 0)
    {
        if (strstr((char *)g_w800_rx_buf, "+OK=1") != NULL)
        {
            connected = 1;
            break;
        }
        if (strstr((char *)g_w800_rx_buf, "+OK=0") != NULL)
        {
            connected = 0;
            break;
        }
        if (uart6_rx_available() > 0)
        {
            uint8_t ch;
            if (uart6_rx_read(&ch) == 0)
            {
                if (idx < sizeof(g_w800_rx_buf) - 1)
                    g_w800_rx_buf[idx++] = ch;
            }
        }
        else
        {
            vTaskDelay(pdMS_TO_TICKS(1));
            timeout--;
        }
    }

    return connected;
}

/* ------------------------------------------------------------------ */
/*  w800_is_cloud_connected - 检查云端连接是否就绪                       */
/*  返回: 1=WiFi和Socket均已连接, 0=未就绪                              */
/* ------------------------------------------------------------------ */
int w800_is_cloud_connected(void)
{
    /* W800 首个 socket 的 ID 可能为 0，不能用 “>0” 判断 */
    return (g_w800_state == WIFI_STATE_SOCKET_CONNECTED) ? 1 : 0;
}

/* 丢弃服务端 ACK 等下行数据，避免透传模式下 UART 接收缓冲区堆积 */
void w800_drain_tcp_rx(void)
{
    uint8_t buf[96];
    int n;
    int guard = 0;
    do {
        n = w800_recv_data(buf, sizeof(buf), 10);
        if (++guard > 48)
            break;
    } while (n > 0);
}

/* ------------------------------------------------------------------ */
/*  w800_report_vitals - 上报完整生命体征数据到云端                        */
/*  格式: VITALS,device_id,HR,bpm,HRV,ms,TVOC,ugm3,CO2,ppm,HCHO,ugm3,FALL,0/1,SOS,0/1,timestamp\r\n */
/*  示例: VITALS,RA6M5_001,HR,72,HRV,850,TVOC,123,CO2,456,HCHO,78,FALL,0,SOS,0,1234567\r\n */
/*  供 WiFiTask 主循环每1秒调用一次，上报 g_vitals_data 中的最新数据      */
/* ------------------------------------------------------------------ */
int w800_report_vitals(void)
{
    /* 检查连接状态 */
    if (!w800_is_cloud_connected())
        return W800_ERROR;

    char msg_buf[192];
    uint32_t timestamp = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS / 1000);

    /* 从 g_vitals_data 读取最新数据，组装完整生命体征文本协议 */
    int len = snprintf(msg_buf, sizeof(msg_buf),
        "VITALS,%s,HR,%u,HRV,%u,TVOC,%u,CO2,%ld,HCHO,%u,FALL,%u,SOS,%u,%lu\r\n",
        DEVICE_ID,
        (unsigned)g_vitals_data.heart_rate,
        (unsigned)g_vitals_data.hrv,
        (unsigned)g_vitals_data.tvoc,
        (long)g_vitals_data.co2,
        (unsigned)g_vitals_data.hcho,
        (unsigned)g_vitals_data.fall,
        (unsigned)g_vitals_data.sos,
        (unsigned long)timestamp);

    if (len <= 0 || (uint32_t)len >= sizeof(msg_buf))
        return W800_ERROR;

    int sent = w800_send_data((const uint8_t *)msg_buf, (uint32_t)len);
    if (sent > 0)
    {
        printf("[Cloud] VITALS: HR=%u HRV=%u TVOC=%u CO2=%ld HCHO=%u FALL=%u SOS=%u\r\n",
               (unsigned)g_vitals_data.heart_rate,
               (unsigned)g_vitals_data.hrv,
               (unsigned)g_vitals_data.tvoc,
               (long)g_vitals_data.co2,
               (unsigned)g_vitals_data.hcho,
               (unsigned)g_vitals_data.fall,
               (unsigned)g_vitals_data.sos);
        w800_drain_tcp_rx();
    }

    return (sent > 0) ? W800_OK : W800_ERROR;
}

/* ------------------------------------------------------------------ */
/*  w800_report_alarm - 上报报警事件                                     */
/*  格式: ALARM,device_id,kind,timestamp\r\n                           */
/*  示例: ALARM,RA6M5_001,fall,1234567\r\n                              */
/* ------------------------------------------------------------------ */
int w800_report_alarm(const char *kind)
{
    /* 检查连接状态 */
    if (!w800_is_cloud_connected())
        return W800_ERROR;

    char msg_buf[128];
    uint32_t timestamp = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS / 1000);

    /* 组装文本协议: ALARM,device,kind,timestamp */
    int len = snprintf(msg_buf, sizeof(msg_buf),
        "ALARM,%s,%s,%lu\r\n",
        DEVICE_ID, kind, (unsigned long)timestamp);

    if (len <= 0 || (uint32_t)len >= sizeof(msg_buf))
        return W800_ERROR;

    int sent = w800_send_data((const uint8_t *)msg_buf, (uint32_t)len);
    if (sent > 0)
    {
        printf("[Cloud] Alarm reported: %s\r\n", kind);
        w800_drain_tcp_rx();
    }

    return (sent > 0) ? W800_OK : W800_ERROR;
}

/* ------------------------------------------------------------------ */
/*  w800_report_heartbeat - 上报心跳(保持连接)                           */
/*  格式: HEARTBEAT,device_id,timestamp\r\n                            */
/*  示例: HEARTBEAT,RA6M5_001,1234567\r\n                               */
/* ------------------------------------------------------------------ */
int w800_report_heartbeat(void)
{
    /* 检查连接状态 */
    if (!w800_is_cloud_connected())
        return W800_ERROR;

    char msg_buf[96];
    uint32_t timestamp = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS / 1000);

    /* 组装文本协议: HEARTBEAT,device,timestamp */
    int len = snprintf(msg_buf, sizeof(msg_buf),
        "HEARTBEAT,%s,%lu\r\n",
        DEVICE_ID, (unsigned long)timestamp);

    if (len <= 0 || (uint32_t)len >= sizeof(msg_buf))
        return W800_ERROR;

    int sent = w800_send_data((const uint8_t *)msg_buf, (uint32_t)len);
    if (sent > 0)
        w800_drain_tcp_rx();

    return (sent > 0) ? W800_OK : W800_ERROR;
}

/* ------------------------------------------------------------------ */
/*  以下是设备对象方法的具体实现（内部函数）                             */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/*  设备初始化                                                         */
/* ------------------------------------------------------------------ */
static int w800_device_init(W800Device_t *dev)
{
    (void)dev;
    return w800_init();
}

/* ------------------------------------------------------------------ */
/*  发送AT指令                                                         */
/* ------------------------------------------------------------------ */
static int w800_device_send_cmd(W800Device_t *dev, const char *cmd)
{
    (void)dev;
    return uart6_send((const uint8_t *)cmd, strlen(cmd));
}

/* ------------------------------------------------------------------ */
/*  等待响应（非阻塞延时实现）                                          */
/* ------------------------------------------------------------------ */
static int w800_device_wait_response(W800Device_t *dev, const char *expected, uint32_t timeout_ms)
{
    (void)dev;
    uint32_t timeout = timeout_ms;
    uint16_t idx = 0;
    
    memset(g_w800_rx_buf, 0, sizeof(g_w800_rx_buf));
    
    while (timeout > 0)
    {
        /* 检查是否收到期望的响应 */
        if (strstr((char *)g_w800_rx_buf, expected) != NULL)
        {
            return W800_OK;
        }
        
        /* 检查是否收到错误响应 */
        if (strstr((char *)g_w800_rx_buf, "+ERR") != NULL)
        {
            return W800_ERROR;
        }
        
        /* 从接收缓冲区读取数据 */
        if (uart6_rx_available() > 0)
        {
            uint8_t ch;
            if (uart6_rx_read(&ch) == 0)
            {
                printf("%c", ch);
                if (idx < sizeof(g_w800_rx_buf) - 1)
                {
                    g_w800_rx_buf[idx++] = ch;
                }
            }
        }
        else
        {
            /* 非阻塞延时：让出CPU时间 */
            vTaskDelay(pdMS_TO_TICKS(1));
            timeout--;
        }
    }
    
    return W800_TIMEOUT;
}

/* ------------------------------------------------------------------ */
/*  设置工作模式                                                       */
/* ------------------------------------------------------------------ */
static int w800_device_set_mode(W800Device_t *dev, wifi_mode_t mode)
{
    (void)dev;
    return w800_set_work_mode(mode);
}

/* ------------------------------------------------------------------ */
/*  使能DHCP                                                          */
/* ------------------------------------------------------------------ */
static int w800_device_enable_dhcp(W800Device_t *dev)
{
    (void)dev;
    return w800_enable_dhcp();
}

/* ------------------------------------------------------------------ */
/*  禁用DHCP                                                          */
/* ------------------------------------------------------------------ */
static int w800_device_disable_dhcp(W800Device_t *dev, const char *ip, const char *netmask, const char *gateway)
{
    (void)dev;
    return w800_disable_dhcp(ip, netmask, gateway);
}

/* ------------------------------------------------------------------ */
/*  连接热点                                                           */
/* ------------------------------------------------------------------ */
static int w800_device_connect_ap(W800Device_t *dev, const char *ssid, const char *password)
{
    (void)dev;
    return w800_connect_wifi(ssid, password);
}

/* ------------------------------------------------------------------ */
/*  断开热点                                                           */
/* ------------------------------------------------------------------ */
static int w800_device_disconnect_ap(W800Device_t *dev)
{
    (void)dev;
    return w800_disconnect_wifi();
}

/* ------------------------------------------------------------------ */
/*  获取本地IP                                                         */
/* ------------------------------------------------------------------ */
static int w800_device_get_local_ip(W800Device_t *dev, char *ip_buf, uint16_t buf_len)
{
    (void)dev;
    return w800_get_local_ip(ip_buf, buf_len);
}

static int w800_device_ping(W800Device_t *dev, const char *ip)
{
    (void)dev;
    return w800_ping(ip);
}

/* ------------------------------------------------------------------ */
/*  建立socket连接                                                     */
/* ------------------------------------------------------------------ */
static int w800_device_socket_connect(W800Device_t *dev, wifi_connect_info_t *info)
{
    (void)dev;
    return w800_socket_connect(info);
}

/* ------------------------------------------------------------------ */
/*  断开socket连接                                                     */
/* ------------------------------------------------------------------ */
static int w800_device_socket_disconnect(W800Device_t *dev, wifi_connect_info_t *info)
{
    (void)dev;
    return w800_socket_disconnect(info);
}

/* ------------------------------------------------------------------ */
/*  发送数据                                                           */
/* ------------------------------------------------------------------ */
static int w800_device_send_data(W800Device_t *dev, const uint8_t *data, uint32_t len)
{
    (void)dev;
    return w800_send_data(data, len);
}

/* ------------------------------------------------------------------ */
/*  接收数据                                                           */
/* ------------------------------------------------------------------ */
static int w800_device_recv_data(W800Device_t *dev, uint8_t *buf, uint32_t len, uint32_t timeout_ms)
{
    (void)dev;
    return w800_recv_data(buf, len, timeout_ms);
}
