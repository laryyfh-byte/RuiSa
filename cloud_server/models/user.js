/**
 * 用户模型
 */
const db = require('../config/database');
const bcrypt = require('bcryptjs');

const userModel = {
    // 根据用户名查找用户
    findByUsername(username) {
        return db.prepare('SELECT * FROM users WHERE username = ?').get(username);
    },

    // 根据ID查找用户
    findById(id) {
        return db.prepare('SELECT id, username, role, real_name, phone, email, created_at, last_login FROM users WHERE id = ?').get(id);
    },

    // 创建用户
    create(userData) {
        const { username, password, role, real_name, phone, email } = userData;
        const password_hash = bcrypt.hashSync(password, 10);
        const result = db.prepare(`
            INSERT INTO users (username, password_hash, role, real_name, phone, email)
            VALUES (?, ?, ?, ?, ?, ?)
        `).run(username, password_hash, role || 'family', real_name, phone, email);
        return result.lastInsertRowid;
    },

    // 更新最后登录时间
    updateLastLogin(id) {
        return db.prepare('UPDATE users SET last_login = CURRENT_TIMESTAMP WHERE id = ?').run(id);
    },

    // 验证密码
    verifyPassword(plainPassword, hashedPassword) {
        return bcrypt.compareSync(plainPassword, hashedPassword);
    },

    // 获取所有用户 (管理员)
    findAll() {
        return db.prepare('SELECT id, username, role, real_name, phone, email, created_at, last_login FROM users').all();
    },

    // 删除用户
    delete(id) {
        return db.prepare('DELETE FROM users WHERE id = ?').run(id);
    }
};

module.exports = userModel;
