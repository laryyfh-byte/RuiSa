#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
模拟设备连接测试脚本
用于验证服务端是否正常接收字符串协议并显示「在线」
用法: python test_device.py [服务器IP] [端口] [心跳间隔秒数]
示例: python test_device.py 47.95.179.158 80 10
      python test_device.py 127.0.0.1 80 5
      (按 Ctrl+C 停止发送)
"""

import socket
import sys
import time

def main():
    host = sys.argv[1] if len(sys.argv) > 1 else "127.0.0.1"
    port = int(sys.argv[2]) if len(sys.argv) > 2 else 80
    interval = int(sys.argv[3]) if len(sys.argv) > 3 else 10  # 心跳间隔，默认10秒

    print("连接服务器 %s:%d ..." % (host, port))
    try:
        sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        sock.settimeout(300)  # 保持长连接，设置较长超时
        sock.connect((host, port))
        print("已连接，持续发送 HEARTBEAT (按 Ctrl+C 停止)...")
        
        try:
            while True:
                msg = "HEARTBEAT,RA6M5_001,%d\r\n" % int(time.time())
                sock.send(msg.encode("utf-8"))
                print("已发送: %r" % msg.strip())
                time.sleep(interval)  # 每隔 interval 秒发送一次
        except KeyboardInterrupt:
            print("\n用户中断，停止发送")
        
        sock.close()
        print("连接已关闭")
        print("请刷新网页 http://%s:8081 查看设备状态" % host)
    except Exception as e:
        print("失败: %s" % e)
        print("请检查: 1) 服务器已启动  2) 防火墙放行端口 %d  3) IP 是否正确" % port)
        sys.exit(1)

if __name__ == "__main__":
    main()
