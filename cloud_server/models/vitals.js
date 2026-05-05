/**
 * 体征数据模型 - 心率、环境数据、患者状态
 */
const db = require('../config/database');

const MAX_HISTORY = 500;

const vitalsModel = {
    // 创建心率数据记录
    create(data) {
        const { device_id, patient_id, bpm, ibi } = data;
        const result = db.prepare(`
            INSERT INTO vitals_heartrate (device_id, patient_id, bpm, ibi)
            VALUES (?, ?, ?, ?)
        `).run(device_id, patient_id, bpm, ibi);
        
        // 清理历史数据
        db.prepare(`DELETE FROM vitals_heartrate WHERE id NOT IN (SELECT id FROM vitals_heartrate ORDER BY timestamp DESC LIMIT ?)`).run(MAX_HISTORY);
        return result.lastInsertRowid;
    },

    // 存储心率数据 (兼容旧方法)
    saveHeartRate(data) {
        const { device_id, patient_id, bpm, ibi, ppg_wave } = data;
        const waveStr = ppg_wave ? JSON.stringify(ppg_wave) : null;
        const result = db.prepare(`
            INSERT INTO vitals_heartrate (device_id, patient_id, bpm, ibi, ppg_wave)
            VALUES (?, ?, ?, ?, ?)
        `).run(device_id, patient_id, bpm, ibi, waveStr);
        
        // 清理历史数据
        db.prepare(`DELETE FROM vitals_heartrate WHERE id NOT IN (SELECT id FROM vitals_heartrate ORDER BY timestamp DESC LIMIT ?)`).run(MAX_HISTORY);
        return result.lastInsertRowid;
    },

    // 根据患者ID获取心率历史
    findByPatientId(patientId, limit = 50) {
        return db.prepare(`
            SELECT * FROM vitals_heartrate
            WHERE patient_id = ?
            ORDER BY timestamp DESC
            LIMIT ?
        `).all(patientId, limit);
    },

    // 获取心率历史
    getHeartRateHistory(patientId, limit = 50) {
        return db.prepare(`
            SELECT * FROM vitals_heartrate
            WHERE patient_id = ?
            ORDER BY timestamp DESC
            LIMIT ?
        `).all(patientId, limit);
    },

    // 获取最新心率
    getLatestHeartRate(patientId) {
        return db.prepare(`
            SELECT * FROM vitals_heartrate
            WHERE patient_id = ?
            ORDER BY timestamp DESC
            LIMIT 1
        `).get(patientId);
    },

    // 存储环境数据
    saveEnvData(data) {
        const { device_id, patient_id, tvoc, co2, hcho, temperature, humidity } = data;
        const result = db.prepare(`
            INSERT INTO env_data (device_id, patient_id, tvoc, co2, hcho, temperature, humidity)
            VALUES (?, ?, ?, ?, ?, ?, ?)
        `).run(device_id, patient_id, tvoc, co2, hcho, temperature, humidity);
        
        // 清理历史数据
        db.prepare(`DELETE FROM env_data WHERE id NOT IN (SELECT id FROM env_data ORDER BY timestamp DESC LIMIT ?)`).run(MAX_HISTORY);
        return result.lastInsertRowid;
    },

    // 获取环境数据历史
    getEnvDataHistory(patientId, limit = 50) {
        return db.prepare(`
            SELECT * FROM env_data
            WHERE patient_id = ?
            ORDER BY timestamp DESC
            LIMIT ?
        `).all(patientId, limit);
    },

    // 获取最新环境数据
    getLatestEnvData(patientId) {
        return db.prepare(`
            SELECT * FROM env_data
            WHERE patient_id = ?
            ORDER BY timestamp DESC
            LIMIT 1
        `).get(patientId);
    },

    // 存储患者状态
    savePatientStatus(data) {
        const { device_id, patient_id, status, event_source } = data;
        const result = db.prepare(`
            INSERT INTO patient_status (device_id, patient_id, status, event_source)
            VALUES (?, ?, ?, ?)
        `).run(device_id, patient_id, status, event_source);
        
        // 清理历史数据
        db.prepare(`DELETE FROM patient_status WHERE id NOT IN (SELECT id FROM patient_status ORDER BY timestamp DESC LIMIT ?)`).run(MAX_HISTORY);
        return result.lastInsertRowid;
    },

    // 获取患者状态历史
    getPatientStatusHistory(patientId, limit = 20) {
        return db.prepare(`
            SELECT * FROM patient_status
            WHERE patient_id = ?
            ORDER BY timestamp DESC
            LIMIT ?
        `).all(patientId, limit);
    },

    // 获取最新患者状态
    getLatestPatientStatus(patientId) {
        return db.prepare(`
            SELECT * FROM patient_status
            WHERE patient_id = ?
            ORDER BY timestamp DESC
            LIMIT 1
        `).get(patientId);
    }
};

module.exports = vitalsModel;
