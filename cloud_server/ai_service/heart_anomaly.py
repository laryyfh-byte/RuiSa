"""
心率异常检测模块
使用机器学习模型检测心率异常
"""
import numpy as np
from datetime import datetime
import os
import joblib

class HeartAnomalyDetector:
    def __init__(self):
        self.model = None
        self.load_model()
        
        # 正常心率范围
        self.normal_range = (60, 100)
        self.warning_range = (50, 120)
        
    def load_model(self):
        """加载训练好的模型"""
        model_path = os.path.join(os.path.dirname(__file__), 'models', 'heart_anomaly_model.pkl')
        if os.path.exists(model_path):
            try:
                self.model = joblib.load(model_path)
                print(f"[HeartAnomaly] 模型已加载")
            except Exception as e:
                print(f"[HeartAnomaly] 模型加载失败: {e}")
                self.model = None
        else:
            print(f"[HeartAnomaly] 模型文件不存在，将使用规则检测")
            
    def extract_features(self, heart_rate, ibi_data, duration):
        """提取心率特征"""
        features = {}
        
        # 基本统计
        features['heart_rate'] = heart_rate
        features['duration'] = duration
        
        # IBI分析
        if len(ibi_data) > 0:
            features['ibi_mean'] = np.mean(ibi_data)
            features['ibi_std'] = np.std(ibi_data)
            features['ibi_min'] = np.min(ibi_data)
            features['ibi_max'] = np.max(ibi_data)
            features['ibi_range'] = np.max(ibi_data) - np.min(ibi_data)
            
            # 心率变异性(HRV)分析
            if len(ibi_data) > 1:
                # RMSSD - 连续差异的均方根
                diff = np.diff(ibi_data)
                features['rmssd'] = np.sqrt(np.mean(diff ** 2))
                
                # SDNN - IBI标准差
                features['sdnn'] = features['ibi_std']
                
                # 心率变异系数
                if features['ibi_mean'] > 0:
                    features['cv'] = features['ibi_std'] / features['ibi_mean'] * 100
                else:
                    features['cv'] = 0
        else:
            # 默认值
            features['ibi_mean'] = 857  # 约70 BPM
            features['ibi_std'] = 0
            features['ibi_min'] = 857
            features['ibi_max'] = 857
            features['ibi_range'] = 0
            features['rmssd'] = 0
            features['sdnn'] = 0
            features['cv'] = 0
            
        return features
        
    def detect(self, heart_rate, ibi_data, duration=60):
        """
        检测心率异常
        
        Args:
            heart_rate: 心率值 (BPM)
            ibi_data: R-R间期数据数组 (毫秒)
            duration: 监测时长 (秒)
            
        Returns:
            dict: 检测结果
        """
        features = self.extract_features(heart_rate, ibi_data, duration)
        
        # 如果有训练好的模型，使用模型预测
        if self.model is not None:
            try:
                # 准备特征向量
                feature_vector = np.array([[
                    features['heart_rate'],
                    features['ibi_mean'],
                    features['ibi_std'],
                    features['rmssd'],
                    features['cv']
                ]])
                
                # 模型预测
                prediction = self.model.predict(feature_vector)[0]
                probability = self.model.predict_proba(feature_vector)[0]
                
                return {
                    'is_anomaly': bool(prediction),
                    'anomaly_type': self._get_anomaly_type(heart_rate, features),
                    'confidence': float(max(probability)),
                    'heart_rate': heart_rate,
                    'hrv_metrics': {
                        'rmssd': round(features['rmssd'], 2),
                        'sdnn': round(features['sdnn'], 2),
                        'cv': round(features['cv'], 2)
                    },
                    'advice': self._get_advice(heart_rate, features)
                }
            except Exception as e:
                print(f"[HeartAnomaly] 模型预测失败: {e}")
                
        # 使用规则检测
        return self._rule_based_detection(heart_rate, features)
        
    def _rule_based_detection(self, heart_rate, features):
        """基于规则的异常检测"""
        is_anomaly = False
        anomaly_type = 'normal'
        confidence = 0.95
        advice = '心率正常，继续保持健康生活习惯。'
        
        # 心动过缓
        if heart_rate < 50:
            is_anomaly = True
            anomaly_type = 'bradycardia'
            confidence = 0.9
            advice = '检测到心动过缓（心率<50 BPM），建议立即就医。'
            
        # 心动过速
        elif heart_rate > 120:
            is_anomaly = True
            anomaly_type = 'tachycardia'
            confidence = 0.9
            advice = '检测到心动过速（心率>120 BPM），建议休息并监测。'
            
        # 心率偏高
        elif heart_rate > 100:
            is_anomaly = True
            anomaly_type = 'elevated'
            confidence = 0.7
            advice = '心率偏高，建议放松休息，避免剧烈运动。'
            
        # 心率偏低
        elif heart_rate < 60:
            is_anomaly = True
            anomaly_type = 'low'
            confidence = 0.6
            advice = '心率偏低，如有不适请咨询医生。'
            
        # 检查HRV异常
        if features.get('rmssd', 0) < 10:
            if is_anomaly:
                advice = '心率异常且HRV偏低，建议就医检查。'
            else:
                advice = 'HRV偏低，建议关注心脏健康。'
                
        return {
            'is_anomaly': is_anomaly,
            'anomaly_type': anomaly_type,
            'confidence': confidence,
            'heart_rate': heart_rate,
            'hrv_metrics': {
                'rmssd': round(features.get('rmssd', 0), 2),
                'sdnn': round(features.get('sdnn', 0), 2),
                'cv': round(features.get('cv', 0), 2)
            },
            'advice': advice
        }
        
    def _get_anomaly_type(self, heart_rate, features):
        """判断异常类型"""
        if heart_rate < 50:
            return 'bradycardia'
        elif heart_rate > 120:
            return 'tachycardia'
        elif heart_rate > 100:
            return 'elevated'
        elif heart_rate < 60:
            return 'low'
        elif features.get('ibi_std', 0) > 100:
            return 'irregular'
        else:
            return 'normal'
            
    def _get_advice(self, heart_rate, features):
        """生成健康建议"""
        if heart_rate < 50:
            return '检测到心动过缓（心率<50 BPM），建议立即就医。'
        elif heart_rate > 120:
            return '检测到心动过速（心率>120 BPM），建议休息并监测。'
        elif heart_rate > 100:
            return '心率偏高，建议放松休息，避免剧烈运动。'
        elif heart_rate < 60:
            return '心率偏低，如有不适请咨询医生。'
        else:
            return '心率正常，继续保持健康生活习惯。'