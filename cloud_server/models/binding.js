/**
 * 绑定关系模型 - 核心权限控制
 */
const db = require('../config/database');

const bindingModel = {
    // 创建绑定关系
    create(bindingData) {
        const { device_id, patient_id, user_id } = bindingData;
        const result = db.prepare(`
            INSERT INTO bindings (device_id, patient_id, user_id)
            VALUES (?, ?, ?)
        `).run(device_id, patient_id, user_id);
        return result.lastInsertRowid;
    },

    // 获取用户的所有绑定关系
    findByUserId(userId) {
        return db.prepare(`
            SELECT b.*, d.device_type, d.model, d.status as device_status,
                   p.name as patient_name, p.patient_code
            FROM bindings b
            JOIN devices d ON b.device_id = d.device_id
            JOIN patients p ON b.patient_id = p.id
            WHERE b.user_id = ? AND b.is_active = 1
        `).all(userId);
    },

    // 获取设备的绑定信息
    findByDeviceId(deviceId) {
        return db.prepare(`
            SELECT b.*, u.username, u.real_name as user_real_name,
                   p.name as patient_name, p.patient_code
            FROM bindings b
            JOIN users u ON b.user_id = u.id
            JOIN patients p ON b.patient_id = p.id
            WHERE b.device_id = ? AND b.is_active = 1
        `).all(deviceId);
    },

    // 解除绑定
    deactivate(id) {
        return db.prepare('UPDATE bindings SET is_active = 0 WHERE id = ?').run(id);
    },

    // 检查绑定是否存在
    exists(deviceId, patientId, userId) {
        return db.prepare(`
            SELECT id FROM bindings
            WHERE device_id = ? AND patient_id = ? AND user_id = ? AND is_active = 1
        `).get(deviceId, patientId, userId);
    },

    // 获取设备关联的患者ID列表
    getPatientIdsByDevice(deviceId) {
        const rows = db.prepare(`
            SELECT patient_id FROM bindings
            WHERE device_id = ? AND is_active = 1
        `).all(deviceId);
        return rows.map(r => r.patient_id);
    },

    // 根据患者ID查找绑定关系
    findByPatientId(patientId) {
        return db.prepare(`
            SELECT b.*, d.device_type, d.model, d.status as device_status,
                   p.name as patient_name, p.patient_code
            FROM bindings b
            JOIN devices d ON b.device_id = d.device_id
            JOIN patients p ON b.patient_id = p.id
            WHERE b.patient_id = ? AND b.is_active = 1
        `).all(patientId);
    }
};

module.exports = bindingModel;
