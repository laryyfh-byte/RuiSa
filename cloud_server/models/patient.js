/**
 * 患者模型
 */
const db = require('../config/database');

const patientModel = {
    // 根据ID查找患者
    findById(id) {
        return db.prepare('SELECT * FROM patients WHERE id = ?').get(id);
    },

    // 根据患者编号查找
    findByCode(patientCode) {
        return db.prepare('SELECT * FROM patients WHERE patient_code = ?').get(patientCode);
    },

    // 创建患者
    create(patientData) {
        const { patient_code, name, age, gender, blood_type, medical_history, emergency_contact, emergency_phone, room_number } = patientData;
        const result = db.prepare(`
            INSERT INTO patients (patient_code, name, age, gender, blood_type, medical_history, emergency_contact, emergency_phone, room_number)
            VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)
        `).run(patient_code, name, age, gender, blood_type, medical_history, emergency_contact, emergency_phone, room_number);
        return result.lastInsertRowid;
    },

    // 更新患者
    update(id, patientData) {
        const fields = [];
        const values = [];
        for (const [key, value] of Object.entries(patientData)) {
            if (['name', 'age', 'gender', 'blood_type', 'medical_history', 'emergency_contact', 'emergency_phone', 'room_number'].includes(key)) {
                fields.push(`${key} = ?`);
                values.push(value);
            }
        }
        values.push(id);
        return db.prepare(`UPDATE patients SET ${fields.join(', ')} WHERE id = ?`).run(...values);
    },

    // 删除患者
    delete(id) {
        return db.prepare('DELETE FROM patients WHERE id = ?').run(id);
    },

    // 获取用户绑定的所有患者
    findByUserId(userId) {
        return db.prepare(`
            SELECT p.* FROM patients p
            JOIN bindings b ON p.id = b.patient_id
            WHERE b.user_id = ? AND b.is_active = 1
        `).all(userId);
    },

    // 获取所有患者
    findAll() {
        return db.prepare('SELECT * FROM patients ORDER BY id DESC').all();
    },

    // 根据ID列表批量查找患者
    findByIds(ids) {
        if (!ids || ids.length === 0) return [];
        const placeholders = ids.map(() => '?').join(',');
        return db.prepare(`SELECT * FROM patients WHERE id IN (${placeholders})`).all(...ids);
    }
};

module.exports = patientModel;
