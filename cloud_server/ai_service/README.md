# AI服务部署指南

## 概述

本文档说明如何在ECS服务器上部署AI服务，实现心率异常检测、跌倒检测、睡眠分析、健康趋势预测和AI语音助手功能。

### 启动时提示「模型文件不存在」

若控制台出现 `模型文件不存在，将使用规则检测` 等提示，**属于正常现象**：未在 `ai_service/models/` 下放置 `.pkl` 时，各模块会自动退回到**规则/阈值/统计**逻辑，接口仍可返回 200。需要机器学习模型时，在 `ai_service` 目录执行 `python train_models.py`（需已安装依赖），生成 `models/*.pkl` 后重启 Flask 即可。千问对话 `/api/qwen_chat` 不依赖这些本地模型，仅需配置 `QWEN_API_KEY`。

生产环境请用 **gunicorn/waitress** 等 WSGI 服务替代 Flask 自带的开发服务器（控制台中的 `WARNING: This is a development server`）。

---

## 一、阿里云配置

### 1.1 开通阿里云服务

1. 登录阿里云控制台 (https://console.aliyun.com)
2. 开通以下服务:
   - **机器学习PAI** (可选，用于模型训练)
   - **语音合成服务** (nls-gateway)
   - **智能对话服务** (可选，dashscope)

### 1.2 获取API密钥

1. 登录阿里云控制台
2. 进入 "AccessKey管理"
3. 创建AccessKey，保存:
   - AccessKeyId
   - AccessKeySecret
4. 获取语音合成Appkey:
   - 进入 "智能语音交互"
   - 创建应用，获取Appkey

---

## 二、ECS环境配置

### 2.1 安装Python依赖

```bash
# 连接ECS服务器
ssh root@your-ecs-ip

# 安装Python 3.8+
python3 --version

# 创建AI服务目录
mkdir -p ~/ai_service
cd ~/ai_service

# 安装依赖
pip3 install -r requirements.txt
```

### 2.2 配置环境变量

```bash
# 编辑环境变量配置文件
nano ~/.bashrc

# 添加以下内容:
export ALIYUN_ACCESS_KEY_ID="your_access_key_id"
export ALIYUN_ACCESS_KEY_SECRET="your_access_key_secret"
export ALIYUN_APPKEY="your_appkey"
export FLASK_ENV=production
export PORT=5000

# 生效配置
source ~/.bashrc
```

---

## 三、部署AI服务

### 3.1 复制项目文件

将 `cloud_server/ai_service` 目录上传到ECS服务器:

```bash
scp -r ./cloud_server/ai_service root@your-ecs-ip:~/ai_service/
```

### 3.2 启动AI服务

```bash
cd ~/ai_service

# 使用systemd管理服务
nano /etc/systemd/system/ai-service.service
```

创建服务文件:

```ini
[Unit]
Description=AI Health Service
After=network.target

[Service]
Type=simple
User=root
WorkingDirectory=/root/ai_service
ExecStart=/usr/bin/python3 app.py
Restart=always
Environment=ALIYUN_ACCESS_KEY_ID=your_key
Environment=ALIYUN_ACCESS_KEY_SECRET=your_secret
Environment=ALIYUN_APPKEY=your_appkey

[Install]
WantedBy=multi-user.target
```

启动服务:

```bash
systemctl daemon-reload
systemctl enable ai-service
systemctl start ai-service
systemctl status ai-service
```

### 3.3 验证AI服务

```bash
# 测试健康检查
curl http://localhost:5000/health

# 测试心率检测
curl -X POST http://localhost:5000/api/ai/heart_anomaly \
  -H "Content-Type: application/json" \
  -d '{"heart_rate": 75, "ibi_data": [], "duration": 60}'
```

---

## 四、配置Node.js后端

### 4.1 安装依赖

```bash
cd cloud_server
npm install axios
```

### 4.2 启动服务

```bash
# 启用AI服务
export ENABLE_AI=true
export AI_SERVICE_URL=http://localhost:5000

# 启动Node.js服务
node server.js 8080 8081
```

---

## 五、使用说明

### 5.1 功能测试

1. 登录Web界面
2. 进入 "AI分析" 页面
3. 测试各项功能:
   - 心率异常检测
   - 跌倒检测
   - 睡眠质量分析
   - 健康趋势预测
4. 进入 "AI语音助手" 页面
5. 输入健康问题，测试语音回答

### 5.2 API接口说明

| 接口 | 方法 | 说明 |
|------|------|------|
| `/api/ai/heart_anomaly` | POST | 心率异常检测 |
| `/api/ai/fall_detect` | POST | 跌倒检测 |
| `/api/ai/sleep_analyze` | POST | 睡眠分析 |
| `/api/ai/health_trend` | POST | 健康趋势预测 |
| `/api/ai/voice` | POST | 语音合成 |
| `/api/ai/health_score/:deviceId` | GET | 健康评分 |
| `/api/ai/chat` | POST | AI对话 |

---

## 六、模型训练(可选)

如需训练自定义模型:

```bash
cd ~/ai_service
python3 train_models.py
```

训练后的模型保存在 `models/` 目录:

- `heart_anomaly_model.pkl` - 心率异常检测
- `fall_detect_model.pkl` - 跌倒检测
- `sleep_model.pkl` - 睡眠分析
- `health_trend_model.pkl` - 健康趋势预测

---

## 七、常见问题

### Q1: AI服务无法启动
A: 检查Python版本和依赖是否正确安装，查看日志: `journalctl -u ai-service`

### Q2: 语音合成无声音
A: 确认阿里云配置正确，检查Appkey是否有效

### Q3: 心率检测不准确
A: 可以收集更多真实数据，重新训练模型

### Q4: 前端无法连接AI服务
A: 检查防火墙是否开放5000端口，检查ENABLE_AI环境变量

---

## 八、安全建议

1. 定期更换阿里云AccessKey
2. 使用防火墙限制AI服务访问
3. 定期备份模型文件
4. 监控服务运行状态
5. 启用HTTPS(可选)