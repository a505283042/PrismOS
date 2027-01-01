# P1.4.2d.19j — 自然环境粒子 V5.4.1
- 9 类、每类 3 张原始抗锯齿 A8 贴图，合计 11704 bytes 常量。以 LVGL A8 软件混合路径直接使用天气色，无新增 SD 文件、每粒子解码、旋转或对象。
- 雨：斜线雨丝、渐变雨尾、不同速度和大小；雪：点状/六角冰晶，横向摆动；落叶、花瓣：三种剪影轮换；云：不同轮廓和柔边；星光、灯光、光晕、萤火：不同相位脉动。
- 继承 PEN2 当前天气及昼夜预算 24、未知天气不伪造、PMO 自定义图片优先、200ms 环境更新和音频 QoS 跳帧。不改角色帧率、音频核心或素材合约。贴图增大可能增加实际混合与局部刷新量，真机必须复测。
- Studio V5.4.1 离线预览用同一组掩码/运动公式。图像为原创小尺寸程序生成，不是写实天气视频。
- 使用生成器：python tools/generate_environment_art.py --header common/theme/prism_env_art.h --python /path/to/studio/particle_art.py
- 本地主机 PEN/场景合约、Studio、C/Python 运动一致性测试通过。Windows 原生渲染与 S31 96kHz/24bit FLAC、RAM、帧率需验收。
