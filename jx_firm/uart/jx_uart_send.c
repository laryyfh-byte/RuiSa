#include "jx_uart_send.h"

// 串口通信消息头
const unsigned char g_uart_send_head[] = {
  0xAA, 0x55
};

// 串口通信消息尾
const unsigned char g_uart_send_foot[] = {
  0x55, 0xAA
};

// 串口发送函数实现
void _uart_send_impl(unsigned char* buff, int len) {
  // TODO: 调用项目实际的串口发送函数
  /*
  int i = 0;
  unsigned char c;
  for (i = 0; i < len; i++) {
    c = buff[i];
    printf("%02X ", c);
  }
  printf("\n");
  */
}

// action: Measure_respond
void _uart_Measure_respond(int heart_rate) {
  uart_param_t param;
  int i = 0;
  unsigned char buff[UART_SEND_MAX] = {0};
  for (i = 0; i < UART_MSG_HEAD_LEN; i++) {
      buff[i + 0] = g_uart_send_head[i];
  }
  buff[2] = U_MSG_Measure_respond;
  param.d_int = heart_rate;
  _int16_to_int32(&param);
  buff[3] = param.d_ucs[0];
  buff[4] = param.d_ucs[1];
  buff[5] = param.d_ucs[2];
  buff[6] = param.d_ucs[3];
  for (i = 0; i < UART_MSG_FOOT_LEN; i++) {
      buff[i + 7] = g_uart_send_foot[i];
  }
  _uart_send_impl(buff, 9);
}

// action: Measure_FS
void _uart_Measure_FS(int measureco, double measuretvoc, double measurehcho) {
  uart_param_t param;
  int i = 0;
  unsigned char buff[UART_SEND_MAX] = {0};
  for (i = 0; i < UART_MSG_HEAD_LEN; i++) {
      buff[i + 0] = g_uart_send_head[i];
  }
  buff[2] = U_MSG_Measure_FS;
  param.d_int = measureco;
  _int16_to_int32(&param);
  buff[3] = param.d_ucs[0];
  buff[4] = param.d_ucs[1];
  buff[5] = param.d_ucs[2];
  buff[6] = param.d_ucs[3];
  param.d_double = measuretvoc;
  _float_to_double(&param);
  buff[7] = param.d_ucs[0];
  buff[8] = param.d_ucs[1];
  buff[9] = param.d_ucs[2];
  buff[10] = param.d_ucs[3];
  buff[11] = param.d_ucs[4];
  buff[12] = param.d_ucs[5];
  buff[13] = param.d_ucs[6];
  buff[14] = param.d_ucs[7];
  param.d_double = measurehcho;
  _float_to_double(&param);
  buff[15] = param.d_ucs[0];
  buff[16] = param.d_ucs[1];
  buff[17] = param.d_ucs[2];
  buff[18] = param.d_ucs[3];
  buff[19] = param.d_ucs[4];
  buff[20] = param.d_ucs[5];
  buff[21] = param.d_ucs[6];
  buff[22] = param.d_ucs[7];
  for (i = 0; i < UART_MSG_FOOT_LEN; i++) {
      buff[i + 23] = g_uart_send_foot[i];
  }
  _uart_send_impl(buff, 25);
}

