# CiA 子协议参考

## 当前实现状态

| 协议 | 状态 | 备注 |
|------|:---:|------|
| CiA-301 v4.2.0 | **已实现** | CANopen 应用层与通信协议（NMT/SDO/PDO/SYNC/TIME/EMCY/Heartbeat/OD） |
| 以下全部 | **待实现** | 独立 `.c/.h`，通过 dispatch 链按需挂载 |

---

## 协议族全景

### 通信子协议（运行时帧交互）

| 协议 | 全称 | 新增帧类型 | 伺服相关度 |
|------|------|-----------|:---:|
| **CiA-302** | CANopen Manager 附加功能 | 动态 SDO 连接（flying master、SDO manager） | ★★★ |
| **CiA-304** | 安全相关通信 | SRDO（安全数据对象，双 CRC） | ★★★ |
| **CiA-305** | 层设置服务 (LSS) | `0x7E4`/`0x7E5` LSS 帧 | ★★★ |
| **CiA-309** | TCP/IP 网关 | ASCII 命令帧（TCP 隧道） | ★★☆ |

### 设备 Profile（对象字典定义，无新帧）

| 协议 | 全称 | 设备类型 | 伺服相关度 |
|------|------|---------|:---:|
| **CiA-401** | I/O 模块 | 数字/模拟 IO | ★☆☆ |
| **CiA-402** | 驱动器与运动控制 | 伺服、变频器、步进 | ★★★ |
| **CiA-406** | 编码器 | 绝对值/增量编码器 | ★★☆ |
| **CiA-408** | 比例阀/液压 | 液压执行器 | ☆☆☆ |
| **CiA-417** | 楼宇电梯 | 电梯控制器 | ☆☆☆ |
| **CiA-424** | 轨道车辆 | 车门、空调、制动 | ☆☆☆ |
| **CiA-425** | 医疗设备 | 造影注射器 | ☆☆☆ |

### 配套标准（非运行时协议）

| 标准 | 内容 |
|------|------|
| **CiA-303** | 线缆、连接器、终端电阻（DB9/M12 引脚定义） |
| **CiA-306** | 电子数据表（EDS / DCF 文件格式） |
| **CiA-310** | CANopen 一致性测试规范 |
| **CiA-311** | CANopen 指示灯规范（LED 行为定义） |
| **CiA-313** | 子协议版本管理 |

---

## 伺服关键子协议详解

### CiA-305 LSS —— 动态 ID 分配

- **COB-ID**：请求 `0x7E5`（主站到从站），响应 `0x7E4`（从站到主站）
- **帧格式**：8 字节，首字节为命令码
- **命令集**：

| 命令 | 说明 |
|------|------|
| Switch Mode Global | 所有节点进入 LSS 配置模式 |
| Switch Mode Selective | 按 LSS 地址匹配选中节点 |
| Configure Node ID | 写新 node-ID（1..127） |
| Configure Bit Timing | 写新波特率索引 |
| Store Configuration | 保存到非易失存储 |
| Identify | 查询 node-ID / 波特率 |

- **实现量**：约 500 行，一个 `.c` 文件
- **构建**：`canopen_lss_slave.c`（从站侧）或 `canopen_lss_master.c`（主站侧）

### CiA-302 —— 管理器增强

- **动态 SDO 连接**：从站主动向主站建立 SDO 连接（反方向）
- **SDO Manager**：多主站共享 SDO 通道时的协调
- **Flying Master**：主站热切换，不影响总线通信
- **实现量**：约 1200 行（完整套件）
- **构建**：`canopen_302.c`（核心）+ `canopen_302_slave.c` / `canopen_302_master.c`

### CiA-304 —— 安全通信

- **SRDO 帧**：每个方向两个帧，携带反向 CRC（SIL2/3）
- **安全状态机**：安全初始化 → 安全运行 → 安全停止
- **配置校验**：安全配置 (SCF) 上的 CRC 校验
- **认证周期长**：需要 TÜV 等机构评估
- **实现量**：约 2000 行
- **构建**：`canopen_safety.c` + `canopen_safety_config.h`

---

## 架构承载方式

所有子协议通过 dispatch 链挂载，不影响 CiA-301 核心：

### 帧路由

```c
// canopen_slave_recv() — 添加位置
error_t canopen_slave_recv(canopen_slave_t self,
                           const struct canopen_frame *frame)
{
    // 1. CiA-301 核心（已有）
    _canopen_slave_nmt_recv(self, frame);
    // ...

    // 2. 子协议——按优先级排列
#ifdef CANOPEN_ENABLE_LSS
    if (_canopen_lss_recv(self, frame) == 0) return 0;
#endif
#ifdef CANOPEN_ENABLE_SAFETY
    if (_canopen_safety_recv(self, frame) == 0) return 0;
#endif

    // 3. 应用 hook（已有）
    // ...
}
```

### 状态嵌入

```c
// canopen_define.h — struct canopen_slave 末尾
struct canopen_slave {
    // ... 现有成员 ...
#ifdef CANOPEN_ENABLE_LSS
    struct canopen_lss lss;
#endif
#ifdef CANOPEN_ENABLE_SAFETY
    struct canopen_safety safety;
#endif
};
```

### 编译开关

`canopen_config.h` 中按需启用：

```c
#define CANOPEN_ENABLE_LSS    0U  // 1U 启用
#define CANOPEN_ENABLE_SAFETY 0U  // 1U 启用
```

---

## 实施优先级建议

```
P0 — CiA-305 LSS          改动小、价值大、伺服标配
P1 — CiA-402 Profile      对象字典定义，非新协议
P2 — CiA-302 Manager      需多主站时才做
P3 — CiA-304 Safety       认证周期长，按项目需求
P4 — CiA-309 Gateway      调试/远程监控用
```
