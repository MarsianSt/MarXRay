pub fn to_text(id: u64, out: &mut [u8]) {
    let len = out.len().min(8);
    for (index, slot) in out[..len].iter_mut().enumerate() {
        *slot = (id >> (56 - index * 8)) as u8;
    }
    if out.len() > 8 {
        out[8] = 0;
    }
}

pub fn from_text(text: &[u8]) -> u64 {
    let mut bytes = [b' '; 8];
    let len = text.len().min(8);
    bytes[..len].copy_from_slice(&text[..len]);
    bytes
        .iter()
        .fold(0u64, |value, &byte| (value << 8) | u64::from(byte))
}

#[no_mangle]
pub unsafe extern "C" fn xr_clsid_to_text(id: u64, out: *mut u8, out_len: usize) {
    if out.is_null() || out_len == 0 {
        return;
    }
    to_text(id, std::slice::from_raw_parts_mut(out, out_len));
}

#[no_mangle]
pub unsafe extern "C" fn xr_clsid_from_text(text: *const u8, len: usize) -> u64 {
    if text.is_null() {
        return from_text(&[]);
    }
    from_text(std::slice::from_raw_parts(text, len))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn writes_low_eight_bytes_big_endian() {
        let mut out = [0u8; 9];
        to_text(0x0102_0304_0506_0708, &mut out);
        assert_eq!(&out[..8], &[1, 2, 3, 4, 5, 6, 7, 8]);
        assert_eq!(out[8], 0);
    }

    #[test]
    fn round_trips_text() {
        let text = b"OBJECT  ";
        let id = from_text(text);
        let mut out = [0u8; 9];
        to_text(id, &mut out);
        assert_eq!(&out[..8], text);
    }

    #[test]
    fn pads_short_text_with_spaces() {
        assert_eq!(from_text(b"ABC"), from_text(b"ABC     "));
        let mut out = [0u8; 9];
        to_text(from_text(b"ABC"), &mut out);
        assert_eq!(&out[..8], b"ABC     ");
    }

    #[test]
    fn truncates_long_text() {
        assert_eq!(from_text(b"ABCDEFGHI"), from_text(b"ABCDEFGH"));
    }
}
