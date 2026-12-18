//! Decoder for the `imu_to_dxl` v2 12-byte window.
//!
//! The sensor board performs SFLP fusion. The host converts gyro units, decodes the three
//! transmitted quaternion components, reconstructs `w`, and rotates into trunk coordinates.
//!
//! Physical mount: trunk = [imu_z, -imu_y, imu_x].

use crate::model::DEFAULT_READ_LENGTH;
use serde::Serialize;

const GYRO_RAD_PER_LSB: f64 = 0.0175 * std::f64::consts::PI / 180.0;
const WORLD_GRAVITY: [f64; 3] = [0.0, 0.0, -1.0];

#[derive(Debug, Clone, Copy, PartialEq, Serialize)]
pub struct ImuData {
    pub gyro_rad_s: [f64; 3],
    pub quaternion: [f64; 4],
    pub gravity: [f64; 3],
}

impl Default for ImuData {
    fn default() -> Self {
        Self {
            gyro_rad_s: [0.0; 3],
            quaternion: [1.0, 0.0, 0.0, 0.0],
            gravity: WORLD_GRAVITY,
        }
    }
}

#[derive(Debug)]
pub struct ImuDecoder {
    last_quaternion: [f64; 4],
    valid_samples: u32,
    pitch_offset_rad: f64,
}

impl Default for ImuDecoder {
    fn default() -> Self {
        Self {
            last_quaternion: [1.0, 0.0, 0.0, 0.0],
            valid_samples: 0,
            pitch_offset_rad: 0.0,
        }
    }
}

impl ImuDecoder {
    pub fn ready(&self) -> bool {
        self.valid_samples >= 25
    }

    /// Bias the reported upright by a fixed pitch offset, radians.
    ///
    /// Positive treats a nose-down (forward-leaning) stance as upright. Kept for the
    /// `[bus] imu_pitch_offset_rad` parameter.
    pub fn set_pitch_offset(&mut self, radians: f64) -> bool {
        if !radians.is_finite() {
            return false;
        }
        self.pitch_offset_rad = radians;
        true
    }

    pub fn decode(&mut self, bytes: &[u8]) -> Option<ImuData> {
        if bytes.len() < DEFAULT_READ_LENGTH as usize {
            return None;
        }

        let gyro_raw = [
            i16::from_le_bytes([bytes[0], bytes[1]]) as f64,
            i16::from_le_bytes([bytes[2], bytes[3]]) as f64,
            i16::from_le_bytes([bytes[4], bytes[5]]) as f64,
        ];
        let gyro_sensor = gyro_raw.map(|v| v * GYRO_RAD_PER_LSB);
        // Physical mount: trunk = [imu_z, -imu_y, imu_x].
        let gyro_rad_s = [gyro_sensor[2], -gyro_sensor[1], gyro_sensor[0]];

        let packed = [
            u16::from_le_bytes([bytes[6], bytes[7]]),
            u16::from_le_bytes([bytes[8], bytes[9]]),
            u16::from_le_bytes([bytes[10], bytes[11]]),
        ];
        if packed != [0, 0, 0] {
            let [x, y, z] = packed.map(half_to_f64);
            let norm_sq = x * x + y * y + z * z;
            if x.is_finite() && y.is_finite() && z.is_finite() && norm_sq <= 1.02 {
                let w = (1.0 - norm_sq).max(0.0).sqrt();
                // Physical mount: trunk = [imu_z, -imu_y, imu_x], a 180 deg rotation
                // about (1, 0, 1)/sqrt(2). q_trunk = q_imu * q_mount^-1.
                let sensor_quaternion = [w, x, y, z];
                let mount_inverse = [
                    0.0,
                    -std::f64::consts::FRAC_1_SQRT_2,
                    0.0,
                    -std::f64::consts::FRAC_1_SQRT_2,
                ];
                let q = mul(sensor_quaternion, mount_inverse);
                let norm = q.iter().map(|v| v * v).sum::<f64>().sqrt();
                if norm > 0.5 {
                    self.last_quaternion = q.map(|v| v / norm);
                    self.valid_samples = self.valid_samples.saturating_add(1);
                }
            }
        }

        let gravity = normalise_or(
            rotate_pitch(
                rotate_inverse(self.last_quaternion, WORLD_GRAVITY),
                self.pitch_offset_rad,
            ),
            WORLD_GRAVITY,
        );
        Some(ImuData {
            gyro_rad_s,
            quaternion: self.last_quaternion,
            gravity,
        })
    }
}

fn rotate_inverse(q: [f64; 4], v: [f64; 3]) -> [f64; 3] {
    let (t, c) = cross_terms(q, v);
    [
        v[0] - q[0] * t[0] + c[0],
        v[1] - q[0] * t[1] + c[1],
        v[2] - q[0] * t[2] + c[2],
    ]
}

fn mul(a: [f64; 4], b: [f64; 4]) -> [f64; 4] {
    let ([aw, ax, ay, az], [bw, bx, by, bz]) = (a, b);
    [
        aw * bw - ax * bx - ay * by - az * bz,
        aw * bx + ax * bw + ay * bz - az * by,
        aw * by - ax * bz + ay * bw + az * bx,
        aw * bz + ax * by - ay * bx + az * bw,
    ]
}

fn rotate_pitch(v: [f64; 3], radians: f64) -> [f64; 3] {
    let (s, c) = radians.sin_cos();
    [c * v[0] + s * v[2], v[1], -s * v[0] + c * v[2]]
}

fn cross_terms(q: [f64; 4], v: [f64; 3]) -> ([f64; 3], [f64; 3]) {
    let (x, y, z) = (q[1], q[2], q[3]);
    let t = [
        (y * v[2] - z * v[1]) * 2.0,
        (z * v[0] - x * v[2]) * 2.0,
        (x * v[1] - y * v[0]) * 2.0,
    ];
    let c = [
        y * t[2] - z * t[1],
        z * t[0] - x * t[2],
        x * t[1] - y * t[0],
    ];
    (t, c)
}

fn normalise_or(v: [f64; 3], fallback: [f64; 3]) -> [f64; 3] {
    let magnitude = v.iter().map(|value| value * value).sum::<f64>().sqrt();
    if magnitude.is_finite() && magnitude > 1e-9 {
        v.map(|value| value / magnitude)
    } else {
        fallback
    }
}

fn half_to_f64(bits: u16) -> f64 {
    let sign = if bits & 0x8000 != 0 { -1.0 } else { 1.0 };
    let exponent = i32::from((bits >> 10) & 0x1f);
    let fraction = f64::from(bits & 0x03ff);
    match exponent {
        0 => sign * fraction * 2.0_f64.powi(-24),
        0x1f if fraction == 0.0 => sign * f64::INFINITY,
        0x1f => f64::NAN,
        _ => sign * (1.0 + fraction / 1024.0) * 2.0_f64.powi(exponent - 15),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn decodes_zero_rate_and_identity_orientation() {
        let mut decoder = ImuDecoder::default();
        let data = decoder.decode(&[0; 12]).unwrap();
        assert_eq!(data.gyro_rad_s, [0.0; 3]);
        assert_eq!(data.quaternion, [1.0, 0.0, 0.0, 0.0]);
        assert!(!decoder.ready());
    }

    #[test]
    fn preserves_last_valid_quaternion_when_board_has_not_started() {
        let mut decoder = ImuDecoder::default();
        let mut bytes = [0; 12];
        bytes[6..8].copy_from_slice(&0x3000u16.to_le_bytes()); // binary16 0.125
        let first = decoder.decode(&bytes).unwrap().quaternion;
        let next = decoder.decode(&[0; 12]).unwrap().quaternion;
        assert_eq!(first, next);
    }
}
