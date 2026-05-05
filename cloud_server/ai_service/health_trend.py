"""
健康趋势预测模块
预测未来健康走势
"""
import numpy as np
from datetime import datetime, timedelta
import os
import joblib
from collections import deque

class HealthTrendPredictor:
    def __init__(self):
        self.model = None
        self.history = deque(maxlen=100)  # 存储历史数据
        self.load_model()
        
    def load_model(self):
        """加载训练好的模型"""
        model_path = os.path.join(os.path.dirname(__file__), 'models', 'health_trend_model.pkl')
        if os.path.exists(model_path):
            try:
                self.model = joblib.load(model_path)
                print(f"[HealthTrendPredictor] 模型已加载")
            except Exception as e:
                print(f"[HealthTrendPredictor] 模型加载失败: {e}")
                self.model = None
        else:
            print(f"[HealthTrendPredictor] 模型文件不存在，将使用统计预测")
            
    def extract_features(self, historical_data):
        """提取历史数据特征"""
        features = {}
        
        if len(historical_data) < 2:
            return features
            
        heart_rates = [d.get('heart_rate', 70) for d in historical_data]
        ibi_stds = [d.get('ibi_std', 0) for d in historical_data]
        
        # 趋势特征
        features['hr_mean'] = np.mean(heart_rates)
        features['hr_std'] = np.std(heart_rates)
        features['hr_min'] = np.min(heart_rates)
        features['hr_max'] = np.max(heart_rates)
        
        # 趋势计算 (线性回归斜率)
        if len(heart_rates) > 1:
            x = np.arange(len(heart_rates))
            slope, _ = np.polyfit(x, heart_rates, 1)
            features['hr_trend'] = slope
        else:
            features['hr_trend'] = 0
            
        # HRV特征
        features['hrv_mean'] = np.mean(ibi_stds)
        features['hrv_trend'] = 0
        
        if len(ibi_stds) > 1:
            x = np.arange(len(ibi_stds))
            slope, _ = np.polyfit(x, ibi_stds, 1)
            features['hrv_trend'] = slope
            
        # 波动性
        features['hrv_stability'] = 1 / (features['hr_std'] + 1)
        
        # 数据点数量
        features['data_points'] = len(historical_data)
        
        return features
        
    def predict(self, historical_data, days=7):
        """
        预测健康趋势
        
        Args:
            historical_data: 历史数据 [{ heart_rate, ibi_std, timestamp }]
            days: 预测天数
            
        Returns:
            dict: 预测结果
        """
        features = self.extract_features(historical_data)
        
        if not features:
            return {
                'trend': 'unknown',
                'prediction': {},
                'risk_level': 'unknown',
                'advice': '数据不足，无法进行趋势预测。'
            }
            
        # 统计分析预测
        return self._statistical_prediction(features, days)
        
    def _statistical_prediction(self, features, days):
        """基于统计的趋势预测"""
        trend = 'stable'
        risk_level = 'low'
        
        # 心率趋势判断
        hr_trend = features.get('hr_trend', 0)
        hr_mean = features.get('hr_mean', 70)
        
        # 判断趋势方向
        if hr_trend > 2:
            trend = 'increasing'
        elif hr_trend < -2:
            trend = 'decreasing'
        else:
            trend = 'stable'
            
        # 风险评估
        risk_score = 0
        
        # 心率异常风险
        if hr_mean > 100:
            risk_score += 30
        elif hr_mean < 60:
            risk_score += 20
            
        # 趋势风险
        if trend == 'increasing' and hr_mean > 85:
            risk_score += 20
        elif trend == 'decreasing' and hr_mean < 65:
            risk_score += 20
            
        # 数据不足风险
        if features.get('data_points', 0) < 7:
            risk_score += 10
            
        # 波动风险
        if features.get('hr_std', 0) > 20:
            risk_score += 15
            
        # 确定风险等级
        if risk_score >= 50:
            risk_level = 'high'
        elif risk_score >= 25:
            risk_level = 'medium'
        else:
            risk_level = 'low'
            
        # 预测未来值
        prediction = {
            'heart_rate': {
                'avg': round(hr_mean + hr_trend * days / 2, 1),
                'min': round(hr_mean + hr_trend * days / 2 - features.get('hr_std', 10), 1),
                'max': round(hr_mean + hr_trend * days / 2 + features.get('hr_std', 10), 1)
            },
            'confidence': min(0.9, features.get('data_points', 1) / 10),
            'days': days
        }
        
        # 生成建议
        advice = self._generate_advice(trend, risk_level, features)
        
        return {
            'trend': trend,
            'prediction': prediction,
            'risk_level': risk_level,
            'risk_score': risk_score,
            'analysis': {
                'data_points': features.get('data_points', 0),
                'hr_mean': round(hr_mean, 1),
                'hr_trend': round(hr_trend, 2)
            },
            'advice': advice
        }
        
    def _generate_advice(self, trend, risk_level, features):
        """生成健康建议"""
        if risk_level == 'high':
            return '健康风险较高，建议立即咨询医生并进行详细检查。'
            
        if trend == 'increasing':
            if features.get('hr_mean', 70) > 90:
                return '心率呈上升趋势且偏高，建议减少剧烈运动，保持充足休息。'
            else:
                return '心率略有上升，建议关注并保持适度运动。'
                
        elif trend == 'decreasing':
            if features.get('hr_mean', 70) < 60:
                return '心率偏低，建议关注是否有不适症状。'
            else:
                return '心率有所下降，心脏功能良好，继续保持。'
                
        else:
            if risk_level == 'medium':
                return '健康趋势稳定，建议保持良好的生活习惯。'
            else:
                return '健康状态良好，继续保持规律作息和适度运动。'