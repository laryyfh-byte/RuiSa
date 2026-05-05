"""
阿里云配置
"""
import os

# 通义千问API配置
QWEN_CONFIG = {
    'api_key': os.environ.get('QWEN_API_KEY', ''),
    'endpoint': 'https://dashscope.aliyuncs.com/compatible-mode/v1/chat/completions',
    'model': 'qwen-turbo',
}

# 阿里云配置
ALIYUN_CONFIG = {
    # 阿里云AccessKey (请替换为你的实际密钥)
    'access_key_id': os.environ.get('ALIYUN_ACCESS_KEY_ID', ''),
    'access_key_secret': os.environ.get('ALIYUN_ACCESS_KEY_SECRET', ''),

    # 语音合成服务配置
    'tts_endpoint': 'https://nls-gateway-cn-shanghai.aliyuncs.com/stream/v1/tts',
    'appkey': os.environ.get('ALIYUN_APPKEY', ''),

    # 智能对话配置
    'dashscope_endpoint': 'https://dashscope.aliyuncs.com/api/v1/services/aigc/text-generation/generation',

    # 模型存储路径
    'model_path': os.path.join(os.path.dirname(__file__), 'models'),
}

# 数据库配置
DB_CONFIG = {
    'host': os.environ.get('DB_HOST', 'localhost'),
    'port': int(os.environ.get('DB_PORT', 3306)),
    'database': os.environ.get('DB_NAME', 'health_iot'),
    'user': os.environ.get('DB_USER', 'root'),
    'password': os.environ.get('DB_PASSWORD', ''),
}

# Redis配置 (可选，用于缓存)
REDIS_CONFIG = {
    'host': os.environ.get('REDIS_HOST', 'localhost'),
    'port': int(os.environ.get('REDIS_PORT', 6379)),
    'password': os.environ.get('REDIS_PASSWORD', ''),
}