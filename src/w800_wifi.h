#ifndef W800_WIFI_H_
#define W800_WIFI_H_

#include <stdint.h>
#include <stdbool.h>

/* ------------------------------------------------------------------ */
/*  错误码定义                                                         */
/* ------------------------------------------------------------------ */
#define W800_OK         0
#define W800_ERROR     -1
#define W800_TIMEOUT   -2
#define W800_BUSY      -3

/* ------------------------------------------------------------------ */
/*  WiFi工作模式                                                       */
/* ------------------------------------------------------------------ */
typedef enum {
    WIFI_MODE_STA = 0,       /* 站点模式：连接热点 */
    WIFI_MODE_SOFTAP = 2,  /* SoftAP模式：作为热点 */
    WIFI_MODE_APSTA = 3     /* AP+STA模式：既作热点又连热点 */
} wifi_mode_t;

/* ------------------------------------------------------------------ */
/*  网络协议类型                                                       */
/* ------------------------------------------------------------------ */
typedef enum {
    PROTOCOL_TCP = 0,       /* TCP协议 */
    PROTOCOL_UDP = 1        /* UDP协议 */
} network_protocol_t;

/* ------------------------------------------------------------------ */
/*  本机角色                                                           */
/* ------------------------------------------------------------------ */
typedef enum {
    ROLE_CLIENT = 0,        /* 客户端 */
    ROLE_SERVER = 1        /* 服务器 */
} local_role_t;

/* ------------------------------------------------------------------ */
/*  连接信息结构体                                                     */
/* ------------------------------------------------------------------ */
typedef struct {
    network_protocol_t  protocol;     /* TCP或UDP */
    local_role_t        role;        /* 客户端或服务器 */
    char               *ip;          /* 远端IP地址 */
    uint16_t            remote_port; /* 远端端口 */
    uint16_t            local_port;  /* 本地端口 */
    uint8_t             socket_id;  /* socket号（连接成功后填充） */
} wifi_connect_info_t;

/* ------------------------------------------------------------------ */
/*  WiFi状态                                                           */
/* ------------------------------------------------------------------ */
typedef enum {
    WIFI_STATE_IDLE = 0,         /* 空闲 */
    WIFI_STATE_INIT,             /* 已初始化 */
    WIFI_STATE_CONNECTED,        /* 已连接热点 */
    WIFI_STATE_SOCKET_CONNECTED, /* socket已连接 */
    WIFI_STATE_DISCONNECTED      /* 已断开 */
} wifi_state_t;

/* ------------------------------------------------------------------ */
/*  WiFi设备结构体（面向对象设计）                                      */
/* ------------------------------------------------------------------ */
typedef struct W800Device {
    char           name[32];
    wifi_state_t   state;
    
    /* 初始化 */
    int (*init)(struct W800Device *dev);
    
    /* AT指令操作 */
    int (*send_cmd)(struct W800Device *dev, const char *cmd);
    int (*wait_response)(struct W800Device *dev, const char *expected, uint32_t timeout_ms);
    
    /* WiFi配置 */
    int (*set_mode)(struct W800Device *dev, wifi_mode_t mode);
    int (*enable_dhcp)(struct W800Device *dev);
    int (*disable_dhcp)(struct W800Device *dev, const char *ip, const char *netmask, const char *gateway);
    int (*connect_ap)(struct W800Device *dev, const char *ssid, const char *password);
    int (*disconnect_ap)(struct W800Device *dev);
    int (*get_local_ip)(struct W800Device *dev, char *ip_buf, uint16_t buf_len);
    int (*ping)(struct W800Device *dev, const char *ip);

    /* Socket操作 */
    int (*socket_connect)(struct W800Device *dev, wifi_connect_info_t *info);
    int (*socket_disconnect)(struct W800Device *dev, wifi_connect_info_t *info);
    
    /* 数据收发 */
    int (*send_data)(struct W800Device *dev, const uint8_t *data, uint32_t len);
    int (*recv_data)(struct W800Device *dev, uint8_t *buf, uint32_t len, uint32_t timeout_ms);
} W800Device_t;

/* ------------------------------------------------------------------ */
/*  函数声明                                                           */
/* ------------------------------------------------------------------ */

/**
 * @brief 获取WiFi设备实例
 * @return WiFi设备指针
 */
W800Device_t *w800_get_device(void);

/**
 * @brief 初始化W800 WiFi模块
 * @return 0:成功，其他:错误码
 */
int w800_init(void);

/**
 * @brief 发送AT指令并等待响应（非阻塞延时）
 * @param cmd AT指令字符串
 * @param expected 期望的响应字符串
 * @param timeout_ms 超时时间（毫秒）
 * @return 0:成功，其他:错误码
 */
int w800_send_command(const char *cmd, const char *expected, uint32_t timeout_ms);

/**
 * @brief 设置WiFi工作模式
 * @param mode 工作模式
 * @return 0:成功，其他:错误码
 */
int w800_set_work_mode(wifi_mode_t mode);

/**
 * @brief 使能DHCP（自动获取IP）
 * @return 0:成功，其他:错误码
 */
int w800_enable_dhcp(void);

/**
 * @brief 禁用DHCP（手动设置IP）
 * @param ip IP地址
 * @param netmask 子网掩码
 * @param gateway 网关
 * @return 0:成功，其他:错误码
 */
int w800_disable_dhcp(const char *ip, const char *netmask, const char *gateway);

/**
 * @brief 连接WiFi热点
 * @param ssid 热点名称
 * @param password 热点密码
 * @return 0:成功，其他:错误码
 */
int w800_connect_wifi(const char *ssid, const char *password);

/**
 * @brief 断开WiFi连接
 * @return 0:成功，其他:错误码
 */
int w800_disconnect_wifi(void);

/**
 * @brief 获取本地IP地址
 * @param ip_buf IP存储缓冲区
 * @param buf_len 缓冲区长度
 * @return 0:成功，其他:错误码
 */
int w800_get_local_ip(char *ip_buf, uint16_t buf_len);

/**
 * @brief Ping一个IP地址，测试网络连通性
 * @param ip 目标IP地址
 * @return 0:成功，其他:错误码
 */
int w800_ping(const char *ip);

/**
 * @brief 建立socket连接
 * @param info 连接信息结构体指针
 * @return 0:成功，其他:错误码
 */
int w800_socket_connect(wifi_connect_info_t *info);

/**
 * @brief 断开socket连接
 * @param info 连接信息结构体指针
 * @return 0:成功，其他:错误码
 */
int w800_socket_disconnect(wifi_connect_info_t *info);

/**
 * @brief 发送数据（透传模式）
 * @param data 数据指针
 * @param len 数据长度
 * @return 发送的字节数，或错误码
 */
int w800_send_data(const uint8_t *data, uint32_t len);

/**
 * @brief 接收数据（透传模式）
 * @param buf 接收缓冲区
 * @param len 希望接收的长度
 * @param timeout_ms 超时时间
 * @return 接收的字节数，或错误码
 */
int w800_recv_data(uint8_t *buf, uint32_t len, uint32_t timeout_ms);

/**
 * @brief 获取WiFi模块状态
 * @return WiFi状态
 */
wifi_state_t w800_get_state(void);

/**
 * @brief 获取当前socket ID
 * @return socket ID，0表示未连接
 */
uint8_t w800_get_socket_id(void);

/**
 * @brief 检查socket连接状态
 * @return 0=已断开, 1=已连接
 */
int w800_check_connection(void);

/* ------------------------------------------------------------------ */
/*  云端数据上报接口                                                    */
/* ------------------------------------------------------------------ */

/**
 * @brief 设备ID（用于标识设备身份）
 *        可在编译时通过keil配置覆盖此默认值
 */
#ifndef DEVICE_ID
#define DEVICE_ID     "RA6M5_001"
#endif

/**
 * @brief 上报完整生命体征数据到云端（TVOC/CO2/HCHO/HR/HRV/跌倒/SOS）
 *        从 g_vitals_data 读取最新数据，由 WiFiTask 每1秒调用一次
 * @return 0=成功，其他=错误码
 */
int w800_report_vitals(void);

/**
 * @brief 上报报警事件
 * @param kind 报警类型: "fall"=跌倒, "bpm_high"=心率过高, "bpm_low"=心率过低
 * @return 0=成功，其他=错误码
 */
int w800_report_alarm(const char *kind);

/**
 * @brief 上报设备状态（心跳/保持连接）
 * @return 0=成功，其他=错误码
 */
int w800_report_heartbeat(void);

/**
 * @brief 检查是否已建立云端连接（WiFi + Socket均已就绪）
 * @return 1=已连接，0=未连接
 */
int w800_is_cloud_connected(void);

/** 清空 UART 上堆积的 TCP 下行（如 ACK），避免缓冲区满导致异常 */
void w800_drain_tcp_rx(void);

/** 透传异常时复位，下次发送重新走 AT+SKSND */
void w800_reset_transparent_mode(void);

/** TCP 断开后清除 socket 状态，便于 w800_socket_connect 重连 */
void w800_clear_socket_state(void);

#endif /* W800_WIFI_H_ */
