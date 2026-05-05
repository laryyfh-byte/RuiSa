"""
AI语音助手模块
接入阿里云语音合成服务 + 通义千问AI对话
"""
import os
import base64
import hashlib
import hmac
import time
import json
import requests
from datetime import datetime

class VoiceAssistant:
    def __init__(self, config):
        self.config = config
        self.access_key_id = config.get('access_key_id')
        self.access_key_secret = config.get('access_key_secret')
        self.appkey = config.get('appkey')
        self.tts_endpoint = config.get('tts_endpoint', 'https://nls-gateway-cn-shanghai.aliyuncs.com/stream/v1/tts')

        # 通义千问配置
        self.qwen_config = config.get('QWEN_CONFIG', {})
        self.qwen_api_key = self.qwen_config.get('api_key')
        self.qwen_endpoint = self.qwen_config.get('endpoint', 'https://dashscope.aliyuncs.com/compatible-mode/v1/chat/completions')
        self.qwen_model = self.qwen_config.get('model', 'qwen-turbo')

        # 语音合成参数
        self.voice_map = {
            'xiaoyun': 'xiaoyun',    # 女声-青年女声
            'xiaogang': 'xiaogang',  # 男声-青年男声
            'ruoxi': 'ruoxi',        # 女声-柔情女声
            'aixia': 'aixia',        # 女声-活泼女声
        }

        # 健康知识提示词
        self.health_context = """你是一位专业的医疗健康助手，专门为用户提供健康咨询和建议。
请用温暖、专业、易懂的语言回答用户的问题。
如果用户问的是健康相关问题，请给出合理的建议。
如果问题涉及紧急医疗情况，请提醒用户立即就医。"""
        
    def synthesize(self, text, voice='xiaoyun'):
        """
        语音合成
        
        Args:
            text: 要合成的文本
            voice: 语音类型
            
        Returns:
            dict: 合成结果
        """
        if not text:
            return {
                'success': False,
                'error': '文本不能为空'
            }
            
        # 检查配置
        if not self.access_key_id or self.access_key_id == 'your_access_key_id':
            # 返回模拟数据（用于测试）
            return self._mock_synthesis(text, voice)
            
        try:
            # 调用阿里云语音合成API
            audio_data = self._call_tts_api(text, voice)
            
            if audio_data:
                # 将音频数据保存为Base64
                audio_base64 = base64.b64encode(audio_data).decode('utf-8')
                
                return {
                    'success': True,
                    'audio_base64': audio_base64,
                    'audio_format': 'mp3',
                    'text': text,
                    'voice': voice,
                    'duration': len(audio_data) / 128  # 估算时长
                }
            else:
                return self._mock_synthesis(text, voice)
                
        except Exception as e:
            print(f"[VoiceAssistant] 语音合成失败: {e}")
            return self._mock_synthesis(text, voice)
            
    def _call_tts_api(self, text, voice):
        """调用阿里云TTS API"""
        try:
            url = self.tts_endpoint
            
            # 构建请求参数
            params = {
                'appkey': self.appkey,
                'token': self._get_token(),
                'text': text,
                'format': 'mp3',
                'voice': self.voice_map.get(voice, 'xiaoyun'),
                'speech_rate': 0,
                'pitch_rate': 0
            }
            
            response = requests.post(url, data=params, timeout=30)
            
            if response.status_code == 200:
                return response.content
            else:
                print(f"[VoiceAssistant] TTS API错误: {response.status_code}")
                return None
                
        except Exception as e:
            print(f"[VoiceAssistant] API调用失败: {e}")
            return None
            
    def _get_token(self):
        """获取阿里云访问Token"""
        # 简化实现，实际需要调用阿里云STS服务
        # 这里使用模拟token
        return "mock_token"
        
    def _mock_synthesis(self, text, voice):
        """模拟语音合成（用于测试）"""
        # 返回模拟响应
        return {
            'success': True,
            'audio_base64': '',
            'audio_format': 'mp3',
            'text': text,
            'voice': voice,
            'duration': len(text) * 0.3,  # 估算
            'mock': True,
            'note': '请配置阿里云AccessKey以启用实际语音合成'
        }
        
    def generate_response(self, question):
        """
        生成AI对话响应
        
        Args:
            question: 用户问题
            
        Returns:
            dict: 响应结果
        """
        # 检查是否配置了通义千问API
        if not self.qwen_api_key or self.qwen_api_key == 'your_api_key':
            # 使用本地关键词匹配（备用方案）
            return self._local_response(question)

        try:
            # 调用通义千问API
            return self._call_qwen_api(question)
        except Exception as e:
            print(f"[VoiceAssistant] 通义千问调用失败: {e}")
            # 降级使用本地响应
            return self._local_response(question)

    def _call_qwen_api(self, question):
        """调用通义千问API（OpenAI兼容格式）"""
        try:
            # 使用 OpenAI 兼容接口
            url = 'https://dashscope.aliyuncs.com/compatible-mode/v1/chat/completions'
            headers = {
                'Content-Type': 'application/json',
                'Authorization': f'Bearer {self.qwen_api_key}'
            }

            payload = {
                'model': self.qwen_model,
                'messages': [
                    {
                        'role': 'system',
                        'content': self.health_context
                    },
                    {
                        'role': 'user',
                        'content': question
                    }
                ]
            }

            response = requests.post(url, json=payload, headers=headers, timeout=30)

            if response.status_code == 200:
                result = response.json()
                ai_text = result.get('choices', [{}])[0].get('message', {}).get('content', '')

                return {
                    'success': True,
                    'text': ai_text,
                    'voice': self._text_to_speech(ai_text)
                }
            else:
                print(f"[VoiceAssistant] 通义千问API错误: {response.status_code} - {response.text}")
                return self._local_response(question)

        except Exception as e:
            print(f"[VoiceAssistant] 通义千问调用异常: {e}")
            raise

    def _local_response(self, question):
        """本地关键词匹配响应（备用方案）"""
        # 简单的关键词匹配响应
        responses = {
            '心率': '您的心率正常范围是60-100次/分。如果感到不适，请及时就医。',
            '血压': '正常血压范围是收缩压90-140mmHg，舒张压60-90mmHg。',
            '睡眠': '良好的睡眠对健康很重要，建议保持7-8小时的睡眠时间。',
            '运动': '建议每天进行适度的运动，如散步、慢跑等。',
            '饮食': '保持均衡饮食，多吃蔬菜水果，少吃高脂肪食物。',
            '急救': '如遇到紧急情况，请立即拨打120急救电话。',
            'default': '您好，我是您的健康助手。如有健康问题，请咨询专业医生。'
        }
        
        # 关键词匹配
        for keyword, response in responses.items():
            if keyword in question:
                return {
                    'success': True,
                    'text': response,
                    'voice': self._text_to_speech(response)
                }
                
        return {
            'success': True,
            'text': responses['default'],
            'voice': self._text_to_speech(responses['default'])
        }
        
    def _text_to_speech(self, text):
        """文本转语音"""
        return self.synthesize(text, 'xiaoyun')
        
    def get_health_tips(self):
        """获取健康小贴士"""
        tips = [
            '保持充足的睡眠对心脏健康很重要。',
            '每天适量运动可以改善心肺功能。',
            '多吃水果蔬菜有助于降低心血管疾病风险。',
            '戒烟限酒可以保护心脏健康。',
            '定期体检可以及早发现问题。',
            '保持良好的心态有助于整体健康。'
        ]

        import random
        tip = random.choice(tips)

        return {
            'tip': tip,
            'voice': self._text_to_speech(tip)
        }

    def call_qwen_api(self, question):
        """
        通义千问对话接口（供外部调用）
        优先使用Qwen API，失败时回退到本地规则

        Args:
            question: 用户问题

        Returns:
            dict: { success: bool, answer: str, text: str }
        """
        return self.generate_response(question)