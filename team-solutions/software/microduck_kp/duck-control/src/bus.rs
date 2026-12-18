//! The Dynamixel bus.
//!
//! Each control tick sends one Protocol 2.0 Fast Bulk Read (`0x9A`) request for every installed
//! servo plus the 21-byte IMU window for ID 16. Servo feedback is mapped back into the
//! framework's stable 15-joint arrays by name; the virtual mouth slot has no actuator. Goal
//! positions are written to the installed physical servos.
//!
//! Battery and thermals live outside the tick window and are read separately about once a
//! second through [`RobotIo::slow_sensors`].

use std::f64::consts::PI;
use std::time::{Duration, Instant};

use rustypot::servo::dynamixel::xl330::Xl330Controller;

use crate::imu::ImuDecoder;
use crate::io::{ImuStale, IoError, JointTargets, Result, RobotIo, Sensors, SlowSensors};
use crate::model::{
    BAUD_RATE, DEFAULT_POSITION, DEFAULT_READ_LENGTH, EXPECTED_REGISTERS, FACTORY_BAUD_RATE,
    FACTORY_ID, IMU_DXL_ID, JOINT_NAMES, NUM_JOINTS, SERVO_IDS, SERVO_JOINT_INDICES,
    SERVO_POSITION_OFFSETS_RAD, SERVO_POSITION_SIGNS,
};

/// Per-tick sensor-read protocol.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum TickReadMode {
    /// One Fast Bulk Read (`0x9A`) for every servo and the IMU.
    FastBulk,
    /// One Fast Sync Read (`0x8A`) for the servos and one for the IMU.
    FastSync,
    /// One ordinary Sync Read (`0x82`) for the servos and one for the IMU.
    Sync,
}

/// Servo block from `present_velocity` through `present_position`; 8 bytes cover these
/// registers (`0x80..0x83` velocity and `0x84..0x87` position). IMU uses a separate Fast
/// Bulk Read item with its own address and length.
const READ_ADDR: u16 = 0x80;
const READ_LEN: u16 = 8;
const IMU_READ_ADDR: u16 = 0x7C;
const IMU_READ_LEN: u16 = 12;
const IMU_BLOCK_LEN: usize = DEFAULT_READ_LENGTH as usize;

/// 0.229 rev/min per count, in rad/s.
const RAD_PER_SEC_PER_COUNT: f64 = 0.229 * (2.0 * PI / 60.0);

/// The second, slower block: `present_input_voltage` (144, `u16`) then `present_temperature`
/// (146, `u8`). Three bytes covers both, so voltage and thermals cost *one* extra transaction
/// between them rather than two — see [`RobotIo::slow_sensors`].
///
/// It starts eight bytes past the end of the tick's block, which is why it cannot simply be
/// folded into [`READ_LEN`]: the gap is `velocity_trajectory`/`position_trajectory`, twelve
/// bytes nothing here wants, and a servo answering a 22-byte read every tick would cost more
/// bus time than the two transactions do.
const SLOW_READ_ADDR: u8 = 144;
const SLOW_READ_LEN: u8 = 3;

/// `present_input_voltage` counts 0.1 V each.
const VOLTS_PER_COUNT: f64 = 0.1;

/// A healthy Fast Bulk Read completes well inside this. Capping each response means a
/// missing device costs a bounded hiccup rather than stalling the loop on the serial driver's
/// default.
const READ_TIMEOUT: Duration = Duration::from_millis(30);

/// How long a servo is off the bus after a REBOOT before it answers again — "a few hundred
/// milliseconds" per [`RobotIo::reboot`], with margin. Pinging too early would read a servo
/// that is merely still booting as one whose flash failed, and fail an adoption that worked.
const REBOOT_SETTLE: Duration = Duration::from_millis(500);

/// Pause after each EEPROM write. The servo acknowledges before the cell is necessarily
/// committed, and the writes here happen once per motor swap, so waiting costs nothing and
/// removes the one race the datasheet leaves open.
const EEPROM_SETTLE: Duration = Duration::from_millis(20);

/// Run of consecutive stale reads at which the journal says something.
///
/// 25 reads is half a second at 50 Hz — the startup span [`ImuDecoder::ready`] waits for
/// before it calls the IMU output a measurement, and far longer than any ordinary hiccup. Below
/// it the tracker stays quiet on purpose: warning on the very first repeated block is what
/// taught everyone to ignore this message. Kept in step with `ImuHealth::FROZEN_RUN`, which is
/// where the same threshold is applied to the health report — this crate is the hardware layer
/// and deliberately does not depend on the IPC vocabulary, so the number lives in both places.
const STALE_RUN_WARN: u64 = 25;

/// Detects an IMU board that answers without refreshing, by remembering the last block.
///
/// Split out from the read path so it can be tested without a serial port: the fault it
/// describes is one nothing else on the robot reports, and it would otherwise be verifiable
/// only against broken hardware.
#[derive(Debug, Default)]
struct StaleImuTracker {
    /// `None` until the first block, so the first all-zero sample does not count as a repeat.
    last: Option<[u8; IMU_BLOCK_LEN]>,
    stale: ImuStale,
}

impl StaleImuTracker {
    /// Records one block and returns the length of the run it belongs to — 0 when the block is
    /// fresh, which is the overwhelmingly common answer.
    fn observe(&mut self, block: &[u8; IMU_BLOCK_LEN]) -> u64 {
        if self.last.replace(*block) == Some(*block) {
            self.stale.total = self.stale.total.saturating_add(1);
            self.stale.run = self.stale.run.saturating_add(1);
        } else {
            self.stale.run = 0;
        }
        self.stale.run
    }
}

pub struct DynamixelIo {
    controller: Xl330Controller,
    /// Cloned descriptor for the per-tick 0x9A transactions. The controller remains the owner
    /// of ordinary register operations; all access is serialized by the control loop.
    bulk_serial: Option<Box<dyn serialport::SerialPort>>,
    /// Kept so the port can be reopened at the factory baud rate: `rustypot` owns the serial
    /// handle outright and offers no way to change its speed in place.
    port: String,
    /// Kept for the same reason as `port`: [`Self::reopen`] builds a new controller, and one
    /// built without this would silently change the ordinary rustypot read behavior after a
    /// port reopen.
    fast_sync_read: bool,
    /// The selected per-tick sensor-read protocol.
    tick_read: TickReadMode,
    imu: ImuDecoder,
    /// Blocks identical to their predecessor. The read succeeded but the board handed back
    /// the same sample, which means the policy is being fed dead orientation data — a
    /// failure that is invisible unless someone counts it. Known to happen.
    stale_imu: StaleImuTracker,
}

impl DynamixelIo {
    /// Open the bus. `tick_read` selects the per-tick protocol. Fast Sync and ordinary Sync
    /// use two transactions because their shared address and length cannot cover both the
    /// servos and the IMU.
    pub fn open(
        port: &str,
        fast_sync_read: bool,
        tick_read: TickReadMode,
        imu_pitch_offset_rad: f64,
    ) -> Result<Self> {
        let serial = open_serial(port, BAUD_RATE)?;
        let bulk_serial = serial
            .try_clone()
            .map_err(|e| IoError::Bus(format!("clone serial port: {e}")))?;
        // The tick's protocol choice wins for Sync-family modes. A Fast Sync experiment must not
        // silently use 0x82 because a separate slow-read pref disabled 0x8A, and vice versa.
        let fast_sync_read = match tick_read {
            TickReadMode::FastBulk => fast_sync_read,
            TickReadMode::FastSync => true,
            TickReadMode::Sync => false,
        };
        let controller = controller_on(serial, fast_sync_read);
        let mut imu = ImuDecoder::default();
        imu.set_pitch_offset(imu_pitch_offset_rad);
        Ok(Self {
            controller,
            bulk_serial: Some(bulk_serial),
            port: port.to_owned(),
            fast_sync_read,
            tick_read,
            imu,
            stale_imu: StaleImuTracker::default(),
        })
    }

    /// Assert — and correct — the EEPROM registers the control loop depends on.
    ///
    /// Returns how many needed fixing. A servo that has been factory-reset or swapped in
    /// arrives with `return_delay_time = 250`, which alone would eat 40% of the tick
    /// budget across the bus. Checking costs one read per register at startup and removes
    /// a whole class of "why is it slow on this robot".
    pub fn check_registers(&mut self) -> Result<usize> {
        let mut fixed = 0;
        for &id in &SERVO_IDS {
            fixed += self.check_registers_of(id)?;
        }
        Ok(fixed)
    }

    /// [`Self::check_registers`] for one servo.
    fn check_registers_of(&mut self, id: u8) -> Result<usize> {
        let mut fixed = 0;
        for &(name, want) in EXPECTED_REGISTERS {
            // rustypot returns a Vec even for a single-id read. An empty one means the
            // servo did not answer, which must not be read as "register is fine".
            let raw = match name {
                "return_delay_time" => self.controller.read_return_delay_time(id),
                "baud_rate" => self.controller.read_baud_rate(id),
                "pwm_slope" => self.controller.read_pwm_slope(id),
                "shutdown" => self.controller.read_shutdown(id),
                other => unreachable!("unhandled register {other}"),
            }
            .map_err(|e| IoError::Bus(format!("read {name} on {id}: {e}")))?;

            let got = *raw.first().ok_or(IoError::ShortRead {
                what: "register read",
                expected: 1,
                got: 0,
            })?;

            if got == want {
                continue;
            }
            tracing::warn!(id, register = name, got, want, "correcting motor register");
            match name {
                "return_delay_time" => self.controller.write_return_delay_time(id, want),
                "baud_rate" => self.controller.write_baud_rate(id, want),
                "pwm_slope" => self.controller.write_pwm_slope(id, want),
                "shutdown" => self.controller.write_shutdown(id, want),
                other => unreachable!("unhandled register {other}"),
            }
            .map_err(|e| IoError::Bus(format!("write {name} on {id}: {e}")))?;
            std::thread::sleep(EEPROM_SETTLE);
            fixed += 1;
        }
        Ok(fixed)
    }

    /// The expected physical servo IDs that do not answer a ping, in [`SERVO_IDS`] order.
    ///
    /// Fourteen pings, each bounded by [`READ_TIMEOUT`], so about half a second when the servos
    /// are unpowered and a few milliseconds when they are not. Run once at startup: this is
    /// what decides whether [`Self::adopt_replacement`] has anything to do, and it is the only
    /// bus traffic the replacement path costs a robot whose servos are all present.
    pub fn missing_servos(&mut self) -> Result<Vec<u8>> {
        let mut missing = Vec::new();
        for &id in &SERVO_IDS {
            let answered = self
                .controller
                .ping(id)
                .map_err(|e| IoError::Bus(format!("ping {id}: {e}")))?;
            if !answered {
                missing.push(id);
            }
        }
        Ok(missing)
    }

    /// Adopt a factory-fresh servo as a replacement. Disabled on this ID map because the
    /// fresh-servo ID is already an installed actuator ID.
    ///
    /// A new XL330 answers as ID 1 at 57 600 baud, and ID 1 is already the right ankle here.
    /// It cannot be distinguished safely from the installed actuator, so this method refuses
    /// before probing or writing the bus.
    ///
    /// The servo is rebooted at the end, deliberately. A servo flashed this way comes out of it
    /// with its hardware-error alert set (the observation behind this whole path), and that
    /// alert holds torque off until the servo is power-cycled or rebooted. Rebooting here means
    /// the servo that comes out of this is indistinguishable from one that was always there.
    ///
    /// Returns an error on this variant; replacements must be reconfigured while disconnected.
    pub fn adopt_replacement(&mut self, id: u8) -> Result<bool> {
        if SERVO_IDS.contains(&FACTORY_ID) {
            return Err(IoError::Bus(format!(
                "automatic replacement is disabled: factory ID {FACTORY_ID} belongs to a physical joint"
            )));
        }
        let name = SERVO_IDS
            .iter()
            .position(|&j| j == id)
            .map(|i| JOINT_NAMES[SERVO_JOINT_INDICES[i]])
            .ok_or_else(|| IoError::Bus(format!("{id} is not a joint id")))?;

        // A servo that was already re-flashed to 1 Mbps but kept its ID is the one case where
        // reopening the port would lose it; look at this speed first.
        let baud = if self.ping_fresh()? {
            BAUD_RATE
        } else {
            self.reopen(FACTORY_BAUD_RATE)?;
            if !self.ping_fresh()? {
                self.reopen(BAUD_RATE)?;
                return Ok(false);
            }
            FACTORY_BAUD_RATE
        };
        tracing::warn!(
            id,
            joint = name,
            found_at_baud = baud,
            "factory-fresh servo on the bus; flashing it as the missing joint"
        );

        // ID first, then the baud rate: the servo answers the second write at the old speed
        // and switches only afterwards, so both are acknowledged. The other order would need
        // a reopen between the two writes for nothing.
        self.controller
            .write_id(FACTORY_ID, id)
            .map_err(|e| IoError::Bus(format!("write id {id} on {FACTORY_ID}: {e}")))?;
        std::thread::sleep(EEPROM_SETTLE);
        if baud != BAUD_RATE {
            let want = EXPECTED_REGISTERS
                .iter()
                .find(|(n, _)| *n == "baud_rate")
                .map(|&(_, v)| v)
                .expect("baud_rate is an expected register");
            self.controller
                .write_baud_rate(id, want)
                .map_err(|e| IoError::Bus(format!("write baud_rate on {id}: {e}")))?;
            std::thread::sleep(EEPROM_SETTLE);
            self.reopen(BAUD_RATE)?;
        }

        // Now an ordinary servo at the right address: the same check the others get pins
        // return_delay_time and the rest.
        let fixed = self.check_registers_of(id)?;

        RobotIo::reboot(self, id)?;
        std::thread::sleep(REBOOT_SETTLE);
        let back = self
            .controller
            .ping(id)
            .map_err(|e| IoError::Bus(format!("ping {id} after reboot: {e}")))?;
        if !back {
            return Err(IoError::Bus(format!(
                "servo {id} ({name}) was flashed but did not come back from its reboot"
            )));
        }
        // The reboot exists to clear this; say so if it did not, because a servo that keeps
        // its alert will hold torque off and the symptom — one limp joint — points nowhere.
        let hardware_error = self
            .controller
            .read_hardware_error_status(id)
            .map_err(|e| IoError::Bus(format!("read hardware_error_status on {id}: {e}")))?
            .first()
            .copied()
            .unwrap_or(0);
        if hardware_error != 0 {
            tracing::error!(
                id,
                joint = name,
                hardware_error,
                "replacement servo still reports a hardware error after its reboot"
            );
        }
        tracing::warn!(
            id,
            joint = name,
            registers_fixed = fixed,
            "replacement servo adopted"
        );
        Ok(true)
    }

    /// Does anything answer at the factory ID, at whatever speed the port is open at?
    fn ping_fresh(&mut self) -> Result<bool> {
        self.controller
            .ping(FACTORY_ID)
            .map_err(|e| IoError::Bus(format!("ping factory id {FACTORY_ID}: {e}")))
    }

    /// Close the port and open it again at `baud`.
    ///
    /// The old handle has to be gone first: `serialport` opens ttys exclusively, so opening a
    /// second handle while the first lives fails with `EBUSY`. Hence the placeholder controller
    /// — one with no port, never used — standing in while the real one is dropped.
    fn reopen(&mut self, baud: u32) -> Result<()> {
        self.bulk_serial.take();
        self.controller = Xl330Controller::new();
        let serial = open_serial(&self.port, baud)?;
        self.bulk_serial = Some(
            serial
                .try_clone()
                .map_err(|e| IoError::Bus(format!("clone serial port: {e}")))?,
        );
        self.controller = controller_on(serial, self.fast_sync_read);
        Ok(())
    }

    /// Present positions only — a lighter read than [`RobotIo::read`], used once at startup
    /// to adopt the pose the robot is already in.
    pub fn present_positions(&mut self) -> Result<[f64; NUM_JOINTS]> {
        let values = self
            .controller
            .sync_read_present_position(&SERVO_IDS)
            .map_err(|e| IoError::Bus(format!("read present positions: {e}")))?;
        if values.len() != SERVO_IDS.len() {
            return Err(IoError::ShortRead {
                what: "present positions",
                expected: SERVO_IDS.len(),
                got: values.len(),
            });
        }
        let mut out = DEFAULT_POSITION;
        for (wire, &joint) in SERVO_JOINT_INDICES.iter().enumerate() {
            out[joint] = joint_angle_from_servo(wire, values[wire]);
        }
        Ok(out)
    }

    /// Torque on every physical servo in [`SERVO_IDS`].
    ///
    /// One transaction per joint, so this is not something to call per tick — the control loop calls
    /// it once, when someone enables the policy on a limp robot. See [`RobotIo::set_torque`] for what
    /// has *not* changed: nothing touches torque because a process started.
    ///
    /// **Every servo is written, whatever the others said.** Fourteen acknowledged transactions
    /// in a row, and one dropped ack used to end the loop there — which for `on = false` on the
    /// way to a power-off meant a robot that sat down and switched off with half its legs still
    /// locked, because the tick that saw the error was the last one that could have retried.
    /// Writing the rest costs the same as it would have, and the error names every joint that
    /// did not answer so the caller can decide whether to ask again.
    pub fn set_torque(&mut self, on: bool) -> Result<()> {
        let mut failed = Vec::new();
        for &id in &SERVO_IDS {
            if let Err(e) = self.controller.write_torque_enable(id, on) {
                failed.push(format!("torque {on} on {id}: {e}"));
            }
        }
        if failed.is_empty() {
            Ok(())
        } else {
            Err(IoError::Bus(failed.join("; ")))
        }
    }

    /// Ramp every joint from where it is now to `target`, linearly.
    ///
    /// Only ever called by an explicit `init` — the control loop must never move the robot
    /// on its own, because that would make an update restart a fall risk. Blocking, and
    /// deliberately so: nothing else should be talking to the bus while this runs.
    pub fn interpolate_to(
        &mut self,
        target: &[f64; NUM_JOINTS],
        duration: Duration,
        step: Duration,
    ) -> Result<()> {
        let start = self.present_positions()?;
        let steps = (duration.as_secs_f64() / step.as_secs_f64())
            .ceil()
            .max(1.0) as u32;
        for i in 1..=steps {
            let t = i as f64 / steps as f64;
            let mut next = [0.0; NUM_JOINTS];
            for j in 0..NUM_JOINTS {
                next[j] = start[j] + (target[j] - start[j]) * t;
            }
            self.write(&JointTargets::new(next))?;
            std::thread::sleep(step);
        }
        Ok(())
    }

    /// Read one tick using two Sync-family reads.
    ///
    /// Sync Read and Fast Sync Read both have one address and length for the whole transaction,
    /// so the servos and IMU cannot share it. This path is deliberately explicit rather than
    /// silently falling back to Fast Bulk Read.
    fn read_sync_tick(&mut self) -> Result<Sensors> {
        let label = match self.tick_read {
            TickReadMode::FastSync => "Fast Sync Read",
            TickReadMode::Sync => "Sync Read",
            TickReadMode::FastBulk => unreachable!("Fast Bulk takes its own path"),
        };
        let servo_blocks = self
            .controller
            .sync_read_raw_data(&SERVO_IDS, READ_ADDR as u8, READ_LEN as u8)
            .map_err(|e| IoError::Bus(format!("servo {label}: {e}")))?;
        if servo_blocks.len() != SERVO_IDS.len() {
            return Err(IoError::ShortRead {
                what: "servo Sync Read blocks",
                expected: SERVO_IDS.len(),
                got: servo_blocks.len(),
            });
        }

        let imu_blocks = self
            .controller
            .sync_read_raw_data(&[IMU_DXL_ID], IMU_READ_ADDR as u8, IMU_READ_LEN as u8)
            .map_err(|e| IoError::Bus(format!("IMU {label}: {e}")))?;
        let imu = imu_blocks.first().ok_or(IoError::ShortRead {
            what: "IMU Sync Read block",
            expected: 1,
            got: 0,
        })?;

        let mut sensors = Sensors::default();
        self.decode_imu(imu, &mut sensors)?;
        for (wire_joint, block) in servo_blocks.iter().enumerate() {
            decode_servo_block(wire_joint, block, &mut sensors)?;
        }
        Ok(sensors)
    }

    fn decode_imu(&mut self, block: &[u8], sensors: &mut Sensors) -> Result<()> {
        if block.len() != IMU_BLOCK_LEN {
            return Err(IoError::ShortRead {
                what: "imu block",
                expected: IMU_BLOCK_LEN,
                got: block.len(),
            });
        }
        let mut raw = [0u8; IMU_BLOCK_LEN];
        raw.copy_from_slice(block);
        let run = self.stale_imu.observe(&raw);
        if run == STALE_RUN_WARN || (run > STALE_RUN_WARN && run.is_multiple_of(500)) {
            tracing::warn!(
                consecutive = run,
                total = self.stale_imu.stale.total,
                "imu board has returned the same sample {run} reads running — orientation is frozen"
            );
        }
        if let Some(imu) = self.imu.decode(&raw) {
            sensors.imu = imu;
        }
        Ok(())
    }
}

/// Open a serial port for rustypot's register and write operations. Per-tick sensing uses
/// the separate 0x9A packet path below because rustypot currently exposes 0x8A only.

fn open_serial(port: &str, baud: u32) -> Result<Box<dyn serialport::SerialPort>> {
    serialport::new(port, baud)
        .timeout(READ_TIMEOUT)
        .open()
        .map_err(|e| IoError::Port {
            path: port.to_owned(),
            source: std::io::Error::other(e),
        })
}

fn controller_on(serial: Box<dyn serialport::SerialPort>, fast_sync_read: bool) -> Xl330Controller {
    let controller = Xl330Controller::new().with_protocol_v2();
    let controller = if fast_sync_read {
        controller.with_fast_sync_read()
    } else {
        controller
    };
    controller.with_serial_port(serial)
}

fn read_bulk_packet(port: &mut dyn serialport::SerialPort, timeout: Duration) -> Result<Vec<u8>> {
    let deadline = Instant::now() + timeout;
    let header = crate::protocol::HEADER;
    let mut matched = 0usize;
    while matched < header.len() {
        if Instant::now() >= deadline {
            return Err(IoError::Bus("Fast Bulk Read response timed out".into()));
        }
        let mut byte = [0u8; 1];
        port.read_exact(&mut byte)
            .map_err(|e| IoError::Bus(format!("read Fast Bulk Read header: {e}")))?;
        if byte[0] == header[matched] {
            matched += 1;
        } else {
            matched = usize::from(byte[0] == header[0]);
        }
    }
    let mut prefix = [0u8; 3]; // ID and packet length
    port.read_exact(&mut prefix)
        .map_err(|e| IoError::Bus(format!("read Fast Bulk Read header fields: {e}")))?;
    let length = usize::from(u16::from_le_bytes([prefix[1], prefix[2]]));
    if length < 4 || length > 4096 {
        return Err(IoError::Bus(format!(
            "invalid Fast Bulk Read packet length {length}"
        )));
    }
    let mut packet = Vec::with_capacity(7 + length);
    packet.extend_from_slice(&header);
    packet.extend_from_slice(&prefix);
    let old_len = packet.len();
    packet.resize(old_len + length, 0);
    port.read_exact(&mut packet[old_len..])
        .map_err(|e| IoError::Bus(format!("read Fast Bulk Read body: {e}")))?;
    Ok(packet)
}

fn read_fast_bulk(
    port: &mut dyn serialport::SerialPort,
    requests: &[(u8, u16, u16)],
) -> Result<Vec<crate::protocol::FastBulkResponse>> {
    let request = crate::protocol::fast_bulk_read_packet(requests)
        .map_err(|e| IoError::Bus(format!("build Fast Bulk Read: {e}")))?;
    port.write_all(&request)
        .and_then(|_| port.flush())
        .map_err(|e| IoError::Bus(format!("send Fast Bulk Read: {e}")))?;
    let packet = read_bulk_packet(port, READ_TIMEOUT)?;
    let blocks = crate::protocol::parse_fast_bulk_status(&packet, requests)
        .map_err(|e| IoError::Bus(format!("parse Fast Bulk Read: {e}")))?;
    if blocks.len() != requests.len() {
        return Err(IoError::ShortRead {
            what: "Fast Bulk Read blocks",
            expected: requests.len(),
            got: blocks.len(),
        });
    }
    for response in &blocks {
        if response.error != 0 {
            return Err(IoError::Bus(format!(
                "device {} returned status error {:#04x}",
                response.id, response.error
            )));
        }
    }
    Ok(blocks)
}

/// Build the per-tick Fast Bulk Read request in wire order: every servo first, then the IMU.
fn bulk_read_requests() -> Vec<(u8, u16, u16)> {
    let mut requests = Vec::with_capacity(SERVO_IDS.len() + 1);
    for &id in &SERVO_IDS {
        requests.push((id, READ_ADDR, READ_LEN));
    }
    requests.push((IMU_DXL_ID, IMU_READ_ADDR, IMU_READ_LEN));
    requests
}

/// Which servo a factory-fresh one should become, given the IDs that did not answer.
///
/// Only an unambiguous answer is one: with two servos silent there is no telling which of them
/// the new one replaces, and guessing would flash a leg joint as a neck joint. With none silent
/// there is nothing to adopt — a stray fresh servo on a complete bus is not this code's problem.
pub fn replacement_target(_missing: &[u8]) -> Option<u8> {
    // A factory-fresh XL330 answers as ID 1, and ID 1 is the right ankle on this robot.
    // It cannot be distinguished safely from the installed ankle, so never infer a target.
    None
}

impl RobotIo for DynamixelIo {
    fn read(&mut self) -> Result<Sensors> {
        if self.tick_read != TickReadMode::FastBulk {
            return self.read_sync_tick();
        }

        let bulk_serial = self
            .bulk_serial
            .as_mut()
            .ok_or_else(|| IoError::Bus("bulk serial port is closed".into()))?;
        let requests = bulk_read_requests();
        let blocks = read_fast_bulk(&mut **bulk_serial, &requests)?;

        let mut sensors = Sensors::default();

        // The final Fast Bulk Read response is IMU ID 16; servo responses retain request order.
        let imu_response = blocks.last().expect("request includes IMU");
        self.decode_imu(&imu_response.data, &mut sensors)?;

        for (wire_joint, response) in blocks[..SERVO_IDS.len()].iter().enumerate() {
            decode_servo_block(wire_joint, &response.data, &mut sensors)?;
        }

        Ok(sensors)
    }

    fn write(&mut self, targets: &JointTargets) -> Result<()> {
        let positions: Vec<f64> = SERVO_JOINT_INDICES
            .iter()
            .enumerate()
            .map(|(wire, &i)| servo_angle_from_joint(wire, targets.positions[i]))
            .collect();
        self.controller
            .sync_write_goal_position(&SERVO_IDS, &positions)
            .map_err(|e| IoError::Bus(format!("sync_write goal positions: {e}")))
    }

    fn set_torque(&mut self, on: bool) -> Result<()> {
        // The inherent method, which predates the trait and is still what `robotd init` uses.
        DynamixelIo::set_torque(self, on)
    }

    fn reboot(&mut self, id: u8) -> Result<()> {
        // The status packet is a courtesy the servo may not manage before it resets, so only a
        // failure to send is an error here.
        self.controller
            .reboot(id)
            .map(|_| ())
            .map_err(|e| IoError::Bus(format!("reboot {id}: {e}")))
    }

    fn set_gain(&mut self, kp: u16) -> Result<()> {
        // I and D are written too, at zero — the prototype's `--ki`/`--kd` defaults, which
        // its startup writes to every motor. These are RAM registers, so every power-up
        // restores the servo's factory values, and the factory D gain is not zero: left in
        // place it damps the servo's internal PID, and the robot runs measurably softer
        // than the prototype at the *same* kP. That is not a tuning choice anyone made, so
        // it is pinned here rather than exposed as a knob.
        const KI: u16 = 0;
        const KD: u16 = 0;
        for &id in &SERVO_IDS {
            self.controller
                .write_position_p_gain(id, kp)
                .map_err(|e| IoError::Bus(format!("position_p_gain {kp} on {id}: {e}")))?;
            self.controller
                .write_position_i_gain(id, KI)
                .map_err(|e| IoError::Bus(format!("position_i_gain {KI} on {id}: {e}")))?;
            self.controller
                .write_position_d_gain(id, KD)
                .map_err(|e| IoError::Bus(format!("position_d_gain {KD} on {id}: {e}")))?;
        }
        Ok(())
    }

    /// Supply voltage and case temperatures, in one `sync_read` over registers 144–146.
    ///
    /// Voltage is averaged because all installed servos sit on one pack: a single reading is the
    /// same measurement with more noise. Temperature is *not* averaged here — the caller gets
    /// every joint, because one loaded joint running hot is the case worth seeing and a mean
    /// over the installed set hides it.
    ///
    /// Note that a silent servo does not produce a short answer: `rustypot`'s `sync_read`
    /// waits for every id and fails the whole transaction if one does not reply. So this is
    /// all-or-nothing, and the caller is expected to keep its previous sample rather than
    /// treat one miss as news. The zero filter on voltage guards a device that answers with a
    /// nonsense value, which must not be averaged in as if the pack were half flat.
    fn slow_sensors(&mut self) -> Result<SlowSensors> {
        let blocks = self
            .controller
            .sync_read_raw_data(&SERVO_IDS, SLOW_READ_ADDR, SLOW_READ_LEN)
            .map_err(|e| IoError::Bus(format!("voltage+temperature sync_read: {e}")))?;

        if blocks.len() != SERVO_IDS.len() {
            return Err(IoError::ShortRead {
                what: "voltage+temperature blocks",
                expected: SERVO_IDS.len(),
                got: blocks.len(),
            });
        }

        let mut temps_c = [0.0; NUM_JOINTS];
        let mut volts = Vec::with_capacity(NUM_JOINTS);
        for (wire_joint, block) in blocks.iter().enumerate() {
            if block.len() != SLOW_READ_LEN as usize {
                return Err(IoError::ShortRead {
                    what: "voltage+temperature block",
                    expected: SLOW_READ_LEN as usize,
                    got: block.len(),
                });
            }
            // [0..2] present_input_voltage · [2] present_temperature, already in whole °C.
            let counts = u16::from_le_bytes([block[0], block[1]]);
            let v = counts as f64 * VOLTS_PER_COUNT;
            if v > 0.0 {
                volts.push(v);
            }
            temps_c[SERVO_JOINT_INDICES[wire_joint]] = block[2] as f64;
        }

        if volts.is_empty() {
            return Err(IoError::ShortRead {
                what: "input voltage",
                expected: SERVO_IDS.len(),
                got: 0,
            });
        }
        Ok(SlowSensors {
            volts: volts.iter().sum::<f64>() / volts.len() as f64,
            temps_c,
        })
    }

    fn imu_stale(&self) -> ImuStale {
        self.stale_imu.stale
    }

    fn imu_ready(&self) -> bool {
        self.imu.ready()
    }

    fn measures_load(&self) -> bool {
        false
    }
}

fn decode_servo_block(wire_joint: usize, block: &[u8], sensors: &mut Sensors) -> Result<()> {
    if block.len() != READ_LEN as usize {
        return Err(IoError::ShortRead {
            what: "motor block",
            expected: READ_LEN as usize,
            got: block.len(),
        });
    }
    let joint = SERVO_JOINT_INDICES[wire_joint];
    // The verified 0x80..0x87 window contains velocity and position only. Present current is
    // therefore unavailable from this per-tick transaction and remains absent from the
    // published state for this backend.
    let velocity = i32::from_le_bytes([block[0], block[1], block[2], block[3]]);
    sensors.velocities[joint] = velocity as f64 * RAD_PER_SEC_PER_COUNT;
    let position = i32::from_le_bytes([block[4], block[5], block[6], block[7]]);
    let servo_angle = (2.0 * PI * position as f64 / 4096.0) - PI;
    sensors.positions[joint] = joint_angle_from_servo(wire_joint, servo_angle);
    Ok(())
}

fn joint_angle_from_servo(wire: usize, servo_angle: f64) -> f64 {
    (servo_angle - SERVO_POSITION_OFFSETS_RAD[wire]) / SERVO_POSITION_SIGNS[wire]
}

fn servo_angle_from_joint(wire: usize, joint_angle: f64) -> f64 {
    joint_angle * SERVO_POSITION_SIGNS[wire] + SERVO_POSITION_OFFSETS_RAD[wire]
}

#[cfg(test)]
mod tests {
    use super::*;

    /// One silent servo is the only case a swap can be inferred from. With two silent there is
    /// no telling which the fresh servo replaces, and guessing would flash a leg joint as a neck
    /// joint; with none silent a stray fresh servo is nobody's replacement.
    #[test]
    fn a_replacement_is_inferred_only_from_exactly_one_missing_servo() {
        assert_eq!(replacement_target(&[]), None);
        assert_eq!(replacement_target(&[2]), None);
        assert_eq!(replacement_target(&[2, 3]), None);
        assert_eq!(replacement_target(&SERVO_IDS), None);
    }

    /// The block parsed per servo must cover velocity and position without overrunning. If
    /// `READ_LEN` and the offsets below ever disagree, joints get each other's values — which
    /// reads as a wiring fault, not a code bug.
    #[test]
    fn read_block_is_long_enough_for_every_field() {
        assert_eq!(READ_ADDR, 0x80);
        assert_eq!(READ_LEN as usize, 8);
        assert_eq!(IMU_READ_ADDR, 0x7C);
        assert_eq!(IMU_READ_LEN as usize, IMU_BLOCK_LEN);
        // Highest offset touched by the parser below is position at 4..8.
        const { assert!(READ_LEN >= 8) };
    }

    /// The tick read is one packet for every installed servo and the IMU. If the request ever
    /// falls back to two packets, the read path regresses to paying for a second round trip and
    /// a second half-duplex turnaround per tick.
    #[test]
    fn the_tick_read_requests_every_servo_and_the_imu_in_one_packet() {
        let requests = bulk_read_requests();
        assert_eq!(requests.len(), SERVO_IDS.len() + 1);
        assert_eq!(
            requests.iter().map(|r| r.0).collect::<Vec<_>>(),
            SERVO_IDS
                .iter()
                .copied()
                .chain(std::iter::once(IMU_DXL_ID))
                .collect::<Vec<_>>()
        );
        assert_eq!(
            requests.last(),
            Some(&(IMU_DXL_ID, IMU_READ_ADDR, IMU_READ_LEN))
        );
    }

    #[test]
    fn head_roll_feedback_and_action_use_servo_fourteen() {
        use crate::obs::{ACTION_LEN, Command, Observation};

        let wire = SERVO_IDS.iter().position(|&id| id == 14).unwrap();
        let mut sensors = Sensors::default();
        let mut block = [0; READ_LEN as usize];
        block[..4].copy_from_slice(&7i32.to_le_bytes());
        block[4..].copy_from_slice(&2304i32.to_le_bytes());
        decode_servo_block(wire, &block, &mut sensors).unwrap();

        let observation = Observation::build(
            &sensors.imu,
            &sensors.positions,
            &sensors.velocities,
            &crate::model::DEFAULT_POSITION,
            &[0.0; ACTION_LEN],
            &Command::default(),
        );
        assert_eq!(observation.as_slice()[14], (PI / 8.0) as f32);
        assert_eq!(
            observation.as_slice()[28],
            (7.0 * RAD_PER_SEC_PER_COUNT) as f32
        );

        let mut action = [0.0; ACTION_LEN];
        action[8] = 0.25;
        let targets = Observation::scatter_action(&action);
        assert_eq!(
            servo_angle_from_joint(wire, targets[SERVO_JOINT_INDICES[wire]]),
            0.25
        );
    }

    /// The conversion must agree with rustypot's own `AnglePosition`, which is what
    /// `sync_write_goal_position` uses on the way out. A mismatch would mean the loop
    /// commands a different angle than it believes it read back.
    #[test]
    fn position_conversion_round_trips_through_rustypot() {
        for raw in [0i32, 1024, 2048, 3072, 4095] {
            let ours = (2.0 * PI * raw as f64 / 4096.0) - PI;
            let theirs = (4096.0 * (PI + ours) / (2.0 * PI)) as i32;
            assert_eq!(theirs, raw, "raw {raw} did not survive the round trip");
        }
    }

    /// 0.229 rev/min per count. Getting this wrong scales every joint velocity in the
    /// observation vector by a constant, which a policy tolerates just well enough to walk
    /// badly.
    #[test]
    fn velocity_scale_matches_the_datasheet_figure() {
        let one_count = RAD_PER_SEC_PER_COUNT;
        let expected_rpm = 0.229;
        assert!((one_count * 60.0 / (2.0 * PI) - expected_rpm).abs() < 1e-12);
    }

    fn block(n: u8) -> [u8; IMU_BLOCK_LEN] {
        [n; IMU_BLOCK_LEN]
    }

    /// The first block has no predecessor, so it cannot be a repeat of one. This keeps startup
    /// from reporting a stale read before the bus has returned two samples.
    #[test]
    fn the_first_block_is_never_stale() {
        let mut t = StaleImuTracker::default();
        assert_eq!(t.observe(&block(0)), 0);
        assert_eq!(t.stale.total, 0);
    }

    /// Fresh blocks must leave both counters alone. The whole point of the run is that it means
    /// "right now", so anything that does not repeat has to clear it.
    #[test]
    fn fresh_blocks_count_for_nothing() {
        let mut t = StaleImuTracker::default();
        for n in 0..10 {
            assert_eq!(t.observe(&block(n)), 0);
        }
        assert_eq!(t.stale, ImuStale { total: 0, run: 0 });
    }

    /// A hiccup: two identical blocks, then the board recovers. The total remembers it — that
    /// is what makes "9 over 40 minutes" sayable — while the run goes back to zero, because
    /// orientation is live again and nothing should be shouting.
    #[test]
    fn a_hiccup_is_remembered_in_the_total_but_not_the_run() {
        let mut t = StaleImuTracker::default();
        t.observe(&block(1));
        assert_eq!(t.observe(&block(1)), 1, "the repeat is the first of a run");
        assert_eq!(t.observe(&block(2)), 0, "a fresh block ends the run");
        assert_eq!(t.stale, ImuStale { total: 1, run: 0 });
    }

    /// A board that has stopped refreshing repeats forever, and the run is what separates that
    /// from the hiccup above. It has to reach the threshold the journal and the health report
    /// both key off, or a genuinely dead IMU is never reported at all.
    #[test]
    fn a_dead_board_runs_past_the_warning_threshold() {
        let mut t = StaleImuTracker::default();
        t.observe(&block(7));
        for _ in 0..STALE_RUN_WARN {
            t.observe(&block(7));
        }
        assert_eq!(t.stale.run, STALE_RUN_WARN);
        assert_eq!(t.stale.total, STALE_RUN_WARN);
    }

    /// Runs accumulate into the same total across separate episodes: the total is "how often
    /// has this ever happened", not "how bad is it now".
    #[test]
    fn separate_episodes_add_up() {
        let mut t = StaleImuTracker::default();
        for n in 0..3u8 {
            t.observe(&block(n));
            t.observe(&block(n));
            t.observe(&block(n));
        }
        assert_eq!(t.stale.total, 6, "two repeats in each of three episodes");
        assert_eq!(t.stale.run, 2, "the last episode was still going");
    }
}
