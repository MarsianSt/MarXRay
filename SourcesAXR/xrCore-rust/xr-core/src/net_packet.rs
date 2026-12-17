use crate::compressed_normal;

pub const PACKET_SIZE: usize = 16 * 1024;

const EPS_S: f32 = 1e-6;
const PI_MUL_2: f32 = std::f32::consts::PI * 2.0;

#[repr(C, packed)]
pub struct XrNetPacket {
    pub inistream: *mut std::ffi::c_void,
    pub data: [u8; PACKET_SIZE],
    pub count: u32,
    pub r_pos: u32,
    pub time_receive: u32,
    pub w_allow: bool,
}

unsafe fn data_ptr(packet: *mut XrNetPacket) -> *mut u8 {
    std::ptr::addr_of_mut!((*packet).data) as *mut u8
}

unsafe fn packet_count(packet: *mut XrNetPacket) -> u32 {
    std::ptr::addr_of!((*packet).count).read_unaligned()
}

unsafe fn set_packet_count(packet: *mut XrNetPacket, count: u32) {
    std::ptr::addr_of_mut!((*packet).count).write_unaligned(count);
}

unsafe fn packet_r_pos(packet: *mut XrNetPacket) -> u32 {
    std::ptr::addr_of!((*packet).r_pos).read_unaligned()
}

unsafe fn set_packet_r_pos(packet: *mut XrNetPacket, pos: u32) {
    std::ptr::addr_of_mut!((*packet).r_pos).write_unaligned(pos);
}

unsafe fn packet_time_receive(packet: *mut XrNetPacket) -> u32 {
    std::ptr::addr_of!((*packet).time_receive).read_unaligned()
}

unsafe fn write_bytes(packet: *mut XrNetPacket, source: *const u8, len: usize) {
    if source.is_null() || len == 0 {
        return;
    }
    let pos = packet_count(packet) as usize;
    let Some(end) = pos.checked_add(len) else {
        return;
    };
    if end >= PACKET_SIZE {
        return;
    }
    std::ptr::copy_nonoverlapping(source, data_ptr(packet).add(pos), len);
    set_packet_count(packet, end as u32);
}

unsafe fn read_bytes(packet: *mut XrNetPacket, len: usize) -> Option<*const u8> {
    let pos = packet_r_pos(packet) as usize;
    let end = pos.checked_add(len)?;
    if end > packet_count(packet) as usize {
        return None;
    }
    set_packet_r_pos(packet, end as u32);
    Some(data_ptr(packet).add(pos))
}

unsafe fn write_u8_at(packet: *mut XrNetPacket, pos: usize, value: u8) {
    *data_ptr(packet).add(pos) = value;
}

pub unsafe fn init(packet: *mut XrNetPacket) {
    set_packet_count(packet, 0);
    set_packet_r_pos(packet, 0);
    std::ptr::addr_of_mut!((*packet).time_receive).write_unaligned(0);
    std::ptr::addr_of_mut!((*packet).w_allow).write_unaligned(true);
}

pub unsafe fn construct(packet: *mut XrNetPacket, source: *const u8, size: u32) {
    let size = (size as usize).min(PACKET_SIZE);
    if !source.is_null() && size > 0 {
        std::ptr::copy_nonoverlapping(source, data_ptr(packet), size);
    }
    set_packet_count(packet, size as u32);
}

pub unsafe fn write_start(packet: *mut XrNetPacket) {
    set_packet_count(packet, 0);
}

pub unsafe fn w_begin(packet: *mut XrNetPacket, packet_type: u16) {
    set_packet_count(packet, 0);
    w_u16(packet, packet_type);
}

pub unsafe fn write(packet: *mut XrNetPacket, source: *const u8, len: u32) {
    write_bytes(packet, source, len as usize);
}

pub unsafe fn w_seek(packet: *mut XrNetPacket, pos: u32, source: *const u8, len: u32) {
    if source.is_null() || len == 0 {
        return;
    }
    let pos = pos as usize;
    let len = len as usize;
    let Some(end) = pos.checked_add(len) else {
        return;
    };
    if end > packet_count(packet) as usize {
        return;
    }
    std::ptr::copy_nonoverlapping(source, data_ptr(packet).add(pos), len);
}

pub unsafe fn w_tell(packet: *mut XrNetPacket) -> u32 {
    packet_count(packet)
}

pub unsafe fn w_float(packet: *mut XrNetPacket, value: f32) {
    write_bytes(packet, value.to_ne_bytes().as_ptr(), 4);
}

pub unsafe fn w_vec3(packet: *mut XrNetPacket, value: *const f32) {
    write_bytes(packet, value.cast::<u8>(), 12);
}

pub unsafe fn w_vec4(packet: *mut XrNetPacket, value: *const f32) {
    write_bytes(packet, value.cast::<u8>(), 16);
}

pub unsafe fn w_u64(packet: *mut XrNetPacket, value: u64) {
    write_bytes(packet, value.to_ne_bytes().as_ptr(), 8);
}

pub unsafe fn w_s64(packet: *mut XrNetPacket, value: i64) {
    write_bytes(packet, value.to_ne_bytes().as_ptr(), 8);
}

pub unsafe fn w_u32(packet: *mut XrNetPacket, value: u32) {
    write_bytes(packet, value.to_ne_bytes().as_ptr(), 4);
}

pub unsafe fn w_s32(packet: *mut XrNetPacket, value: i32) {
    write_bytes(packet, value.to_ne_bytes().as_ptr(), 4);
}

pub unsafe fn w_u16(packet: *mut XrNetPacket, value: u16) {
    write_bytes(packet, value.to_ne_bytes().as_ptr(), 2);
}

pub unsafe fn w_s16(packet: *mut XrNetPacket, value: i16) {
    write_bytes(packet, value.to_ne_bytes().as_ptr(), 2);
}

pub unsafe fn w_u8(packet: *mut XrNetPacket, value: u8) {
    write_bytes(packet, &value, 1);
}

pub unsafe fn w_s8(packet: *mut XrNetPacket, value: i8) {
    write_bytes(packet, &value as *const i8 as *const u8, 1);
}

pub unsafe fn w_float_q16(packet: *mut XrNetPacket, value: f32, min: f32, max: f32) {
    let q = (value - min) / (max - min);
    let q = (q * 65535.0 + 0.5).floor().clamp(0.0, 65535.0) as u16;
    w_u16(packet, q);
}

pub unsafe fn w_float_q8(packet: *mut XrNetPacket, value: f32, min: f32, max: f32) {
    let q = (value - min) / (max - min);
    let q = (q * 255.0 + 0.5).floor().clamp(0.0, 255.0) as u8;
    w_u8(packet, q);
}

pub fn angle_normalize(value: f32) -> f32 {
    if (0.0..=PI_MUL_2).contains(&value) {
        return value;
    }
    let div = value / PI_MUL_2;
    let round = if div > 0.0 { div.floor() } else { div.ceil() };
    let frac = div - round;
    let frac = if frac < 0.0 { frac + 1.0 } else { frac };
    frac * PI_MUL_2
}

pub unsafe fn w_angle16(packet: *mut XrNetPacket, value: f32) {
    w_float_q16(packet, angle_normalize(value), 0.0, PI_MUL_2);
}

pub unsafe fn w_angle8(packet: *mut XrNetPacket, value: f32) {
    w_float_q8(packet, angle_normalize(value), 0.0, PI_MUL_2);
}

pub unsafe fn w_dir(packet: *mut XrNetPacket, value: *const f32) {
    let direction = std::slice::from_raw_parts(value, 3);
    let packed = compressed_normal::compress(direction[0], direction[1], direction[2]);
    w_u16(packet, packed);
}

pub unsafe fn w_sdir(packet: *mut XrNetPacket, value: *const f32) {
    let direction = std::slice::from_raw_parts(value, 3);
    let magnitude =
        (direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2])
            .sqrt();
    let (x, y, z, scale) = if magnitude > EPS_S {
        (
            direction[0] / magnitude,
            direction[1] / magnitude,
            direction[2] / magnitude,
            magnitude,
        )
    } else {
        (0.0, 0.0, 1.0, 0.0)
    };
    w_u16(packet, compressed_normal::compress(x, y, z));
    w_float(packet, scale);
}

pub unsafe fn w_stringz(packet: *mut XrNetPacket, value: *const u8) {
    if value.is_null() {
        w_u8(packet, 0);
        return;
    }
    let mut len = 0usize;
    while *value.add(len) != 0 {
        len += 1;
    }
    write_bytes(packet, value, len + 1);
}

pub unsafe fn w_matrix(packet: *mut XrNetPacket, matrix: *const f32) {
    for offset in [0usize, 4, 8, 12] {
        write_bytes(packet, matrix.add(offset).cast::<u8>(), 12);
    }
}

pub unsafe fn w_client_id(packet: *mut XrNetPacket, value: u32) {
    w_u32(packet, value);
}

pub unsafe fn w_chunk_open8(packet: *mut XrNetPacket, position: *mut u32) {
    if !position.is_null() {
        *position = w_tell(packet);
    }
    w_u8(packet, 0);
}

pub unsafe fn w_chunk_close8(packet: *mut XrNetPacket, position: u32) {
    let size = w_tell(packet).saturating_sub(position).saturating_sub(1);
    if (position as usize) < packet_count(packet) as usize && size < 256 {
        write_u8_at(packet, position as usize, size as u8);
    }
}

pub unsafe fn w_chunk_open16(packet: *mut XrNetPacket, position: *mut u32) {
    if !position.is_null() {
        *position = w_tell(packet);
    }
    w_u16(packet, 0);
}

pub unsafe fn w_chunk_close16(packet: *mut XrNetPacket, position: u32) {
    let size = w_tell(packet).saturating_sub(position).saturating_sub(2);
    if position as usize + 1 < packet_count(packet) as usize && size < 65536 {
        let bytes = (size as u16).to_ne_bytes();
        let data = data_ptr(packet);
        *data.add(position as usize) = bytes[0];
        *data.add(position as usize + 1) = bytes[1];
    }
}

pub unsafe fn read_start(packet: *mut XrNetPacket) {
    set_packet_r_pos(packet, 0);
}

pub unsafe fn r_begin(packet: *mut XrNetPacket, packet_type: *mut u16) -> u32 {
    set_packet_r_pos(packet, 0);
    let value = r_u16(packet);
    if !packet_type.is_null() {
        *packet_type = value;
    }
    packet_time_receive(packet)
}

pub unsafe fn r_seek(packet: *mut XrNetPacket, pos: u32) {
    if pos <= packet_count(packet) {
        set_packet_r_pos(packet, pos);
    }
}

pub unsafe fn r_tell(packet: *mut XrNetPacket) -> u32 {
    packet_r_pos(packet)
}

pub unsafe fn r_eof(packet: *mut XrNetPacket) -> bool {
    packet_r_pos(packet) >= packet_count(packet)
}

pub unsafe fn r_elapsed(packet: *mut XrNetPacket) -> u32 {
    packet_count(packet).saturating_sub(packet_r_pos(packet))
}

pub unsafe fn r_advance(packet: *mut XrNetPacket, size: u32) {
    let pos = packet_r_pos(packet).saturating_add(size);
    set_packet_r_pos(packet, pos.min(packet_count(packet)));
}

pub unsafe fn read(packet: *mut XrNetPacket, destination: *mut u8, len: u32) {
    if destination.is_null() {
        return;
    }
    match read_bytes(packet, len as usize) {
        Some(source) => std::ptr::copy_nonoverlapping(source, destination, len as usize),
        None => std::ptr::write_bytes(destination, 0, len as usize),
    }
}

unsafe fn read_array<const N: usize>(packet: *mut XrNetPacket) -> Option<[u8; N]> {
    let source = read_bytes(packet, N)?;
    let mut result = [0u8; N];
    std::ptr::copy_nonoverlapping(source, result.as_mut_ptr(), N);
    Some(result)
}

pub unsafe fn r_float(packet: *mut XrNetPacket) -> f32 {
    read_array::<4>(packet)
        .map(f32::from_ne_bytes)
        .unwrap_or(0.0)
}

pub unsafe fn r_vec3(packet: *mut XrNetPacket, value: *mut f32) {
    if value.is_null() {
        return;
    }
    match read_bytes(packet, 12) {
        Some(source) => std::ptr::copy_nonoverlapping(source, value.cast::<u8>(), 12),
        None => std::ptr::write_bytes(value, 0, 3),
    }
}

pub unsafe fn r_vec4(packet: *mut XrNetPacket, value: *mut f32) {
    if value.is_null() {
        return;
    }
    match read_bytes(packet, 16) {
        Some(source) => std::ptr::copy_nonoverlapping(source, value.cast::<u8>(), 16),
        None => std::ptr::write_bytes(value, 0, 4),
    }
}

pub unsafe fn r_u64(packet: *mut XrNetPacket) -> u64 {
    read_array::<8>(packet).map(u64::from_ne_bytes).unwrap_or(0)
}

pub unsafe fn r_s64(packet: *mut XrNetPacket) -> i64 {
    read_array::<8>(packet).map(i64::from_ne_bytes).unwrap_or(0)
}

pub unsafe fn r_u32(packet: *mut XrNetPacket) -> u32 {
    read_array::<4>(packet).map(u32::from_ne_bytes).unwrap_or(0)
}

pub unsafe fn r_s32(packet: *mut XrNetPacket) -> i32 {
    read_array::<4>(packet).map(i32::from_ne_bytes).unwrap_or(0)
}

pub unsafe fn r_u16(packet: *mut XrNetPacket) -> u16 {
    read_array::<2>(packet).map(u16::from_ne_bytes).unwrap_or(0)
}

pub unsafe fn r_s16(packet: *mut XrNetPacket) -> i16 {
    read_array::<2>(packet).map(i16::from_ne_bytes).unwrap_or(0)
}

pub unsafe fn r_u8(packet: *mut XrNetPacket) -> u8 {
    read_array::<1>(packet).map(|bytes| bytes[0]).unwrap_or(0)
}

pub unsafe fn r_s8(packet: *mut XrNetPacket) -> i8 {
    read_array::<1>(packet)
        .map(|bytes| i8::from_ne_bytes(bytes))
        .unwrap_or(0)
}

pub unsafe fn r_float_q16(packet: *mut XrNetPacket, min: f32, max: f32) -> f32 {
    crate::net::decode_q16(r_u16(packet), min, max)
}

pub unsafe fn r_float_q8(packet: *mut XrNetPacket, min: f32, max: f32) -> f32 {
    crate::net::decode_q8(r_u8(packet), min, max)
}

pub unsafe fn r_angle16(packet: *mut XrNetPacket) -> f32 {
    r_float_q16(packet, 0.0, PI_MUL_2)
}

pub unsafe fn r_angle8(packet: *mut XrNetPacket) -> f32 {
    r_float_q8(packet, 0.0, PI_MUL_2)
}

pub unsafe fn r_dir(packet: *mut XrNetPacket, value: *mut f32) {
    if value.is_null() {
        return;
    }
    let packed = r_u16(packet);
    let (x, y, z) = compressed_normal::decompress(packed);
    *value = x;
    *value.add(1) = y;
    *value.add(2) = z;
}

pub unsafe fn r_sdir(packet: *mut XrNetPacket, value: *mut f32) {
    if value.is_null() {
        return;
    }
    let packed = r_u16(packet);
    let scale = r_float(packet);
    let (x, y, z) = compressed_normal::decompress(packed);
    *value = x * scale;
    *value.add(1) = y * scale;
    *value.add(2) = z * scale;
}

unsafe fn stringz_length(packet: *mut XrNetPacket) -> usize {
    let pos = packet_r_pos(packet) as usize;
    let count = packet_count(packet) as usize;
    if pos >= count {
        return 0;
    }
    let data = data_ptr(packet);
    let mut len = 0usize;
    while pos + len < count && *data.add(pos + len) != 0 {
        len += 1;
    }
    len
}

pub unsafe fn r_stringz_buf(packet: *mut XrNetPacket, destination: *mut u8) {
    if destination.is_null() {
        return;
    }
    let len = stringz_length(packet);
    let source = data_ptr(packet).add(packet_r_pos(packet) as usize);
    std::ptr::copy_nonoverlapping(source, destination, len);
    *destination.add(len) = 0;
    r_advance(packet, (len + 1) as u32);
}

static EMPTY_STRING: [u8; 1] = [0];

pub unsafe fn r_stringz_view(packet: *mut XrNetPacket) -> *const u8 {
    let len = stringz_length(packet);
    let pos = packet_r_pos(packet) as usize;
    let source = if len > 0 {
        data_ptr(packet).add(pos)
    } else {
        EMPTY_STRING.as_ptr()
    };
    r_advance(packet, (len + 1) as u32);
    source
}

pub unsafe fn skip_stringz(packet: *mut XrNetPacket) {
    let len = stringz_length(packet);
    r_advance(packet, (len + 1) as u32);
}

pub unsafe fn r_stringz_s(packet: *mut XrNetPacket, destination: *mut u8, size: u32) {
    if destination.is_null() || size == 0 {
        skip_stringz(packet);
        return;
    }
    let len = stringz_length(packet);
    let copy_len = len.min(size as usize - 1);
    let source = data_ptr(packet).add(packet_r_pos(packet) as usize);
    std::ptr::copy_nonoverlapping(source, destination, copy_len);
    *destination.add(copy_len) = 0;
    r_advance(packet, (len + 1) as u32);
}

pub unsafe fn r_matrix(packet: *mut XrNetPacket, matrix: *mut f32) {
    if matrix.is_null() {
        return;
    }
    for offset in [0usize, 4, 8, 12] {
        match read_bytes(packet, 12) {
            Some(source) => {
                std::ptr::copy_nonoverlapping(source, matrix.add(offset).cast::<u8>(), 12)
            }
            None => std::ptr::write_bytes(matrix.add(offset), 0, 3),
        }
    }
    *matrix.add(3) = 0.0;
    *matrix.add(7) = 0.0;
    *matrix.add(11) = 0.0;
    *matrix.add(15) = 1.0;
}

pub unsafe fn r_client_id(packet: *mut XrNetPacket, value: *mut u32) {
    if !value.is_null() {
        *value = r_u32(packet);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn packet() -> Box<XrNetPacket> {
        let mut packet: Box<XrNetPacket> = Box::new(unsafe { std::mem::zeroed() });
        unsafe { init(&mut *packet) };
        packet
    }

    #[test]
    fn packet_layout_matches_cpp() {
        assert_eq!(std::mem::size_of::<XrNetPacket>(), 16405);
    }

    #[test]
    fn summary_tests() {
        let mut packet = packet();
        unsafe {
            w_begin(&mut *packet, 0x1234);
            w_u8(&mut *packet, 0xab);
            w_u16(&mut *packet, 0x1234);
            w_u32(&mut *packet, 0x12345678);
            w_float(&mut *packet, 1.5);
            assert_eq!(w_tell(&mut *packet), 13);
            let mut packet_type = 0;
            r_begin(&mut *packet, &mut packet_type);
            assert_eq!(packet_type, 0x1234);
            assert_eq!(r_u8(&mut *packet), 0xab);
            assert_eq!(r_u16(&mut *packet), 0x1234);
            assert_eq!(r_u32(&mut *packet), 0x12345678);
            assert_eq!(r_float(&mut *packet), 1.5);
            assert!(r_eof(&mut *packet));
        }
    }

    #[test]
    fn string_and_vector_roundtrip() {
        let mut packet = packet();
        unsafe {
            let text = b"hello\0";
            w_stringz(&mut *packet, text.as_ptr());
            let position = w_tell(&mut *packet);
            w_vec3(&mut *packet, [1.0f32, 2.0, 3.0].as_ptr());
            assert_eq!(w_tell(&mut *packet) - position, 12);
            let mut out = [0u8; 6];
            r_stringz_buf(&mut *packet, out.as_mut_ptr());
            assert_eq!(&out, text);
            let mut vector = [0.0f32; 3];
            r_vec3(&mut *packet, vector.as_mut_ptr());
            assert_eq!(vector, [1.0, 2.0, 3.0]);
        }
    }

    #[test]
    fn q16_and_q8_roundtrip() {
        let mut packet = packet();
        unsafe {
            w_float_q16(&mut *packet, 0.5, -1.0, 1.0);
            assert!((r_float_q16(&mut *packet, -1.0, 1.0) - 0.5).abs() < 1e-4);
            w_float_q8(&mut *packet, 0.5, 0.0, 1.0);
            assert!((r_float_q8(&mut *packet, 0.0, 1.0) - 0.5).abs() < 0.01);
        }
    }
}
