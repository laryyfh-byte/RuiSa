/**
 * RA6M5 健康监护云端服务器 (Node.js版)
 *
 * 权限隔离架构（RBAC + Socket 房间）：
 *   ┌──────────────────────────────────────────────────────┐
 *   │  家属 (family) 登录后 JWT payload 携带 patientCode    │
 *   │  → 加入 room_patient_<patientCode>                   │
 *   │  → 只接收该患者的数据                                 │
 *   │  → REST API 通过 bindingModel 过滤                  │
 *   ├──────────────────────────────────────────────────────┤
 *   │  管理员 (admin) 登录后无 patientCode                │
 *   │  → 加入 room_admin                                  │
 *   │  → 接收所有患者的数据                                │
 *   │  → REST API 无过滤                                 │
 *   └──────────────────────────────────────────────────────┘
 *
 * 数据镜像：
 *   RA6M5_001 (唯一硬件) → 张三(P001) 原始数据
 *                       → 李四(P002) 镜像数据（±随机扰动）
 *
 * 使用: node server.js [TCP端口] [HTTP端口]
 * 默认: node server.js 8080 8081
 */

const express = require('express');
const http = require('http');
const socketIo = require('socket.io');
const cors = require('cors');
const path = require('path');
const net = require('net');
const jwt = require('jsonwebtoken');
const axios = require('axios');

// 引入数据库和模型
const db = require('./config/database');
const userModel = require('./models/user');
const deviceModel = require('./models/device');
const bindingModel = require('./models/binding');
const vitalsModel = require('./models/vitals');
const alarmModel = require('./models/alarm');
const patientModel = require('./models/patient');
const { generateToken, JWT_SECRET, authMiddleware, adminMiddleware } = require('./middleware/auth');
const { canAccessDevice, canAccessPatient } = require('./middleware/rbac');

// ==================== AI服务配置 ====================
const AI_SERVICE_URL = process.env.AI_SERVICE_URL || 'http://localhost:5000';
const ENABLE_AI = process.env.ENABLE_AI === 'true';
const AI_HTTP_TIMEOUT_MS = parseInt(process.env.AI_HTTP_TIMEOUT_MS || '20000', 10);
const AI_QWEN_TIMEOUT_MS = parseInt(process.env.AI_QWEN_TIMEOUT_MS || '120000', 10);

// ==================== 诊断开关 ====================
// 设为 'true' 时：每个 TCP chunk 到达时打印原始 hex + 字符串（排查 VITALS 是否真到）
// 用完记得改回 'false'，否则日志刷屏
const DEBUG_TCP_RAW = process.env.DEBUG_TCP_RAW === 'true';

// ==================== 启动参数 ====================
const TCP_PORT = process.argv[2] ? parseInt(process.argv[2]) : 8080;
const HTTP_PORT = process.argv[3] ? parseInt(process.argv[3]) : 8081;

// ==================== 数据镜像配置 ====================
// 硬件真实设备 ID（唯一来源）
const MIRROR_SOURCE_DEVICE = 'RA6M5_001';
// 镜像目标：李四
const MIRROR_PATIENT_LISI = {
    patientId: null,     // 数据库 ID，seedTestData 中填充
    patientCode: 'P002',
    patientName: '李四'
};

// ==================== 全局实时数据存储 ====================
// latestByPatient: { patientCode: { ...vitals, online, timestamp } }
const GLOBAL_DATA = {
    latestByPatient: {},  // 按 patientCode 索引（支持一主多从）
    deviceStatus: {},      // { deviceId: { online, lastSeen, alarm, fall, sos } }
    connectedDevices: new Set(),
    /** 上一帧 VITALS 的跌倒/SOS 电平，用于上升沿检测（避免设备每秒上报 FALL=1 时重复弹窗） */
    lastVitalsAlarmState: {}  // deviceId -> { fall: 0|1, sos: 0|1 }
};

// ==================== Express & Socket.io ====================
const app = express();
const server = http.createServer(app);
const io = socketIo(server, {
    cors: { origin: '*', methods: ['GET', 'POST'] }
});

app.use(cors());
app.use(express.json());
app.use(express.static(path.join(__dirname, 'public')));

// ==================== Socket.io 房间隔离 ====================
// 房间设计：
//   room_patient_<patientCode> : 特定患者的专属房间（张三/李四家属各自房间）
//   room_admin                  : 管理员房间（接收所有数据）
io.on('connection', (socket) => {
    console.log('[Socket] 连接:', socket.id);

    // 认证：前端登录后发送 auth 事件，附上 token
    socket.on('auth', (token) => {
        try {
            const decoded = jwt.verify(token, JWT_SECRET);
            socket.userId = decoded.id;
            socket.username = decoded.username;
            socket.role = decoded.role;
            socket.patientCode = decoded.patientCode || null;  // 家属有，admin 为 null

            if (decoded.role === 'admin') {
                // --- 管理员：加入 admin 房间 ---
                socket.join('room_admin');
                console.log(`[Socket] 管理员 ${decoded.username} → room_admin`);
                // 发所有患者的实时数据
                socket.emit('init-data', {
                    latestByPatient: GLOBAL_DATA.latestByPatient,
                    deviceStatus: GLOBAL_DATA.deviceStatus
                });

            } else if (decoded.role === 'family' && decoded.patientCode) {
                // --- 家属：通过 patientCode 加入专属患者房间 ---
                socket.join(`room_patient_${decoded.patientCode}`);
                console.log(`[Socket] 家属 ${decoded.username} → room_patient_${decoded.patientCode}`);

                // 只发该患者自己的实时数据
                const myPatientData = GLOBAL_DATA.latestByPatient[decoded.patientCode] || {};
                socket.emit('init-data', {
                    latestByPatient: { [decoded.patientCode]: myPatientData },
                    deviceStatus: GLOBAL_DATA.deviceStatus
                });

            } else {
                // 未知角色：只能广播，不发数据
                socket.emit('init-data', { latestByPatient: {}, deviceStatus: {} });
            }

        } catch (err) {
            socket.emit('auth-error', 'Token无效');
        }
    });

    socket.on('disconnect', () => {
        console.log('[Socket] 断开:', socket.id);
    });
});

// ==================== 精准推送函数（只发给有权限的人）====================
// 推送给特定患者房间（自动包含该患者的家属）
function emitToPatient(patientCode, event, data) {
    io.to(`room_patient_${patientCode}`).emit(event, data);
}

// 推送给管理员房间
function emitToAdmin(event, data) {
    io.to('room_admin').emit(event, data);
}

// 同时推送给患者 + 管理员（数据镜像时用）
function emitToPatientAndAdmin(patientCode, event, data) {
    emitToPatient(patientCode, event, data);
    emitToAdmin(event, data);
}

// ==================== AI 服务调用 ====================
async function callAIService(endpoint, data, timeoutMs = AI_HTTP_TIMEOUT_MS) {
    if (!ENABLE_AI) return null;
    try {
        const response = await axios.post(`${AI_SERVICE_URL}${endpoint}`, data, { timeout: timeoutMs });
        return response.data;
    } catch (err) {
        const detail = err.code === 'ECONNABORTED'
            ? `超时(${timeoutMs}ms)，可设环境变量 AI_QWEN_TIMEOUT_MS 加大`
            : err.message;
        console.error(`[AI] 调用失败: ${detail}`);
        return null;
    }
}

// ==================== 数据镜像函数 ====================
// 对原始体征做随机扰动，模拟李四与张三的差异
function applyMirrorVariation(orig) {
    return {
        bpm:   Math.max(40,  Math.min(200, orig.bpm  + Math.floor(Math.random() * 5) - 2)),
        ibi:   Math.max(300, Math.min(1500, orig.ibi + Math.floor(Math.random() * 51) - 25)),
        hrv:   Math.max(0,   orig.hrv + Math.floor(Math.random() * 11) - 5),
        tvoc:  Math.max(0,   orig.tvoc + Math.floor(Math.random() * 11) - 5),
        co2:   Math.max(300, orig.co2  + Math.floor(Math.random() * 51) - 25),
        hcho:  Math.max(0,   parseFloat((orig.hcho + Math.random() * 0.06 - 0.03).toFixed(3))),
        fall:  orig.fall,
        sos:   orig.sos
    };
}

// ==================== TCP 服务器 ====================
function isHTTPRequest(firstLine) {
    return /^(GET|POST|HTTP\/)/i.test(firstLine.trim());
}

function handleTCPClient(clientSocket) {
    // net.createServer 只传入 socket，没有第二个 addr 参数；必须用 socket.remoteAddress/remotePort
    const peerDesc = () =>
        `${clientSocket.remoteAddress || 'unknown'}:${clientSocket.remotePort ?? '?'}`;

    let peer = peerDesc();
    let totalBytes = 0;   // 诊断：本次连接累计收到字节数

    console.log(`[TCP] 设备连接: ${peer}`);
    let buffer = '';

    clientSocket.on('data', (data) => {
        const raw = data.toString('hex');           // hex 用于诊断
        const txt = data.toString();                 // 原始字符串
        const len = data.length;
        totalBytes += len;

        // ========== 诊断：每个 chunk 到达时打印 hex + 字符串 ==========
        if (DEBUG_TCP_RAW) {
            console.log(`[RAW] ${peer} 收到 ${len} bytes | hex=${raw} | txt="${txt.replace(/\r?\n/g, '↵')}"`);
        }

        buffer += txt;
        // 必须用 includes/indexOf；'in' 只用于对象属性，用于字符串会抛 TypeError 导致进程退出
        while (buffer.includes('\r\n')) {
            const line = buffer.split('\r\n')[0];
            buffer = buffer.substring(buffer.indexOf('\r\n') + 2);
            if (!line.trim()) continue;
            if (isHTTPRequest(line)) {
                clientSocket.write('HTTP/1.1 302 Found\r\nLocation: /\r\nContent-Length: 0\r\n\r\n');
                clientSocket.end();
                return;
            }
            processDeviceData(line, clientSocket);
        }
    });

    clientSocket.on('close', () => {
        console.log(`[TCP] 设备断开: ${peer}  (本次累计收 ${totalBytes} bytes)`);
    });
    clientSocket.on('error', (err) => console.error(`[TCP] 错误: ${err.message}`));
}

function parseKeyValueFields(parts, startIdx) {
    const fields = {};
    for (let i = startIdx; i < parts.length - 1; i += 2) {
        fields[parts[i].toUpperCase()] = parts[i + 1];
    }
    return fields;
}

function processDeviceData(textStr, clientSocket) {
    try {
        textStr = textStr.trim();
        console.log(`[DATA] ${textStr}`);
        if (DEBUG_TCP_RAW) {
            console.log(`[RAW] processDeviceData 被调用，原始行为: "${textStr}"`);
        }

        const parts = textStr.split(',').map(p => p.trim());
        if (parts.length < 2) return;

        const msgType = parts[0].toUpperCase();
        const deviceId = parts[1];
        const timestamp = Math.floor(Date.now() / 1000);

        if (!deviceId || deviceId === 'undefined') {
            console.warn(`[TCP] 缺少 deviceId: ${textStr}`);
            return;
        }

        // 确保设备已注册
        if (!deviceModel.findByDeviceId(deviceId)) {
            deviceModel.create({ device_id: deviceId, device_type: 'RA6M5', model: 'RA6M5 Health Terminal', firmware_version: '1.0' });
            console.log(`[DB] 新设备已注册: ${deviceId}`);
        }

        // 查询该设备绑定的患者
        const bindings = bindingModel.findByDeviceId(deviceId);
        // 注意：一个设备可能绑定多个患者（admin 看所有人）
        const primaryBinding = bindings[0] || {};
        const patientId  = primaryBinding.patient_id  || null;
        const patientCode = primaryBinding.patient_code || null;
        const patientName = primaryBinding.patient_name || null;
        const bindingUserId = primaryBinding.user_id || null;

        // 更新设备在线状态
        GLOBAL_DATA.deviceStatus[deviceId] = {
            ...GLOBAL_DATA.deviceStatus[deviceId],
            online: true,
            lastSeen: timestamp
        };

        // ==================== VITALS ====================
        // 固件格式: VITALS,<device>,HR,<bpm>,HRV,<ms>,TVOC,...,TIMESTAMP,<unix>（键值对从索引2起）
        if (msgType === 'VITALS') {
            if (parts.length < 4) {
                console.warn(`[TCP] VITALS 字段过少: ${textStr}`);
                return;
            }
            const fields = parseKeyValueFields(parts, 2);
            const bpm = parseInt(fields['HR'], 10) || parseInt(parts[2], 10) || 0;
            const ibi = parseInt(fields['IBI'], 10) || 0;
            const hrv  = parseInt(fields['HRV'], 10)  || 0;
            const tvoc = parseInt(fields['TVOC'], 10) || 0;
            const co2  = parseInt(fields['CO2'], 10)  || 0;
            const hcho = parseFloat(fields['HCHO']) || 0;
            const fall = parseInt(fields['FALL'], 10) || 0;
            const sos  = parseInt(fields['SOS'], 10)  || 0;
            const dataTimestamp = parseInt(fields['TIMESTAMP'], 10) || timestamp;

            const origData = { bpm, ibi, hrv, tvoc, co2, hcho, fall, sos };

            // ---- 入库：存入张三 ----
            if (patientId) {
                vitalsModel.create({ device_id: deviceId, patient_id: patientId, bpm, ibi });
                if (tvoc > 0 || co2 > 0 || hcho > 0) {
                    vitalsModel.saveEnvData({ device_id: deviceId, patient_id: patientId, tvoc, co2, hcho, temperature: 0, humidity: 0 });
                }
            }

            // ---- 全局更新：张三 ----
            if (patientCode) {
                GLOBAL_DATA.latestByPatient[patientCode] = {
                    ...origData, timestamp: dataTimestamp, deviceId,
                    patientName, patientCode, online: true, source: 'original'
                };
            }

            const origPayload = {
                deviceId, ...origData, timestamp: dataTimestamp,
                patientName: patientName || null,
                patientCode: patientCode || null,
                source: 'original',
                online: true
            };
            // 家属房间：仅当有绑定患者时推送
            if (patientCode) {
                emitToPatient(patientCode, 'vitals-update', origPayload);
            }
            // 管理员必须始终收到（避免绑定查询异常时界面无数据；未绑定时 patientCode 为 null）
            emitToAdmin('vitals-update', origPayload);
            console.log(`[OK] VITALS ${deviceId} BPM=${bpm} HRV=${hrv} → admin${patientCode ? ` + ${patientCode}` : ''}`);

            // ---- 镜像：李四 ----
            if (deviceId === MIRROR_SOURCE_DEVICE && MIRROR_PATIENT_LISI.patientId) {
                const mirrorData = applyMirrorVariation(origData);

                // 入库：李四
                vitalsModel.create({ device_id: deviceId, patient_id: MIRROR_PATIENT_LISI.patientId, bpm: mirrorData.bpm, ibi: mirrorData.ibi });
                if (mirrorData.tvoc > 0 || mirrorData.co2 > 0 || mirrorData.hcho > 0) {
                    vitalsModel.saveEnvData({ device_id: deviceId, patient_id: MIRROR_PATIENT_LISI.patientId, tvoc: mirrorData.tvoc, co2: mirrorData.co2, hcho: mirrorData.hcho, temperature: 0, humidity: 0 });
                }

                // 全局更新：李四
                GLOBAL_DATA.latestByPatient[MIRROR_PATIENT_LISI.patientCode] = {
                    ...mirrorData, timestamp: dataTimestamp, deviceId,
                    patientName: MIRROR_PATIENT_LISI.patientName,
                    patientCode: MIRROR_PATIENT_LISI.patientCode,
                    online: true, source: 'mirror'
                };

                // 精准推送：李四的数据只推给 room_patient_P002 + room_admin
                const mirrorPayload = { deviceId, ...mirrorData, timestamp: dataTimestamp,
                    patientName: MIRROR_PATIENT_LISI.patientName,
                    patientCode: MIRROR_PATIENT_LISI.patientCode, source: 'mirror', online: true };
                emitToPatient(MIRROR_PATIENT_LISI.patientCode, 'vitals-update', mirrorPayload);
                emitToAdmin('vitals-update', mirrorPayload);
                console.log(`[MIRROR] 心率: ${bpm} → ${mirrorData.bpm} BPM (${MIRROR_PATIENT_LISI.patientName})`);
            }

            // ---- 报警处理（仅上升沿推送 Socket，避免每秒 VITALS 带 FALL=1 重复弹窗）----
            const prevAS = GLOBAL_DATA.lastVitalsAlarmState[deviceId] || { fall: 0, sos: 0 };
            const fallNow = fall > 0 ? 1 : 0;
            const sosNow = sos > 0 ? 1 : 0;
            const fallRising = fallNow === 1 && prevAS.fall === 0;
            const sosRising = sosNow === 1 && prevAS.sos === 0;
            GLOBAL_DATA.lastVitalsAlarmState[deviceId] = { fall: fallNow, sos: sosNow };

            if (fallRising || sosRising) {
                const alarmKind = sosRising ? 'sos' : 'fall';
                const severity = 'critical';

                if (patientId && bindingUserId) {
                    alarmModel.create({
                        device_id: deviceId, patient_id: patientId, user_id: bindingUserId,
                        alarm_type: alarmKind, alarm_level: 'critical',
                        description: alarmKind === 'fall' ? '检测到跌倒事件' : '检测到紧急呼救'
                    });
                }

                const alarmMsg = { deviceId, alarmKind, timestamp, patientName, patientCode, severity, fall: fall > 0, sos: sos > 0, source: 'original' };

                // 只发 fall-event / sos-event（不再同时发 alarm，避免前端同一时刻弹两次）
                if (patientCode) {
                    emitToPatient(patientCode, alarmKind === 'sos' ? 'sos-event' : 'fall-event', alarmMsg);
                }
                emitToAdmin(alarmKind === 'sos' ? 'sos-event' : 'fall-event', alarmMsg);
                console.log(`[ALARM] ${alarmKind.toUpperCase()} 设备 ${deviceId} 患者 ${patientName}(${patientCode}) [edge]`);

                // 镜像报警：李四（如果原设备是 RA6M5_001）
                if (deviceId === MIRROR_SOURCE_DEVICE && MIRROR_PATIENT_LISI.patientId) {
                    const mirrorAlarm = { ...alarmMsg, source: 'mirror',
                        patientName: MIRROR_PATIENT_LISI.patientName,
                        patientCode: MIRROR_PATIENT_LISI.patientCode };
                    emitToPatient(MIRROR_PATIENT_LISI.patientCode, alarmKind === 'sos' ? 'sos-event' : 'fall-event', mirrorAlarm);
                    emitToAdmin(alarmKind === 'sos' ? 'sos-event' : 'fall-event', mirrorAlarm);
                    console.log(`[MIRROR] ${alarmKind.toUpperCase()} 镜像 → ${MIRROR_PATIENT_LISI.patientName}`);
                }
            }

            // ---- AI 心率异常检测 ----
            if (bpm > 0 && ENABLE_AI) {
                setTimeout(() => {
                    detectHeartAnomaly(deviceId, bpm, ibi, patientId, bindingUserId).catch((e) =>
                        console.error(`[AI] detectHeartAnomaly: ${e && e.message ? e.message : e}`)
                    );
                }, 100);
            }

        // ==================== ALARM ====================
        } else if (msgType === 'ALARM') {
            if (parts.length < 3) {
                console.warn(`[TCP] ALARM 字段不足: ${textStr}`);
                return;
            }
            const alarmKind = parts[2].trim();
            const fall = alarmKind === 'fall' ? 1 : 0;
            const sos  = alarmKind === 'sos'  ? 1 : 0;

            if (patientId && bindingUserId) {
                alarmModel.create({
                    device_id: deviceId, patient_id: patientId, user_id: bindingUserId,
                    alarm_type: alarmKind,
                    alarm_level: (alarmKind === 'fall' || alarmKind === 'sos') ? 'critical' : 'warning',
                    payload: parts.length > 3 ? `ts=${parts[3]}` : null
                });
            }

            GLOBAL_DATA.deviceStatus[deviceId] = {
                ...GLOBAL_DATA.deviceStatus[deviceId],
                alarm: alarmKind, fall: fall > 0, sos: sos > 0
            };

            const alarmMsg = { deviceId, alarmKind, timestamp, patientName, patientCode,
                severity: (alarmKind === 'fall' || alarmKind === 'sos') ? 'critical' : 'warning',
                fall: fall > 0, sos: sos > 0 };

            if (patientCode) {
                if (alarmKind === 'fall' || alarmKind === 'sos') {
                    emitToPatient(patientCode, alarmKind === 'sos' ? 'sos-event' : 'fall-event', alarmMsg);
                } else {
                    emitToPatient(patientCode, 'alarm', alarmMsg);
                }
            }
            if (alarmKind === 'fall' || alarmKind === 'sos') {
                emitToAdmin(alarmKind === 'sos' ? 'sos-event' : 'fall-event', alarmMsg);
            } else {
                emitToAdmin('alarm', alarmMsg);
            }

            if (deviceId === MIRROR_SOURCE_DEVICE && MIRROR_PATIENT_LISI.patientId) {
                const mirrorAlarm = { ...alarmMsg, source: 'mirror',
                    patientName: MIRROR_PATIENT_LISI.patientName, patientCode: MIRROR_PATIENT_LISI.patientCode };
                if (alarmKind === 'fall' || alarmKind === 'sos') {
                    emitToPatient(MIRROR_PATIENT_LISI.patientCode, alarmKind === 'sos' ? 'sos-event' : 'fall-event', mirrorAlarm);
                    emitToAdmin(alarmKind === 'sos' ? 'sos-event' : 'fall-event', mirrorAlarm);
                } else {
                    emitToPatient(MIRROR_PATIENT_LISI.patientCode, 'alarm', mirrorAlarm);
                    emitToAdmin('alarm', mirrorAlarm);
                }
            }

        // ==================== HEARTBEAT ====================
        } else if (msgType === 'HEARTBEAT') {
            GLOBAL_DATA.connectedDevices.add(deviceId);
            console.log(`[OK] 心跳: ${deviceId}, 在线: ${GLOBAL_DATA.connectedDevices.size}`);

            /* 前端患者卡依赖 latestByPatient.online；仅 VITALS 写入时 HEARTBEAT 阶段界面会一直显示离线 */
            const syncPatientOnlineFromHeartbeat = (code, name) => {
                if (!code) return;
                GLOBAL_DATA.latestByPatient[code] = {
                    ...GLOBAL_DATA.latestByPatient[code],
                    deviceId,
                    patientCode: code,
                    patientName: name || GLOBAL_DATA.latestByPatient[code]?.patientName,
                    online: true,
                    timestamp
                };
                const hb = { deviceId, patientCode: code, patientName: name || GLOBAL_DATA.latestByPatient[code]?.patientName };
                emitToPatient(code, 'patient-online', hb);
                emitToAdmin('patient-online', hb);
            };
            if (patientCode) syncPatientOnlineFromHeartbeat(patientCode, patientName);
            if (deviceId === MIRROR_SOURCE_DEVICE && MIRROR_PATIENT_LISI.patientCode) {
                syncPatientOnlineFromHeartbeat(MIRROR_PATIENT_LISI.patientCode, MIRROR_PATIENT_LISI.patientName);
            }
        }

        if (clientSocket && !clientSocket.destroyed) {
            clientSocket.write('ACK,ok\r\n');
        }

    } catch (err) {
        console.error(`[ERROR] 处理数据失败: ${err.message}`);
    }
}

// 心率异常 AI 检测
async function detectHeartAnomaly(deviceId, bpm, ibi, patientId, userId) {
    const result = await callAIService('/api/ai/heart_anomaly', { heart_rate: bpm, ibi_data: ibi > 0 ? [ibi] : [], duration: 60 });
    if (result && result.success && result.data.is_anomaly) {
        console.log(`[AI] 心率异常: 设备=${deviceId} BPM=${bpm} 类型=${result.data.anomaly_type}`);
        if (patientId && userId) {
            const advice = result.data.advice != null ? String(result.data.advice) : '';
            alarmModel.create({
                device_id: deviceId,
                patient_id: patientId,
                user_id: userId,
                alarm_type: `heart_${result.data.anomaly_type}`,
                alarm_level: 'warning',
                payload: advice || null
            });
            io.to(`room_user_${userId}`).emit('ai-alarm', {
                deviceId,
                alarmType: 'heart_anomaly',
                message: result.data.advice,
                confidence: result.data.confidence
            });
        }
    }
    return result;
}

// 定期检查设备离线状态
setInterval(() => {
    const now = Math.floor(Date.now() / 1000);
    const THRESHOLD = 60;
    for (const [deviceId, status] of Object.entries(GLOBAL_DATA.deviceStatus)) {
        if (now - status.lastSeen > THRESHOLD && status.online !== false) {
            status.online = false;
            console.log(`[离线] 设备 ${deviceId}`);
            emitToAdmin('device-offline', { deviceId });
            // 更新 latestByPatient 中该设备对应患者的在线状态
            for (const [pc, pv] of Object.entries(GLOBAL_DATA.latestByPatient)) {
                if (pv.deviceId === deviceId) {
                    GLOBAL_DATA.latestByPatient[pc].online = false;
                    emitToPatient(pc, 'device-offline', { deviceId, patientCode: pc });
                }
            }
        }
    }
}, 10000);

// 启动 TCP 服务器
net.createServer(handleTCPClient).listen(TCP_PORT, '0.0.0.0', () => {
    console.log(`[TCP] 监听端口 ${TCP_PORT}`);
});

// ==================== REST API ====================

// 1. 登录
app.post('/api/auth/login', (req, res) => {
    const { username, password } = req.body;
    const user = userModel.findByUsername(username);
    if (!user || !userModel.verifyPassword(password, user.password_hash)) {
        return res.json({ success: false, error: '账号或密码错误' });
    }
    const token = generateToken(user);
    userModel.updateLastLogin(user.id);
    res.json({
        success: true, token,
        user: { id: user.id, username: user.username, role: user.role, realName: user.real_name }
    });
});

app.post('/api/auth/register', (req, res) => {
    const { username, password, realName, phone, email } = req.body;
    if (userModel.findByUsername(username)) {
        return res.json({ success: false, error: '用户名已存在' });
    }
    userModel.create({ username, password, role: 'family', real_name: realName, phone, email });
    res.json({ success: true, message: '注册成功' });
});

// 2. 当前用户信息
app.get('/api/user/me', authMiddleware, (req, res) => {
    const user = userModel.findById(req.user.id);
    if (!user) return res.status(404).json({ error: '用户不存在' });
    res.json({ user });
});

// 3. 仪表盘数据（按角色隔离）
//    family : 只返回自己绑定患者的数据（通过 bindingModel.findByUserId 过滤）
//    admin  : 返回所有患者的数据
app.get('/api/dashboard', authMiddleware, (req, res) => {
    const bindings = bindingModel.findByUserId(req.user.id);   // 无论角色都走此查询
    const patients = bindings.map(b => {
        const profile = patientModel.findById(b.patient_id) || {};
        const latestVitals = vitalsModel.getLatestHeartRate(b.patient_id) || {};
        const latestEnv    = vitalsModel.getLatestEnvData(b.patient_id)    || {};
        const devStatus    = GLOBAL_DATA.deviceStatus[b.device_id] || {};
        const realtime     = GLOBAL_DATA.latestByPatient[b.patient_code]   || {};
        return {
            patientId: b.patient_id,
            patientCode: b.patient_code,
            patientName: b.patient_name,
            age: profile.age, gender: profile.gender,
            roomNumber: profile.room_number,
            emergencyContact: profile.emergency_contact,
            emergencyPhone: profile.emergency_phone,
            deviceId: b.device_id,
            deviceStatus: devStatus.online ? 'online' : 'offline',
            currentAlarm: devStatus.alarm || null,
            fall: devStatus.fall || false,
            sos:  devStatus.sos  || false,
            latestVitals: {
                bpm: realtime.bpm ?? latestVitals.bpm ?? null,
                ibi: realtime.ibi ?? latestVitals.ibi ?? null,
                hrv: realtime.hrv ?? null,
                timestamp: realtime.timestamp || latestVitals.timestamp
            },
            latestEnv: (realtime.tvoc || realtime.co2 || realtime.hcho || latestEnv.timestamp) ? {
                tvoc: realtime.tvoc ?? latestEnv.tvoc ?? null,
                co2:  realtime.co2  ?? latestEnv.co2  ?? null,
                hcho: realtime.hcho ?? latestEnv.hcho ?? null,
                temperature: latestEnv.temperature,
                humidity: latestEnv.humidity,
                timestamp: latestEnv.timestamp
            } : null
        };
    });
    res.json({ patients });
});

// 4. 设备列表（隔离）
app.get('/api/devices', authMiddleware, (req, res) => {
    const bindings = bindingModel.findByUserId(req.user.id);
    const devices = bindings.map(b => ({
        id: b.id, deviceId: b.device_id, deviceType: b.device_type, model: b.model,
        status: GLOBAL_DATA.deviceStatus[b.device_id]?.online ? 'online' : 'offline',
        patientId: b.patient_id, patientName: b.patient_name, patientCode: b.patient_code,
        lastSeen: GLOBAL_DATA.deviceStatus[b.device_id]?.lastSeen,
        currentAlarm: GLOBAL_DATA.deviceStatus[b.device_id]?.alarm
    }));
    res.json({ devices });
});

// 5. 设备实时数据（权限检查）
app.get('/api/vitals/latest/:deviceId', authMiddleware, (req, res) => {
    const { deviceId } = req.params;
    if (!canAccessDevice(req.user.id, deviceId, req.user.role)) {
        return res.status(403).json({ error: '无权限访问' });
    }
    const vitals = GLOBAL_DATA.deviceStatus[deviceId] || { online: false };
    const realtime = Object.values(GLOBAL_DATA.latestByPatient).find(p => p.deviceId === deviceId) || {};
    res.json({ deviceId, ...realtime, online: vitals.online, lastSeen: vitals.lastSeen, fall: vitals.fall || false, sos: vitals.sos || false });
});

// 6. 历史数据（权限检查）
app.get('/api/vitals/history/:deviceId', authMiddleware, (req, res) => {
    const { deviceId } = req.params;
    const { limit = 50 } = req.query;
    if (!canAccessDevice(req.user.id, deviceId, req.user.role)) {
        return res.status(403).json({ error: '无权限访问' });
    }
    const bindings = bindingModel.findByDeviceId(deviceId);
    if (!bindings.length) return res.json({ history: [], envHistory: [] });
    const patientId = bindings[0].patient_id;
    res.json({ history: vitalsModel.findByPatientId(patientId, parseInt(limit)),
               envHistory: vitalsModel.getEnvDataHistory(patientId, parseInt(limit)) });
});

// 7. 报警列表（admin 全量，family 过滤）
app.get('/api/alarms', authMiddleware, (req, res) => {
    const { limit = 20 } = req.query;
    const alarms = req.user.role === 'admin'
        ? alarmModel.findAll(parseInt(limit))
        : alarmModel.findByUserId(req.user.id, parseInt(limit));
    const result = alarms.map(a => ({
        ...a,
        deviceStatus: GLOBAL_DATA.deviceStatus[a.device_id]?.online ? 'online' : 'offline'
    }));
    res.json({ alarms: result });
});

// 8. 确认报警
app.post('/api/alarms/:alarmId/acknowledge', authMiddleware, (req, res) => {
    const result = alarmModel.acknowledge(req.params.alarmId, req.user.id);
    res.json(result ? { success: true } : { error: '报警记录不存在' });
});

// 9. 管理员：所有设备
app.get('/api/admin/devices', authMiddleware, adminMiddleware, (req, res) => {
    const devices = deviceModel.findAll().map(d => ({
        deviceId: d.device_id, deviceType: d.device_type, model: d.model,
        status: GLOBAL_DATA.deviceStatus[d.device_id]?.online ? 'online' : d.status,
        lastSeen: GLOBAL_DATA.deviceStatus[d.device_id]?.lastSeen || d.last_seen
    }));
    res.json({ devices });
});

// 10. 管理员：所有患者实时数据
app.get('/api/admin/all-patients', authMiddleware, adminMiddleware, (req, res) => {
    const patients = patientModel.findAll().map(p => {
        const realtime = GLOBAL_DATA.latestByPatient[p.patient_code] || {};
        const bindings = bindingModel.findByPatientId(p.id);
        const devStatus = bindings.length > 0 ? (GLOBAL_DATA.deviceStatus[bindings[0].device_id] || {}) : {};
        return {
            patientId: p.id, patientCode: p.patient_code, patientName: p.name,
            age: p.age, gender: p.gender, roomNumber: p.room_number,
            emergencyContact: p.emergency_contact, emergencyPhone: p.emergency_phone,
            bpm: realtime.bpm ?? null, ibi: realtime.ibi ?? null, hrv: realtime.hrv ?? null,
            tvoc: realtime.tvoc ?? null, co2: realtime.co2 ?? null, hcho: realtime.hcho ?? null,
            fall: realtime.fall ?? false, sos: realtime.sos ?? false,
            online: realtime.online ?? devStatus.online ?? false,
            timestamp: realtime.timestamp ?? null
        };
    });
    res.json({ patients });
});

// 11. 患者列表（admin 全量，family 只看自己）
app.get('/api/patients', authMiddleware, (req, res) => {
    if (req.user.role === 'admin') {
        res.json({ patients: patientModel.findAll() });
    } else {
        const bindings = bindingModel.findByUserId(req.user.id);
        const ids = bindings.map(b => b.patient_id);
        res.json({ patients: patientModel.findByIds(ids) });
    }
});

// 12. 绑定设备到患者
app.post('/api/bindings', authMiddleware, (req, res) => {
    const { deviceId, patientId } = req.body;
    const device = deviceModel.findByDeviceId(deviceId);
    if (!device) return res.status(404).json({ error: '设备不存在' });
    const patient = patientModel.findById(patientId);
    if (!patient) return res.status(404).json({ error: '患者不存在' });
    if (bindingModel.exists(deviceId, patientId, req.user.id)) {
        return res.json({ error: '绑定关系已存在' });
    }
    bindingModel.create({ device_id: deviceId, patient_id: patientId, user_id: req.user.id });
    res.json({ success: true, message: '绑定成功' });
});

// ==================== 前端页面路由 ====================
app.get('/', (req, res) => res.sendFile(path.join(__dirname, 'public', 'index.html')));
app.get('/admin', (req, res) => res.sendFile(path.join(__dirname, 'public', 'admin.html')));

// ==================== AI API 代理 ====================
function proxyAI(endpoint, timeoutMs) {
    return async (req, res) => {
        const result = await callAIService(endpoint, req.body, timeoutMs);
        res.json(result || { success: false, error: 'AI服务不可用' });
    };
}

app.post('/api/ai/heart_anomaly', authMiddleware, proxyAI('/api/ai/heart_anomaly', AI_HTTP_TIMEOUT_MS));
app.post('/api/ai/fall_detect',   authMiddleware, proxyAI('/api/ai/fall_detect',   AI_HTTP_TIMEOUT_MS));
app.post('/api/ai/sleep_analyze',  authMiddleware, proxyAI('/api/ai/sleep_analyze',  AI_HTTP_TIMEOUT_MS));
app.post('/api/ai/health_trend',   authMiddleware, proxyAI('/api/ai/health_trend',   AI_HTTP_TIMEOUT_MS));
app.post('/api/ai/voice',          authMiddleware, proxyAI('/api/ai/voice',           AI_HTTP_TIMEOUT_MS));

app.get('/api/ai/health_score/:deviceId', authMiddleware, async (req, res) => {
    if (!canAccessDevice(req.user.id, req.params.deviceId, req.user.role)) {
        return res.status(403).json({ error: '无权限访问' });
    }
    const rt = Object.values(GLOBAL_DATA.latestByPatient).find(p => p.deviceId === req.params.deviceId) || {};
    const result = await callAIService('/api/ai/health_score', { heart_rate: rt.bpm || 0, ibi_data: rt.ibi ? [rt.ibi] : [] });
    res.json(result || { success: false, error: 'AI服务不可用' });
});

app.post('/api/ai/chat', authMiddleware, async (req, res) => {
    const { question } = req.body;
    const qwen = await callAIService('/api/qwen_chat', { question }, AI_QWEN_TIMEOUT_MS);
    if (qwen && qwen.success) {
        return res.json({ success: true, answer: qwen.answer || qwen.text, source: 'qwen' });
    }
    const voice = await callAIService('/api/ai/voice', { text: question, voice: 'xiaoyun' }, AI_QWEN_TIMEOUT_MS);
    if (voice) {
        res.json({ success: true, answer: voice.data?.text || '抱歉无法回答', voice, source: 'voice' });
    } else {
        res.json({ success: false, error: 'AI服务不可用' });
    }
});

app.post('/api/ai/qwen_chat', authMiddleware, proxyAI('/api/qwen_chat', AI_QWEN_TIMEOUT_MS));

// ==================== 数据库初始化补充 ====================
// 仅填充运行时需要的镜像配置，不重复创建账号（database.js 已处理）
function seedTestData() {
    const dbInst = db.getDb();
    if (!dbInst) return;

    // 填充李四的 patientId（供镜像函数使用）
    const liRow = db.exec("SELECT id FROM patients WHERE patient_code = 'P002'");
    if (liRow.length > 0 && liRow[0].values.length > 0) {
        MIRROR_PATIENT_LISI.patientId = liRow[0].values[0][0];
    }

    console.log('[MIRROR] 镜像配置:', MIRROR_PATIENT_LISI);
}

// ==================== 启动服务器 ====================
db.ready.then(() => {
    seedTestData();
    server.listen(HTTP_PORT, '0.0.0.0', () => {
        console.log('');
        console.log('='.repeat(60));
        console.log('  RA6M5 健康监护云端服务器  v2.1  (RBAC + 房间隔离)');
        console.log('='.repeat(60));
        console.log(`[HTTP] Web服务器:      http://localhost:${HTTP_PORT}`);
        console.log(`[TCP]  设备服务器:    tcp://localhost:${TCP_PORT}`);
        console.log(`[ADMIN] 管理者大盘:   http://localhost:${HTTP_PORT}/admin`);
        console.log('');
        console.log('测试账号:');
        console.log('  admin             / admin123              (管理员，看全部患者)');
        console.log('  family_zhangsan  / family_zhangsan123   (张三家属，仅张三)');
        console.log('  family_lisi       / family_lisi123        (李四家属，仅李四)');
        console.log('');
        console.log('数据镜像:');
        console.log(`  硬件 ${MIRROR_SOURCE_DEVICE} → 张三(P001) 原始 + 李四(P002) 镜像`);
        console.log('='.repeat(60));
    });
}).catch(err => {
    console.error('数据库初始化失败:', err);
    process.exit(1);
});
