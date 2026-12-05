# 第一章：BOM 物料清单

本章给出 **RD05T 版 Microduck** 双足机器人的整机物料清单，按 **电子件**、**结构件**、**研发与调试辅助材料** 三部分列示。表中「数量」均为单台整机用量。

---

## 一、电子件（核心驱动、主控、传感与供电）

| 序号 | 物料名称 | 型号与规格 | 数量 | 备注 / 用途 | 采购 / 替换说明 | 实物参考 |
| :---: | :--- | :--- | :---: | :--- | :--- | :---: |
| 1 | **串口总线舵机** | Kpower RD05T，DYNAMIXEL Protocol 2.0 协议，1 Mbps 波特率，2S 供电（额定电压范围 3.6~8.4V） | 15 | 左腿 ID `20~24`、右腿 ID `10~14`、颈/头/嘴 ID `30~34`，共 15 个自由度 | 驱动关节运动，同时承担结构支撑作用 | &lt;img src=&quot;images/RD05T.JPEG&quot; width=&quot;80&quot; alt=&quot;RD05T&quot; /&gt; |
| 2 | **主控板** | Radxa Zero 3（瑞莎 Zero 3W / 3E），RK3566 | 1 | 运行整机控制、步态解算与上位机通信程序 | 3W 自带 Wi-Fi / 蓝牙，3E 带以太网口；二者引脚兼容，推荐 Zero 3W | &lt;img src=&quot;images/Radxa%20Zero%203W.PNG&quot; width=&quot;80&quot; alt=&quot;Radxa Zero 3W&quot; /&gt; |
| 3 | **MicroSD 存储卡** | 32GB 高速卡（UHS-I、Class 10 及以上） | 1 | 烧写系统镜像，存放控制程序与标定参数 | 建议选 A1 / A2 应用性能等级卡，避免低速卡导致系统卡顿 | &lt;img src=&quot;images/TF卡.PNG&quot; width=&quot;80&quot; alt=&quot;TF卡&quot; /&gt; |
| 4 | **IMU 姿态模块** | `imu_to_dxl v2` 总线姿态板，总线 ID `200` | 1 | 挂载在与舵机相同的串行总线上，提供机身姿态反馈 | 须与舵机共用总线，确认出厂 ID 为 `200`，避免与其他节点冲突 | &lt;img src=&quot;images/IMU.PNG&quot; width=&quot;80&quot; alt=&quot;IMU&quot; /&gt; |
| 5 | **摄像头模组** | MIPI CSI 接口广角摄像头（如 IMX219） | 1（选配） | 头部视觉图传与目标检测 | 需确认与 Radxa Zero 3 的 CSI 排线座规格匹配 | &lt;img src=&quot;images/广角摄像头.PNG&quot; width=&quot;80&quot; alt=&quot;广角摄像头&quot; /&gt; |
| 6 | **ToF 测距模块** | VL53L5X V2 ToF 模块（I2C 接口） | 1（选配） | 头部前方距离感知与避障 | 安装位置避开头部结构件遮挡，接入前确认电平为 3.3V | &lt;img src=&quot;images/TOF模型.PNG&quot; width=&quot;80&quot; alt=&quot;TOF模块&quot; /&gt; |
| 7 | **麦克风** | 驻极体 / 模拟麦克风（接 HAT 音频输入） | 1（选配） | 摸头声识别（`pet-detect`）与环境拾音 | 优先使用 HAT 板载 TLV320AIC3104 通路，免额外 USB 声卡 | &lt;img src=&quot;images/麦克风.PNG&quot; width=&quot;80&quot; alt=&quot;麦克风&quot; /&gt; |
| 8 | **喇叭** | 腔体小喇叭（接 HAT 功放输出） | 1（选配） | 鸭叫合成音效与交互播报 | 接 TLV320AIC3104 功放输出 | &lt;img src=&quot;images/喇叭.PNG&quot; width=&quot;80&quot; alt=&quot;喇叭&quot; /&gt; |
| 9 | **NP-F550 电池** | 2S 锂电池，标称 7.4V、满电 8.4V，容量约 2200 mAh | 1 | 整机主电源，为 15 只 RD05T 及主控供电 | 常见摄影器材通用电池，易于更换与充电 | &lt;img src=&quot;images/NP-F550电池.PNG&quot; width=&quot;80&quot; alt=&quot;NP-F550电池&quot; /&gt; |
| 10 | **总线扩展板（HAT）** | 集成主控供电、舵机总线引出与 TLV320AIC3104 音频编解码 | 1 | 为 Radxa Zero 3 供电，并引出 2S 电源与总线信号至舵机链 | 注意主控 5V 与舵机 2S 电源分路，严禁反接 | &lt;img src=&quot;images/HAT拓展板.png&quot; width=&quot;80&quot; alt=&quot;HAT拓展板&quot; /&gt; |
| 11 | **分线板（HUB）** | 集成香蕉头与 EH2.54 / 3P 接口 | 1 | 分担串联舵机供电压力，将单路供电划分为 3 路（左腿/右腿/头部） | 降低大电流动作时的总线末端压降 | &lt;img src=&quot;images/HUB分线板.png&quot; width=&quot;80&quot; alt=&quot;HUB分线板&quot; /&gt; |

---

## 二、结构件（3D 打印外壳与标准五金轴承）

| 序号 | 物料名称 | 型号与规格 | 数量 | 备注 / 用途 | 采购 / 替换说明 | 实物参考 |
| :---: | :--- | :--- | :---: | :--- | :--- | :---: |
| 1 | **机身主结构件** | 3D 打印件（见仓库 `../3D-CAD/` 目录） | 1 套 | 承载主控、电池与双腿机构的主体框架 | 建议按给定材料、层高、壁厚与填充率打印，勿随意降低填充 | &lt;img src=&quot;images/3D打印结构件.png&quot; width=&quot;80&quot; alt=&quot;3D打印结构件&quot; /&gt; |
| 2 | **6700K 轴承** | 15 × 10 × 3 mm | 3 | 各转动关节支撑与减摩，替代纯打印轴套 | 优先选金属轴承以提升耐用度，数量按结构版本核对 | &lt;img src=&quot;images/6700轴承.png&quot; width=&quot;80&quot; alt=&quot;6700轴承&quot; /&gt; |
| 3 | **ET2216 轴承** | 22 × 16 × 4 mm | 1 | 头部连接支撑 | 原版 Pollen Microduck 用 11 个，简化版结构仅需 1 个 | &lt;img src=&quot;images/ET2216轴承.png&quot; width=&quot;80&quot; alt=&quot;ET2216轴承&quot; /&gt; |
| 4 | **螺丝紧固包** | M2 × 5 自攻螺丝 | 1 套 | 结构件拼装、舵机与舵机盘锁紧 | 建议额外备 10% 余量；塑料件攻牙处拧到贴合即可，勿拧死 | — |

---

## 三、研发与调试辅助材料（刷机、标定、线束与工具）

| 序号 | 物料名称 | 型号与规格 | 数量 | 备注 / 用途 | 采购 / 替换说明 |
| :---: | :--- | :--- | :---: | :--- | :--- |
| 1 | **直流稳压电源** | 7.4V 限流电源适配器 | 1（可选） | 台架调试时为 HAT 与主控供电，可不装电池 | 建议用带限流的稳压电源，便于实时观察整机电流 |
| 2 | **USB 读卡器** | MicroSD / TF 读卡器（USB 2.0 及以上） | 1 | 烧写系统镜像、备份标定参数 | 通用配件 |
| 3 | **Micro-HDMI 线** | Micro-HDMI 转 HDMI | 1（可选） | 首次配置时连接显示器（也可直接无屏 Wi-Fi 配网） | Radxa Zero 3 为 **Micro-HDMI**，注意与 Mini-HDMI 区分 |
| 4 | **USB 数据线** | Type-C 数据线（支持数据传输） | 1 | 串口登录、镜像烧写与调试 | 须为数据线，纯充电线无法识别设备 |
| 5 | **舵机调试与标定线材** | U2D2 或兼容 TTL 总线转 USB 调试板 + 单舵机调试线 | 1 套 | 单颗舵机改 ID、回中位与通信测试 | 建议专备一根单舵机调试线，编号标定完再串入整机总线 |
| 6 | **备用线束与端子** | 3P 排线（建议干线 22 AWG）、端子与热缩管 | 若干 | 线束返修、加长与更换 | 建议随包备一套端子与热缩管 |
| 7 | **精密螺丝刀套装** | 十字 / 一字 / 内六角（1.5 mm、2.0 mm） | 1 套 | 结构件与电子件拆装 | 推荐带磁性批头 |
| 8 | **数字万用表** | 支持直流电压、通断与电流档 | 1 | 上电前测电池与总线电压，排查虚接与短路 | 装机必备，用于核对末端压降 |

---

## 装机前核对提示

* **总线 ID 唯一性**：整条总线上的节点 ID 必须互不重复——右腿 `10~14`、左腿 `20~24`、颈/头/嘴 `30~34`、IMU `200`。请逐颗单独接线完成 ID 设置与波特率统一（`1 Mbps`）后再串入总线；同 ID 冲突会导致整条总线通信异常。
* **线束与压降**：腿部串联线束须逐段插接到位并留出 U 形弯曲余量，避免运动中拉断或虚接掉电。干线与腿部选用较粗线径（建议 `22 AWG`），整机连续动作后复测末端电压。

---

物料备齐后进入：**[第二章：舵机编号](https://www.google.com/search?q=..%2Fdocs%2F02-servo-id.md)**