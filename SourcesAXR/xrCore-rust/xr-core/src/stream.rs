fn is_term(byte: u8) -> bool {
    byte == b'\r' || byte == b'\n'
}

pub fn advance_term_string(data: &[u8], pos: &mut usize) -> u32 {
    let mut size = 0u32;
    while *pos < data.len() {
        *pos += 1;
        size += 1;
        if *pos < data.len() && is_term(data[*pos]) {
            while *pos < data.len() && is_term(data[*pos]) {
                *pos += 1;
            }
            break;
        }
    }
    size
}

pub fn read_string(data: &[u8], pos: &mut usize, dest: &mut [u8]) -> Option<u32> {
    let start = *pos;
    let size = advance_term_string(data, pos);
    let needed = size as usize + 1;
    if needed >= dest.len() {
        return None;
    }
    let end = start.saturating_add(size as usize).min(data.len());
    let count = end.saturating_sub(start);
    dest[..count].copy_from_slice(&data[start..end]);
    dest[count] = 0;
    Some(size)
}

pub fn skip_string_z(data: &[u8], pos: &mut usize) {
    while *pos < data.len() && data[*pos] != 0 {
        *pos += 1;
    }
    *pos += 1;
}

pub fn grow_writer_buffer(
    data: &mut *mut u8,
    mem_size: &mut u32,
    position: u32,
    count: u32,
) -> bool {
    let needed = match position.checked_add(count) {
        Some(value) => value,
        None => return false,
    };
    if needed <= *mem_size {
        return true;
    }

    let mut new_size = (*mem_size).max(128);
    while new_size <= needed {
        new_size = match new_size.checked_mul(2) {
            Some(value) => value,
            None => return false,
        };
    }

    let new_data = unsafe {
        if (*data).is_null() {
            crate::alloc::xr_alloc_malloc(new_size as usize) as *mut u8
        } else {
            crate::alloc::xr_alloc_realloc(*data as *mut _, new_size as usize) as *mut u8
        }
    };
    if new_data.is_null() {
        return false;
    }
    *data = new_data;
    *mem_size = new_size;
    true
}

#[no_mangle]
pub unsafe extern "C" fn xr_mem_writer_grow(
    data: *mut *mut u8,
    mem_size: *mut u32,
    position: u32,
    count: u32,
) -> i32 {
    if data.is_null() || mem_size.is_null() {
        return 0;
    }
    i32::from(grow_writer_buffer(
        &mut *data,
        &mut *mem_size,
        position,
        count,
    ))
}

#[no_mangle]
pub unsafe extern "C" fn xr_reader_advance_term_string(
    data: *const u8,
    size: usize,
    pos: *mut i32,
) -> u32 {
    if pos.is_null() {
        return 0;
    }
    let data = if data.is_null() {
        &[]
    } else {
        std::slice::from_raw_parts(data, size)
    };
    let mut offset = (*pos).max(0) as usize;
    let result = advance_term_string(data, &mut offset);
    *pos = offset as i32;
    result
}

#[no_mangle]
pub unsafe extern "C" fn xr_reader_read_string(
    data: *const u8,
    size: usize,
    pos: *mut i32,
    dest: *mut u8,
    capacity: usize,
) -> i32 {
    if pos.is_null() || dest.is_null() || capacity == 0 {
        return -1;
    }
    let data = if data.is_null() {
        &[]
    } else {
        std::slice::from_raw_parts(data, size)
    };
    let mut offset = (*pos).max(0) as usize;
    let dest = std::slice::from_raw_parts_mut(dest, capacity);
    let result = read_string(data, &mut offset, dest);
    *pos = offset as i32;
    match result {
        Some(value) => value as i32,
        None => -1,
    }
}

pub fn read_string_z(data: &[u8], pos: &mut usize, dest: &mut [u8]) -> Option<u32> {
    let start = *pos;
    let end = start + data.get(start..)?.iter().position(|&byte| byte == 0)?;
    let size = end - start;
    if size + 1 > dest.len() {
        return None;
    }
    dest[..size].copy_from_slice(&data[start..end]);
    dest[size] = 0;
    *pos = end + 1;
    Some(size as u32)
}

#[no_mangle]
pub unsafe extern "C" fn xr_reader_read_string_z(
    data: *const u8,
    size: usize,
    pos: *mut i32,
    dest: *mut u8,
    capacity: usize,
) -> i32 {
    if pos.is_null() || dest.is_null() || capacity == 0 {
        return -1;
    }
    let data = if data.is_null() {
        &[]
    } else {
        std::slice::from_raw_parts(data, size)
    };
    let mut offset = (*pos).max(0) as usize;
    let dest = std::slice::from_raw_parts_mut(dest, capacity);
    match read_string_z(data, &mut offset, dest) {
        Some(value) => {
            *pos = offset as i32;
            value as i32
        }
        None => -1,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_reader_read_string_view(
    data: *const u8,
    size: usize,
    pos: *mut i32,
    out_data: *mut *const u8,
    out_len: *mut u32,
) -> i32 {
    if pos.is_null() || out_data.is_null() || out_len.is_null() {
        return -1;
    }
    let data = if data.is_null() {
        &[]
    } else {
        std::slice::from_raw_parts(data, size)
    };
    let mut offset = (*pos).max(0) as usize;
    if offset > data.len() {
        return -1;
    }
    let start = offset;
    let count = advance_term_string(data, &mut offset);
    *out_data = if count == 0 {
        std::ptr::null()
    } else {
        data.as_ptr().add(start)
    };
    *out_len = count;
    *pos = offset as i32;
    1
}

#[no_mangle]
pub unsafe extern "C" fn xr_reader_read_string_z_view(
    data: *const u8,
    size: usize,
    pos: *mut i32,
    out_data: *mut *const u8,
    out_len: *mut u32,
) -> i32 {
    if pos.is_null() || out_data.is_null() || out_len.is_null() {
        return -1;
    }
    let data = if data.is_null() {
        &[]
    } else {
        std::slice::from_raw_parts(data, size)
    };
    let offset = (*pos).max(0) as usize;
    if offset >= data.len() {
        return -1;
    }
    let Some(length) = data[offset..].iter().position(|&byte| byte == 0) else {
        return -1;
    };
    *out_data = data.as_ptr().add(offset);
    *out_len = length as u32;
    *pos = (offset + length + 1) as i32;
    1
}

#[no_mangle]
pub unsafe extern "C" fn xr_reader_skip_string_z(data: *const u8, size: usize, pos: *mut i32) {
    if pos.is_null() {
        return;
    }
    let data = if data.is_null() {
        &[]
    } else {
        std::slice::from_raw_parts(data, size)
    };
    let mut offset = (*pos).max(0) as usize;
    skip_string_z(data, &mut offset);
    *pos = offset as i32;
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn advance_term_string_matches_reader_semantics() {
        let data = b"abc\r\nnext\r\n";
        let mut pos = 0usize;
        assert_eq!(advance_term_string(data, &mut pos), 3);
        assert_eq!(pos, 5);
        assert_eq!(advance_term_string(data, &mut pos), 4);
        assert_eq!(pos, 11);

        let mut pos = 0usize;
        assert_eq!(advance_term_string(b"\r\n", &mut pos), 1);
        assert_eq!(pos, 2);

        let mut pos = 0usize;
        assert_eq!(advance_term_string(b"abc", &mut pos), 3);
        assert_eq!(pos, 3);
    }

    #[test]
    fn read_string_copies_without_terminator() {
        let data = b"abc\r\nnext";
        let mut pos = 0usize;
        let mut dest = [0u8; 8];
        assert_eq!(read_string(data, &mut pos, &mut dest), Some(3));
        assert_eq!(&dest[..4], b"abc\0");
        assert_eq!(pos, 5);
        assert_eq!(read_string(data, &mut pos, &mut dest), Some(4));
        assert_eq!(&dest[..5], b"next\0");
    }

    #[test]
    fn read_string_rejects_short_destination() {
        let data = b"abc\r\n";
        let mut pos = 0usize;
        let mut dest = [0u8; 3];
        assert_eq!(read_string(data, &mut pos, &mut dest), None);
        assert_eq!(pos, 5);
    }

    #[test]
    fn string_views_return_stable_ranges_and_advance() {
        let data = b"abc\r\nrest";
        let mut pos = 0i32;
        let mut ptr = std::ptr::null();
        let mut len = 0u32;
        let result = unsafe {
            xr_reader_read_string_view(data.as_ptr(), data.len(), &mut pos, &mut ptr, &mut len)
        };
        assert_eq!(result, 1);
        assert_eq!(len, 3);
        assert_eq!(
            unsafe { std::slice::from_raw_parts(ptr, len as usize) },
            b"abc"
        );
        assert_eq!(pos, 5);

        let mut pos = 0i32;
        let result = unsafe {
            xr_reader_read_string_z_view(b"hello\0rest".as_ptr(), 10, &mut pos, &mut ptr, &mut len)
        };
        assert_eq!(result, 1);
        assert_eq!(len, 5);
        assert_eq!(
            unsafe { std::slice::from_raw_parts(ptr, len as usize) },
            b"hello"
        );
        assert_eq!(pos, 6);
    }

    #[test]
    fn string_z_view_rejects_missing_terminator() {
        let mut pos = 3i32;
        let mut ptr = std::ptr::null();
        let mut len = 0u32;
        let result = unsafe {
            xr_reader_read_string_z_view(b"abc".as_ptr(), 3, &mut pos, &mut ptr, &mut len)
        };
        assert_eq!(result, -1);
        assert_eq!(pos, 3);
    }

    #[test]
    fn grow_writer_buffer_allocates_and_preserves_data() {
        let mut data: *mut u8 = std::ptr::null_mut();
        let mut size = 0u32;
        assert!(grow_writer_buffer(&mut data, &mut size, 0, 16));
        assert!(!data.is_null());
        assert!(size >= 16);
        unsafe {
            for i in 0..16 {
                *data.add(i) = i as u8;
            }
        }

        let old_size = size;
        assert!(grow_writer_buffer(&mut data, &mut size, 16, 4000));
        assert!(size > old_size);
        unsafe {
            for i in 0..16 {
                assert_eq!(*data.add(i), i as u8);
            }
            crate::alloc::xr_alloc_free(data as *mut _);
        }
    }

    #[test]
    fn read_string_z_copies_and_advances() {
        let data = b"abc\0next\0";
        let mut pos = 0usize;
        let mut dest = [0u8; 8];
        assert_eq!(read_string_z(data, &mut pos, &mut dest), Some(3));
        assert_eq!(&dest[..4], b"abc\0");
        assert_eq!(pos, 4);
        assert_eq!(read_string_z(data, &mut pos, &mut dest), Some(4));
        assert_eq!(&dest[..5], b"next\0");
        assert_eq!(pos, 9);
    }

    #[test]
    fn read_string_z_rejects_short_destination_and_missing_terminator() {
        let data = b"abc\0";
        let mut pos = 0usize;
        let mut dest = [0u8; 3];
        assert_eq!(read_string_z(data, &mut pos, &mut dest), None);
        assert_eq!(pos, 0);

        let mut pos = 0usize;
        assert_eq!(read_string_z(b"abc", &mut pos, &mut dest), None);
        assert_eq!(pos, 0);
    }

    #[test]
    fn skip_string_z_stops_after_terminator() {
        let data = b"abc\0next";
        let mut pos = 0usize;
        skip_string_z(data, &mut pos);
        assert_eq!(pos, 4);
        assert_eq!(&data[pos..], b"next");
    }
}
