**简体中文** | [English](README_EN.md)
 
 # 3D-CAD（RD05T 适配版 3D 打印结构件）

本目录包含适配 **Kpower RD05T**（兼容 XL330-M288-T 安装尺寸）的 Microduck 整机 3D 打印结构件，结构基于社区开源复刻模型优化，已结合实机装配与强化学习测试验证。

> **致谢**：感谢 [@fanhao375](https://www.google.com/search?q=https%3A%2F%2Fgithub.com%2Ffanhao375) 的 [microduck-replica](https://github.com/fanhao375/microduck-replica) 仓库提供的参考模型与结构基础。

---

## 一、打印与五金配合说明

结合《第一章：BOM 物料清单》与《第三章：Microduck 组装》实机经验，打印与装机前请留意以下要点：

1. **打印强度**：机身主结构件（躯干、大腿根、脚部）承受整机与落脚冲击载荷，请按给定层高、壁厚与填充率打印，**勿随意降低填充率**。
2. **配合轴承与紧固件**：
   * `6700K` 轴承（15×10×3 mm）× 3
   * `ET2216` 轴承（22×16×4 mm）× 1（头部支撑）
   * `M2×5` 自攻螺丝 1 套（建议多备 10% 余量）
3. **螺丝拧紧原则**：自攻牙在 3D 打印塑料件上**拧到贴合即可，切勿拧死**——多拧半圈容易把塑料件挤裂，或导致关节两侧夹死、转动发涩。
4. **装机前必检**：所有 RD05T 舵机在装入结构件前，需先完成 ID 编号（右腿 `10~14`、左腿 `20~24`、头颈嘴 `30~34`，波特率 `1 Mbps`）并**回中位（`Goal Position = 2048`）**。

---

## 二、结构优化记录（v20260919）

1. **修复小腿支撑件与脚部连接处干涉**：优化配合间隙，保证踝关节全行程摆动顺滑无卡顿。
2. **加强躯干内部双舵机固定板**：对机身内部并排舵机固定板加厚并增加加强筋，提升受载抗扭刚性。
3. **重新建模大腿固定支撑件**：改善受力分布并提高打印成功率。
4. **合并脚部组件为单一零件**：将原本拆分的脚部零件合并为整体打印件，减少拼接误差。

---

## 三、已知模型说明

当前部分模型由 STL 网格转换而来，可能存在局部三角面片较多或平面轻微接缝纹理，不影响正常切片打印与装配强度；后续将逐步推进参数化 CAD 逐件重绘。

---

## 四、零件清单（共 25 项）

| 序号 | 文件名称 | 数量 | 部位说明 |
| :---: | :--- | :---: | :--- |
| 1 | 下巴 | ×1 | Chin / 下鸭嘴 |
| 2 | 前脸 | ×1 | Face plate / 面罩 |
| 3 | 右脚 | ×1 | Right foot（一体打印） |
| 4 | 右脚底板 | ×1 | Right foot sole |
| 5 | 右腿内测 | ×1 | Right leg inner shell |
| 6 | 右躯干 | ×1 | Right torso |
| 7 | 大腿固定件 | ×2 | Thigh fixture |
| 8 | 大腿根 | ×2 | Thigh root |
| 9 | 大腿轴承固定件 | ×2 | Thigh bearing mount |
| 10 | 头内部固定件 | ×1 | Head internal mount |
| 11 | 头盖骨 | ×1 | Head skull / top shell |
| 12 | 头颈连接件 | ×1 | Head-neck connector |
| 13 | 头骨架 | ×1 | Head skeleton / frame |
| 14 | 小腿固定件 | ×2 | Calf fixture |
| 15 | 左右腿内测 | ×2 | Left/right leg inner shell |
| 16 | 左脚 | ×1 | Left foot（一体打印） |
| 17 | 左脚底板 | ×1 | Left foot sole |
| 18 | 左腿外侧 | ×1 | Left leg outer shell |
| 19 | 左躯干 | ×1 | Left torso |
| 20 | 电池支撑架 | ×1 | Battery support bracket |
| 21 | 眼圈 | ×1 | Eye ring |
| 22 | 舌头 | ×1 | Tongue |
| 23 | 踝关节固定件 | ×2 | Ankle joint mount |
| 24 | 躯干舵机底座 | ×1 | Torso servo base |
| 25 | 颈部连接件 | ×2 | Neck connector |

