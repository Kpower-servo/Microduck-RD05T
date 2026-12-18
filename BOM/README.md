
**简体中文** | [English](README_EN.md)

# 第一章：BOM 物料清单

本章给出 **RD05T 版 Microduck** 双足机器人的整机物料清单，按 **电子件**、**结构件**、**研发与调试辅助材料** 三部分列示。表中「数量」均为单台整机用量。

---

## 一、电子件（核心驱动、主控、传感与供电）

| 序号 | 物料名称 | 型号与规格 | 数量 | 备注 / 用途 | 采购 / 替换说明 | 实物参考 |
| :---: | :--- | :--- | :---: | :--- | :--- | :---: |
| 1 | [**串口总线舵机**](https://item.taobao.com/item.htm?abbucket=9&id=1081652218038&mi_id=0000bP8SUQy5fE-jp02VlZEs5_z7xcO8tCM1UMtF6z3eBrw&ns=1&priceTId=213e033017961141582661146e1ff6&spm=a21n57.1.hoverItem.2&utparam=%7B%22aplus_abtest%22%3A%221d1fca2d15671a271482ed068ee1d918%22%7D&xxc=taobaoSearch) | Kpower RD05T，DYNAMIXEL Protocol 2.0 协议，1 Mbps 波特率，2S 供电（额定电压范围 3.6~8.4V） | 15 | 左腿 ID `20~24`、右腿 ID `10~14`、颈/头/嘴 ID `30~34`，共 15 个自由度 | 驱动关节运动，同时承担结构支撑作用 | <img src="images/RD05T.JPEG" width="80" alt="RD05T" /> |
| 2 | [**主控板**](https://item.taobao.com/item.htm?id=763812025816&mi_id=0000prNOfAEA-zCHUtmqh_t2QlLErXVt60-cri5RKDzfdMw&skuId=6066053424674&spm=tbpc.boughtlist.suborder_itempic.d763812025816.69072e8dmvpTPp) | Radxa Zero 3（瑞莎 Zero 3W / 3E），RK3566 | 1 | 运行整机控制、步态解算与上位机通信程序 | 3W 自带 Wi-Fi / 蓝牙，3E 带以太网口；二者引脚兼容，推荐 Zero 3W | <img src="images/Radxa%20Zero%203W.PNG" width="80" alt="Radxa Zero 3W" /> |
| 3 | [**MicroSD 存储卡**](https://item.taobao.com/item.htm?id=683920611896&mi_id=0000J7nuy96WVw5ZzzIbVb9grtSXBQJ4MP6MM2PxnDjCfIU&skuId=6183730702313&spm=tbpc.boughtlist.suborder_itempic.d683920611896.69072e8dmvpTPp) | 32GB 高速卡（UHS-I、Class 10 及以上） | 1 | 烧写系统镜像，存放控制程序与标定参数 | 建议选 A1 / A2 应用性能等级卡，避免低速卡导致系统卡顿 | <img src="images/TF卡.PNG" width="80" alt="TF卡" /> |
| 4 | [**IMU 姿态模块**](https://item.taobao.com/item.htm?id=1085185543605&mi_id=000019cNb0hZMCre1Gar0YaJ1DCfAJxSIj3-3HEXXhwvVt0&skuId=6306053575567&spm=tbpc.boughtlist.suborder_itempic.d1085185543605.69072e8dmvpTPp) | `imu_to_dxl v2` 总线姿态板，总线 ID `200` | 1 | 挂载在与舵机相同的串行总线上，提供机身姿态反馈 | 须与舵机共用总线，确认出厂 ID 为 `200`，避免与其他节点冲突 | <img src="images/IMU.PNG" width="80" alt="IMU" /> |
| 5 | [**摄像头模组**](https://detail.tmall.com/item.htm?id=775872575316&mi_id=0000SVwaZkHei-iUnKckE6IJp5UZRsrFoT5KvwXKr9xNw0Y&skuId=5474618334312&spm=tbpc.boughtlist.suborder_itempic.d775872575316.69072e8dmvpTPp) | MIPI CSI 接口广角摄像头（如 IMX219） | 1（选配） | 头部视觉图传与目标检测 | 需确认与 Radxa Zero 3 的 CSI 排线座规格匹配 | <img src="images/广角摄像头.PNG" width="80" alt="广角摄像头" /> |
| 6 | [**ToF 测距模块**](https://item.taobao.com/item.htm?id=737603917521&mi_id=0000u2FRC6nDUKRJS33pwZRphLHvEg6aHSFgcAZWchSp1nQ&skuId=5090650052053&spm=tbpc.boughtlist.suborder_itempic.d737603917521.69072e8dmvpTPp) | VL53L5X V2 ToF 模块（I2C 接口） | 1（选配） | 头部前方距离感知与避障 | 安装位置避开头部结构件遮挡，接入前确认电平为 3.3V | <img src="images/TOF模型.PNG" width="80" alt="TOF模块" /> |
| 7 | [**麦克风**](https://item.taobao.com/item.htm?id=959745693559&mi_id=0000aeb2maehn4abITTK4JerJmXng09tWaABQ9ONq0UEdfE&skuId=6054682178221&spm=tbpc.boughtlist.suborder_itempic.d959745693559.69072e8dmvpTPp) | 驻极体 / 模拟麦克风（接 HAT 音频输入） | 1（选配） | 摸头声识别（`pet-detect`）与环境拾音 | 优先使用 HAT 板载 TLV320AIC3104 通路，免额外 USB 声卡 | <img src="images/麦克风.PNG" width="80" alt="麦克风" /> |
| 8 | [**喇叭**](https://item.taobao.com/item.htm?id=959745693559&mi_id=0000aeb2maehn4abITTK4JerJmXng09tWaABQ9ONq0UEdfE&skuId=6054682178221&spm=tbpc.boughtlist.suborder_itempic.d959745693559.69072e8dmvpTPp) | 腔体小喇叭（接 HAT 功放输出） | 1（选配） | 鸭叫合成音效与交互播报 | 接 TLV320AIC3104 功放输出 | <img src="images/喇叭.PNG" width="80" alt="喇叭" /> |
| 9 | [**NP-F550 电池**](https://detail.tmall.com/item.htm?id=585415365001&mi_id=0000hSm5ZW7CdpTnA2M1uBS_ZGvP_XXBOWtFe0T2bNQMbYE&skuId=4815878738378&spm=tbpc.boughtlist.suborder_itempic.d585415365001.69072e8dmvpTPp) | 2S 锂电池，标称 7.4V、满电 8.4V，容量约 2200 mAh | 1 | 整机主电源，为 15 只 RD05T 及主控供电 | 常见摄影器材通用电池，易于更换与充电 | <img src="images/NP-F550电池.PNG" width="80" alt="NP-F550电池" /> |
| 10 | [**总线扩展板（HAT）**](https://item.taobao.com/item.htm?id=1090876838510&mi_id=00006sW_PLgsy7w290vuHt24k1xakF7jz8LJa3eDHcnkX7c&skuId=6311561534333&spm=tbpc.boughtlist.suborder_itempic.d1090876838510.69072e8dmvpTPp) | 集成主控供电、舵机总线引出与 TLV320AIC3104 音频编解码 | 1 | 为 Radxa Zero 3 供电，并引出 2S 电源与总线信号至舵机链 | 注意主控 5V 与舵机 2S 电源分路，严禁反接 | <img src="images/HAT拓展板.png" width="80" alt="HAT拓展板" /> |
| 11 | [**分线板（HUB）**](https://item.taobao.com/item.htm?id=1092860382158&mi_id=0000KasgUKnZ4oqh_hM2eqf0vAlZvAnEm0wn3H1eFuQcTRs&spm=tbpc.boughtlist.suborder_itempic.d1092860382158.69072e8dmvpTPp) | 集成香蕉头与 EH2.54 / 3P 接口 | 1 | 分担串联舵机供电压力，将单路供电划分为 3 路（左腿/右腿/头部） | 降低大电流动作时的总线末端压降 | <img src="images/HUB分线板.png" width="80" alt="HUB分线板" /> |

---

## 二、结构件（3D 打印外壳与标准五金轴承）

| 序号 | 物料名称 | 型号与规格 | 数量 | 备注 / 用途 | 采购 / 替换说明 | 实物参考 |
| :---: | :--- | :--- | :---: | :--- | :--- | :---: |
| 1 | **机身主结构件** | 3D 打印件（见仓库 `../3D-CAD/` 目录） | 1 套 | 承载主控、电池与双腿机构的主体框架 | 建议按给定材料、层高、壁厚与填充率打印，勿随意降低填充 | <img src="images/3D打印结构件.png" width="80" alt="3D打印结构件" /> |
| 2 | [**6700K 轴承**](https://item.taobao.com/item.htm?id=623683951202&mi_id=0000CR5v9gQgMeuQ0xnoW7fAEutLOL9NUmtabs-b4vuilJU&spm=tbpc.boughtlist.suborder_itemtitle.1.caaf2e8dmeKhz1) | 15 × 10 × 3 mm | 3 | 各转动关节支撑与减摩，替代纯打印轴套 | 优先选金属轴承以提升耐用度，数量按结构版本核对 | <img src="images/6700轴承.png" width="80" alt="6700轴承" /> |
| 3 | [**ET2216 轴承**](https://item.taobao.com/item.htm?id=539024647147&mi_id=0000CRBXGvCQryYk6lnU1KmaHt1LxlEJiUcAeAbK_94GVic&skuId=5716548727712&spm=tbpc.boughtlist.suborder_itemtitle.1.caaf2e8dmeKhz1) | 22 × 16 × 4 mm | 1 | 头部连接支撑 | 原版 Pollen Microduck 用 11 个，简化版结构仅需 1 个 | <img src="images/ET2216轴承.png" width="80" alt="ET2216轴承" /> |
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

