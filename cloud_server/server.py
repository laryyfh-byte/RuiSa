#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
RA6M5 + W800 云端服务器
功能: 接收设备上报的字符串协议数据 (VITALS/ALARM/HEARTBEAT)，提供 REST API 和 Web 前端
用法: python server.py [TCP端口] [HTTP端口]，例如 python server.py 80 8081
注意: 设备连 TCP 端口；Web 请访问 HTTP 端口 (如 http://服务器IP:8081)
"""

import socket
import threading
import json
import time
from http.server import HTTPServer, BaseHTTPRequestHandler
from urllib.parse import urlparse, parse_qs
import socketserver

# ==================== 全局存储 ====================
# 简化版: 使用内存存储，可替换为SQLite/MySQL
DATA_STORE = {
    "vitals_history": [],   # 生命体征历史 [(timestamp, bpm, ibi), ...]
    "alarms": [],            # 报警记录 [(timestamp, kind, device), ...]
    "latest_vitals": None,   # 最新一条
    "device_status": {}      # 设备状态
}
MAX_HISTORY = 200  # 最多保存最近200条
OFFLINE_THRESHOLD = 60  # 设备超过60秒无心跳则视为离线

def check_device_online_status():
    """定期检查设备在线状态，超时则设为离线"""
    while True:
        try:
            current_time = time.time()
            for device, info in DATA_STORE["device_status"].items():
                last_seen = info.get("last_seen", 0)
                if current_time - last_seen > OFFLINE_THRESHOLD:
                    if info.get("online", False):
                        info["online"] = False
                        print(f"[离线检测] 设备 {device!r} 已离线 (超过{OFFLINE_THRESHOLD}秒无心跳)")
        except Exception as e:
            print(f"[离线检测] 错误: {e}")
        time.sleep(10)  # 每10秒检查一次

# ==================== TCP 服务器 (接收设备数据) ====================
def _is_http_request(first_line):
    """判断是否为 HTTP 请求（浏览器误连设备端口时）"""
    s = first_line.strip().upper()
    return s.startswith(('GET ', 'POST ', 'HEAD ', 'PUT ', 'DELETE ', 'OPTIONS ')) or s.startswith('HTTP/')

def handle_tcp_client(client_sock, addr):
    """处理TCP客户端连接：区分设备协议与误连的 HTTP 请求"""
    print(f"[TCP] Client connected: {addr}")
    buffer = ""
    first_line_seen = False
    is_http_client = False

    try:
        while True:
            data = client_sock.recv(1024)
            if not data:
                break

            buffer += data.decode('utf-8')

            # 按行处理 (每条协议以 \r\n 结尾)
            while '\r\n' in buffer:
                line, buffer = buffer.split('\r\n', 1)
                if not line.strip():
                    continue

                # 首次收到数据：判断是设备协议还是 HTTP
                if not first_line_seen:
                    first_line_seen = True
                    if _is_http_request(line):
                        is_http_client = True
                        # 从已收数据中解析 Host 头，用于重定向到正确地址
                        host = "localhost"
                        for hline in (line + "\r\n" + buffer).split("\r\n"):
                            if hline.lower().startswith("host:"):
                                host = hline[5:].strip().split(":")[0].strip() or host
                                break
                        redirect = (
                            "HTTP/1.1 302 Found\r\n"
                            "Location: http://%s:8081/\r\n"
                            "Content-Length: 0\r\n\r\n"
                        ) % host
                        try:
                            client_sock.send(redirect.encode('utf-8'))
                        except Exception:
                            pass
                        break

                if is_http_client:
                    break

                # 设备协议：字符串格式
                process_device_data(line)
                # 发送字符串协议 ACK
                ack = "ACK,ok\r\n"
                try:
                    client_sock.send(ack.encode('utf-8'))
                except Exception:
                    pass

        if is_http_client:
            print(f"[TCP] HTTP client (redirect sent): {addr}")
    except Exception as e:
        print(f"[TCP] Error: {e}")
    finally:
        client_sock.close()
        print(f"[TCP] Client disconnected: {addr}")

def process_device_data(text_str):
    """解析并存储设备上报的数据 (字符串协议)"""
    try:
        # 去除首尾空白
        text_str = text_str.strip()
        print(f"[DATA] {text_str}")

        # 按逗号分割，并去掉每段首尾空格，避免解析异常
        parts = [p.strip() for p in text_str.split(',')]
        if len(parts) < 2:
            print(f"[ERROR] Invalid format: {text_str}")
            return

        msg_type = parts[0].upper()

        if msg_type == "VITALS":
            # 格式: VITALS,device,bpm,ibi,timestamp
            if len(parts) < 5:
                print(f"[ERROR] VITALS format error: {text_str}")
                return
            device = parts[1]
            bpm = int(parts[2])
            ibi = int(parts[3])
            timestamp = int(parts[4])

            record = (timestamp, bpm, ibi)
            DATA_STORE["vitals_history"].append(record)
            DATA_STORE["latest_vitals"] = record
            DATA_STORE["device_status"][device] = {"last_seen": timestamp, "online": True}

            # 保持历史记录不超过上限
            if len(DATA_STORE["vitals_history"]) > MAX_HISTORY:
                DATA_STORE["vitals_history"] = DATA_STORE["vitals_history"][-MAX_HISTORY:]

        elif msg_type == "ALARM":
            # 格式: ALARM,device,kind,timestamp
            if len(parts) < 4:
                print(f"[ERROR] ALARM format error: {text_str}")
                return
            device = parts[1].strip()
            kind = parts[2].strip()
            timestamp = int(parts[3])

            record = (timestamp, kind, device)
            DATA_STORE["alarms"].append(record)
            DATA_STORE["device_status"][device] = {"last_seen": timestamp, "online": True, "alarm": kind}

            # 保持报警记录不超过上限
            if len(DATA_STORE["alarms"]) > MAX_HISTORY:
                DATA_STORE["alarms"] = DATA_STORE["alarms"][-MAX_HISTORY:]

        elif msg_type == "HEARTBEAT":
            # 格式: HEARTBEAT,device,timestamp
            if len(parts) < 3:
                print(f"[ERROR] HEARTBEAT format error: {text_str}")
                return
            device = parts[1].strip()
            try:
                timestamp = int(parts[2].strip())
            except ValueError:
                print(f"[ERROR] HEARTBEAT timestamp 无效: {parts[2]!r}")
                return

            DATA_STORE["device_status"][device] = {"last_seen": timestamp, "online": True}
            print(f"[OK] 设备 {device!r} 已在线 (心跳)，当前设备数: {len(DATA_STORE['device_status'])}")

        else:
            print(f"[ERROR] Unknown message type: {msg_type}")

    except Exception as e:
        print(f"[ERROR] Process data error: {e}")

def start_tcp_server(port=8080):
    """启动TCP服务器"""
    server_sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    server_sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    server_sock.bind(('0.0.0.0', port))
    server_sock.listen(5)
    print(f"[TCP] Server listening on port {port}")
    
    while True:
        client_sock, addr = server_sock.accept()
        thread = threading.Thread(target=handle_tcp_client, args=(client_sock, addr))
        thread.daemon = True
        thread.start()

# ==================== HTTP 服务器 (Web前端+API) ====================
class RequestHandler(BaseHTTPRequestHandler):
    def do_GET(self):
        parsed = urlparse(self.path)
        path = parsed.path
        query = parse_qs(parsed.query)
        
        # API路由 - 返回JSON
        if path == "/api/vitals/latest":
            self.send_response(200)
            self.send_header('Content-type', 'application/json')
            self.send_header('Access-Control-Allow-Origin', '*')
            self.end_headers()
            latest = DATA_STORE["latest_vitals"]
            if latest:
                resp = {
                    "timestamp": latest[0],
                    "bpm": latest[1],
                    "ibi": latest[2]
                }
            else:
                resp = {"bpm": 0, "ibi": 0}
            self.wfile.write(json.dumps(resp).encode())
            
        elif path == "/api/vitals/history":
            self.send_response(200)
            self.send_header('Content-type', 'application/json')
            self.send_header('Access-Control-Allow-Origin', '*')
            self.end_headers()
            limit = int(query.get('limit', [50])[0])
            history = DATA_STORE["vitals_history"][-limit:]
            resp = [
                {"timestamp": h[0], "bpm": h[1], "ibi": h[2]} 
                for h in history
            ]
            self.wfile.write(json.dumps(resp).encode())
            
        elif path == "/api/alarms/recent":
            self.send_response(200)
            self.send_header('Content-type', 'application/json')
            self.send_header('Access-Control-Allow-Origin', '*')
            self.end_headers()
            limit = int(query.get('limit', [20])[0])
            alarms = DATA_STORE["alarms"][-limit:]
            resp = [
                {"timestamp": a[0], "kind": a[1], "device": a[2]} 
                for a in alarms
            ]
            self.wfile.write(json.dumps(resp).encode())
            
        elif path == "/api/status":
            self.send_response(200)
            self.send_header('Content-type', 'application/json')
            self.send_header('Access-Control-Allow-Origin', '*')
            self.send_header('Cache-Control', 'no-store, no-cache, must-revalidate')
            self.end_headers()
            resp = DATA_STORE["device_status"]
            self.wfile.write(json.dumps(resp).encode())
            
        elif path == "/" or path == "/index.html":
            self.send_response(200)
            self.send_header('Content-type', 'text/html; charset=utf-8')
            self.end_headers()
            html = get_html_page()
            self.wfile.write(html.encode('utf-8'))
            
        else:
            self.send_response(404)
            self.send_header('Content-type', 'application/json')
            self.send_header('Access-Control-Allow-Origin', '*')
            self.end_headers()
            self.wfile.write(json.dumps({"error": "not found"}).encode())
    
    def log_message(self, format, *args):
        print(f"[HTTP] {args[0]}")

def get_html_page():
    """生成Web前端页面"""
    return '''<!DOCTYPE html>
<html lang="zh-CN">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0">
    <title>RA6M5 健康监护平台</title>
    <script src="https://cdn.jsdelivr.net/npm/echarts@5.4.3/dist/echarts.min.js"></script>
    <style>
        * { margin: 0; padding: 0; box-sizing: border-box; }
        body { font-family: "Segoe UI", Arial, sans-serif; background: #f5f7fa; padding: 20px; }
        .container { max-width: 1200px; margin: 0 auto; }
        h1 { color: #333; margin-bottom: 20px; text-align: center; }
        .status-bar { background: #fff; padding: 15px; border-radius: 8px; margin-bottom: 20px; 
                      display: flex; justify-content: space-around; flex-wrap: wrap; }
        .status-item { text-align: center; padding: 10px 20px; }
        .status-label { color: #666; font-size: 14px; }
        .status-value { font-size: 24px; font-weight: bold; color: #2196F3; }
        .status-value.online { color: #4CAF50; }
        .status-value.offline { color: #f44336; }
        .status-value.alarm { color: #ff9800; }
        .grid { display: grid; grid-template-columns: 2fr 1fr; gap: 20px; }
        @media (max-width: 768px) { .grid { grid-template-columns: 1fr; } }
        .card { background: #fff; border-radius: 8px; padding: 20px; box-shadow: 0 2px 8px rgba(0,0,0,0.1); }
        .card h2 { color: #333; margin-bottom: 15px; font-size: 18px; border-bottom: 1px solid #eee; padding-bottom: 10px; }
        #bpm-chart { width: 100%; height: 300px; }
        .alarm-list { max-height: 300px; overflow-y: auto; }
        .alarm-item { padding: 10px; border-bottom: 1px solid #f0f0f0; display: flex; justify-content: space-between; }
        .alarm-item:last-child { border-bottom: none; }
        .alarm-time { color: #999; font-size: 12px; }
        .alarm-kind { padding: 2px 8px; border-radius: 4px; font-size: 12px; }
        .alarm-kind.fall { background: #ffebee; color: #c62828; }
        .alarm-kind.bpm_high { background: #fff3e0; color: #ef6c00; }
        .alarm-kind.bpm_low { background: #e3f2fd; color: #1565c0; }
        .timestamp { color: #999; font-size: 12px; text-align: center; margin-top: 10px; }
    </style>
</head>
<body>
    <div class="container">
        <h1>RA6M5 健康监护平台</h1>
        
        <div class="status-bar">
            <div class="status-item">
                <div class="status-label">当前心率</div>
                <div class="status-value" id="current-bpm">--</div>
            </div>
            <div class="status-item">
                <div class="status-label">当前IBI</div>
                <div class="status-value" id="current-ibi">--</div>
            </div>
            <div class="status-item">
                <div class="status-label">设备状态</div>
                <div class="status-value" id="device-status">离线</div>
            </div>
            <div class="status-item">
                <div class="status-label">最后更新</div>
                <div class="status-value" id="last-update">--</div>
            </div>
        </div>
        
        <div class="grid">
            <div class="card">
                <h2>心率趋势</h2>
                <div id="bpm-chart"></div>
            </div>
            <div class="card">
                <h2>报警记录</h2>
                <div class="alarm-list" id="alarm-list">
                    <div style="text-align:center;color:#999;padding:20px;">暂无报警</div>
                </div>
            </div>
        </div>
        
        <div class="timestamp">页面自动刷新间隔: 3秒</div>
    </div>

    <script>
        // ECharts图表初始化
        var chart = echarts.init(document.getElementById('bpm-chart'));
        var bpmData = [];
        var timeData = [];
        
        chart.setOption({
            tooltip: { trigger: 'axis' },
            grid: { left: 50, right: 20, top: 30, bottom: 30 },
            xAxis: { type: 'category', data: timeData, boundaryGap: false },
            yAxis: { type: 'value', min: 40, max: 140, name: 'BPM' },
            series: [{
                name: '心率',
                type: 'line',
                data: bpmData,
                smooth: true,
                lineStyle: { color: '#2196F3', width: 2 },
                areaStyle: { color: 'rgba(33,150,243,0.1)' },
                markLine: {
                    data: [
                        { yAxis: 50, name: '低', lineStyle: { color: '#f44336' } },
                        { yAxis: 120, name: '高', lineStyle: { color: '#ff9800' } }
                    ]
                }
            }]
        });
        
        function formatTime(ts) {
            var d = new Date(ts * 1000);
            return d.getHours().toString().padStart(2,'0') + ':' + 
                   d.getMinutes().toString().padStart(2,'0') + ':' + 
                   d.getSeconds().toString().padStart(2,'0');
        }
        
        function fetchData() {
            // 获取最新数据
            fetch('/api/vitals/latest')
                .then(r => r.json())
                .then(data => {
                    document.getElementById('current-bpm').textContent = data.bpm || '--';
                    document.getElementById('current-ibi').textContent = data.ibi || '--';
                    if (data.timestamp) {
                        document.getElementById('last-update').textContent = formatTime(data.timestamp);
                    }
                });
            
            // 获取历史数据
            fetch('/api/vitals/history?limit=50')
                .then(r => r.json())
                .then(data => {
                    bpmData = data.map(d => d.bpm);
                    timeData = data.map(d => formatTime(d.timestamp));
                    chart.setOption({
                        xAxis: { data: timeData },
                        series: [{ data: bpmData }]
                    });
                });
            
            // 获取设备状态（加时间戳避免缓存；必须通过本服务器打开页面，不能以静态文件打开）
            fetch('/api/status?t=' + Date.now())
                .then(function(r) {
                    if (!r.ok) throw new Error('status ' + r.status);
                    return r.json();
                })
                .then(function(data) {
                    var statusEl = document.getElementById('device-status');
                    var keys = Object.keys(data);
                    if (keys.length > 0) {
                        var dev = data[keys[0]];
                        if (dev && dev.online) {
                            statusEl.textContent = '在线';
                            statusEl.className = 'status-value online';
                        } else {
                            statusEl.textContent = '离线';
                            statusEl.className = 'status-value offline';
                        }
                    } else {
                        statusEl.textContent = '离线';
                        statusEl.className = 'status-value offline';
                    }
                })
                .catch(function(err) {
                    console.error('[设备状态] 请求失败:', err);
                    var statusEl = document.getElementById('device-status');
                    statusEl.textContent = '离线(接口异常)';
                    statusEl.className = 'status-value offline';
                });
            
            // 获取报警列表
            fetch('/api/alarms/recent?limit=10')
                .then(r => r.json())
                .then(data => {
                    var list = document.getElementById('alarm-list');
                    if (data.length === 0) {
                        list.innerHTML = '<div style="text-align:center;color:#999;padding:20px;">暂无报警</div>';
                    } else {
                        list.innerHTML = data.map(a => 
                            '<div class="alarm-item">' +
                                '<span class="alarm-time">' + formatTime(a.timestamp) + '</span>' +
                                '<span class="alarm-kind ' + a.kind + '">' + 
                                (a.kind === 'fall' ? '跌倒' : a.kind === 'bpm_high' ? '心率过高' : '心率过低') + 
                                '</span>' +
                            '</div>'
                        ).join('');
                    }
                });
        }
        
        // 初始加载
        fetchData();
        
        // 定时刷新
        setInterval(fetchData, 3000);
        
        // 窗口大小变化时重绘图表
        window.addEventListener('resize', function() {
            chart.resize();
        });
    </script>
</body>
</html>'''

def start_http_server(port=8081):
    """启动HTTP服务器"""
    server = HTTPServer(('0.0.0.0', port), RequestHandler)
    print(f"[HTTP] Web server running at http://localhost:{port}")
    server.serve_forever()

# ==================== 主入口 ====================
if __name__ == "__main__":
    import sys
    
    tcp_port = 8080
    http_port = 8081
    
    if len(sys.argv) > 1:
        tcp_port = int(sys.argv[1])
    if len(sys.argv) > 2:
        http_port = int(sys.argv[2])
    
    print("=" * 50)
    print("RA6M5 + W800 云端服务器")
    print(f"TCP接收端口: {tcp_port} (设备连此端口)")
    print(f"HTTP前端端口: {http_port}")
    try:
        import socket
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("8.8.8.8", 80))
        local_ip = s.getsockname()[0]
        s.close()
        print(f"本机IP(供设备连接): {local_ip}")
    except Exception:
        pass
    print("若设备连不上: 控制面板->防火墙->高级->入站规则->新建规则->端口8080(TCP)->允许")
    print("=" * 50)
    
    # 启动TCP服务器线程
    tcp_thread = threading.Thread(target=start_tcp_server, args=(tcp_port,))
    tcp_thread.daemon = True
    tcp_thread.start()
    
    # 启动离线检测线程
    offline_thread = threading.Thread(target=check_device_online_status)
    offline_thread.daemon = True
    offline_thread.start()
    
    # 启动HTTP服务器 (主线程)
    start_http_server(http_port)
