use std::ffi::c_void;

struct MemoryWriter {
    data: Vec<u8>,
    position: u32,
    file_size: u32,
}

fn state<'a>(value: *mut c_void) -> Option<&'a mut MemoryWriter> {
    if value.is_null() {
        None
    } else {
        Some(unsafe { &mut *(value as *mut MemoryWriter) })
    }
}

#[no_mangle]
pub extern "C" fn xr_mem_writer_create() -> *mut c_void {
    Box::into_raw(Box::new(MemoryWriter {
        data: Vec::new(),
        position: 0,
        file_size: 0,
    })) as *mut c_void
}

#[no_mangle]
pub unsafe extern "C" fn xr_mem_writer_destroy(value: *mut c_void) {
    if !value.is_null() {
        drop(Box::from_raw(value as *mut MemoryWriter));
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_mem_writer_write(
    value: *mut c_void,
    data: *const c_void,
    count: u32,
) -> i32 {
    let Some(writer) = state(value) else {
        return 0;
    };
    if count == 0 {
        return 1;
    }
    if data.is_null() {
        return 0;
    }
    let Some(end) = writer.position.checked_add(count) else {
        return 0;
    };
    let end = end as usize;
    if writer.data.len() < end {
        writer.data.resize(end, 0);
    }
    std::ptr::copy_nonoverlapping(
        data as *const u8,
        writer.data.as_mut_ptr().add(writer.position as usize),
        count as usize,
    );
    writer.position = end as u32;
    writer.file_size = writer.file_size.max(writer.position);
    1
}

#[no_mangle]
pub unsafe extern "C" fn xr_mem_writer_seek(value: *mut c_void, position: u32) {
    if let Some(writer) = state(value) {
        writer.position = position;
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_mem_writer_tell(value: *mut c_void) -> u32 {
    state(value).map_or(0, |writer| writer.position)
}

#[no_mangle]
pub unsafe extern "C" fn xr_mem_writer_size(value: *mut c_void) -> u32 {
    state(value).map_or(0, |writer| writer.file_size)
}

#[no_mangle]
pub unsafe extern "C" fn xr_mem_writer_pointer(value: *mut c_void) -> *mut u8 {
    match state(value) {
        Some(writer) if !writer.data.is_empty() => writer.data.as_mut_ptr(),
        _ => std::ptr::null_mut(),
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_mem_writer_clear(value: *mut c_void) {
    if let Some(writer) = state(value) {
        writer.position = 0;
        writer.file_size = 0;
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_mem_writer_free(value: *mut c_void) {
    if let Some(writer) = state(value) {
        writer.data = Vec::new();
        writer.position = 0;
        writer.file_size = 0;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn writes_grows_and_seeks() {
        let writer = xr_mem_writer_create();
        unsafe {
            assert!(xr_mem_writer_pointer(writer).is_null());
            assert_eq!(
                xr_mem_writer_write(writer, b"abc".as_ptr() as *const c_void, 3),
                1
            );
            assert_eq!(xr_mem_writer_size(writer), 3);
            assert_eq!(xr_mem_writer_tell(writer), 3);
            xr_mem_writer_seek(writer, 1);
            assert_eq!(
                xr_mem_writer_write(writer, b"Z".as_ptr() as *const c_void, 1),
                1
            );
            assert_eq!(xr_mem_writer_size(writer), 3);
            let data = std::slice::from_raw_parts(xr_mem_writer_pointer(writer), 3);
            assert_eq!(data, b"aZc");
            xr_mem_writer_seek(writer, 8);
            assert_eq!(
                xr_mem_writer_write(writer, b"!".as_ptr() as *const c_void, 1),
                1
            );
            assert_eq!(xr_mem_writer_size(writer), 9);
            let data = std::slice::from_raw_parts(xr_mem_writer_pointer(writer), 9);
            assert_eq!(&data[..4], b"aZc\0");
            assert_eq!(data[8], b'!');
            xr_mem_writer_destroy(writer);
        }
    }

    #[test]
    fn clear_keeps_buffer_and_free_releases_it() {
        let writer = xr_mem_writer_create();
        unsafe {
            assert_eq!(
                xr_mem_writer_write(writer, b"payload".as_ptr() as *const c_void, 7),
                1
            );
            xr_mem_writer_clear(writer);
            assert_eq!(xr_mem_writer_size(writer), 0);
            assert_eq!(xr_mem_writer_tell(writer), 0);
            assert!(!xr_mem_writer_pointer(writer).is_null());
            xr_mem_writer_free(writer);
            assert!(xr_mem_writer_pointer(writer).is_null());
            xr_mem_writer_destroy(writer);
        }
    }

    #[test]
    fn zero_length_write_is_success() {
        let writer = xr_mem_writer_create();
        unsafe {
            assert_eq!(xr_mem_writer_write(writer, std::ptr::null(), 0), 1);
            assert_eq!(xr_mem_writer_write(writer, std::ptr::null(), 1), 0);
            xr_mem_writer_destroy(writer);
        }
    }
}
