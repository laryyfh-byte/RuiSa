// 智能健康监护系统 - 前端 JavaScript
// 家属：仅展示绑定患者；管理员：仪表盘/实时监控/设备列表展示全部绑定患者（如张三+李四）
// 权限由后端 JWT 与接口过滤保证，前端按返回列表渲染

const API_BASE = window.location.origin;
let token = localStorage.getItem('token');
let currentUser = null;       // { id, username, role, realName }
let socket = null;
let audioContext = null;
let currentAlarm = null;
let dashboardTimer = null;

/** 将仪表盘行转为实时监控用的体征对象（按 patientCode 区分，避免同设备多患者串数据） */
function dashboardPatientToVitals(p) {
    const ts = p.latestVitals && p.latestVitals.timestamp;
    let tsUnix = ts;
    if (typeof ts === 'string' && ts) {
        const t = Date.parse(ts);
        tsUnix = Number.isNaN(t) ? undefined : Math.floor(t / 1000);
    }
    return {
        bpm: p.latestVitals && p.latestVitals.bpm,
        ibi: p.latestVitals && p.latestVitals.ibi,
        hrv: p.latestVitals && p.latestVitals.hrv,
        tvoc: p.latestEnv && p.latestEnv.tvoc,
        co2: p.latestEnv && p.latestEnv.co2,
        hcho: p.latestEnv && p.latestEnv.hcho,
        fall: p.fall,
        sos: p.sos,
        timestamp: tsUnix,
        patientName: p.patientName,
        patientCode: p.patientCode
    };
}

/** 接口无患者时，管理员用演示骨架补两行占位（不泄露账号密码） */
function dashboardRowsOrDemo(data) {
    let rows = data.patients || [];
    if (rows.length > 0) return rows;
    if (currentUser && currentUser.role === 'admin' && window.PATIENT_DEMO_CATALOG) {
        return window.PATIENT_DEMO_CATALOG.map((d) => ({
            ...d,
            latestVitals: {},
            latestEnv: null,
            fall: false,
            sos: false,
            currentAlarm: null
        }));
    }
    return [];
}

/** 设备列表无数据时，管理员用演示骨架展示两条绑定关系占位 */
function deviceRowsOrDemo(data) {
    let rows = data.devices || [];
    if (rows.length > 0) return rows;
    if (currentUser && currentUser.role === 'admin' && window.PATIENT_DEMO_CATALOG) {
        return window.PATIENT_DEMO_CATALOG.map((d) => ({
            deviceId: d.deviceId,
            patientName: d.patientName,
            patientCode: d.patientCode,
            status: 'offline',
            lastSeen: null
        }));
    }
    return [];
}

// ==================== 页面加载 ====================
document.addEventListener('DOMContentLoaded', () => {
    if (token) {
        // 尝试从 localStorage 恢复用户信息
        try {
            currentUser = JSON.parse(localStorage.getItem('currentUser') || 'null');
        } catch (_) { /* ignore */ }

        showMainPage();
        initSocket();
        loadDashboard();
    } else {
        showLoginPage();
    }

    document.getElementById('login-form').addEventListener('submit', handleLogin);

    document.querySelectorAll('.nav-btn').forEach(btn => {
        btn.addEventListener('click', () => switchPage(btn.dataset.page));
    });

    document.getElementById('chat-input').addEventListener('keypress', (e) => {
        if (e.key === 'Enter') sendChat();
    });

    updateDashboardTime();
});

// ==================== Socket.io 连接（发送 token，后端根据 role/patientCode 分配房间）====================
function initSocket() {
    if (socket) return;

    socket = io(API_BASE, { transports: ['websocket', 'polling'] });

    socket.on('connect', () => {
        updateConnectionStatus(true);
        console.log('[Socket] 已连接:', socket.id);
        // 发送 token 触发后端 auth
        // 后端会根据 token 的 role 和 patientCode 自动分配到对应房间
        if (token) {
            socket.emit('auth', token);
        }
    });

    socket.on('authenticated', () => {
        console.log('[Socket] 认证成功');
    });

    socket.on('auth-error', (err) => {
        console.error('[Socket] 认证失败:', err);
        updateConnectionStatus(false);
    });

    // init-data：后端根据角色返回对应的数据
    // family 只会收到 { latestByPatient: { P001: {...} } }
    socket.on('init-data', (data) => {
        console.log('[Socket] 收到初始数据:', data);
        /* 空对象会清空实时监控 DOM，导致 vitals-update 找不到 vm-bpm-* 节点 */
        if (data.latestByPatient && Object.keys(data.latestByPatient).length > 0) {
            renderRealtimeMonitor(data.latestByPatient);
        }
    });

    /* HEARTBEAT 同步的在线状态（latestByPatient 已更新，此处刷新徽章） */
    socket.on('patient-online', (data) => {
        if (data && data.deviceId) updateDeviceOnlineStatus(data.deviceId, true);
    });

    // vitals-update：只推送当前用户绑定患者的实时数据
    socket.on('vitals-update', (data) => {
        if (data && data.deviceId) updateDeviceOnlineStatus(data.deviceId, true);
        updateVitalsUI(data);
    });

    // 报警事件
    socket.on('alarm', (data) => {
        showAlarmPopup(data);
    });
    socket.on('sos-event', (data) => {
        showAlarmPopup({ ...data, alarmKind: 'sos' });
    });
    socket.on('fall-event', (data) => {
        showAlarmPopup({ ...data, alarmKind: 'fall' });
    });
    socket.on('ai-alarm', (data) => {
        showAlarmPopup({ ...data, alarmKind: data.alarmType, severity: data.severity });
    });

    // 设备离线
    socket.on('device-offline', (data) => {
        updateDeviceOnlineStatus(data.deviceId, false);
    });

    socket.on('disconnect', () => {
        console.log('[Socket] 连接断开');
        updateConnectionStatus(false);
    });
}

// 更新连接状态指示灯
function updateConnectionStatus(online) {
    const badge = document.getElementById('connection-status');
    if (!badge) return;
    const dot = badge.querySelector('.status-dot');
    const text = badge.querySelector('.status-text');
    if (dot) dot.className = `status-dot ${online ? 'online' : 'offline'}`;
    if (text) text.textContent = online ? '已连接' : '未连接';
}

function updateDashboardTime() {
    const el = document.getElementById('dashboard-time');
    if (!el) return;
    const update = () => {
        el.textContent = new Date().toLocaleString('zh-CN', {
            year: 'numeric', month: '2-digit', day: '2-digit',
            hour: '2-digit', minute: '2-digit', second: '2-digit'
        });
    };
    update();
    setInterval(update, 1000);
}

// ==================== 登录 / 登出 ====================
async function handleLogin(e) {
    e.preventDefault();
    const username = document.getElementById('username').value.trim();
    const password = document.getElementById('password').value;

    try {
        const res = await fetch(`${API_BASE}/api/auth/login`, {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ username, password })
        });
        const data = await res.json();

        if (data.success) {
            token = data.token;
            currentUser = data.user;
            localStorage.setItem('token', token);
            localStorage.setItem('currentUser', JSON.stringify(currentUser));
            document.getElementById('user-name').textContent = currentUser.realName || currentUser.username;
            showMainPage();
            initSocket();
            loadDashboard();
        } else {
            document.getElementById('login-error').textContent = data.error;
        }
    } catch (err) {
        document.getElementById('login-error').textContent = '登录失败，请检查网络';
    }
}

function logout() {
    localStorage.removeItem('token');
    localStorage.removeItem('currentUser');
    token = null;
    currentUser = null;
    if (socket) { socket.disconnect(); socket = null; }
    if (dashboardTimer) { clearInterval(dashboardTimer); dashboardTimer = null; }
    showLoginPage();
}

function showLoginPage() {
    document.getElementById('login-page').classList.remove('hidden');
    document.getElementById('main-page').classList.add('hidden');
}

function showMainPage() {
    document.getElementById('login-page').classList.add('hidden');
    document.getElementById('main-page').classList.remove('hidden');
}

// ==================== 页面切换 ====================
function switchPage(pageId) {
    document.querySelectorAll('.content-page').forEach(p => p.classList.add('hidden'));
    document.querySelectorAll('.nav-btn').forEach(b => b.classList.remove('active'));
    const target = document.getElementById(pageId);
    if (target) target.classList.remove('hidden');
    const btn = document.querySelector(`[data-page="${pageId}"]`);
    if (btn) btn.classList.add('active');
    if (pageId === 'dashboard') loadDashboard();
    if (pageId === 'devices') loadDevices();
    if (pageId === 'realtime-monitor') loadRealtimeMonitor();
}

// ==================== 仪表盘 ====================
function buildPatientDashboardCard(p) {
    const pc = p.patientCode || 'UNK';
    const devId = (p.deviceId || '').replace(/'/g, '\\\'');
    const online = p.deviceStatus === 'online';
    return `
            <div class="patient-card" id="patient-card-${pc}" data-device-id="${p.deviceId || ''}" data-patient-code="${pc}">
                <div class="patient-card-header">
                    <div>
                        <span class="patient-name">${p.patientName || '-'}</span>
                        ${pc !== 'UNK' ? `<span class="patient-code">${pc}</span>` : ''}
                    </div>
                    <span class="patient-status-badge ${online ? 'online' : 'offline'}">
                        <span class="status-dot ${online ? 'online' : 'offline'}"></span>
                        ${online ? '在线' : '离线'}
                    </span>
                </div>

                <div class="patient-info-grid">
                    <div class="patient-info-item">
                        <div class="patient-info-label">年龄</div>
                        <div class="patient-info-value">${p.age != null ? p.age : '-'}</div>
                    </div>
                    <div class="patient-info-item">
                        <div class="patient-info-label">性别</div>
                        <div class="patient-info-value">${p.gender === 'male' ? '男' : p.gender === 'female' ? '女' : '-'}</div>
                    </div>
                    <div class="patient-info-item">
                        <div class="patient-info-label">病房</div>
                        <div class="patient-info-value">${p.roomNumber || '-'}</div>
                    </div>
                    <div class="patient-info-item">
                        <div class="patient-info-label">设备</div>
                        <div class="patient-info-value">${p.deviceId || '-'}</div>
                    </div>
                    <div class="patient-info-item">
                        <div class="patient-info-label">心率</div>
                        <div class="patient-info-value" id="bpm-score-${pc}">${(p.latestVitals && p.latestVitals.bpm) || '-'} BPM</div>
                    </div>
                    <div class="patient-info-item">
                        <div class="patient-info-label">HRV</div>
                        <div class="patient-info-value" id="dash-hrv-${pc}">${(p.latestVitals && p.latestVitals.hrv) || '-'} ms</div>
                    </div>
                </div>

                <div class="alarm-indicators">
                    <span class="alarm-dot ${p.fall ? 'active' : ''}" id="dash-fall-${pc}">跌倒</span>
                    <span class="alarm-dot alarm-sos ${p.sos ? 'active' : ''}" id="dash-sos-${pc}">SOS</span>
                </div>

                ${p.currentAlarm ? `<p class="alarm-text">报警: ${p.currentAlarm}</p>` : ''}

                <div class="health-score-bar" onclick="loadHealthScore('${devId}','${pc}')">
                    <span class="health-score-label">健康评分</span>
                    <span class="health-score-value" id="score-${pc}">-</span>
                    <span class="health-score-unit">分</span>
                </div>
            </div>`;
}

async function loadDashboard() {
    try {
        const res = await fetch(`${API_BASE}/api/dashboard`, {
            headers: { 'Authorization': `Bearer ${token}` }
        });
        const data = await res.json();

        const container = document.getElementById('patient-list');
        const rows = dashboardRowsOrDemo(data);

        if (rows.length === 0) {
            container.innerHTML = '<p class="no-data-msg">暂无绑定患者数据</p>';
            return;
        }

        container.innerHTML = rows.map((p) => buildPatientDashboardCard(p)).join('');

        rows.forEach((p) => {
            if (p.deviceStatus === 'online' && p.deviceId && p.patientCode) {
                loadHealthScore(p.deviceId, p.patientCode);
            }
        });

        if (dashboardTimer) clearInterval(dashboardTimer);
        dashboardTimer = setInterval(() => {
            const dashEl = document.getElementById('dashboard');
            if (dashEl && !dashEl.classList.contains('hidden')) loadDashboard();
        }, 5000);

    } catch (err) {
        console.error('加载仪表盘失败:', err);
    }
}

// ==================== 实时监控面板 ====================
async function loadRealtimeMonitor() {
    try {
        const res = await fetch(`${API_BASE}/api/dashboard`, {
            headers: { 'Authorization': `Bearer ${token}` }
        });
        const data = await res.json();
        const panel = document.getElementById('realtime-panel');
        const rows = dashboardRowsOrDemo(data);

        if (rows.length === 0) {
            panel.innerHTML = '<p class="no-data-msg">暂无实时体征数据</p>';
            return;
        }

        panel.innerHTML = rows
            .map((p) => {
                const v = dashboardPatientToVitals(p);
                const device = {
                    deviceId: p.deviceId,
                    patientName: p.patientName,
                    status: p.deviceStatus === 'online' ? 'online' : 'offline'
                };
                return buildVitalCardHTML(device, v, p.patientCode || 'UNK');
            })
            .join('');
    } catch (err) {
        console.error('加载实时监控失败:', err);
    }
}

function buildVitalCardHTML(device, v, patientCode) {
    const pc = patientCode || 'UNK';
    const st = device.status === 'online' ? 'online' : 'offline';
    const tsText = v.timestamp ? new Date(v.timestamp * 1000).toLocaleString('zh-CN') : '-';
    return `
        <div class="vital-card" data-patient-code="${pc}" data-device-id="${device.deviceId || ''}">
            <div class="vital-card-header">
                <span class="vital-card-title">${device.patientName || device.deviceId || '-'}</span>
                <span class="patient-status-badge ${st}">
                    <span class="status-dot ${st}"></span>
                    ${st === 'online' ? '在线' : '离线'}
                </span>
            </div>
            <div class="vital-main">
                <div class="vital-main-label">心率</div>
                <div class="vital-main-value" id="vm-bpm-${pc}">${v.bpm != null && v.bpm !== '' ? v.bpm : '-'}</div>
                <div class="vital-main-unit">BPM</div>
            </div>
            <div class="vital-grid">
                <div class="vital-item"><span class="vital-label">IBI</span><span class="vital-value" id="vm-ibi-${pc}">${v.ibi != null && v.ibi !== '' ? v.ibi : '-'}</span><span class="vital-unit">ms</span></div>
                <div class="vital-item"><span class="vital-label">HRV</span><span class="vital-value" id="vm-hrv-${pc}">${v.hrv != null && v.hrv !== '' ? v.hrv : '-'}</span><span class="vital-unit">ms</span></div>
                <div class="vital-item"><span class="vital-label">TVOC</span><span class="vital-value" id="vm-tvoc-${pc}">${v.tvoc != null && v.tvoc !== '' ? v.tvoc : '-'}</span><span class="vital-unit">μg/m³</span></div>
                <div class="vital-item"><span class="vital-label">CO2</span><span class="vital-value" id="vm-co2-${pc}">${v.co2 != null && v.co2 !== '' ? v.co2 : '-'}</span><span class="vital-unit">ppm</span></div>
                <div class="vital-item"><span class="vital-label">HCHO</span><span class="vital-value" id="vm-hcho-${pc}">${v.hcho != null && v.hcho !== '' ? v.hcho : '-'}</span><span class="vital-unit">μg/m³</span></div>
            </div>
            <div class="alarm-indicators">
                <span class="alarm-dot ${v.fall ? 'active' : ''}" id="vm-fall-${pc}">跌倒</span>
                <span class="alarm-dot alarm-sos ${v.sos ? 'active' : ''}" id="vm-sos-${pc}">SOS</span>
            </div>
            <p class="vital-timestamp" id="vm-time-${pc}">${tsText}</p>
        </div>`;
}

// 实时监控：Socket init-data / 多患者时按 patientCode 建卡或增量更新
function renderRealtimeMonitor(latestByPatient) {
    const panel = document.getElementById('realtime-panel');
    if (!panel) return;

    const entries = Object.entries(latestByPatient || {});
    if (entries.length === 0) {
        panel.innerHTML = '<p class="no-data-msg">暂无实时数据</p>';
        return;
    }

    const codesKey = entries.map(([code]) => code).sort().join(',');
    const existingCodes = [...panel.querySelectorAll('.vital-card[data-patient-code]')]
        .map((c) => c.getAttribute('data-patient-code'))
        .filter(Boolean)
        .sort()
        .join(',');
    const needRebuild = existingCodes !== codesKey;

    if (needRebuild) {
        panel.innerHTML = entries
            .map(([patientCode, v]) =>
                buildVitalCardHTML(
                    {
                        deviceId: v.deviceId,
                        patientName: v.patientName,
                        status: v.online ? 'online' : 'offline'
                    },
                    v,
                    patientCode
                )
            )
            .join('');
    } else {
        entries.forEach(([patientCode, v]) => updateVitalCard(v, patientCode));
    }
}

function updateVitalCard(v, patientCode) {
    const pc = patientCode || v.patientCode;
    if (!pc) return;

    const update = (suffix, val) => {
        const el = document.getElementById(`vm-${suffix}-${pc}`);
        if (!el) return;
        el.textContent = val !== undefined && val !== null && val !== '' ? val : '-';
        const parent = el.parentElement;
        if (parent) {
            parent.classList.remove('data-updated');
            void parent.offsetWidth;
            parent.classList.add('data-updated');
        }
    };
    update('bpm', v.bpm);
    update('ibi', v.ibi);
    update('hrv', v.hrv);
    update('tvoc', v.tvoc);
    update('co2', v.co2);
    update('hcho', v.hcho);

    const fallEl = document.getElementById(`vm-fall-${pc}`);
    if (fallEl) fallEl.classList.toggle('active', !!v.fall);
    const sosEl = document.getElementById(`vm-sos-${pc}`);
    if (sosEl) sosEl.classList.toggle('active', !!v.sos);
    const timeEl = document.getElementById(`vm-time-${pc}`);
    if (timeEl && v.timestamp) timeEl.textContent = new Date(v.timestamp * 1000).toLocaleString('zh-CN');
}

function updateVitalsUI(data) {
    const codes = new Set();
    if (data.patientCode) codes.add(data.patientCode);
    else if (data.deviceId) {
        document.querySelectorAll('[data-device-id]').forEach((el) => {
            if (el.getAttribute('data-device-id') === data.deviceId) {
                const c = el.getAttribute('data-patient-code');
                if (c) codes.add(c);
            }
        });
    }
    if (codes.size === 0) return;

    for (const pc of codes) {
        const scoreEl = document.getElementById(`bpm-score-${pc}`);
        if (scoreEl) {
            const b = data.bpm;
            scoreEl.textContent =
                b != null && b !== '' && Number(b) > 0 ? `${b} BPM` : Number(b) === 0 ? '0 BPM' : '-';
        }

        const hrvEl = document.getElementById(`dash-hrv-${pc}`);
        if (hrvEl && data.hrv != null && data.hrv !== '') hrvEl.textContent = `${data.hrv} ms`;

        const fallEl = document.getElementById(`dash-fall-${pc}`);
        if (fallEl) fallEl.classList.toggle('active', !!data.fall);
        const sosEl = document.getElementById(`dash-sos-${pc}`);
        if (sosEl) sosEl.classList.toggle('active', !!data.sos);

        updateVitalCard(data, pc);
    }

    if (data.fall > 0 || data.sos > 0) {
        triggerAlarmBorder(data.sos > 0, data.fall > 0);
    }
}

function updateDeviceOnlineStatus(deviceId, online) {
    if (!deviceId) return;
    document.querySelectorAll(`[data-device-id="${deviceId}"]`).forEach((host) => {
        const badge = host.querySelector('.patient-status-badge');
        if (!badge) return;
        badge.className = `patient-status-badge ${online ? 'online' : 'offline'}`;
        badge.innerHTML = `<span class="status-dot ${online ? 'online' : 'offline'}"></span>${online ? '在线' : '离线'}`;
    });
}

// ==================== 报警弹窗 ====================
let alarmAutoCloseTimer = null;

function showAlarmPopup(data) {
    const popup = document.getElementById('alarm-popup');
    if (!popup) return;

    const kind = data.alarmKind || data.alarm_type || 'alarm';
    const isSos = kind === 'sos';
    const isFall = kind === 'fall';

    document.getElementById('alarm-title').textContent = isSos ? '紧急呼救!' : isFall ? '跌倒报警!' : '报警通知';
    document.getElementById('alarm-patient-name').textContent = data.patientName ? `患者: ${data.patientName}` : '';
    document.getElementById('alarm-device-id').textContent = data.deviceId ? `设备: ${data.deviceId}` : '';
    document.getElementById('alarm-type-text').textContent = isSos ? 'SOS 求救信号' : isFall ? '检测到跌倒事件' : `报警类型: ${kind}`;
    document.getElementById('alarm-contact').textContent = data.emergencyContact || '-';
    document.getElementById('alarm-phone').textContent = data.emergencyPhone || '-';

    popup.className = `alarm-popup alarm-${kind}`;
    popup.classList.remove('hidden');

    startAlarmSound(isSos || isFall);
    triggerAlarmBorder(isSos, isFall);

    if (alarmAutoCloseTimer) clearTimeout(alarmAutoCloseTimer);
    alarmAutoCloseTimer = setTimeout(closeAlarmPopup, 5000);
    currentAlarm = data;
}

function closeAlarmPopup() {
    const popup = document.getElementById('alarm-popup');
    if (popup) popup.classList.add('hidden');
    if (alarmAutoCloseTimer) clearTimeout(alarmAutoCloseTimer);
    stopAlarmSound();
    clearAlarmBorder();
    currentAlarm = null;
}

function triggerAlarmBorder(isSos, isFall) {
    clearAlarmBorder();
    const border = document.createElement('div');
    border.id = 'alarm-border-overlay';
    border.style.cssText = `
        position:fixed;top:0;left:0;right:0;bottom:0;pointer-events:none;z-index:9998;
        box-shadow: inset 0 0 0 6px rgba(220,53,69,0.7);
        animation: alarm-border-flash 0.5s infinite;`;
    document.body.appendChild(border);
}

function clearAlarmBorder() {
    const b = document.getElementById('alarm-border-overlay');
    if (b) b.remove();
}

// 注入报警边缘动画样式
(function addAlarmBorderStyle() {
    if (document.getElementById('alarm-border-style')) return;
    const style = document.createElement('style');
    style.id = 'alarm-border-style';
    style.textContent = `@keyframes alarm-border-flash {
        0%,100%{box-shadow:inset 0 0 0 6px rgba(220,53,69,0.8);}
        50%{box-shadow:inset 0 0 0 6px rgba(139,0,0,0.6);}}`;
    document.head.appendChild(style);
})();

async function acknowledgeAlarm() {
    if (!currentAlarm) {
        closeAlarmPopup();
        return;
    }
    try {
        const res = await fetch(`${API_BASE}/api/alarms?limit=50`, {
            headers: { 'Authorization': `Bearer ${token}` }
        });
        const data = await res.json();
        const list = data.alarms || [];
        const kind = currentAlarm.alarmKind === 'sos' ? 'sos' : currentAlarm.alarmKind === 'fall' ? 'fall' : null;
        const dev = currentAlarm.deviceId;
        let row = list.find((a) => {
            if (a.is_acknowledged) return false;
            if (dev && a.device_id !== dev) return false;
            if (kind && a.alarm_type !== kind) return false;
            return true;
        });
        if (!row) row = list.find((a) => !a.is_acknowledged);
        if (row) {
            await fetch(`${API_BASE}/api/alarms/${row.id}/acknowledge`, {
                method: 'POST',
                headers: { 'Authorization': `Bearer ${token}` }
            });
        }
    } catch (err) {
        console.error('确认报警失败:', err);
    }
    closeAlarmPopup();
}

function startAlarmSound(isUrgent) {
    try {
        if (!audioContext) audioContext = new (window.AudioContext || window.webkitAudioContext)();
        const osc = audioContext.createOscillator();
        const gain = audioContext.createGain();
        osc.connect(gain); gain.connect(audioContext.destination);
        osc.type = isUrgent ? 'sawtooth' : 'square';
        osc.frequency.value = isUrgent ? 880 : 440;
        gain.gain.value = 0.3;
        osc.start();
        osc._timer = setInterval(() => {
            osc.frequency.value = osc.frequency.value === (isUrgent ? 880 : 440)
                ? (isUrgent ? 440 : 880) : (isUrgent ? 880 : 440);
        }, 500);
        osc._gain = gain;
    } catch (err) { console.warn('无法播放声音:', err); }
}

function stopAlarmSound() {
    try { if (audioContext) { audioContext.close(); audioContext = null; } } catch (_) {}
}

// ==================== 设备列表 ====================
async function loadDevices() {
    try {
        const res = await fetch(`${API_BASE}/api/devices`, {
            headers: { 'Authorization': `Bearer ${token}` }
        });
        const data = await res.json();
        const container = document.getElementById('device-list');
        const rows = deviceRowsOrDemo(data);
        if (rows.length === 0) {
            container.innerHTML = '<p class="no-data-msg">暂无绑定设备</p>';
            return;
        }
        container.innerHTML = rows.map((d) => `
            <div class="device-card" data-device-id="${d.deviceId || ''}" data-patient-code="${d.patientCode || ''}">
                <h4>设备: ${d.deviceId}</h4>
                <div class="device-info-row"><span>患者</span><span>${d.patientName || '-'}</span></div>
                <div class="device-info-row">
                    <span>状态</span>
                    <span class="patient-status-badge ${d.status === 'online' ? 'online' : 'offline'}">
                        <span class="status-dot ${d.status === 'online' ? 'online' : 'offline'}"></span>
                        ${d.status === 'online' ? '在线' : '离线'}
                    </span>
                </div>
                <div class="device-info-row">
                    <span>最后在线</span><span>${d.lastSeen ? new Date(d.lastSeen * 1000).toLocaleString() : '-'}</span>
                </div>
            </div>`).join('');
    } catch (err) {
        console.error('加载设备失败:', err);
    }
}

// ==================== 健康评分 ====================
async function loadHealthScore(deviceId, patientCode) {
    if (!deviceId) return;
    const scoreKey = patientCode || 'default';
    try {
        const res = await fetch(`${API_BASE}/api/ai/health_score/${encodeURIComponent(deviceId)}`, {
            headers: { 'Authorization': `Bearer ${token}` }
        });
        const data = await res.json();
        if (data.success) {
            const el = document.getElementById(`score-${scoreKey}`);
            if (el) el.textContent = data.data.score;
        }
    } catch (err) {
        console.error('加载健康评分失败:', err);
    }
}

// ==================== AI 功能 ====================
async function detectHeartAnomaly() {
    const hr = parseInt(document.getElementById('heart-rate-input').value);
    if (!hr) return alert('请输入心率值');
    const box = document.getElementById('heart-result');
    box.innerHTML = '<p>正在检测...</p>';
    try {
        const res = await fetch(`${API_BASE}/api/ai/heart_anomaly`, {
            method: 'POST', headers: { 'Content-Type': 'application/json', 'Authorization': `Bearer ${token}` },
            body: JSON.stringify({ heart_rate: hr, ibi_data: [], duration: 60 })
        });
        const data = await res.json();
        if (data.success) {
            const r = data.data;
            const cls = r.is_anomaly ? 'danger' : 'success';
            box.innerHTML = `<p class="${cls}"><strong>${r.is_anomaly ? '异常' : '正常'}</strong><br>类型: ${r.anomaly_type}<br>置信度: ${(r.confidence*100).toFixed(1)}%<br>心率: ${r.heart_rate} BPM<br>建议: ${r.advice}</p>`;
        } else box.innerHTML = '<p class="danger">AI服务暂不可用</p>';
    } catch (_) { box.innerHTML = '<p class="danger">检测失败</p>'; }
}

async function detectFall() {
    const ax = parseFloat(document.getElementById('acc-x').value) || 0;
    const ay = parseFloat(document.getElementById('acc-y').value) || 0;
    const az = parseFloat(document.getElementById('acc-z').value) || 9.8;
    const box = document.getElementById('fall-result');
    box.innerHTML = '<p>正在检测...</p>';
    try {
        const res = await fetch(`${API_BASE}/api/ai/fall_detect`, {
            method: 'POST', headers: { 'Content-Type': 'application/json', 'Authorization': `Bearer ${token}` },
            body: JSON.stringify({ acc_x: ax, acc_y: ay, acc_z: az, acc_magnitude: Math.sqrt(ax*ax+ay*ay+az*az) })
        });
        const data = await res.json();
        if (data.success) {
            const r = data.data;
            const cls = r.is_fall ? 'danger' : 'success';
            box.innerHTML = `<p class="${cls}"><strong>${r.is_fall ? '检测到跌倒' : '未检测到跌倒'}</strong><br>严重程度: ${r.severity}<br>置信度: ${(r.confidence*100).toFixed(1)}%<br>建议: ${r.advice}</p>`;
        } else box.innerHTML = '<p class="danger">AI服务暂不可用</p>';
    } catch (_) { box.innerHTML = '<p class="danger">检测失败</p>'; }
}

async function analyzeSleep() {
    const dur = parseFloat(document.getElementById('sleep-duration').value) || 7;
    const hrAvg = parseInt(document.getElementById('sleep-hr').value) || 65;
    const box = document.getElementById('sleep-result');
    box.innerHTML = '<p>正在分析...</p>';
    try {
        const res = await fetch(`${API_BASE}/api/ai/sleep_analyze`, {
            method: 'POST', headers: { 'Content-Type': 'application/json', 'Authorization': `Bearer ${token}` },
            body: JSON.stringify({ ibi_data: [], sleep_duration: dur, heart_rate_avg: hrAvg })
        });
        const data = await res.json();
        if (data.success) {
            const r = data.data;
            box.innerHTML = `<p><strong>睡眠质量: ${r.sleep_quality_text}</strong> (${r.score}分)<br>睡眠时长: ${r.sleep_duration}h<br>平均心率: ${r.metrics.heart_rate_avg} BPM<br>HRV: ${r.metrics.rmssd}<br>建议: ${r.advice}</p>`;
        } else box.innerHTML = '<p class="danger">AI服务暂不可用</p>';
    } catch (_) { box.innerHTML = '<p class="danger">分析失败</p>'; }
}

async function predictHealthTrend() {
    const days = parseInt(document.getElementById('trend-days').value) || 7;
    const box = document.getElementById('trend-result');
    box.innerHTML = '<p>正在预测...</p>';
    try {
        const res = await fetch(`${API_BASE}/api/ai/health_trend`, {
            method: 'POST', headers: { 'Content-Type': 'application/json', 'Authorization': `Bearer ${token}` },
            body: JSON.stringify({ historical_data: [], days })
        });
        const data = await res.json();
        if (data.success) {
            const r = data.data;
            const cls = r.risk_level === 'high' ? 'danger' : r.risk_level === 'medium' ? 'warning' : 'success';
            box.innerHTML = `<p><strong>趋势: ${r.trend === 'increasing' ? '↑ 上升' : r.trend === 'decreasing' ? '↓ 下降' : '→ 稳定'}</strong></p><p>风险等级: <span class="${cls}">${r.risk_level === 'high' ? '高' : r.risk_level === 'medium' ? '中' : '低'}</span></p><p>预测心率: ${r.prediction.heart_rate.avg} BPM</p><p>建议: ${r.advice}</p>`;
        } else box.innerHTML = '<p class="danger">AI服务暂不可用</p>';
    } catch (_) { box.innerHTML = '<p class="danger">预测失败</p>'; }
}

// ==================== AI 语音助手（优先 Qwen）====================
let lastVoiceData = null;

async function sendChat() {
    const input = document.getElementById('chat-input');
    const question = input.value.trim();
    if (!question) return;
    const chatBox = document.getElementById('chat-box');
    chatBox.innerHTML += `<div class="chat-message user">${question}</div>`;
    input.value = '';
    chatBox.scrollTop = chatBox.scrollHeight;

    try {
        const res = await fetch(`${API_BASE}/api/ai/qwen_chat`, {
            method: 'POST', headers: { 'Content-Type': 'application/json', 'Authorization': `Bearer ${token}` },
            body: JSON.stringify({ question })
        });
        const data = await res.json();
        if (data.success) {
            chatBox.innerHTML += `<div class="chat-message ai">${data.answer || data.text || '抱歉无法回答'}</div>`;
            if (data.voice) lastVoiceData = data.voice;
        } else {
            chatBox.innerHTML += `<div class="chat-message ai">抱歉，AI服务暂不可用</div>`;
        }
    } catch (_) {
        chatBox.innerHTML += `<div class="chat-message ai">抱歉，出现错误</div>`;
    }
    chatBox.scrollTop = chatBox.scrollHeight;
}

function playVoiceResponse() {
    if (lastVoiceData && lastVoiceData.data && lastVoiceData.data.audio_base64) {
        const audio = new Audio('data:audio/mp3;base64,' + lastVoiceData.data.audio_base64);
        audio.play();
    } else {
        alert('请先发送一个问题');
    }
}
