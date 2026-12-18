[简体中文](01-bom.md) | **English**

# Chapter 1: Bill of Materials (BOM)

This chapter lists the complete Bill of Materials for the **RD05T-based Microduck** bipedal robot, organized into **Electronics**, **Structural Parts**, and **Development & Debugging Tools**. All quantities listed are for a single robot unit.

*(Note: The product links below point to Taobao/Tmall listings in China for reference. International builders can source equivalent parts matching the listed specifications.)*

---

## 1. Electronics (Actuators, Compute, Sensors & Power)

| No. | Component | Model & Specifications | Qty | Notes / Function | Sourcing / Replacement Notes | Reference |
| :---: | :--- | :--- | :---: | :--- | :--- | :---: |
| 1 | [**Serial Bus Servo**](https://item.taobao.com/item.htm?abbucket=9&id=1081652218038&mi_id=0000bP8SUQy5fE-jp02VlZEs5_z7xcO8tCM1UMtF6z3eBrw&ns=1&priceTId=213e033017961141582661146e1ff6&spm=a21n57.1.hoverItem.2&utparam=%7B%22aplus_abtest%22%3A%221d1fca2d15671a271482ed068ee1d918%22%7D&xxc=taobaoSearch) | Kpower RD05T, DYNAMIXEL Protocol 2.0, 1 Mbps baud rate, 2S power (rated 3.6–8.4 V) | 15 | Left leg IDs `20–24`, right leg IDs `10–14`, neck/head/mouth IDs `30–34` (15 DOF total) | Drives all joints and doubles as structural load-bearing members | <img src="images/RD05T.JPEG" width="80" alt="RD05T" /> |
| 2 | [**Main Controller**](https://item.taobao.com/item.htm?id=763812025816&mi_id=0000prNOfAEA-zCHUtmqh_t2QlLErXVt60-cri5RKDzfdMw&skuId=6066053424674&spm=tbpc.boughtlist.suborder_itempic.d763812025816.69072e8dmvpTPp) | Radxa Zero 3 (Zero 3W / 3E), RK3566 | 1 | Runs onboard control daemon, RL policy inference, and host communication | 3W has built-in Wi-Fi/BT; 3E has Ethernet. Pin-compatible; Zero 3W recommended | <img src="images/Radxa%20Zero%203W.PNG" width="80" alt="Radxa Zero 3W" /> |
| 3 | [**MicroSD Card**](https://item.taobao.com/item.htm?id=683920611896&mi_id=0000J7nuy96WVw5ZzzIbVb9grtSXBQJ4MP6MM2PxnDjCfIU&skuId=6183730702313&spm=tbpc.boughtlist.suborder_itempic.d683920611896.69072e8dmvpTPp) | 32 GB high-speed (UHS-I, Class 10 or above) | 1 | Stores OS image, control runtime, and calibration parameters | Recommend A1/A2 application-class cards to prevent I/O stalls | <img src="images/TF卡.PNG" width="80" alt="TF Card" /> |
| 4 | [**IMU Module**](https://item.taobao.com/item.htm?id=1085185543605&mi_id=000019cNb0hZMCre1Gar0YaJ1DCfAJxSIj3-3HEXXhwvVt0&skuId=6306053575567&spm=tbpc.boughtlist.suborder_itempic.d1085185543605.69072e8dmvpTPp) | `imu_to_dxl v2` bus IMU board, Bus ID `200` | 1 | Rides the same serial bus as the servos to provide torso orientation feedback | Shares bus with servos; verify factory ID is `200` to avoid ID collisions | <img src="images/IMU.PNG" width="80" alt="IMU" /> |
| 5 | [**Camera Module**](https://detail.tmall.com/item.htm?id=775872575316&mi_id=0000SVwaZkHei-iUnKckE6IJp5UZRsrFoT5KvwXKr9xNw0Y&skuId=5474618334312&spm=tbpc.boughtlist.suborder_itempic.d775872575316.69072e8dmvpTPp) | MIPI CSI wide-angle camera (e.g., IMX219) | 1 (Optional) | Head-mounted video streaming and object detection | Verify CSI ribbon cable connector matches Radxa Zero 3 | <img src="images/广角摄像头.PNG" width="80" alt="Wide-Angle Camera" /> |
| 6 | [**ToF Ranging Module**](https://item.taobao.com/item.htm?id=737603917521&mi_id=0000u2FRC6nDUKRJS33pwZRphLHvEg6aHSFgcAZWchSp1nQ&skuId=5090650052053&spm=tbpc.boughtlist.suborder_itempic.d737603917521.69072e8dmvpTPp) | VL53L5X V2 ToF sensor (I2C interface) | 1 (Optional) | Forward distance sensing and obstacle avoidance | Keep sensor FOV clear of head shell; confirm 3.3 V logic level before wiring | <img src="images/TOF模型.PNG" width="80" alt="ToF Module" /> |
| 7 | [**Microphone**](https://item.taobao.com/item.htm?id=959745693559&mi_id=0000aeb2maehn4abITTK4JerJmXng09tWaABQ9ONq0UEdfE&skuId=6054682178221&spm=tbpc.boughtlist.suborder_itempic.d959745693559.69072e8dmvpTPp) | Electret / analog microphone (connects to HAT audio input) | 1 (Optional) | Head-pat audio detection (`pet-detect`) and ambient pickup | Prefer the HAT's onboard TLV320AIC3104 path; no extra USB audio card needed | <img src="images/麦克风.PNG" width="80" alt="Microphone" /> |
| 8 | [**Speaker**](https://item.taobao.com/item.htm?id=959745693559&mi_id=0000aeb2maehn4abITTK4JerJmXng09tWaABQ9ONq0UEdfE&skuId=6054682178221&spm=tbpc.boughtlist.suborder_itempic.d959745693559.69072e8dmvpTPp) | Enclosed mini speaker (connects to HAT amp output) | 1 (Optional) | Synthesized duck sounds and interactive audio feedback | Connects to the TLV320AIC3104 amplifier output | <img src="images/喇叭.PNG" width="80" alt="Speaker" /> |
| 9 | [**NP-F550 Battery**](https://detail.tmall.com/item.htm?id=585415365001&mi_id=0000hSm5ZW7CdpTnA2M1uBS_ZGvP_XXBOWtFe0T2bNQMbYE&skuId=4815878738378&spm=tbpc.boughtlist.suborder_itempic.d585415365001.69072e8dmvpTPp) | 2S Li-ion pack, 7.4 V nominal / 8.4 V full, ~2200 mAh | 1 | Main power supply for all 15 RD05T servos and controller | Standard camera battery; widely available and easy to swap/charge | <img src="images/NP-F550电池.PNG" width="80" alt="NP-F550 Battery" /> |
| 10 | [**Bus Expansion Board (HAT)**](https://item.taobao.com/item.htm?id=1090876838510&mi_id=00006sW_PLgsy7w290vuHt24k1xakF7jz8LJa3eDHcnkX7c&skuId=6311561534333&spm=tbpc.boughtlist.suborder_itempic.d1090876838510.69072e8dmvpTPp) | Integrates SBC power, servo bus breakout, and TLV320AIC3104 audio codec | 1 | Powers Radxa Zero 3 and routes 2S power + TTL bus signal to servo chains | Separate 5 V logic rail and 2S servo rail—never reverse polarity | <img src="images/HAT拓展板.png" width="80" alt="HAT Expansion Board" /> |
| 11 | [**Power/Bus Splitter (HUB)**](https://item.taobao.com/item.htm?id=1092860382158&mi_id=0000KasgUKnZ4oqh_hM2eqf0vAlZvAnEm0wn3H1eFuQcTRs&spm=tbpc.boughtlist.suborder_itempic.d1092860382158.69072e8dmvpTPp) | Integrated banana-plug + EH2.54 / 3P connectors | 1 | Splits single bus power into 3 branches (left leg / right leg / head) | Reduces voltage drop at the end of servo chains during high-current moves | <img src="images/HUB分线板.png" width="80" alt="HUB Splitter Board" /> |

---

## 2. Structural Parts (3D-Printed Frame & Standard Bearings)

| No. | Component | Model & Specifications | Qty | Notes / Function | Sourcing / Replacement Notes | Reference |
| :---: | :--- | :--- | :---: | :--- | :--- | :---: |
| 1 | **Main Structural Frame** | 3D-printed parts (see `../3D-CAD/` in this repo) | 1 set | Main chassis holding the controller, battery, and leg assemblies | Print with the specified material, layer height, walls, and infill; do not lower infill | <img src="images/3D打印结构件.png" width="80" alt="3D-Printed Parts" /> |
| 2 | [**6700K Bearing**](https://item.taobao.com/item.htm?id=623683951202&mi_id=0000CR5v9gQgMeuQ0xnoW7fAEutLOL9NUmtabs-b4vuilJU&spm=tbpc.boughtlist.suborder_itemtitle.1.caaf2e8dmeKhz1) | 15 × 10 × 3 mm | 3 | Low-friction rotary joint support, replacing bare printed bushings | Prefer metal bearings for durability; verify count against your frame revision | <img src="images/6700轴承.png" width="80" alt="6700K Bearing" /> |
| 3 | [**ET2216 Bearing**](https://item.taobao.com/item.htm?id=539024647147&mi_id=0000CRBXGvCQryYk6lnU1KmaHt1LxlEJiUcAeAbK_94GVic&skuId=5716548727712&spm=tbpc.boughtlist.suborder_itemtitle.1.caaf2e8dmeKhz1) | 22 × 16 × 4 mm | 1 | Head support bearing | Original Pollen Microduck uses 11; this simplified frame requires only 1 | <img src="images/ET2216轴承.png" width="80" alt="ET2216 Bearing" /> |
| 4 | **Fastener Kit** | M2 × 5 self-tapping screws | 1 set | Frame assembly, servo mounting, and horn fastening | Keep ~10% spare; tighten until snug in plastic—never over-tighten | — |

---

## 3. Development & Debugging Tools (Flashing, Calibration, Wiring & Bench Gear)

| No. | Component | Model & Specifications | Qty | Notes / Function | Sourcing / Replacement Notes |
| :---: | :--- | :--- | :---: | :--- | :--- |
| 1 | **DC Bench Power Supply** | 7.4 V current-limited power supply | 1 (Optional) | Powers the HAT and controller on the bench without a battery | Current-limited supply recommended to monitor live current draw |
| 2 | **USB Card Reader** | MicroSD / TF reader (USB 2.0 or above) | 1 | Flashing OS images and backing up calibration files | Standard accessory |
| 3 | **Micro-HDMI Cable** | Micro-HDMI to HDMI | 1 (Optional) | Display connection for initial setup (optional if using headless Wi-Fi setup) | Radxa Zero 3 uses **Micro-HDMI** (not Mini-HDMI) |
| 4 | **USB Data Cable** | USB Type-C cable (data-capable) | 1 | Serial console, image flashing, and debugging | Must support data transfer; charge-only cables will not enumerate |
| 5 | **Servo Debug & Calibration Cable** | U2D2 or compatible USB-to-TTL bus adapter + single-servo cable | 1 set | Setting individual servo IDs, centering, and bus checks | Keep a dedicated single-servo cable to configure each servo before daisy-chaining |
| 6 | **Spare Harnesses & Crimps** | 3P ribbon/silicone wire (22 AWG recommended for main trunk), crimp pins, heat-shrink tubing | Assorted | Harness rework, extensions, and replacements | Keep spare terminals and heat-shrink on hand |
| 7 | **Precision Screwdriver Set** | Phillips / flathead / hex (1.5 mm, 2.0 mm) | 1 set | Assembly and disassembly of frame and electronics | Magnetic tips recommended |
| 8 | **Digital Multimeter** | DC voltage, continuity, and current measurement | 1 | Checking battery/bus voltage, continuity, and shorts before power-on | Essential for verifying voltage drop at the end of leg chains |

---

## Pre-Assembly Checklist

- **Unique Bus IDs**: Every node on the bus must have a unique ID—right leg `10–14`, left leg `20–24`, neck/head/mouth `30–34`, and IMU `200`. Connect each servo individually to set its ID and standardize the baud rate to `1 Mbps` before daisy-chaining; duplicate IDs will disrupt the entire bus.
- **Harness Routing & Voltage Drop**: Seat every leg harness connector firmly and leave a U-shaped service loop to prevent pulling or intermittent brownouts during motion. Use thicker wire gauge for main trunks and leg chains (`22 AWG` recommended), and re-check end-of-chain voltage under continuous dynamic motion.

---

Once all parts are ready, proceed to: **[Chapter 2: Servo ID Configuration](../docs/02-servo-id.md)**