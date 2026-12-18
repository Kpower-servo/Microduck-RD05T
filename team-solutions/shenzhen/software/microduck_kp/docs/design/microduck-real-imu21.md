# microduck_real_imu21 hardware map

This workspace copy retains the 15-joint control, policy, safety, IPC and daemon interfaces. The
hardware adapter maps the fourteen XL330 servos into those existing joint
slots. The `mouth` remains a virtual joint. The
Dynamixel bus is `/dev/ttyS8` at 1 Mbps.

| ID | Framework joint |
|---:|---|
| 1 | `right_ankle` |
| 2 | `right_knee` |
| 3 | `right_hip_pitch` |
| 4 | `right_hip_roll` |
| 5 | `right_hip_yaw` |
| 6 | `left_ankle` |
| 7 | `left_knee` |
| 8 | `left_hip_pitch` |
| 9 | `left_hip_roll` |
| 10 | `left_hip_yaw` |
| 11 | `head_pitch` |
| 12 | `neck_pitch` |
| 13 | `head_yaw` |
| 14 | `head_roll` |
| 16 | IMU |

The policy-facing order is `[10, 9, 8, 7, 6, 12, 11, 13, 14, 5, 4, 3, 2, 1]`.
IDs 2 and 7 use the calibrated 2560-tick zero. The other servos use 2048 ticks, and the
configured directions are positive. Verify the nominal zero and direction of ID 14 on the robot.
The adapter applies these offsets on both feedback and goal positions, so the policy and viewer
use the same joint frame.

## Bus read

The control tick requests servo registers `0x80–0x87` (8 bytes: present velocity followed by
present position) for the installed servos and a 21-byte IMU window at address `0x4C` for ID 16
using Protocol 2.0 Fast Bulk Read (`0x9A`). The read covers IDs 1–14 plus ID 16. All of those
items ride in one request, saving
one send/receive round trip and one half-duplex turnaround per tick compared with the previous
two-packet adapter split. Each request item carries its own device ID, address and length. The
aggregate response CRC and each returned device ID are checked before any sample is used. The
existing rustypot controller still handles servo writes, startup register checks and the slower
voltage/temperature sampling.

`bus.tick_read = "fast_sync"` and `"sync"` are diagnostic fallbacks. Sync Read has one address
and length for the whole transaction, so the tick becomes two `0x8A` or `0x82` transactions:
IDs 1–14 at `0x80/8`, then the IMU at its own window. They cost one extra transaction but
distinguish a suspect Fast Bulk implementation from a missing device.

## IMU integration

ID 16 returns a 21-byte block at `0x4C`. Acceleration X/Y/Z are signed little-endian 16-bit
values at byte offsets 0, 2 and 4, scaled by `0.0002 g/LSB`. Gyro X/Y/Z are at byte offsets
6, 8 and 12, scaled by `0.001 rad/s/LSB`; the 7 remaining bytes are reserved. The decoder maps
raw yaw, pitch, roll into policy roll, pitch, yaw with axis order `[2, 1, 0]` and signs
`[1, -1, 1]`, then negates normalized acceleration to match the framework's gravity
convention. The decoder keeps these offsets, scales and mappings in one module.

The controller consumes gyro, projected gravity and orientation. Projected gravity comes from the
accelerometer after the existing three-sample median filter. Since this device does not return a
fused quaternion, the adapter estimates roll/pitch from gravity and integrates gyro Z for yaw. Yaw
has no absolute reference and can drift; translational acceleration also affects the gravity
estimate. This preserves the existing data shape and policy inputs, while quaternion-based
odometry is approximate compared with the previous fused IMU.

## Hardware caveats

ID 1 is both the right ankle and the XL330 factory-default ID. The original automatic replacement
flow cannot safely identify a fresh servo on this map, so it is disabled. A replacement must be
configured manually while isolated from the robot bus. The control and policy interfaces retain the
virtual mouth joint, but there is no physical actuator for mouth animation on this 14-servo map.
