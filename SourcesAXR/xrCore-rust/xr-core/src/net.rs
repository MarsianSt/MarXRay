use crate::compressed_normal;

#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct NetVector {
    pub x: f32,
    pub y: f32,
    pub z: f32,
}

fn read_u16(data: &[u8], pos: usize) -> Option<u16> {
    let bytes = data.get(pos..pos + 2)?;
    Some(u16::from_le_bytes([bytes[0], bytes[1]]))
}

fn read_u8(data: &[u8], pos: usize) -> Option<u8> {
    data.get(pos).copied()
}

fn read_f32(data: &[u8], pos: usize) -> Option<f32> {
    let bytes = data.get(pos..pos + 4)?;
    Some(f32::from_le_bytes([bytes[0], bytes[1], bytes[2], bytes[3]]))
}

pub fn decode_q16(value: u16, min: f32, max: f32) -> f32 {
    (value as f32 * (max - min)) / 65535.0 + min
}

pub fn decode_q8(value: u8, min: f32, max: f32) -> f32 {
    (value as f32 / 255.0001) * (max - min) + min
}

pub fn read_q16(data: &[u8], pos: u32, min: f32, max: f32) -> f32 {
    read_u16(data, pos as usize)
        .map(|value| decode_q16(value, min, max))
        .unwrap_or(min)
}

pub fn read_q8(data: &[u8], pos: u32, min: f32, max: f32) -> f32 {
    read_u8(data, pos as usize)
        .map(|value| decode_q8(value, min, max))
        .unwrap_or(min)
}

pub fn read_dir(data: &[u8], pos: u32) -> NetVector {
    match read_u16(data, pos as usize) {
        Some(packed) => {
            let (x, y, z) = compressed_normal::decompress(packed);
            NetVector { x, y, z }
        }
        None => NetVector::default(),
    }
}

pub fn read_sdir(data: &[u8], pos: u32) -> NetVector {
    let Some(packed) = read_u16(data, pos as usize) else {
        return NetVector::default();
    };
    let Some(scale) = read_f32(data, pos as usize + 2) else {
        return NetVector::default();
    };
    let (x, y, z) = compressed_normal::decompress(packed);
    NetVector {
        x: x * scale,
        y: y * scale,
        z: z * scale,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn q16_decodes_limits() {
        assert_eq!(decode_q16(0, -2.0, 2.0), -2.0);
        assert!((decode_q16(65535, -2.0, 2.0) - 2.0).abs() < 1e-6);
    }

    #[test]
    fn q8_decodes_limits() {
        assert_eq!(decode_q8(0, 0.0, 1.0), 0.0);
        assert!((decode_q8(255, 0.0, 1.0) - 1.0).abs() < 1e-6);
    }

    #[test]
    fn quantized_values_are_read_from_packet_bytes() {
        let mut data = 32768u16.to_le_bytes().to_vec();
        data.push(128);
        let q16 = read_q16(&data, 0, -1.0, 1.0);
        assert!(q16.abs() < 1e-3);
        let q8 = read_q8(&data, 2, 0.0, 1.0);
        assert!((q8 - 0.50196).abs() < 1e-3);
    }

    #[test]
    fn directions_are_read_from_packet_bytes() {
        let packed = compressed_normal::compress(1.0, 0.0, 0.0);
        let mut data = packed.to_le_bytes().to_vec();
        data.extend_from_slice(&0.5f32.to_le_bytes());
        let direction = read_dir(&data, 0);
        assert!(direction.x > 0.99);
        assert!(direction.y.abs() < 1e-4);
        assert!(direction.z.abs() < 1e-4);
        let scaled = read_sdir(&data, 0);
        assert!(scaled.x > 0.49);
    }
}
