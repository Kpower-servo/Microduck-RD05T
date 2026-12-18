**简体中文** | [English](README_EN.md)

# 第二章：舵机编号与配套工具（`tool/`）

本目录包含 **RD05T 版 Microduck** 装机前的配套工具与资料，以及使用 **ROBOTIS DYNAMIXEL Wizard 2.0** 为 15 颗 RD05T 逐颗写号的完整教程。

## 目录内容说明

| 文件 / 目录 | 说明 |
| :--- | :--- |
| **`microduck_rd05t_3d_id.html`** | 交互式 3D 装配与舵机 ID 查看器（[点击在线 3D 预览](https://kpower-servo.github.io/Microduck-RD05T/tool/microduck_rd05t_3d_id.html)，或下载后本地打开，可 360° 查看 15 颗 RD05T 与 IMU 200 的空间位置和编号） |
| **`RD05T-Servo/`** | Kpower RD05T 官方规格书 PDF 与 3D 外形图（`.stp`），供二次开发与结构改装参考 |
| **`image/`** | DYNAMIXEL Wizard 2.0 编号配置步骤截图（`步骤一.png` ～ `步骤三.png`） |
| **`zero_stand_npf550_r3.step`** | **零位标定辅助支架（适配 NP-F550 电池）**，复刻玩家可提前 3D 打印，在零位标定时用于稳固夹持机身进行辅助定位 |

---

## 一、准备工作与工具清单

* **舵机**：Kpower RD05T 串口总线舵机 × 15（兼容 DYNAMIXEL Protocol 2.0 协议，出厂默认 ID 为 `1`，默认波特率为 `57,600 bps`，**必须一颗一颗单独改号**）。
* **调试硬件**：支持 DYNAMIXEL TTL 3P 接口的 USB 转串口调试板（如 U2D2 / U2D2 Power Hub 或兼容 TTL 总线转接板）、≥ 5V 或 2S（7.4V）直流供电电源、USB 数据线、3P 舵机连接线。
* **上位机软件**：ROBOTIS 官方 **DYNAMIXEL Wizard 2.0**（支持 Windows / macOS / Linux）。
  * 官方下载与使用说明：[DYNAMIXEL Wizard 2.0 官方手册](https://docs.robotis.com/docs/software/dynamixel_wizard_2_0/introduction/)
* **辅助物料**：标签贴纸或记号笔，每改完一颗立刻贴上对应 ID，防止装机混料。

---

## 二、舵机编号步骤

> 第 1～3 步只需做一次（搭好供电与串口）；第 4～8 步是单颗舵机的循环操作，15 颗舵机各走一遍。

1. **接通电源**：给 DYNAMIXEL TTL 调试驱动板接入 ≥ 5V（推荐 7.4V 2S）直流供电，注意正负极方向，切勿超压。
2. **连接电脑**：用 USB 数据线将调试板连到电脑，确认设备管理器中已识别到对应 `COM` 端口。
3. **设置扫描参数**：打开 DYNAMIXEL Wizard 2.0，点击左上角 **`Options`（选项） → `Scan`（扫描设置）**：
   * 勾选 **`Protocol 2.0`**
   * 勾选对应 **`COM` 串口**
   * 勾选 **`57600 bps`** 与 **`1000000 bps`（1 Mbps）**（两档都勾上，出厂与目标波特率不同）
   * 点击 `OK` 保存设置。

   <p align="center"><img src="image/步骤一.png" width="720" /></p>

   

4. **接入单颗舵机（循环开始）**：用 3P 舵机线将**一颗** RD05T 接到调试板上。**务必一次只接一颗**，多颗默认 ID=1 的舵机同时接入会直接总线冲突。
5. **扫描识别**：点击左上角 **`Scan`（扫描）**，扫出当前舵机（默认 ID 为 `1`）后等待完成或点击停止。
6. **确认扭矩关闭**：选中左侧扫到的舵机，确认控制表中 **`Torque Enable`（地址 `64`）** 处于 **OFF（关闭）** 状态（EEPROM 参数只能在卸力状态下写入）。
7. **修改 ID、波特率与 Shutdown 保护**：
   * 在 **`Dashboard`**（或控制表）中将 **`ID`（地址 `7`）** 改为目标编号（例如 `10`），将 **`Baud Rate (Bus)`（地址 `8`）** 设为 **`1 Mbps`（值 `3`）**，点击 **`Save`** 保存。

   <p align="center"><img src="image/步骤二.png" width="720" /></p>

   

   * 切换到 **`Control Table`**，找到 **`Shutdown`（地址 `63`）**，将十进制值修改为 **`52`**（十六进制 `0x34`，取消勾选 `Bit 0 Input voltage error`，避免 2S 满电瞬时压尖误触发超压保护关机）并保存。

   <p align="center"><img src="image/步骤三.png" width="720" /></p>

   

   * 写入成功后，**立刻在舵机外壳可见面贴上对应 ID 标签**。
8. **换下一颗（循环结束）**：断开当前舵机，回到第 4 步接入下一颗 RD05T，重复第 4～7 步，直到 15 颗全部完成。

### 关键 EEPROM 参数汇总

| 参数名称 | 地址 | 目标值 | 说明 |
| :--- | :---: | :--- | :--- |
| **ID** | `7` | `10~14` / `20~24` / `30~34` | 按下方对照表逐颗填写 |
| **Baud Rate** | `8` | `3`（`1,000,000 bps` / 1 Mbps） | 整机总线统一波特率 |
| **Shutdown** | `63` | `52`（`0x34`） | 避免 2S 满电触发输入电压报错关机 |
| **Torque Enable** | `64` | `OFF`（`0`） | 修改上述 EEPROM 参数前必须关闭 |

---

> **Shutdown = 52（0x34）保护位与安全说明**：十进制 `52` = 过热（Bit 2, `0x04`）+ 电击（Bit 4, `0x10`）+ 过载（Bit 5, `0x20`），仅关闭 Bit 0 输入电压报错以兼容 2S 满电 8.4V（高于默认 7.0V 阈值），其余三项硬件保护仍生效。**严禁接入 3S（11.1V+）电池或反接供电**，请勿在不明电压下盲抄。

## 三、Microduck 15 个舵机 ID 完整对照表

<a href='https://kpower-servo.github.io/Microduck-RD05T/tool/microduck_rd05t_3d_id.html'><img src='image/编号图.png' width='380' alt='点击进入 3D 舵机 ID 在线预览'></a>

> 点击上方图片即可进入交互式 3D 舵机 ID 在线预览

> 装机时可同步打开本目录下的 **`microduck_rd05t_3d_id.html`** 对照三维空间位置核对。

| 所属部位 | ID 编号 | 关节中文名 | 代码键名 |
| :--- | :---: | :--- | :--- |
| 右腿 | `10` | 右髋偏航 | `right_hip_yaw` |
| 右腿 | `11` | 右髋侧摆 | `right_hip_roll` |
| 右腿 | `12` | 右髋俯仰 | `right_hip_pitch` |
| 右腿 | `13` | 右膝俯仰 | `right_knee` |
| 右腿 | `14` | 右踝俯仰 | `right_ankle` |
| 左腿 | `20` | 左髋偏航 | `left_hip_yaw` |
| 左腿 | `21` | 左髋侧摆 | `left_hip_roll` |
| 左腿 | `22` | 左髋俯仰 | `left_hip_pitch` |
| 左腿 | `23` | 左膝俯仰 | `left_knee` |
| 左腿 | `24` | 左踝俯仰 | `left_ankle` |
| 头颈嘴 | `30` | 颈部俯仰 | 
eck_pitch` |
| 头颈嘴 | `31` | 头部俯仰 | `head_pitch` |
| 头颈嘴 | `32` | 头部偏航 | `head_yaw` |
| 头颈嘴 | `33` | 头部侧倾 | `head_roll` |
| 头颈嘴 | `34` | 鸭嘴开合 | `mouth` |

> **重要提醒**：总线姿态板 **IMU 固定占用 ID `200`**，切勿将任何舵机设为 `200`，否则上电后总线冲突、姿态数据全部失效。

---

## 四、装机前核对与常见问题

* **严禁带电热插拔舵机线**：插拔前务必断电，TTL 总线带电插拔容易打火并损坏舵机或调试板。
* **严禁同时接两颗未改号的舵机**：出厂默认 ID 均为 `1`，改号阶段务必坚持“一颗一颗来”。
* **全部改完后整体复检**：将改好号的舵机串联到同一总线，在 DYNAMIXEL Wizard 2.0 中按 `1 Mbps` 一次性 **`Scan`**，确认 `10~14`、`20~24`、`30~34` 全部在线、无漏号、无重号。
* **关于机械零位**：本步骤只完成 ID、波特率与 Shutdown 配置；装连杆前请将全部舵机回中位（`Goal Position = 2048`），最终零位将在装机后统一校准。







> **零位标定提示**：装机完成后，建议 3D 打印本目录下的 **[zero_stand_npf550_r3.step](zero_stand_npf550_r3.step)** 零位标定支架，配合 **[servo-web](../servo-web/README.md)** 稳固夹持机身进行辅助零位标定。


