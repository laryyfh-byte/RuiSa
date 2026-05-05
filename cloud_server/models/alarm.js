/**
 * 报警模型
 */
const db = require('../config/database');

const alarmModel = {
    /**
     * 创建报警记录。
     * sql.js 不允许绑定 undefined，必须显式 null；description 为历史字段别名，映射到 payload。
     */
    create(alarmData) {
        const device_id = alarmData.device_id;
        const patient_id = alarmData.patient_id;
        const user_id = alarmData.user_id;
        const alarm_type = alarmData.alarm_type;
        const alarm_level = alarmData.alarm_level != null ? alarmData.alarm_level : 'warning';
        const payload =
            alarmData.payload != null
                ? alarmData.payload
                : alarmData.description != null
                  ? alarmData.description
                  : null;

        const result = db.prepare(`
            INSERT INTO alarms (device_id, patient_id, user_id, alarm_type, alarm_level, payload)
            VALUES (?, ?, ?, ?, ?, ?)
        `).run(device_id, patient_id, user_id, alarm_type, alarm_level, payload);
        return result.lastInsertRowid;
    },

    // 获取用户的报警记录
    findByUserId(userId, limit = 50) {
        return db.prepare(`
            SELECT a.*, p.name as patient_name, d.device_id
            FROM alarms a
            JOIN patients p ON a.patient_id = p.id
            JOIN devices d ON a.device_id = d.device_id
            WHERE a.user_id = ?
            ORDER BY a.created_at DESC
            LIMIT ?
        `).all(userId, limit);
    },

    // 获取患者的报警记录
    findByPatientId(patientId, limit = 50) {
        return db.prepare(`
            SELECT a.*, d.device_id
            FROM alarms a
            JOIN devices d ON a.device_id = d.device_id
            WHERE a.patient_id = ?
            ORDER BY a.created_at DESC
            LIMIT ?
        `).all(patientId, limit);
    },

    // 确认报警
    acknowledge(id, userId) {
        return db.prepare(`
            UPDATE alarms SET is_acknowledged = 1, acknowledged_at = CURRENT_TIMESTAMP, acknowledged_by = ?
            WHERE id = ?
        `).run(userId, id);
    },

    // 获取未确认的报警
    findUnacknowledged(userId) {
        return db.prepare(`
            SELECT a.*, p.name as patient_name, d.device_id
            FROM alarms a
            JOIN patients p ON a.patient_id = p.id
            JOIN devices d ON a.device_id = d.device_id
            WHERE a.user_id = ? AND a.is_acknowledged = 0
            ORDER BY a.created_at DESC
        `).all(userId);
    },

    // 获取所有报警 (管理员)
    findAll(limit = 50) {
        return db.prepare(`
            SELECT a.*, p.name as patient_name, d.device_id
            FROM alarms a
            JOIN patients p ON a.patient_id = p.id
            JOIN devices d ON a.device_id = d.device_id
            ORDER BY a.created_at DESC
            LIMIT ?
        `).all(limit);
    }
};

module.exports = alarmModel;
