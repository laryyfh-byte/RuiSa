/**
 * JWT 认证中间件
 * 关键设计：
 *   - JWT payload 携带 role + patientCode
 *   - patientCode: 家属账号在登录时通过 bindings 查询填充
 *   - admin 无 patientCode，只有 role='admin'
 */
const jwt = require('jsonwebtoken');
const bindingModel = require('../models/binding');

const JWT_SECRET = 'ra-health-iot-secret-key-2024';

// 生成 Token（会注入 patientCode 给家属账号）
function generateToken(user) {
    let patientCode = null;

    // 只有 family 角色才查绑定并注入 patientCode
    // admin 角色不注入（admin 无专属患者，靠房间隔离）
    if (user.role === 'family') {
        const bindings = bindingModel.findByUserId(user.id);
        if (bindings.length > 0) {
            patientCode = bindings[0].patient_code;
        }
    }

    return jwt.sign(
        {
            id: user.id,
            username: user.username,
            role: user.role,
            patientCode          // 家属有值，admin 为 null
        },
        JWT_SECRET,
        { expiresIn: '24h' }
    );
}

// 验证 Token 中间件
function authMiddleware(req, res, next) {
    const authHeader = req.headers.authorization;

    if (!authHeader || !authHeader.startsWith('Bearer ')) {
        return res.status(401).json({ error: '未授权，请先登录' });
    }

    const token = authHeader.substring(7);

    try {
        const decoded = jwt.verify(token, JWT_SECRET);
        req.user = decoded;          // { id, username, role, patientCode }
        next();
    } catch (err) {
        return res.status(401).json({ error: 'Token 已过期，请重新登录' });
    }
}

// 管理员权限中间件
function adminMiddleware(req, res, next) {
    if (req.user.role !== 'admin') {
        return res.status(403).json({ error: '需要管理员权限' });
    }
    next();
}

module.exports = {
    JWT_SECRET,
    generateToken,
    authMiddleware,
    adminMiddleware
};
