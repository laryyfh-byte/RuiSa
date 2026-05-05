"""
跌倒检测模块
通过加速度传感器数据判断跌倒
"""
import numpy as np
from datetime import datetime
import os
import joblib

class FallDetector:
    def __init__(self):
        self.model = None
        self.thresholds = self._load_thresholds()
        self.load_model()
        
        # 跌倒检测参数
        self.fall_acceleration_threshold = 25.0  # m/s² 加速度阈值
        self.fall_duration_threshold = 0.5  # 秒
        
    def _load_thresholds(self):
        """加载阈值配置"""
        return {
            'fall_threshold': 25.0,  # 加速度峰值阈值
            'low_acc_threshold': 3.0,  # 跌倒后低加速度阈值
            'impact_duration': 0.3,    # 撞击持续时间(秒)
            'recovery_time': 2.0       # 恢复时间(秒)
        }
        
    def load_model(self):
        """加载训练好的模型"""
        model_path = os.path.join(os.path.dirname(__file__), 'models', 'fall_detect_model.pkl')
        if os.path.exists(model_path):
            try:
                self.model = joblib.load(model_path)
                print(f"[FallDetector] 模型已加载")
            except Exception as e:
                print(f"[FallDetector] 模型加载失败: {e}")
                self.model = None
        else:
            print(f"[FallDetector] 模型文件不存在，将使用阈值检测")
            
    def extract_features(self, acc_x, acc_y, acc_z, acc_magnitude):
        """提取加速度特征"""
        features = {}
        
        # 加速度幅度
        features['acc_magnitude'] = acc_magnitude
        
        # 三轴加速度
        features['acc_x'] = acc_x
        features['acc_y'] = acc_y
        features['acc_z'] = acc_z
        
        # 计算合加速度（如果未提供）
        if acc_magnitude < 1:  # 如果传入的是标准化值
            features['acc_total'] = np.sqrt(acc_x**2 + acc_y**2 + acc_z**2)
        else:
            features['acc_total'] = acc_magnitude
            
        return features
        
    def detect(self, acc_x, acc_y, acc_z, acc_magnitude=9.8):
        """
        检测跌倒事件
        
        Args:
            acc_x: X轴加速度 (m/s²)
            acc_y: Y轴加速度 (m/s²)
            acc_z: Z轴加速度 (m/s²)
            acc_magnitude: 合加速度 (m/s²)
            
        Returns:
            dict: 检测结果
        """
        features = self.extract_features(acc_x, acc_y, acc_z, acc_magnitude)
        
        # 如果有训练好的模型，使用模型预测
        if self.model is not None:
            try:
                # 准备特征向量
                feature_vector = np.array([[
                    features['acc_x'],
                    features['acc_y'],
                    features['acc_z'],
                    features['acc_magnitude'],
                    features['acc_total']
                ]])
                
                # 模型预测
                prediction = self.model.predict(feature_vector)[0]
                probability = self.model.predict_proba(feature_vector)[0]
                
                confidence = float(max(probability))
                is_fall = bool(prediction)
                
                return {
                    'is_fall': is_fall,
                    'confidence': confidence,
                    'severity': 'high' if confidence > 0.8 else 'medium' if confidence > 0.6 else 'low',
                    'acceleration': {
                        'x': round(acc_x, 2),
                        'y': round(acc_y, 2),
                        'z': round(acc_z, 2),
                        'magnitude': round(acc_magnitude, 2)
                    },
                    'advice': self._get_advice(is_fall, confidence)
                }
            except Exception as e:
                print(f"[FallDetector] 模型预测失败: {e}")
                
        # 使用阈值检测
        return self._threshold_based_detection(features)
        
    def _threshold_based_detection(self, features):
        """基于阈值的跌倒检测"""
        acc_magnitude = features['acc_magnitude']
        acc_total = features['acc_total']
        
        # 判断跌倒
        is_fall = False
        confidence = 0.0
        severity = 'none'
        
        # 撞击检测 (加速度突然增大)
        if acc_total > self.thresholds['fall_threshold']:
            is_fall = True
            confidence = min(0.95, (acc_total / self.thresholds['fall_threshold']) * 0.8)
            severity = 'high'
            
        # 静止检测 (跌倒后可能静止)
        elif acc_total < self.thresholds['low_acc_threshold']:
            confidence = 0.3
            # 需要连续检测才能确定
            
        # 异常加速度检测
        elif acc_total > 15:
            is_fall = True
            confidence = 0.7
            severity = 'medium'
            
        return {
            'is_fall': is_fall,
            'confidence': confidence,
            'severity': severity,
            'acceleration': {
                'x': round(features['acc_x'], 2),
                'y': round(features['acc_y'], 2),
                'z': round(features['acc_z'], 2),
                'magnitude': round(acc_magnitude, 2)
            },
            'advice': self._get_advice(is_fall, confidence)
        }
        
    def _get_advice(self, is_fall, confidence):
        """生成建议"""
        if is_fall and confidence > 0.8:
            return '检测到跌倒！请立即检查用户状态，必要时拨打急救电话。'
        elif is_fall and confidence > 0.5:
            return '可能发生跌倒，请确认用户安全。'
        elif confidence > 0.3:
            return '检测到异常活动，请关注。'
        else:
            return '活动正常，未检测到跌倒。'