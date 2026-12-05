# 板端运行环境与控制源码 (`robot/`)

- `duck_rc.py`：手机/电脑网页遥控台（支持摇杆、音量调节、长按 Wheee、站立随机叫声、安全关机）。
- `config/etc/robot/robotd.toml` & `config/var/lib/robot/robotd.toml`：RD05T 实机调优配置（`gain = 200`、`action_scale = 0.75`、`legs_lowpass = 0.7`、`head_lowpass = 0.9`）。
- `config/etc/robot/imu_trim.json`：IMU 水平零位微调（`pitch_deg = 1.5`, `roll_deg = -1.0`）。
- `config/etc/systemd/system/robotd.service.d/kd.conf`：腿部阻尼设置（`MICRODUCK_KD=20`）。
- `config/etc/systemd/system/duck-rc.service`：遥控台开机自启服务。
- `microduck/`：板端 Rust 控制守护进程源码（已适配 RD05T 头部 `kd = 0` 及保留校准零位）。
