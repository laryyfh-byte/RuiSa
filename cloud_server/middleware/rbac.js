/**
 * RBAC 权限中间件 - 确保用户只能访问授权的数据
 * 关键规则：
 *   - admin 角色：可访问所有设备/患者
 *   - family 角色：只能访问自己绑定 patientCode 对应的设备/患者
 */
const bindingModel = require('../models/binding');

// 检查用户是否有权限访问指定设备的数据
function canAccessDevice(userId, deviceId, userRole) {
    // admin 不受限制
    if (userRole === 'admin') return true;
    // family 必须通过 bindings 查
    const bindings = bindingModel.findByUserId(userId);
    return bindings.some(b => b.device_id === deviceId);
}

// 检查用户是否有权限访问指定患者的数据
function canAccessPatient(userId, patientId, userRole) {
    if (userRole === 'admin') return true;
    const bindings = bindingModel.findByUserId(userId);
    return bindings.some(b => b.patient_id === patientId);
}

// 根据 patientCode 判断是否有权限访问（Socket 推送时用）
function canAccessPatientCode(userId, patientCode, userRole) {
    if (userRole === 'admin') return true;
    if (!patientCode) return false;
    const bindings = bindingModel.findByUserId(userId);
    return bindings.some(b => b.patient_code === patientCode);
}

// 设备访问权限中间件
function deviceAccessMiddleware(req, res, next) {
    const deviceId = req.params.deviceId || req.body.device_id;

    if (!deviceId) {
        return res.status(400).json({ error: '缺少设备ID' });
    }

    if (!canAccessDevice(req.user.id, deviceId, req.user.role)) {
        return res.status(403).json({ error: '无权限访问该设备数据' });
    }

    next();
}

// 患者访问权限中间件
function patientAccessMiddleware(req, res, next) {
    const patientId = parseInt(req.params.patientId || req.body.patient_id);

    if (!patientId) {
        return res.status(400).json({ error: '缺少患者ID' });
    }

    if (!canAccessPatient(req.user.id, patientId, req.user.role)) {
        return res.status(403).json({ error: '无权限访问该患者数据' });
    }

    next();
}

module.exports = {
    canAccessDevice,
    canAccessPatient,
    canAccessPatientCode,
    deviceAccessMiddleware,
    patientAccessMiddleware
};
