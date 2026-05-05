/**
 * 设备模型
 */
const db = require('../config/database');

const deviceModel = {
    // 根据设备ID查找
    findByDeviceId(deviceId) {
        return db.prepare('SELECT * FROM devices WHERE device_id = ?').get(deviceId);
    },

    // 查找所有设备
    findAll() {
        return db.prepare('SELECT * FROM devices').all();
    },

    // 创建设备
    create(deviceData) {
        const { device_id, device_type, model, firmware_version } = deviceData;
        const result = db.prepare(`
            INSERT INTO devices (device_id, device_type, model, firmware_version, status)
            VALUES (?, ?, ?, ?, 'offline')
        `).run(device_id, device_type, model, firmware_version);
        return result.lastInsertRowid;
    },

    // 更新设备状态
    updateStatus(deviceId, status) {
        return db.prepare(`
            UPDATE devices SET status = ?, last_seen = CURRENT_TIMESTAMP WHERE device_id = ?
        `).run(status, deviceId);
    },

    // 更新设备最后在线时间
    updateLastSeen(deviceId) {
        return db.prepare(`
            UPDATE devices SET last_seen = CURRENT_TIMESTAMP, status = 'online' WHERE device_id = ?
        `).run(deviceId);
    },

    // 获取用户绑定的所有设备
    findByUserId(userId) {
        return db.prepare(`
            SELECT d.* FROM devices d
            JOIN bindings b ON d.device_id = b.device_id
            WHERE b.user_id = ? AND b.is_active = 1
        `).all(userId);
    }
};

module.exports = deviceModel;
