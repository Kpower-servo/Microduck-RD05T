//! Dynamixel Protocol 2.0 packet framing.
//!
//! `0x9A` is Fast Bulk Read: every request item carries its own ID, address and length. That is
//! the important difference from Fast Sync Read (`0x8A`), which has one address/length pair for
//! all IDs.

use std::fmt;

pub const HEADER: [u8; 4] = [0xFF, 0xFF, 0xFD, 0x00];
pub const BROADCAST_ID: u8 = 0xFE;
pub const FAST_BULK_READ: u8 = 0x9A;
pub const SYNC_WRITE: u8 = 0x83;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct StatusPacket {
    pub id: u8,
    pub error: u8,
    pub parameters: Vec<u8>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct FastBulkResponse {
    pub id: u8,
    pub error: u8,
    pub data: Vec<u8>,
}

#[derive(Debug, thiserror::Error)]
pub enum ProtocolError {
    #[error("packet is too short")]
    TooShort,
    #[error("invalid packet header")]
    Header,
    #[error("packet length field is {0}, but packet is shorter")]
    Length(u16),
    #[error("CRC mismatch: expected {expected:#06x}, got {actual:#06x}")]
    Crc { expected: u16, actual: u16 },
    #[error("status packet has no error byte")]
    MissingError,
    #[error("packet instruction parameters exceed protocol limit")]
    TooLong,
}

/// Dynamixel Protocol 2.0 CRC-16 (polynomial 0x8005).
pub fn update_crc(mut crc: u16, bytes: &[u8]) -> u16 {
    for &byte in bytes {
        crc ^= u16::from(byte) << 8;
        for _ in 0..8 {
            crc = if crc & 0x8000 != 0 {
                (crc << 1) ^ 0x8005
            } else {
                crc << 1
            };
        }
    }
    crc
}

pub fn instruction_packet(
    id: u8,
    instruction: u8,
    parameters: &[u8],
) -> Result<Vec<u8>, ProtocolError> {
    let mut body = Vec::with_capacity(parameters.len() + 1);
    body.push(instruction);
    body.extend_from_slice(parameters);
    let body = byte_stuff(&body);
    // Length covers the instruction, stuffed parameters and the two CRC bytes.
    let length = body.len().checked_add(2).ok_or(ProtocolError::TooLong)?;
    let length = u16::try_from(length).map_err(|_| ProtocolError::TooLong)?;
    let mut packet = Vec::with_capacity(7 + body.len() + 2);
    packet.extend_from_slice(&HEADER);
    packet.push(id);
    packet.extend_from_slice(&length.to_le_bytes());
    packet.extend_from_slice(&body);
    let crc = update_crc(0, &packet);
    packet.extend_from_slice(&crc.to_le_bytes());
    Ok(packet)
}

/// Add Protocol 2.0's `FF FF FD → FF FF FD FD` escape in the instruction/parameter body.
/// Fast Bulk Read status packets are a special exception and explicitly omit this process;
/// their parser therefore consumes the wire format separately below.
fn byte_stuff(bytes: &[u8]) -> Vec<u8> {
    let mut out = Vec::with_capacity(bytes.len());
    for &byte in bytes {
        out.push(byte);
        let n = out.len();
        if n >= 3 && out[n - 3] == 0xFF && out[n - 2] == 0xFF && out[n - 1] == 0xFD {
            out.push(0xFD);
        }
    }
    out
}

pub fn fast_bulk_read_packet(items: &[(u8, u16, u16)]) -> Result<Vec<u8>, ProtocolError> {
    let mut parameters = Vec::with_capacity(items.len() * 5);
    for &(id, address, length) in items {
        parameters.push(id);
        parameters.extend_from_slice(&address.to_le_bytes());
        parameters.extend_from_slice(&length.to_le_bytes());
    }
    instruction_packet(BROADCAST_ID, FAST_BULK_READ, &parameters)
}

pub fn sync_write_packet(
    address: u16,
    length: u16,
    values: &[(u8, &[u8])],
) -> Result<Vec<u8>, ProtocolError> {
    let mut parameters = Vec::with_capacity(4 + values.len() * (1 + usize::from(length)));
    parameters.extend_from_slice(&address.to_le_bytes());
    parameters.extend_from_slice(&length.to_le_bytes());
    for &(id, data) in values {
        if data.len() != usize::from(length) {
            return Err(ProtocolError::TooLong);
        }
        parameters.push(id);
        parameters.extend_from_slice(data);
    }
    instruction_packet(BROADCAST_ID, SYNC_WRITE, &parameters)
}

pub fn parse_status(packet: &[u8]) -> Result<StatusPacket, ProtocolError> {
    if packet.len() < 11 {
        return Err(ProtocolError::TooShort);
    }
    if packet[..4] != HEADER {
        return Err(ProtocolError::Header);
    }
    let length = u16::from_le_bytes([packet[5], packet[6]]) as usize;
    if length < 4 {
        return Err(ProtocolError::MissingError);
    }
    let expected_total = 7usize
        .checked_add(length)
        .ok_or(ProtocolError::Length(length as u16))?;
    if packet.len() < expected_total {
        return Err(ProtocolError::Length(length as u16));
    }
    let expected = update_crc(0, &packet[..expected_total - 2]);
    let actual = u16::from_le_bytes([packet[expected_total - 2], packet[expected_total - 1]]);
    if expected != actual {
        return Err(ProtocolError::Crc { expected, actual });
    }
    if packet[7] != 0x55 {
        return Err(ProtocolError::Header);
    }
    Ok(StatusPacket {
        id: packet[4],
        error: packet[8],
        parameters: packet[9..expected_total - 2].to_vec(),
    })
}

/// Parse the one aggregate status packet emitted by Fast Bulk Read.
///
/// The first requested device contributes the packet's normal status error byte, ID, data and
/// an internal CRC. Every later device contributes its own error byte, ID, data and internal CRC;
/// the final device's CRC is also the packet CRC. The internal CRCs are consumed but the final CRC
/// is the one the controller verifies, exactly as the Dynamixel protocol specifies.
pub fn parse_fast_bulk_status(
    packet: &[u8],
    requested: &[(u8, u16, u16)],
) -> Result<Vec<FastBulkResponse>, ProtocolError> {
    if packet.len() < 11 || packet[..4] != HEADER {
        return Err(if packet.len() < 11 {
            ProtocolError::TooShort
        } else {
            ProtocolError::Header
        });
    }
    if packet[4] != BROADCAST_ID || packet[7] != 0x55 {
        return Err(ProtocolError::Header);
    }
    let length = usize::from(u16::from_le_bytes([packet[5], packet[6]]));
    if length < 4 {
        return Err(ProtocolError::MissingError);
    }
    let total = 7usize.checked_add(length).ok_or(ProtocolError::TooLong)?;
    if packet.len() < total {
        return Err(ProtocolError::Length(length as u16));
    }
    let expected_crc = update_crc(0, &packet[..total - 2]);
    let actual_crc = u16::from_le_bytes([packet[total - 2], packet[total - 1]]);
    if expected_crc != actual_crc {
        return Err(ProtocolError::Crc {
            expected: expected_crc,
            actual: actual_crc,
        });
    }
    if requested.is_empty() {
        return Ok(Vec::new());
    }

    let mut cursor = 8usize;
    let mut responses = Vec::with_capacity(requested.len());
    for (index, &(expected_id, _, expected_length)) in requested.iter().enumerate() {
        let error = *packet.get(cursor).ok_or(ProtocolError::TooShort)?;
        cursor += 1;
        let id = *packet.get(cursor).ok_or(ProtocolError::TooShort)?;
        cursor += 1;
        if id != expected_id {
            return Err(ProtocolError::Header);
        }
        let data_length = usize::from(expected_length);
        let end = cursor
            .checked_add(data_length)
            .ok_or(ProtocolError::TooLong)?;
        if end > total - 2 {
            return Err(ProtocolError::Length(length as u16));
        }
        let data = packet[cursor..end].to_vec();
        cursor = end;

        // Every device contributes an internal CRC. For the last device its two bytes are the
        // aggregate packet CRC already checked above, so only the preceding devices are skipped.
        if index + 1 < requested.len() {
            cursor = cursor.checked_add(2).ok_or(ProtocolError::TooLong)?;
            if cursor > total - 2 {
                return Err(ProtocolError::Length(length as u16));
            }
        }
        responses.push(FastBulkResponse { id, error, data });
    }
    if cursor != total - 2 {
        return Err(ProtocolError::Length(length as u16));
    }
    Ok(responses)
}

impl fmt::Display for StatusPacket {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(
            f,
            "status id={} error={:#04x} {} bytes",
            self.id,
            self.error,
            self.parameters.len()
        )
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn fast_bulk_read_contains_per_device_windows() {
        let packet = fast_bulk_read_packet(&[(1, 0x80, 8), (16, 0x4C, 21)]).unwrap();
        assert_eq!(packet[4], BROADCAST_ID);
        assert_eq!(packet[7], FAST_BULK_READ);
        assert_eq!(&packet[8..13], &[1, 0x80, 0, 8, 0]);
        assert_eq!(&packet[13..18], &[16, 0x4C, 0, 21, 0]);
        let crc = u16::from_le_bytes([packet[packet.len() - 2], packet[packet.len() - 1]]);
        assert_eq!(crc, update_crc(0, &packet[..packet.len() - 2]));
    }

    #[test]
    fn instruction_body_escapes_reserved_header_sequence() {
        let packet = instruction_packet(1, 0x03, &[0xFF, 0xFF, 0xFD]).unwrap();
        assert_eq!(&packet[7..11], &[0x03, 0xFF, 0xFF, 0xFD]);
        assert_eq!(packet[11], 0xFD);
        assert_eq!(u16::from_le_bytes([packet[5], packet[6]]), 7);
    }

    #[test]
    fn status_round_trip_checks_crc() {
        let mut packet = vec![
            HEADER[0], HEADER[1], HEADER[2], HEADER[3], 1, 5, 0, 0x55, 0, 0xAA,
        ];
        let crc = update_crc(0, &packet);
        packet.extend_from_slice(&crc.to_le_bytes());
        let status = parse_status(&packet).unwrap();
        assert_eq!(status.id, 1);
        assert_eq!(status.parameters, vec![0xAA]);
    }

    #[test]
    fn fast_bulk_status_is_one_packet_with_per_device_fragments() {
        // ID 1 returns two bytes and ID 16 returns one byte. The first device's CRC is an
        // internal fragment; the last two bytes are the aggregate packet CRC.
        let mut packet = vec![
            HEADER[0],
            HEADER[1],
            HEADER[2],
            HEADER[3],
            BROADCAST_ID,
            0,
            0,
            0x55,
            0,
            1,
            0xAA,
            0xBB,
            0x12,
            0x34,
            0,
            16,
            0xCC,
        ];
        let length = packet.len() - 7 + 2;
        packet[5..7].copy_from_slice(&(length as u16).to_le_bytes());
        let crc = update_crc(0, &packet);
        packet.extend_from_slice(&crc.to_le_bytes());
        let responses = parse_fast_bulk_status(&packet, &[(1, 0, 2), (16, 0, 1)]).unwrap();
        assert_eq!(responses[0].data, vec![0xAA, 0xBB]);
        assert_eq!(responses[1].data, vec![0xCC]);
    }

    #[test]
    fn parses_the_protocol_manual_fast_bulk_example() {
        let packet = [
            0xFF, 0xFF, 0xFD, 0x00, 0xFE, 0x14, 0x00, 0x55, 0x00, 0x03, 0xA6, 0x00, 0x00, 0x00,
            0x67, 0xA4, 0x00, 0x07, 0xA5, 0x01, 0x24, 0x74, 0x00, 0x04, 0x1F, 0xD9, 0xC1,
        ];
        let responses =
            parse_fast_bulk_status(&packet, &[(3, 132, 4), (7, 124, 2), (4, 146, 1)]).unwrap();
        assert_eq!(responses[0].data, vec![0xA6, 0x00, 0x00, 0x00]);
        assert_eq!(responses[1].data, vec![0xA5, 0x01]);
        assert_eq!(responses[2].data, vec![0x1F]);
    }

    /// The direct-UART tick read puts thirteen servos and the IMU in one aggregate packet. This
    /// pins the parser to the full item count, so merging every device into one packet cannot
    /// break the decode silently.
    #[test]
    fn fast_bulk_status_parses_a_full_servo_and_imu_read() {
        let items: Vec<(u8, u16, u16)> = (1..=13u8)
            .map(|id| (id, 0x80, 8))
            .chain(std::iter::once((16, 0x4C, 21)))
            .collect();

        let mut packet = Vec::new();
        packet.extend_from_slice(&HEADER);
        packet.push(BROADCAST_ID);
        packet.extend_from_slice(&[0, 0]); // length placeholder
        packet.push(0x55);
        for (index, &(id, _, length)) in items.iter().enumerate() {
            packet.push(0); // status error
            packet.push(id);
            packet.extend(std::iter::repeat(0x5A).take(usize::from(length)));
            if index + 1 < items.len() {
                // Internal per-device CRC, consumed rather than verified by the parser.
                packet.extend_from_slice(&[0, 0]);
            }
        }
        let length = packet.len() - 7 + 2;
        packet[5..7].copy_from_slice(&(length as u16).to_le_bytes());
        let crc = update_crc(0, &packet);
        packet.extend_from_slice(&crc.to_le_bytes());

        let responses = parse_fast_bulk_status(&packet, &items).unwrap();
        assert_eq!(responses.len(), items.len());
        assert_eq!(responses[12].id, 13);
        assert_eq!(responses[13].id, 16);
        assert_eq!(responses[13].data.len(), 21);
        assert!(responses.iter().all(|response| response.error == 0));
    }
}
