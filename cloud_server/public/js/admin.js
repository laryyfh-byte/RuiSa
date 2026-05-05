// 管理者监控大盘 - admin.js
// 职责：加入 room_admin，接收所有患者数据，渲染多患者网格视图
// 权限逻辑全部在后端，前端只负责渲染所有患者数据

const API_BASE = window.location.origin;
let token = localStorage.getItem('token');
let socket = null;
let allPatients = {};   // { patientCode: { ...data, isAlarming: false } }
let audioContext = null;
let currentAlarm = null;
let alarmBannerTimer = null;

// ==================== 页面加载 ====================
document.addEventListener('DOMContentLoaded', () => {
    if (!token) {
        alert('请先登录');
        location.href = '/';
        return;
    }
    initAdminSocket();
    loadAllPatients();
});

// ==================== Socket.io 连接（发送 token，后端识别 admin 角色，加入 room_admin）====================
function initAdminSocket() {
    if (socket) return;

    socket = io(API_BASE, { transports: ['websocket', 'polling'] });

    socket.on('connect', () => {
        updateConnStatus(true);
        console.log('[Admin Socket] 已连接:', socket.id);
        // 发送 token，后端识别 role === 'admin'，自动加入 room_admin
        if (token) {
            socket.emit('auth', token);
        }
    });

    socket.on('authenticated', () => {
        console.log('[Admin Socket] 认证成功');
    });

    socket.on('auth-error', (err) => {
        console.error('[Admin Socket] 认证失败:', err);
        updateConnStatus(false);
    });

    // 后端只会推所有患者的数据给 room_admin
    socket.on('init-data', (data) => {
        console.log('[Admin Socket] 收到初始数据:', data);
        if (data.latestByPatient) {
            Object.entries(data.latestByPatient).forEach(([pc, v]) => {
                if (!allPatients[pc]) allPatients[pc] = {};
                Object.assign(allPatients[pc], v);
            });
            renderPatientGrid();
            updateStats();
        }
    });

    // 实时更新：后端推所有患者数据，admin 全部接收
    socket.on('vitals-update', (data) => {
        const pc = data.patientCode;
        if (!pc) return;
        if (!allPatients[pc]) allPatients[pc] = {};
        Object.assign(allPatients[pc], data, { isAlarming: allPatients[pc].isAlarming || false, online: true });
        updatePatientCard(pc, data);
        updateStats();
    });

    socket.on('patient-online', (data) => {
        const pc = data.patientCode;
        if (!pc) return;
        if (!allPatients[pc]) allPatients[pc] = {};
        Object.assign(allPatients[pc], data, { online: true });
        updatePatientCard(pc, allPatients[pc]);
        updateStats();
    });

    // 报警事件
    socket.on('alarm', (data) => {
        handleAdminAlarm(data);
    });
    socket.on('sos-event', (data) => {
        handleAdminAlarm({ ...data, alarmKind: 'sos' });
    });
    socket.on('fall-event', (data) => {
        handleAdminAlarm({ ...data, alarmKind: 'fall' });
    });

    // 设备离线
    socket.on('device-offline', (data) => {
        const pc = findPatientCodeByDevice(data.deviceId);
        if (pc && allPatients[pc]) {
            allPatients[pc].online = false;
            updatePatientCard(pc, allPatients[pc]);
            updateStats();
        }
    });

    socket.on('disconnect', () => {
        console.log('[Admin Socket] 连接断开');
        updateConnStatus(false);
    });
}

// 根据 deviceId 找 patientCode
function findPatientCodeByDevice(deviceId) {
    for (const [pc, p] of Object.entries(allPatients)) {
        if (p.deviceId === deviceId) return pc;
    }
    return null;
}

// ==================== 连接状态 ====================
function updateConnStatus(online) {
    const el = document.getElementById('conn-status');
    if (!el) return;
    const dot = el.querySelector('.conn-dot');
    const text = el.querySelector('.conn-text');
    if (dot) dot.className = `conn-dot ${online ? 'online' : 'offline'}`;
    if (text) text.textContent = online ? '已连接' : '未连接';
}

// ==================== 加载患者数据 ====================
async function loadAllPatients() {
    try {
        const res = await fetch(`${API_BASE}/api/admin/all-patients`, {
            headers: { 'Authorization': `Bearer ${token}` }
        });
        const data = await res.json();
        allPatients = {};
        (data.patients || []).forEach(p => {
            allPatients[p.patientCode] = { ...p, isAlarming: false };
        });
        renderPatientGrid();
        updateStats();
    } catch (err) {
        console.error('加载患者列表失败:', err);
    }
}

// ==================== 渲染患者网格 ====================
function renderPatientGrid() {
    const grid = document.getElementById('patient-grid');
    if (!grid) return;

    const entries = Object.entries(allPatients);
    if (entries.length === 0) {
        grid.innerHTML = '<p class="no-patients">暂无患者数据</p>';
        return;
    }

    // 报警患者排前面
    entries.sort((a, b) => {
        const aA = (a[1].fall > 0 || a[1].sos > 0) ? 1 : 0;
        const bA = (b[1].fall > 0 || b[1].sos > 0) ? 1 : 0;
        return bA - aA;
    });

    grid.innerHTML = entries.map(([pc, p]) => buildPatientCardHTML(pc, p)).join('');
}

function buildPatientCardHTML(patientCode, p) {
    const isAlarming = p.fall > 0 || p.sos > 0;
    const alarmClass = p.sos > 0 ? 'alarm-sos' : isAlarming ? 'alarm-fall' : '';
    const isOnline = p.online !== false;
    const isMirror = p.source === 'mirror';

    return `
        <div class="patient-card ${alarmClass}" id="patient-card-${patientCode}">
            <div class="patient-card-header">
                <div class="patient-identity">
                    <div class="patient-avatar ${isOnline ? 'online' : 'offline'}">
                        ${(p.patientName || patientCode).charAt(0)}
                    </div>
                    <div class="patient-meta">
                        <span class="patient-name">${p.patientName || patientCode}</span>
                        <span class="patient-code-tag">${patientCode}</span>
                    </div>
                </div>
                <div class="patient-badges">
                    <span class="source-tag ${isMirror ? 'mirror' : ''}">${isMirror ? '模拟' : '实时'}</span>
                    <span class="online-badge ${isOnline ? 'online' : 'offline'}">
                        <span class="online-dot"></span>
                        ${isOnline ? '在线' : '离线'}
                    </span>
                </div>
            </div>

            <div class="patient-base-info">
                <div class="info-chip"><span class="info-chip-label">年龄</span><span class="info-chip-value">${p.age || '-'}</span></div>
                <div class="info-chip"><span class="info-chip-label">性别</span><span class="info-chip-value">${p.gender === 'male' ? '男' : p.gender === 'female' ? '女' : '-'}</span></div>
                <div class="info-chip"><span class="info-chip-label">病房</span><span class="info-chip-value">${p.roomNumber || '-'}</span></div>
                <div class="info-chip"><span class="info-chip-label">设备</span><span class="info-chip-value device-id-text">${p.deviceId || '-'}</span></div>
            </div>

            <div class="vitals-showcase">
                <div class="vital-main-block">
                    <div class="vital-main-label">心率</div>
                    <div class="vital-main-value" id="bpm-main-${patientCode}">${p.bpm || '-'}</div>
                    <div class="vital-main-unit">BPM</div>
                </div>
                <div class="vitals-sub-grid">
                    <div class="vital-sub-item"><span class="vital-sub-label">IBI</span><span class="vital-sub-value" id="ibi-${patientCode}">${p.ibi || '-'}</span><span class="vital-sub-unit">ms</span></div>
                    <div class="vital-sub-item"><span class="vital-sub-label">HRV</span><span class="vital-sub-value" id="hrv-${patientCode}">${p.hrv || '-'}</span><span class="vital-sub-unit">ms</span></div>
                </div>
            </div>

            <div class="env-showcase">
                <div class="env-item"><span class="env-label">TVOC</span><span class="env-value" id="tvoc-${patientCode}">${p.tvoc != null ? p.tvoc : '-'}</span><span class="env-unit">μg/m³</span></div>
                <div class="env-item"><span class="env-label">CO2</span><span class="env-value" id="co2-${patientCode}">${p.co2 != null ? p.co2 : '-'}</span><span class="env-unit">ppm</span></div>
                <div class="env-item"><span class="env-label">HCHO</span><span class="env-value" id="hcho-${patientCode}">${p.hcho != null ? p.hcho : '-'}</span><span class="env-unit">μg/m³</span></div>
            </div>

            <div class="alarm-status-bar">
                <span class="alarm-indicator fall ${p.fall > 0 ? 'active' : ''}" id="fall-ind-${patientCode}">&#9679; 跌倒</span>
                <span class="alarm-indicator sos ${p.sos > 0 ? 'active' : ''}" id="sos-ind-${patientCode}">&#9679; SOS</span>
                <span class="last-update" id="time-${patientCode}">${p.timestamp ? new Date(p.timestamp * 1000).toLocaleTimeString('zh-CN') : '-'}</span>
            </div>

            <div class="emergency-section">
                <div class="emergency-contact"><span class="ec-label">紧急联系人:</span><span class="ec-value">${p.emergencyContact || '-'}</span></div>
                <div class="emergency-contact"><span class="ec-label">联系电话:</span><span class="ec-value ec-phone">${p.emergencyPhone || '-'}</span></div>
            </div>
        </div>`;
}

// 更新单个患者卡片
function updatePatientCard(patientCode, data) {
    let card = document.getElementById(`patient-card-${patientCode}`);

    if (!card) {
        // 动态追加新卡片
        const grid = document.getElementById('patient-grid');
        if (!grid || grid.querySelector('.no-patients')) return;
        allPatients[patientCode] = { ...allPatients[patientCode], ...data, isAlarming: data.fall > 0 || data.sos > 0 };
        const tempDiv = document.createElement('div');
        tempDiv.innerHTML = buildPatientCardHTML(patientCode, allPatients[patientCode]);
        grid.appendChild(tempDiv.firstElementChild);
        return;
    }

    // 更新体征数值（闪烁效果）
    const flashEl = (id, val) => {
        const el = document.getElementById(id);
        if (!el) return;
        const newVal = val != null && val !== '' ? val : '-';
        if (el.textContent !== String(newVal)) {
            el.textContent = newVal;
            el.classList.remove('flash-update');
            void el.offsetWidth;
            el.classList.add('flash-update');
        }
    };

    flashEl(`bpm-main-${patientCode}`, data.bpm);
    flashEl(`ibi-${patientCode}`, data.ibi);
    flashEl(`hrv-${patientCode}`, data.hrv);
    flashEl(`tvoc-${patientCode}`, data.tvoc);
    flashEl(`co2-${patientCode}`, data.co2);
    flashEl(`hcho-${patientCode}`, data.hcho);

    const timeEl = document.getElementById(`time-${patientCode}`);
    if (timeEl && data.timestamp) {
        timeEl.textContent = new Date(data.timestamp * 1000).toLocaleTimeString('zh-CN');
    }

    // 更新报警状态
    const fallEl = document.getElementById(`fall-ind-${patientCode}`);
    if (fallEl) fallEl.classList.toggle('active', !!data.fall);
    const sosEl = document.getElementById(`sos-ind-${patientCode}`);
    if (sosEl) sosEl.classList.toggle('active', !!data.sos);

    // 报警态整卡变红并置顶
    const isAlarming = data.fall > 0 || data.sos > 0;
    const alarmClass = data.sos > 0 ? 'alarm-sos' : isAlarming ? 'alarm-fall' : '';
    card.className = `patient-card ${alarmClass}`;

    const grid = document.getElementById('patient-grid');
    if (grid && isAlarming) {
        grid.prepend(card);
    }

    if (allPatients[patientCode]) {
        Object.assign(allPatients[patientCode], data, { isAlarming });
        const on = allPatients[patientCode].online !== false;
        const badge = card.querySelector('.online-badge');
        const avatar = card.querySelector('.patient-avatar');
        if (badge && avatar) {
            badge.className = `online-badge ${on ? 'online' : 'offline'}`;
            badge.innerHTML = `<span class="online-dot"></span>${on ? '在线' : '离线'}`;
            avatar.className = `patient-avatar ${on ? 'online' : 'offline'}`;
        }
    }
}

// ==================== 全局统计 ====================
function updateStats() {
    const ps = Object.values(allPatients);
    const total = ps.length;
    const online = ps.filter(p => p.online !== false).length;
    const alarmCount = ps.filter(p => p.fall > 0 || p.sos > 0).length;

    const set = (id, val) => {
        const el = document.getElementById(id);
        if (el) el.textContent = val;
    };
    set('stat-total', total);
    set('stat-online', online);
    set('stat-offline', total - online);
    set('stat-alarms', alarmCount);
}

// ==================== 报警处理 ====================
function handleAdminAlarm(data) {
    const pc = data.patientCode;
    if (!pc) return;

    if (allPatients[pc]) {
        allPatients[pc].isAlarming = true;
        allPatients[pc].fall = data.fall || allPatients[pc].fall;
        allPatients[pc].sos = data.sos || allPatients[pc].sos;
    }

    updatePatientCard(pc, { fall: data.fall, sos: data.sos });
    updateStats();
    showAlarmBanner(data);
    showAdminAlarmPopup(data);
    startAdminAlarmSound(data.sos > 0 || data.fall > 0);
    currentAlarm = data;
}

function showAlarmBanner(data) {
    const banner = document.getElementById('alarm-banner');
    if (!banner) return;
    const kind = data.alarmKind || '';
    const kindText = kind === 'sos' ? 'SOS 紧急呼救' : kind === 'fall' ? '跌倒报警' : '报警';
    const isMirror = data.source === 'mirror';
    banner.className = `alarm-banner ${kind}`;
    banner.innerHTML = `
        <span class="banner-icon">&#9888;</span>
        <span class="banner-text"><strong>${kindText}</strong> - 患者 <strong>${data.patientName || ''}</strong> ${isMirror ? '<span class="source-tag mirror">模拟</span>' : ''} ${data.deviceId ? '设备: ' + data.deviceId : ''}</span>
        <span class="banner-time">${new Date().toLocaleTimeString('zh-CN')}</span>
        <button class="banner-close" onclick="dismissBanner()">&#10005;</button>`;

    if (alarmBannerTimer) clearTimeout(alarmBannerTimer);
    alarmBannerTimer = setTimeout(dismissBanner, 15000);
}

function dismissBanner() {
    const b = document.getElementById('alarm-banner');
    if (b) b.classList.add('hidden');
    if (alarmBannerTimer) clearTimeout(alarmBannerTimer);
}

function showAdminAlarmPopup(data) {
    const popup = document.getElementById('admin-alarm-popup');
    if (!popup) return;

    const kind = data.alarmKind || '';
    const isSos = kind === 'sos';
    const isFall = kind === 'fall';
    const isMirror = data.source === 'mirror';

    document.getElementById('admin-alarm-title').textContent = isSos ? 'SOS 紧急呼救!' : isFall ? '跌倒报警!' : '报警通知';
    document.getElementById('admin-alarm-patient').textContent = data.patientName || '-';
    document.getElementById('admin-alarm-code').textContent = data.patientCode || '-';
    document.getElementById('admin-alarm-device').textContent = data.deviceId || '-';
    document.getElementById('admin-alarm-kind').textContent = isSos ? 'SOS 求救' : isFall ? '跌倒' : kind;
    document.getElementById('admin-alarm-contact').textContent = data.emergencyContact || '-';
    document.getElementById('admin-alarm-phone').textContent = data.emergencyPhone || '-';
    const srcEl = document.getElementById('admin-alarm-source');
    if (srcEl) {
        srcEl.textContent = isMirror ? '模拟数据' : '真实设备';
        srcEl.className = `info-value source-tag ${isMirror ? 'mirror' : ''}`;
    }

    popup.className = `admin-alarm-popup alarm-${isSos ? 'sos' : isFall ? 'fall' : ''}`;

    if (window._adminAlarmTimer) clearTimeout(window._adminAlarmTimer);
    window._adminAlarmTimer = setTimeout(dismissAdminAlarm, 5000);
}

function dismissAdminAlarm() {
    const popup = document.getElementById('admin-alarm-popup');
    if (popup) popup.classList.add('hidden');
    if (window._adminAlarmTimer) clearTimeout(window._adminAlarmTimer);
    stopAdminAlarmSound();
    currentAlarm = null;
}

function confirmAdminAlarm() {
    dismissAdminAlarm();
    dismissBanner();
}

function startAdminAlarmSound(isUrgent) {
    try {
        if (!audioContext) audioContext = new (window.AudioContext || window.webkitAudioContext)();
        const osc = audioContext.createOscillator();
        const gain = audioContext.createGain();
        osc.connect(gain); gain.connect(audioContext.destination);
        osc.type = isUrgent ? 'sawtooth' : 'square';
        osc.frequency.value = isUrgent ? 880 : 440;
        gain.gain.value = 0.4;
        osc.start();
        osc._timer = setInterval(() => {
            osc.frequency.value = osc.frequency.value === (isUrgent ? 880 : 440)
                ? (isUrgent ? 440 : 880) : (isUrgent ? 880 : 440);
        }, 400);
        osc._gain = gain;
    } catch (err) { console.warn('无法播放声音:', err); }
}

function stopAdminAlarmSound() {
    try { if (audioContext) { audioContext.close(); audioContext = null; } } catch (_) {}
}

// ==================== 工具函数 ====================
function refreshAll() {
    loadAllPatients();
}

function adminLogout() {
    localStorage.removeItem('token');
    token = null;
    location.href = '/';
}
