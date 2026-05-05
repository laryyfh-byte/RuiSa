"""
睡眠质量分析模块
分析IBI数据，评估睡眠质量
"""
import numpy as np
from datetime import datetime, timedelta
import os
import joblib

class SleepAnalyzer:
    def __init__(self):
        self.model = None
        self.load_model()
        
        # 睡眠质量评分参数
        self.good_hrv_threshold = 30   # HRV良好阈值
        self.good_heart_rate_range = (55, 70)  # 良好心率范围
        
    def load_model(self):
        """加载训练好的模型"""
        model_path = os.path.join(os.path.dirname(__file__), 'models', 'sleep_model.pkl')
        if os.path.exists(model_path):
            try:
                self.model = joblib.load(model_path)
                print(f"[SleepAnalyzer] 模型已加载")
            except Exception as e:
                print(f"[SleepAnalyzer] 模型加载失败: {e}")
                self.model = None
        else:
            print(f"[SleepAnalyzer] 模型文件不存在，将使用规则分析")
            
    def extract_features(self, ibi_data, sleep_duration, heart_rate_avg):
        """提取睡���特征"""
        features = {}
        
        # 基本信息
        features['sleep_duration'] = sleep_duration
        features['heart_rate_avg'] = heart_rate_avg
        
        # IBI分析
        if len(ibi_data) > 0:
            features['ibi_mean'] = np.mean(ibi_data)
            features['ibi_std'] = np.std(ibi_data)
            features['ibi_median'] = np.median(ibi_data)
            
            # HRV指标
            if len(ibi_data) > 1:
                diff = np.diff(ibi_data)
                features['rmssd'] = np.sqrt(np.mean(diff ** 2))
                features['sdnn'] = features['ibi_std']
                
                # pNN50
                nn50 = np.sum(np.abs(diff) > 50)
                features['pnn50'] = (nn50 / len(diff)) * 100 if len(diff) > 0 else 0
            else:
                features['rmssd'] = 0
                features['sdnn'] = 0
                features['pnn50'] = 0
                
            # 心率变异性
            if features['ibi_mean'] > 0:
                features['hr'] = 60000 / features['ibi_mean']  # BPM
            else:
                features['hr'] = heart_rate_avg
        else:
            # 默认值
            features['ibi_mean'] = 857
            features['ibi_std'] = 0
            features['ibi_median'] = 857
            features['rmssd'] = 0
            features['sdnn'] = 0
            features['pnn50'] = 0
            features['hr'] = heart_rate_avg
            
        return features
        
    def analyze(self, ibi_data, sleep_duration, heart_rate_avg=70):
        """
        分析睡眠质量
        
        Args:
            ibi_data: R-R间期数据数组 (毫秒)
            sleep_duration: 睡眠时长 (小时)
            heart_rate_avg: 平均心率
            
        Returns:
            dict: 睡眠分析结果
        """
        features = self.extract_features(ibi_data, sleep_duration, heart_rate_avg)
        
        # 如果有训练好的模型，使用模型预测
        if self.model is not None:
            try:
                feature_vector = np.array([[
                    features['sleep_duration'],
                    features['heart_rate_avg'],
                    features['rmssd'],
                    features['sdnn'],
                    features['pnn50']
                ]])
                
                prediction = self.model.predict(feature_vector)[0]
                probability = self.model.predict_proba(feature_vector)[0]
                
                return self._format_result(
                    prediction,
                    max(probability),
                    features
                )
            except Exception as e:
                print(f"[SleepAnalyzer] 模型预测失败: {e}")
                
        # 使用规则分析
        return self._rule_based_analysis(features)
        
    def _rule_based_analysis(self, features):
        """基于规则的睡眠分析"""
        score = 100
        issues = []
        
        # 睡眠时长评分
        if features['sleep_duration'] < 4:
            score -= 30
            issues.append('睡眠时长不足')
        elif features['sleep_duration'] < 6:
            score -= 15
            issues.append('睡眠时长偏少')
        elif features['sleep_duration'] > 9:
            score -= 10
            issues.append('睡眠时长过多')
            
        # 心率评分
        hr = features.get('hr', features['heart_rate_avg'])
        if hr < self.good_heart_rate_range[0]:
            score -= 15
            issues.append('睡眠心率偏低')
        elif hr > self.good_heart_rate_range[1]:
            score -= 15
            issues.append('睡眠心率偏高')
            
        # HRV评分
        rmssd = features.get('rmssd', 0)
        if rmssd < 10:
            score -= 25
            issues.append('HRV极低，睡眠质量差')
        elif rmssd < 20:
            score -= 15
            issues.append('HRV偏低')
        elif rmssd < self.good_hrv_threshold:
            score -= 5
            
        # pNN50评分
        pnn50 = features.get('pnn50', 0)
        if pnn50 < 1:
            score -= 15
            issues.append('HRV严重异常')
        elif pnn50 < 5:
            score -= 10
            
        # 确定睡眠质量等级
        if score >= 90:
            quality = 'excellent'
            quality_text = '优秀'
        elif score >= 75:
            quality = 'good'
            quality_text = '良好'
        elif score >= 60:
            quality = 'fair'
            quality_text = '一般'
        else:
            quality = 'poor'
            quality_text = '较差'
            
        # 生成建议
        advice = self._generate_advice(quality, issues, features)
        
        # 睡眠阶段分析 (简化版)
        stages = self._analyze_sleep_stages(features)
        
        return {
            'sleep_quality': quality,
            'sleep_quality_text': quality_text,
            'score': max(0, score),
            'sleep_duration': round(features['sleep_duration'], 1),
            'stages': stages,
            'metrics': {
                'heart_rate_avg': round(hr, 1),
                'rmssd': round(rmssd, 2),
                'sdnn': round(features.get('sdnn', 0), 2),
                'pnn50': round(pnn50, 2)
            },
            'issues': issues,
            'advice': advice
        }
        
    def _analyze_sleep_stages(self, features):
        """分析睡眠阶段 (简化版)"""
        # 基于HRV和心率估算睡眠阶段分布
        rmssd = features.get('rmssd', 20)
        hr = features.get('hr', 70)
        
        # 简化估算
        rem_ratio = max(20, min(30, 30 - (hr - 60) * 0.5))
        light_ratio = max(40, min(50, 50 + (hr - 65) * 0.3))
        deep_ratio = 100 - rem_ratio - light_ratio
        
        return {
            'deep': round(deep_ratio, 1),
            'light': round(light_ratio, 1),
            'rem': round(rem_ratio, 1)
        }
        
    def _generate_advice(self, quality, issues, features):
        """生成睡眠建议"""
        if quality == 'excellent':
            return '睡眠质量优秀，继续保持规律的作息习惯。'
        
        advice_parts = []
        
        if '睡眠时长不足' in issues or '睡眠时长偏少' in issues:
            advice_parts.append('建议保证7-8小时睡眠时间。')
            
        if '睡眠心率偏高' in issues:
            advice_parts.append('睡前避免咖啡因和剧烈运动。')
            
        if '睡眠心率偏低' in issues:
            advice_parts.append('注意保暖，如持续异常请咨询医生。')
            
        if 'HRV' in str(issues):
            advice_parts.append('建议进行放松训练和深呼吸练习。')
            
        if not advice_parts:
            return '睡眠质量一般，建议保持规律作息。'
            
        return ' '.join(advice_parts)
        
    def _format_result(self, prediction, confidence, features):
        """格式化预测结果"""
        quality_map = {
            0: ('poor', '较差'),
            1: ('fair', '一般'),
            2: ('good', '良好'),
            3: ('excellent', '优秀')
        }
        
        quality, quality_text = quality_map.get(prediction, ('unknown', '未知'))
        score = int(confidence * 100)
        
        return {
            'sleep_quality': quality,
            'sleep_quality_text': quality_text,
            'score': score,
            'sleep_duration': round(features['sleep_duration'], 1),
            'stages': self._analyze_sleep_stages(features),
            'metrics': {
                'heart_rate_avg': round(features.get('hr', features['heart_rate_avg']), 1),
                'rmssd': round(features.get('rmssd', 0), 2),
                'sdnn': round(features.get('sdnn', 0), 2),
                'pnn50': round(features.get('pnn50', 0), 2)
            },
            'issues': [],
            'advice': self._generate_advice(quality, [], features)
        }