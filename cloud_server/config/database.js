/**
 * SQLite 数据库初始化 (使用 sql.js)
 * 创建所有必要的表结构
 */
const initSqlJs = require('sql.js');
const path = require('path');
const fs = require('fs');
const bcrypt = require('bcryptjs');

const DB_PATH = path.join(__dirname, '..', 'data', 'health_iot.db');

// 确保 data 目录存在
const dataDir = path.dirname(DB_PATH);
if (!fs.existsSync(dataDir)) {
    fs.mkdirSync(dataDir, { recursive: true });
}

let db = null;

async function initDatabase() {
    const SQL = await initSqlJs();
    
    // 尝试加载现有数据库
    let data = null;
    if (fs.existsSync(DB_PATH)) {
        data = fs.readFileSync(DB_PATH);
    }
    
    db = new SQL.Database(data);
    
    // 启用外键约束
    db.run('PRAGMA foreign_keys = ON');

    // ==================== 创建表 ====================

    // 用户表
    db.run(`
        CREATE TABLE IF NOT EXISTS users (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            username VARCHAR(50) UNIQUE NOT NULL,
            password_hash VARCHAR(255) NOT NULL,
            role VARCHAR(20) DEFAULT 'family',
            real_name VARCHAR(50),
            phone VARCHAR(20),
            email VARCHAR(100),
            created_at DATETIME DEFAULT CURRENT_TIMESTAMP,
            last_login DATETIME
        )
    `);

    // 患者表
    db.run(`
        CREATE TABLE IF NOT EXISTS patients (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            patient_code VARCHAR(50) UNIQUE NOT NULL,
            name VARCHAR(50) NOT NULL,
            age INTEGER,
            gender VARCHAR(10),
            blood_type VARCHAR(5),
            medical_history TEXT,
            emergency_contact VARCHAR(100),
            emergency_phone VARCHAR(20),
            room_number VARCHAR(20),
            created_at DATETIME DEFAULT CURRENT_TIMESTAMP
        )
    `);

    // 设备表
    db.run(`
        CREATE TABLE IF NOT EXISTS devices (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            device_id VARCHAR(50) UNIQUE NOT NULL,
            device_type VARCHAR(50),
            model VARCHAR(50),
            status VARCHAR(20) DEFAULT 'offline',
            last_seen DATETIME,
            firmware_version VARCHAR(20),
            created_at DATETIME DEFAULT CURRENT_TIMESTAMP
        )
    `);

    // 设备-患者-用户绑定关系表
    db.run(`
        CREATE TABLE IF NOT EXISTS bindings (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            device_id VARCHAR(50) NOT NULL,
            patient_id INTEGER NOT NULL,
            user_id INTEGER NOT NULL,
            binding_time DATETIME DEFAULT CURRENT_TIMESTAMP,
            is_active INTEGER DEFAULT 1,
            FOREIGN KEY (device_id) REFERENCES devices(device_id),
            FOREIGN KEY (patient_id) REFERENCES patients(id),
            FOREIGN KEY (user_id) REFERENCES users(id),
            UNIQUE(device_id, patient_id, user_id)
        )
    `);

    // 报警记录表
    db.run(`
        CREATE TABLE IF NOT EXISTS alarms (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            device_id VARCHAR(50) NOT NULL,
            patient_id INTEGER NOT NULL,
            user_id INTEGER NOT NULL,
            alarm_type VARCHAR(50) NOT NULL,
            alarm_level VARCHAR(20) DEFAULT 'warning',
            payload TEXT,
            is_acknowledged INTEGER DEFAULT 0,
            acknowledged_at DATETIME,
            acknowledged_by INTEGER,
            created_at DATETIME DEFAULT CURRENT_TIMESTAMP,
            FOREIGN KEY (device_id) REFERENCES devices(device_id),
            FOREIGN KEY (patient_id) REFERENCES patients(id),
            FOREIGN KEY (user_id) REFERENCES users(id)
        )
    `);

    // 心率/脉搏数据表
    db.run(`
        CREATE TABLE IF NOT EXISTS vitals_heartrate (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            device_id VARCHAR(50) NOT NULL,
            patient_id INTEGER NOT NULL,
            bpm INTEGER,
            ibi INTEGER,
            ppg_wave TEXT,
            timestamp DATETIME DEFAULT CURRENT_TIMESTAMP
        )
    `);

    // 环境传感器数据表
    db.run(`
        CREATE TABLE IF NOT EXISTS env_data (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            device_id VARCHAR(50) NOT NULL,
            patient_id INTEGER NOT NULL,
            tvoc INTEGER,
            co2 INTEGER,
            hcho REAL,
            temperature REAL,
            humidity REAL,
            timestamp DATETIME DEFAULT CURRENT_TIMESTAMP
        )
    `);

    // 患者状态记录表
    db.run(`
        CREATE TABLE IF NOT EXISTS patient_status (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            device_id VARCHAR(50) NOT NULL,
            patient_id INTEGER NOT NULL,
            status VARCHAR(50),
            event_source VARCHAR(50),
            timestamp DATETIME DEFAULT CURRENT_TIMESTAMP
        )
    `);

    // 操作日志表
    db.run(`
        CREATE TABLE IF NOT EXISTS operation_logs (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            user_id INTEGER,
            action VARCHAR(100),
            detail TEXT,
            ip_address VARCHAR(50),
            created_at DATETIME DEFAULT CURRENT_TIMESTAMP
        )
    `);

    // 创建索引
    db.run(`CREATE INDEX IF NOT EXISTS idx_vitals_time ON vitals_heartrate(timestamp DESC)`);
    db.run(`CREATE INDEX IF NOT EXISTS idx_env_time ON env_data(timestamp DESC)`);
    db.run(`CREATE INDEX IF NOT EXISTS idx_patient_status_time ON patient_status(timestamp DESC)`);
    db.run(`CREATE INDEX IF NOT EXISTS idx_alarms_time ON alarms(created_at DESC)`);
    db.run(`CREATE INDEX IF NOT EXISTS idx_alarms_user ON alarms(user_id, created_at DESC)`);

    // ==================== 初始化默认数据 ====================
    // RBAC 账号体系：
    //   admin          : 管理员，可查看所有患者数据
    //   family_zhangsan: 张三家属，仅能看张三(P001)
    //   family_lisi    : 李四家属，仅能看李四(P002)

    // --- 1. 创建 admin 账号 ---
    const adminExists = db.exec("SELECT id FROM users WHERE username = 'admin'");
    if (adminExists.length === 0 || adminExists[0].values.length === 0) {
        const adminPassword = bcrypt.hashSync('admin123', 10);
        db.run(`INSERT INTO users (username, password_hash, role, real_name) VALUES (?, ?, 'admin', '系统管理员')`, ['admin', adminPassword]);
        console.log('[DB] 管理员账号已创建: admin / admin123');
    }

    // --- 2. 创建张三的家属账号 ---
    const familyZhangsanExists = db.exec("SELECT id FROM users WHERE username = 'family_zhangsan'");
    if (familyZhangsanExists.length === 0 || familyZhangsanExists[0].values.length === 0) {
        const pwd = bcrypt.hashSync('family_zhangsan123', 10);
        db.run(`INSERT INTO users (username, password_hash, role, real_name) VALUES (?, ?, 'family', '张三家属')`, ['family_zhangsan', pwd]);
        console.log('[DB] 家属账号已创建: family_zhangsan / family_zhangsan123');
    }

    // --- 3. 创建李四的家属账号 ---
    const familyLisiExists = db.exec("SELECT id FROM users WHERE username = 'family_lisi'");
    if (familyLisiExists.length === 0 || familyLisiExists[0].values.length === 0) {
        const pwd = bcrypt.hashSync('family_lisi123', 10);
        db.run(`INSERT INTO users (username, password_hash, role, real_name) VALUES (?, ?, 'family', '李四家属')`, ['family_lisi', pwd]);
        console.log('[DB] 家属账号已创建: family_lisi / family_lisi123');
    }

    // --- 4. 创建默认测试设备 ---
    const deviceExists = db.exec("SELECT id FROM devices WHERE device_id = 'RA6M5_001'");
    if (deviceExists.length === 0 || deviceExists[0].values.length === 0) {
        db.run(`INSERT INTO devices (device_id, device_type, model, status) VALUES (?, 'RA6M5', 'RA6M5 Health Terminal', 'offline')`, ['RA6M5_001']);
        console.log('[DB] 默认测试设备已创建: RA6M5_001');
    }

    // --- 5. 创建患者：张三 ---
    const p001Exists = db.exec("SELECT id FROM patients WHERE patient_code = 'P001'");
    if (p001Exists.length === 0 || p001Exists[0].values.length === 0) {
        db.run(`INSERT INTO patients (patient_code, name, age, gender, blood_type, medical_history, emergency_contact, emergency_phone, room_number) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)`,
            ['P001', '张三', 68, 'male', 'O', '{"conditions": ["高血压", "糖尿病"]}', '李四', '13800138000', '101']);
        console.log('[DB] 患者已创建: P001 (张三)');
    }

    // --- 6. 创建患者：李四 ---
    const p002Exists = db.exec("SELECT id FROM patients WHERE patient_code = 'P002'");
    if (p002Exists.length === 0 || p002Exists[0].values.length === 0) {
        db.run(`INSERT INTO patients (patient_code, name, age, gender, blood_type, medical_history, emergency_contact, emergency_phone, room_number) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)`,
            ['P002', '李四', 72, 'female', 'A', '{"conditions": ["冠心病", "慢性支气管炎"]}', '王五', '13900139000', '102']);
        console.log('[DB] 患者已创建: P002 (李四)');
    }

    // --- 7. 创建绑定关系 ---
    const uAdmin  = db.exec("SELECT id FROM users WHERE username = 'admin'");
    const uZhang  = db.exec("SELECT id FROM users WHERE username = 'family_zhangsan'");
    const uLi     = db.exec("SELECT id FROM users WHERE username = 'family_lisi'");
    const devRow  = db.exec("SELECT device_id FROM devices WHERE device_id = 'RA6M5_001'");
    const pZhang  = db.exec("SELECT id FROM patients WHERE patient_code = 'P001'");
    const pLi     = db.exec("SELECT id FROM patients WHERE patient_code = 'P002'");

    if (uAdmin.length > 0 && devRow.length > 0 && pZhang.length > 0 && pLi.length > 0) {
        const adminId  = uAdmin[0].values[0][0];
        const devId    = devRow[0].values[0][0];
        const zhangId  = pZhang[0].values[0][0];
        const liId     = pLi[0].values[0][0];

        function ensureBinding(userId, patientId, label) {
            const exists = db.exec(`SELECT id FROM bindings WHERE user_id = ${userId} AND patient_id = ${patientId} AND is_active = 1`);
            if (exists.length === 0 || exists[0].values.length === 0) {
                db.run(`INSERT INTO bindings (device_id, patient_id, user_id) VALUES (?, ?, ?)`, [devId, patientId, userId]);
                console.log(`[DB] 绑定关系已创建: ${label}`);
            }
        }

        // admin 可看所有患者（张三 + 李四）
        ensureBinding(adminId, zhangId, 'admin -> P001 (张三)');
        ensureBinding(adminId, liId,    'admin -> P002 (李四)');

        // 张三家属 -> 张三
        if (uZhang.length > 0 && uZhang[0].values.length > 0) {
            ensureBinding(uZhang[0].values[0][0], zhangId, 'family_zhangsan -> P001 (张三)');
        }

        // 李四家属 -> 李四
        if (uLi.length > 0 && uLi[0].values.length > 0) {
            ensureBinding(uLi[0].values[0][0], liId, 'family_lisi -> P002 (李四)');
        }
    }

    // 保存数据库
    saveDatabase();

    console.log('[DB] 数据库初始化完成:', DB_PATH);
    
    return db;
}

function saveDatabase() {
    if (db) {
        const data = db.export();
        const buffer = Buffer.from(data);
        fs.writeFileSync(DB_PATH, buffer);
    }
}

// 辅助函数：将 sql.js 结果转换为对象数组
function queryAll(sql, params = []) {
    try {
        const stmt = db.prepare(sql);
        if (params.length > 0) {
            stmt.bind(params);
        }
        const results = [];
        while (stmt.step()) {
            const row = stmt.getAsObject();
            results.push(row);
        }
        stmt.free();
        return results;
    } catch (err) {
        console.error('[DB Query Error]', err.message, sql);
        return [];
    }
}

function queryOne(sql, params = []) {
    const results = queryAll(sql, params);
    return results.length > 0 ? results[0] : null;
}

function run(sql, params = []) {
    try {
        db.run(sql, params);
        saveDatabase();
        return { lastInsertRowid: db.exec("SELECT last_insert_rowid()")[0].values[0][0], changes: db.getRowsModified() };
    } catch (err) {
        console.error('[DB Run Error]', err.message, sql);
        throw err;
    }
}

// 数据库就绪后导出
let dbReady = false;
let readyPromise = initDatabase().then(() => {
    dbReady = true;
    console.log('[DB] 数据库已就绪');
});

module.exports = {
    getDb: () => db,
    ready: readyPromise,
    prepare: (sql) => ({
        all: (...params) => queryAll(sql, params),
        get: (...params) => queryOne(sql, params),
        run: (...params) => run(sql, params)
    }),
    exec: (sql) => db.exec(sql),
    save: saveDatabase
};
