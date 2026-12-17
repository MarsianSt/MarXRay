use std::ffi::{c_char, CStr};

unsafe fn bytes<'a>(value: *const c_char) -> &'a [u8] {
    if value.is_null() {
        &[]
    } else {
        CStr::from_ptr(value).to_bytes()
    }
}

fn copy_out(value: &[u8], out: *mut u8, capacity: usize) {
    if out.is_null() || capacity == 0 {
        return;
    }
    let count = value.len().min(capacity - 1);
    unsafe {
        std::ptr::copy_nonoverlapping(value.as_ptr(), out, count);
        *out.add(count) = 0;
    }
}

fn error_message(index: u32, count: u32, strings: *const *const c_char) -> Vec<u8> {
    let mut temp = Vec::new();
    temp.push(b'[');
    for i in 0..count as usize {
        let value = unsafe { bytes(*strings.add(i)) };
        let length = value.len().min(1024);
        temp.extend_from_slice(&value[..length]);
        temp.push(b']');
        if i + 1 < count as usize {
            temp.extend_from_slice(b"[\r\n");
        }
    }
    let mut out = format!(
        "buffer overflow: cannot concatenate strings({}):\r\n",
        index
    )
    .into_bytes();
    out.extend_from_slice(&temp);
    out
}

#[no_mangle]
pub unsafe extern "C" fn xr_strconcat_array(
    dest: *mut u8,
    dest_size: usize,
    strings: *const *const c_char,
    count: usize,
) -> i32 {
    let mut empty = [0u8; 0];
    let buffer = if dest.is_null() || dest_size == 0 {
        &mut empty[..]
    } else {
        std::slice::from_raw_parts_mut(dest, dest_size)
    };
    if strings.is_null() {
        if !buffer.is_empty() {
            buffer[0] = 0;
        }
        return -1;
    }
    let mut position = 0usize;
    for index in 0..count {
        for &byte in bytes(*strings.add(index)) {
            if byte == 0 || position == buffer.len() {
                break;
            }
            buffer[position] = byte;
            position += 1;
        }
        if position == buffer.len() {
            return index as i32;
        }
    }
    if position < buffer.len() {
        buffer[position] = 0;
    }
    -1
}

#[no_mangle]
pub unsafe extern "C" fn xr_strconcat_measure(
    strings: *const *const c_char,
    count: usize,
    overrun: *mut u32,
) -> usize {
    if !overrun.is_null() {
        *overrun = u32::MAX;
    }
    if strings.is_null() {
        return 0;
    }
    let mut total = 0usize;
    for index in 0..count {
        total += bytes(*strings.add(index)).len();
        if total > 512 * 1024 {
            if !overrun.is_null() {
                *overrun = index as u32;
            }
            return total;
        }
    }
    total
}

#[no_mangle]
pub unsafe extern "C" fn xr_strconcat_overflow(
    dest: *mut u8,
    dest_size: usize,
    s1: *const c_char,
    s2: *const c_char,
    s3: *const c_char,
    s4: *const c_char,
    s5: *const c_char,
    s6: *const c_char,
    count: u32,
) -> i32 {
    let strings = [s1, s2, s3, s4, s5, s6];
    let count = (count as usize).min(strings.len());
    xr_strconcat_array(dest, dest_size, strings.as_ptr(), count)
}

#[no_mangle]
pub unsafe extern "C" fn xr_strconcat_error_message(
    index: u32,
    count: u32,
    strings: *const *const c_char,
    out: *mut u8,
    capacity: usize,
) -> usize {
    let message = error_message(index, count, strings);
    copy_out(&message, out, capacity);
    message.len()
}
pub fn concat(dest: &mut [u8], parts: &[&[u8]]) -> i32 {
    let mut position = 0;
    for (index, part) in parts.iter().enumerate() {
        for &byte in *part {
            if byte == 0 || position == dest.len() {
                break;
            }
            dest[position] = byte;
            position += 1;
        }
        if position == dest.len() {
            return index as i32;
        }
    }
    if position < dest.len() {
        dest[position] = 0;
    }
    -1
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn concatenates_parts() {
        let mut out = [0u8; 16];
        let parts: [&[u8]; 2] = [b"foo", b"bar"];
        assert_eq!(concat(&mut out, &parts), -1);
        assert_eq!(&out[..7], b"foobar\0");
    }

    #[test]
    fn reports_part_that_fills_buffer() {
        let mut out = [0u8; 5];
        let parts: [&[u8]; 2] = [b"abc", b"def"];
        assert_eq!(concat(&mut out, &parts), 1);
        assert_eq!(&out, b"abcde");
    }

    #[test]
    fn exact_fill_is_an_overflow() {
        let mut out = [0u8; 5];
        let parts: [&[u8]; 2] = [b"ab", b"cde"];
        assert_eq!(concat(&mut out, &parts), 1);
    }

    #[test]
    fn stops_at_embedded_nul() {
        let mut out = [0u8; 8];
        let parts: [&[u8]; 2] = [b"ab\0cd", b"ef"];
        assert_eq!(concat(&mut out, &parts), -1);
        assert_eq!(&out[..5], b"abef\0");
    }

    #[test]
    fn empty_buffer_overflows_on_first_part() {
        let mut out = [0u8; 0];
        let parts: [&[u8]; 2] = [b"a", b"b"];
        assert_eq!(concat(&mut out, &parts), 0);
    }

    #[test]
    fn array_concatenation_uses_pointer_list() {
        use std::ffi::CString;
        let first = CString::new("abc").unwrap();
        let second = CString::new("def").unwrap();
        let strings = [first.as_ptr(), second.as_ptr()];
        let mut out = [0u8; 7];
        let result = unsafe {
            xr_strconcat_array(out.as_mut_ptr(), out.len(), strings.as_ptr(), strings.len())
        };
        assert_eq!(result, -1);
        assert_eq!(&out, b"abcdef\0");
    }

    #[test]
    fn array_concatenation_reports_overflow_part() {
        use std::ffi::CString;
        let first = CString::new("abc").unwrap();
        let second = CString::new("def").unwrap();
        let strings = [first.as_ptr(), second.as_ptr()];
        let mut out = [0u8; 5];
        let result = unsafe {
            xr_strconcat_array(out.as_mut_ptr(), out.len(), strings.as_ptr(), strings.len())
        };
        assert_eq!(result, 1);
        assert_eq!(&out, b"abcde");
    }

    #[test]
    fn measure_returns_total_and_first_overrun() {
        use std::ffi::CString;
        let first = CString::new("abc").unwrap();
        let second = CString::new("def").unwrap();
        let strings = [first.as_ptr(), second.as_ptr()];
        let mut overrun = 0u32;
        let total = unsafe { xr_strconcat_measure(strings.as_ptr(), strings.len(), &mut overrun) };
        assert_eq!(total, 6);
        assert_eq!(overrun, u32::MAX);
    }
}
