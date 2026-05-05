import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
import matplotlib.font_manager as fm

# 强制使用 SimHei 中文字体
plt.rcParams['font.family'] = ['SimHei', 'Microsoft YaHei', 'sans-serif']
plt.rcParams['axes.unicode_minus'] = False
import matplotlib.patches as mpatches
from matplotlib.patches import FancyBboxPatch, FancyArrowPatch

fig, ax = plt.subplots(figsize=(18, 12))
ax.set_xlim(0, 18)
ax.set_ylim(0, 12)
ax.axis('off')
fig.patch.set_facecolor('#F0F4F8')

# ── 颜色定义 ──────────────────────────────────────────────
C_MAIN   = '#1A3A5C'   # 主控深蓝
C_SENSE  = '#1B6B3A'   # 感知节点深绿
C_INTER  = '#7B3F00'   # 交互终端深棕
C_CLOUD  = '#4A0080'   # 云端深紫
C_WIFI   = '#005580'   # WiFi 深青
C_ARROW  = '#2C3E50'   # 箭头颜色
C_LABEL  = '#FFFFFF'   # 白色文字
C_BG_S   = '#D4EDDA'   # 感知背景
C_BG_I   = '#FDE8D8'   # 交互背景
C_BG_C   = '#E8D5F5'   # 云端背景

def draw_box(ax, x, y, w, h, fc, ec, text, fontsize=9, bold=False, radius=0.3):
    box = FancyBboxPatch((x, y), w, h,
                         boxstyle=f"round,pad=0.05,rounding_size={radius}",
                         facecolor=fc, edgecolor=ec, linewidth=2, zorder=3)
    ax.add_patch(box)
    weight = 'bold' if bold else 'normal'
    ax.text(x + w/2, y + h/2, text,
            ha='center', va='center', fontsize=fontsize,
            color=C_LABEL, fontweight=weight, zorder=4,
            multialignment='center',
            fontfamily='SimHei')

def draw_arrow(ax, x1, y1, x2, y2, label='', color=C_ARROW, bidirect=False, lw=1.8):
    style = '<->' if bidirect else '->'
    ax.annotate('', xy=(x2, y2), xytext=(x1, y1),
                arrowprops=dict(arrowstyle=style, color=color,
                                lw=lw, mutation_scale=16),
                zorder=5)
    if label:
        mx, my = (x1+x2)/2, (y1+y2)/2
        ax.text(mx, my, label, ha='center', va='center', fontsize=7.5,
                color=color, fontweight='bold', zorder=6,
                bbox=dict(boxstyle='round,pad=0.2', fc='white', ec=color, alpha=0.85),
                fontfamily='SimHei')

# ══════════════════════════════════════════════════════════
# 背景分区
# ══════════════════════════════════════════════════════════
# 左侧感知区背景
sense_bg = FancyBboxPatch((0.3, 1.5), 4.2, 7.5,
    boxstyle="round,pad=0.1", facecolor=C_BG_S, edgecolor=C_SENSE,
    linewidth=1.5, linestyle='--', alpha=0.5, zorder=1)
ax.add_patch(sense_bg)
ax.text(2.4, 9.2, '多模态感知节点', ha='center', va='center',
        fontsize=10, color=C_SENSE, fontweight='bold', fontfamily='SimHei', zorder=2)

# 右侧交互区背景
inter_bg = FancyBboxPatch((13.2, 1.5), 4.5, 7.5,
    boxstyle="round,pad=0.1", facecolor=C_BG_I, edgecolor=C_INTER,
    linewidth=1.5, linestyle='--', alpha=0.5, zorder=1)
ax.add_patch(inter_bg)
ax.text(15.45, 9.2, '交互与执行终端', ha='center', va='center',
        fontsize=10, color=C_INTER, fontweight='bold', fontfamily='SimHei', zorder=2)

# 上方云端区背景
cloud_bg = FancyBboxPatch((5.5, 9.5), 7.0, 2.2,
    boxstyle="round,pad=0.1", facecolor=C_BG_C, edgecolor=C_CLOUD,
    linewidth=1.5, linestyle='--', alpha=0.5, zorder=1)
ax.add_patch(cloud_bg)

# ══════════════════════════════════════════════════════════
# 主控板（中心）
# ══════════════════════════════════════════════════════════
draw_box(ax, 6.2, 3.8, 5.6, 3.2, C_MAIN, '#0A1F33',
         '韦东山 RA6M5 主控板\n\nFreeRTOS 任务调度',
         fontsize=11, bold=True, radius=0.4)

# ══════════════════════════════════════════════════════════
# 左侧感知节点
# ══════════════════════════════════════════════════════════
draw_box(ax, 0.6, 7.2, 3.6, 1.1, C_SENSE, '#0D4A25',
         'CanMV K230\n视觉模块', fontsize=9, bold=True)

draw_box(ax, 0.6, 5.2, 3.6, 1.1, C_SENSE, '#0D4A25',
         'FS00602\nTVOC 传感器', fontsize=9, bold=True)

draw_box(ax, 0.6, 3.2, 3.6, 1.1, C_SENSE, '#0D4A25',
         '腕部 PPG\n心率模块', fontsize=9, bold=True)

# 感知节点 → 主控 箭头
draw_arrow(ax, 4.2, 7.75, 6.2, 6.2, 'UART\n状态码与坐标', color=C_SENSE)
draw_arrow(ax, 4.2, 5.75, 6.2, 5.6, 'UART\n浓度数据', color=C_SENSE)
draw_arrow(ax, 4.2, 3.75, 6.2, 5.0, 'ADC\n生理数据', color=C_SENSE)

# ══════════════════════════════════════════════════════════
# 右侧交互终端
# ══════════════════════════════════════════════════════════
draw_box(ax, 13.5, 7.2, 3.8, 1.1, C_INTER, '#4A2000',
         '主机端串口屏\n（护工 / 家属端）', fontsize=9, bold=True)

draw_box(ax, 13.5, 5.5, 3.8, 1.1, C_INTER, '#4A2000',
         '从机端串口屏\n（老人端）', fontsize=9, bold=True)

draw_box(ax, 13.5, 3.8, 3.8, 1.1, C_INTER, '#4A2000',
         'SU-03T\n语音模块', fontsize=9, bold=True)

draw_box(ax, 13.5, 2.0, 3.8, 1.1, C_INTER, '#4A2000',
         '三维舵机云台\n（视线追踪）', fontsize=9, bold=True)

# 主控 → 右侧 箭头
draw_arrow(ax, 11.8, 6.5, 13.5, 7.75, 'UART', color=C_INTER)
draw_arrow(ax, 11.8, 5.8, 13.5, 6.05, 'UART', color=C_INTER)
draw_arrow(ax, 11.8, 5.2, 13.5, 4.35, 'UART', color=C_INTER, bidirect=True)
draw_arrow(ax, 11.8, 4.2, 13.5, 2.55, 'PWM', color=C_INTER)

# ══════════════════════════════════════════════════════════
# W800 WiFi 模块（主控上方）
# ══════════════════════════════════════════════════════════
draw_box(ax, 7.0, 8.2, 4.0, 1.0, C_WIFI, '#003355',
         'W800 WiFi 模块', fontsize=10, bold=True)

# 主控 ↔ W800
draw_arrow(ax, 9.0, 7.0, 9.0, 8.2, 'UART', color=C_WIFI, bidirect=True)

# ══════════════════════════════════════════════════════════
# 云端（最上方）
# ══════════════════════════════════════════════════════════
draw_box(ax, 5.8, 9.7, 6.4, 1.8, C_CLOUD, '#2D0050',
         '云端平台\n阿里云 ECS  ·  Qwen 大模型  ·  监护网页',
         fontsize=9, bold=True)

# W800 ↔ 云端
draw_arrow(ax, 9.0, 9.2, 9.0, 9.7, 'TCP', color=C_CLOUD, bidirect=True)

# ══════════════════════════════════════════════════════════
# 标题
# ══════════════════════════════════════════════════════════
ax.text(9.0, 11.6, '智能老人健康监护系统 — 硬件框图',
        ha='center', va='center', fontsize=14, fontweight='bold',
        color=C_MAIN, fontfamily='SimHei',
        bbox=dict(boxstyle='round,pad=0.4', fc='white', ec=C_MAIN, linewidth=2))

plt.tight_layout(pad=0.5)
plt.savefig('d:/RA_project/RA_Health_System_RTOS 1.9_PPG/hardware_diagram.png',
            dpi=180, bbox_inches='tight', facecolor=fig.get_facecolor())
print("saved")
