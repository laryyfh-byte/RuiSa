# 阿里云ECS部署指南 - RA6M5健康监护云端

## 一、服务器环境准备

### 1. 远程连接到ECS
- 使用**远程桌面连接(RDP)**连接到您的阿里云ECS
- IP: `47.95.179.158`
- 用户名: 购买时设置的Administrator账户

### 2. 安装Node.js
在ECS上执行以下步骤：

1. 下载Node.js LTS版本
   打开浏览器访问: https://nodejs.org/dist/v20.18.0/node-v20.18.0-x64.msi

2. 运行安装程序，勾选"Add to PATH"，一路Next完成安装

3. 打开**命令提示符(CMD)**验证安装：
```
node -v
npm -v
```
应该显示 v20.x.x 版本

---

## 二、上传项目文件

### 方法1：使用Git（推荐）
在ECS上打开CMD，执行：
```bash
cd C:\
git clone https://github.com/your-repo/RA_Health_System_RTOS.git
cd RA_Health_System_RTOS\cloud_server
npm install
```

### 方法2：手动上传
1. 在本机压缩 `cloud_server` 文件夹为 `cloud_server.zip`
2. 通过远程桌面连接到ECS
3. 将压缩包拖到ECS桌面，解压到 `C:\cloud_server`

---

## 三、安装依赖

在ECS的cloud_server目录下打开CMD：
```bash
cd C:\cloud_server
npm install
```

---

## 四、配置防火墙

阿里云安全组已开放端口，还需要检查ECS内部防火墙：

1. 打开**Windows防火墙高级设置**
2. 入站规则 -> 新建规则
3. 端口: 8080, 8081 (TCP)
4. 允许连接 -> 下一步 -> 完成

---

## 五、启动服务

### 方式1：直接运行（测试用）
```bash
cd C:\cloud_server
node server.js
```

### 方式2：PM2进程管理（生产推荐）
```bash
npm install -g pm2
pm2 start server.js --name health-iot
pm2 save
pm2 startup
```

### 方式3：Windows服务自启动
创建启动脚本 `start.bat`：
```batch
@echo off
cd C:\cloud_server
start "Health IoT Server" node server.js
exit
```

放到开始菜单的**启动**文件夹中，实现开机自启。

---

## 六、验证部署

1. 在ECS本地浏览器访问: http://localhost:8081
2. 在本地电脑浏览器访问: http://47.95.179.158:8081
3. 登录测试：
   - 用户名: admin
   - 密码: admin123

---

## 七、设备接入配置

修改设备端的服务器地址为阿里云ECS IP：

在设备代码(w800_wifi.c或其他配置中)：
```
服务器地址: 47.95.179.158
端口: 8080
```

设备即可通过TCP上报数据。

---

## 八、常用命令

```bash
# 查看PM2运行状态
pm2 status

# 查看日志
pm2 logs health-iot

# 重启服务
pm2 restart health-iot

# 停止服务
pm2 stop health-iot
```

---

## 九、访问地址汇总

| 服务 | 地址 |
|------|------|
| Web前端 | http://47.95.179.158:8081 |
| 设备TCP接入 | tcp://47.95.179.158:8080 |
| API接口 | http://47.95.179.158:8081/api/* |

---

## 十、注意事项

1. **域名绑定（可选）**：如果需要用域名访问，可以购买域名并备案，然后配置DNS解析

2. **数据持久化**：数据库文件在 `cloud_server\data\health_iot.db`，建议定期备份

3. **HTTPS（可选）**：后续可以申请免费SSL证书启用HTTPS

4. **端口冲突**：确保8080和8081端口没有被其他程序占用

---

## 快速部署脚本

在ECS的C盘根目录创建 `deploy.bat`：

```batch
@echo off
echo ===== RA6M5 健康监护云端部署 =====
echo.

echo [1/4] 创建目录...
if not exist C:\cloud_server mkdir C:\cloud_server

echo [2/4] 复制文件提示...
echo 请将本地 cloud_server 文件夹内容复制到 C:\cloud_server
echo 按任意键继续...
pause >nul

echo [3/4] 安装依赖...
cd C:\cloud_server
call npm install

echo [4/4] 启动服务...
start "Health IoT Server" node server.js

echo.
echo ===== 部署完成 =====
echo 请访问: http://localhost:8081
echo.
pause
```

---

如有问题，请查看服务器日志或联系技术支持。
