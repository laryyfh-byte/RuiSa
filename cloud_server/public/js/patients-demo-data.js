/**
 * 与后端种子数据一致的患者演示结构（P001 张三 / P002 李四）。
 * 管理员端在接口暂无数据时可用作占位；正常情况以 /api/dashboard 返回为准。
 */
window.PATIENT_DEMO_CATALOG = [
    {
        patientCode: 'P001',
        patientName: '张三',
        age: 68,
        gender: 'male',
        roomNumber: '101',
        deviceId: 'RA6M5_001',
        deviceStatus: 'offline'
    },
    {
        patientCode: 'P002',
        patientName: '李四',
        age: 72,
        gender: 'female',
        roomNumber: '102',
        deviceId: 'RA6M5_001',
        deviceStatus: 'offline'
    }
];
