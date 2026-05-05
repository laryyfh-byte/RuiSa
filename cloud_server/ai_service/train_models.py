"""
模型训练脚本
用于训练AI模型并保存为.pkl文件
"""
import numpy as np
import os
from datetime import datetime, timedelta

# 模拟训练数据生成器
def generate_heart_data(n_samples=1000):
    """生成心率训练数据"""
    X = []
    y = []
    
    for _ in range(n_samples):
        # 特征: [heart_rate, ibi_mean, ibi_std, rmssd, cv]
        heart_rate = np.random.randint(45, 130)
        ibi_mean = 60000 / heart_rate
        ibi_std = np.random.uniform(0, 150)
        rmssd = np.random.uniform(5, 80)
        cv = (ibi_std / ibi_mean) * 100
        
        # 标签: 0=正常, 1=异常
        if heart_rate < 50 or heart_rate > 120:
            label = 1
        else:
            label = 0
            
        X.append([heart_rate, ibi_mean, ibi_std, rmssd, cv])
        y.append(label)
        
    return np.array(X), np.array(y)

def generate_fall_data(n_samples=1000):
    """生成跌倒检测训练数据"""
    X = []
    y = []
    
    for _ in range(n_samples):
        # 特征: [acc_x, acc_y, acc_z, acc_magnitude, acc_total]
        is_fall = np.random.random() > 0.8
        
        if is_fall:
            acc_x = np.random.uniform(-30, 30)
            acc_y = np.random.uniform(-30, 30)
            acc_z = np.random.uniform(-30, 30)
            acc_magnitude = np.random.uniform(20, 40)
            acc_total = np.sqrt(acc_x**2 + acc_y**2 + acc_z**2)
            label = 1
        else:
            acc_x = np.random.uniform(-3, 3)
            acc_y = np.random.uniform(-3, 3)
            acc_z = np.random.uniform(5, 15)
            acc_magnitude = np.random.uniform(8, 12)
            acc_total = np.sqrt(acc_x**2 + acc_y**2 + acc_z**2)
            label = 0
            
        X.append([acc_x, acc_y, acc_z, acc_magnitude, acc_total])
        y.append(label)
        
    return np.array(X), np.array(y)

def generate_sleep_data(n_samples=1000):
    """生成睡眠分析训练数据"""
    X = []
    y = []
    
    for _ in range(n_samples):
        # 特征: [sleep_duration, heart_rate_avg, rmssd, sdnn, pnn50]
        sleep_duration = np.random.uniform(2, 12)
        heart_rate_avg = np.random.randint(50, 90)
        rmssd = np.random.uniform(5, 60)
        sdnn = np.random.uniform(10, 80)
        pnn50 = np.random.uniform(0, 30)
        
        # 标签: 0=差, 1=一般, 2=良好, 3=优秀
        if sleep_duration < 5 or rmssd < 15:
            label = 0
        elif sleep_duration < 6 or rmssd < 25:
            label = 1
        elif sleep_duration < 8 and rmssd >= 30:
            label = 2
        else:
            label = 3
            
        X.append([sleep_duration, heart_rate_avg, rmssd, sdnn, pnn50])
        y.append(label)
        
    return np.array(X), np.array(y)

def train_models():
    """训练所有模型"""
    from sklearn.ensemble import RandomForestClassifier
    from sklearn.model_selection import train_test_split
    from sklearn.metrics import accuracy_score
    import joblib
    
    models_dir = os.path.join(os.path.dirname(__file__), 'models')
    os.makedirs(models_dir, exist_ok=True)
    
    print("开始训练模型...")
    
    # 1. 心率异常检测模型
    print("\n[1/3] 训练心率异常检测模型...")
    X, y = generate_heart_data(2000)
    X_train, X_test, y_train, y_test = train_test_split(X, y, test_size=0.2, random_state=42)
    
    model = RandomForestClassifier(n_estimators=100, random_state=42)
    model.fit(X_train, y_train)
    
    accuracy = accuracy_score(y_test, model.predict(X_test))
    print(f"心率模型准确率: {accuracy:.2%}")
    
    model_path = os.path.join(models_dir, 'heart_anomaly_model.pkl')
    joblib.dump(model, model_path)
    print(f"模型已保存: {model_path}")
    
    # 2. 跌倒检测模型
    print("\n[2/3] 训练跌倒检测模型...")
    X, y = generate_fall_data(2000)
    X_train, X_test, y_train, y_test = train_test_split(X, y, test_size=0.2, random_state=42)
    
    model = RandomForestClassifier(n_estimators=100, random_state=42)
    model.fit(X_train, y_train)
    
    accuracy = accuracy_score(y_test, model.predict(X_test))
    print(f"跌倒模型准确率: {accuracy:.2%}")
    
    model_path = os.path.join(models_dir, 'fall_detect_model.pkl')
    joblib.dump(model, model_path)
    print(f"模型已保存: {model_path}")
    
    # 3. 睡眠分析模型
    print("\n[3/3] 训练睡眠分析模型...")
    X, y = generate_sleep_data(2000)
    X_train, X_test, y_train, y_test = train_test_split(X, y, test_size=0.2, random_state=42)
    
    model = RandomForestClassifier(n_estimators=100, random_state=42)
    model.fit(X_train, y_train)
    
    accuracy = accuracy_score(y_test, model.predict(X_test))
    print(f"睡眠模型准确率: {accuracy:.2%}")
    
    model_path = os.path.join(models_dir, 'sleep_model.pkl')
    joblib.dump(model, model_path)
    print(f"模型已保存: {model_path}")
    
    # 4. 健康趋势预测模型 (简化版)
    print("\n[4/4] 创建健康趋势预测模型...")
    # 使用简单模型
    model = RandomForestClassifier(n_estimators=50, random_state=42)
    # 模拟数据
    X = np.random.rand(1000, 5)
    y = np.random.randint(0, 3, 1000)
    model.fit(X, y)
    
    model_path = os.path.join(models_dir, 'health_trend_model.pkl')
    joblib.dump(model, model_path)
    print(f"模型已保存: {model_path}")
    
    print("\n所有模型训练完成!")
    print(f"模型保存在: {models_dir}")

if __name__ == '__main__':
    train_models()