"""
阿里云AI服务主程序
提供5个AI推理API端点
"""
from flask import Flask, request, jsonify
import os
import numpy as np
from datetime import datetime, timedelta
import json

app = Flask(__name__)

# 导入配置
from config import ALIYUN_CONFIG, QWEN_CONFIG

# 合并配置
ALIYUN_CONFIG['QWEN_CONFIG'] = QWEN_CONFIG

# 导入AI模块
from heart_anomaly import HeartAnomalyDetector
from fall_detect import FallDetector
from sleep_analyze import SleepAnalyzer
from health_trend import HealthTrendPredictor
from voice_ai import VoiceAssistant

# 初始化AI检测器
heart_detector = HeartAnomalyDetector()
fall_detector = FallDetector()
sleep_analyzer = SleepAnalyzer()
health_predictor = HealthTrendPredictor()
voice_assistant = VoiceAssistant(ALIYUN_CONFIG)

# 健康评分计算
def calculate_health_score(heart_rate, ibi_data):
    """计算综合健康评分 (0-100)"""
    score = 100
    
    # 心率评分
    if heart_rate < 60 or heart_rate > 100:
        score -= 20
    elif heart_rate < 65 or heart_rate > 90:
        score -= 10
    
    # IBI稳定性评分
    if len(ibi_data) > 5:
        ibi_std = np.std(ibi_data)
        if ibi_std > 100:
            score -= 20
        elif ibi_std > 50:
            score -= 10
    
    return max(0, min(100, score))


@app.route('/api/ai/heart_anomaly', methods=['POST'])
def heart_anomaly_detect():
    """
    心率异常检测API
    接收: { heart_rate: number, ibi_data: number[], duration: number }
    返回: { is_anomaly: boolean, anomaly_type: string, confidence: number, advice: string }
    """
    try:
        data = request.get_json()
        heart_rate = data.get('heart_rate', 0)
        ibi_data = data.get('ibi_data', [])
        duration = data.get('duration', 60)
        
        result = heart_detector.detect(heart_rate, ibi_data, duration)
        
        return jsonify({
            'success': True,
            'data': result,
            'timestamp': datetime.now().isoformat()
        })
    except Exception as e:
        return jsonify({
            'success': False,
            'error': str(e)
        }), 500


@app.route('/api/ai/fall_detect', methods=['POST'])
def fall_detection():
    """
    跌倒检测API
    接收: { acc_x: number, acc_y: number, acc_z: number, acc_magnitude: number }
    返回: { is_fall: boolean, confidence: number, severity: string }
    """
    try:
        data = request.get_json()
        acc_x = data.get('acc_x', 0)
        acc_y = data.get('acc_y', 0)
        acc_z = data.get('acc_z', 0)
        acc_magnitude = data.get('acc_magnitude', 9.8)
        
        result = fall_detector.detect(acc_x, acc_y, acc_z, acc_magnitude)
        
        return jsonify({
            'success': True,
            'data': result,
            'timestamp': datetime.now().isoformat()
        })
    except Exception as e:
        return jsonify({
            'success': False,
            'error': str(e)
        }), 500


@app.route('/api/ai/sleep_analyze', methods=['POST'])
def sleep_analysis():
    """
    睡眠质量分析API
    接收: { ibi_data: number[], sleep_duration: number, heart_rate_avg: number }
    返回: { sleep_quality: string, score: number, stages: object, advice: string }
    """
    try:
        data = request.get_json()
        ibi_data = data.get('ibi_data', [])
        sleep_duration = data.get('sleep_duration', 0)
        heart_rate_avg = data.get('heart_rate_avg', 70)
        
        result = sleep_analyzer.analyze(ibi_data, sleep_duration, heart_rate_avg)
        
        return jsonify({
            'success': True,
            'data': result,
            'timestamp': datetime.now().isoformat()
        })
    except Exception as e:
        return jsonify({
            'success': False,
            'error': str(e)
        }), 500


@app.route('/api/ai/health_trend', methods=['POST'])
def health_trend_prediction():
    """
    健康趋势预测API
    接收: { historical_data: [{ heart_rate, ibi_std, timestamp }], days: number }
    返回: { trend: string, prediction: object, risk_level: string, advice: string }
    """
    try:
        data = request.get_json()
        historical_data = data.get('historical_data', [])
        days = data.get('days', 7)
        
        result = health_predictor.predict(historical_data, days)
        
        return jsonify({
            'success': True,
            'data': result,
            'timestamp': datetime.now().isoformat()
        })
    except Exception as e:
        return jsonify({
            'success': False,
            'error': str(e)
        }), 500


@app.route('/api/ai/voice', methods=['POST'])
def voice_synthesis():
    """
    AI语音合成API
    接收: { text: string, voice: string }
    返回: { audio_url: string, duration: number }
    """
    try:
        data = request.get_json()
        text = data.get('text', '')
        voice = data.get('voice', 'xiaoyun')
        
        result = voice_assistant.synthesize(text, voice)
        
        return jsonify({
            'success': True,
            'data': result,
            'timestamp': datetime.now().isoformat()
        })
    except Exception as e:
        return jsonify({
            'success': False,
            'error': str(e)
        }), 500


@app.route('/api/ai/health_score', methods=['POST'])
def health_score():
    """
    综合健康评分API
    接收: { heart_rate: number, ibi_data: number[] }
    返回: { score: number, factors: object }
    """
    try:
        data = request.get_json()
        heart_rate = data.get('heart_rate', 70)
        ibi_data = data.get('ibi_data', [])

        score = calculate_health_score(heart_rate, ibi_data)

        return jsonify({
            'success': True,
            'data': {
                'score': score,
                'level': '优秀' if score >= 90 else '良好' if score >= 70 else '一般' if score >= 50 else '较差'
            },
            'timestamp': datetime.now().isoformat()
        })
    except Exception as e:
        return jsonify({
            'success': False,
            'error': str(e)
        }), 500


@app.route('/api/qwen_chat', methods=['POST'])
def qwen_chat():
    """
    通义千问健康问答API
    接收: { question: string }
    返回: { success: bool, answer: string, text: string }
    """
    try:
        data = request.get_json()
        question = data.get('question', '')

        if not question:
            return jsonify({
                'success': False,
                'error': '问题不能为空'
            }), 400

        result = voice_assistant.call_qwen_api(question)

        return jsonify({
            'success': result.get('success', False),
            'answer': result.get('text', ''),
            'text': result.get('text', ''),
            'timestamp': datetime.now().isoformat()
        })
    except Exception as e:
        return jsonify({
            'success': False,
            'error': str(e)
        }), 500


@app.route('/health', methods=['GET'])
def health_check():
    """健康检查"""
    return jsonify({
        'status': 'ok',
        'service': 'AI Service',
        'timestamp': datetime.now().isoformat()
    })


if __name__ == '__main__':
    port = int(os.environ.get('PORT', 5000))
    app.run(host='0.0.0.0', port=port, debug=True)