use crate::ansi_to_os;
use std::ffi::{c_void, CStr};
use std::fs::{self, File};
use std::io::{Seek, SeekFrom, Write};
use std::os::windows::ffi::OsStrExt;
use std::os::windows::io::{FromRawHandle, RawHandle};
use std::path::PathBuf;

const INVALID_HANDLE_VALUE: *mut c_void = -1isize as *mut c_void;
const GENERIC_WRITE: u32 = 0x4000_0000;
const FILE_SHARE_READ: u32 = 0x0000_0001;
const FILE_SHARE_WRITE: u32 = 0x0000_0002;
const FILE_SHARE_DELETE: u32 = 0x0000_0004;
const CREATE_ALWAYS: u32 = 2;
const FILE_ATTRIBUTE_NORMAL: u32 = 0x80;

unsafe extern "system" {
    fn CreateFileW(
        file_name: *const u16,
        desired_access: u32,
        share_mode: u32,
        security_attributes: *const c_void,
        creation_disposition: u32,
        flags_and_attributes: u32,
        template_file: *mut c_void,
    ) -> *mut c_void;
}

struct Writer {
    file: File,
    path: PathBuf,
}

fn wide_path(bytes: &[u8]) -> Vec<u16> {
    let mut out: Vec<u16> = ansi_to_os(bytes).encode_wide().collect();
    out.push(0);
    out
}

fn clear_readonly(path: &PathBuf) {
    if let Ok(metadata) = fs::metadata(path) {
        let mut permissions = metadata.permissions();
        if permissions.readonly() {
            permissions.set_readonly(false);
            let _ = fs::set_permissions(path, permissions);
        }
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_file_writer_open(path: *const i8, exclusive: i32) -> *mut c_void {
    if path.is_null() {
        return std::ptr::null_mut();
    }
    let bytes = CStr::from_ptr(path).to_bytes();
    if bytes.is_empty() {
        return std::ptr::null_mut();
    }
    let path_buf = PathBuf::from(ansi_to_os(bytes));
    let file_name = wide_path(bytes);
    let share = if exclusive != 0 {
        FILE_SHARE_READ
    } else {
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE
    };
    let handle = CreateFileW(
        file_name.as_ptr(),
        GENERIC_WRITE,
        share,
        std::ptr::null(),
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        std::ptr::null_mut(),
    );
    if handle == INVALID_HANDLE_VALUE {
        return std::ptr::null_mut();
    }
    let file = File::from_raw_handle(handle as RawHandle);
    Box::into_raw(Box::new(Writer {
        file,
        path: path_buf,
    })) as *mut c_void
}

#[no_mangle]
pub unsafe extern "C" fn xr_file_writer_close(writer: *mut c_void) {
    if writer.is_null() {
        return;
    }
    let Writer { file, path } = *Box::from_raw(writer as *mut Writer);
    drop(file);
    clear_readonly(&path);
}

#[no_mangle]
pub unsafe extern "C" fn xr_file_writer_write(
    writer: *mut c_void,
    data: *const c_void,
    count: u32,
) -> i32 {
    if writer.is_null() {
        return 0;
    }
    if count == 0 {
        return 1;
    }
    if data.is_null() {
        return 0;
    }
    let writer = &mut *(writer as *mut Writer);
    let bytes = std::slice::from_raw_parts(data as *const u8, count as usize);
    match writer.file.write_all(bytes) {
        Ok(()) => 1,
        Err(_) => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_file_writer_seek(writer: *mut c_void, position: u32) -> i32 {
    if writer.is_null() {
        return 0;
    }
    let writer = &mut *(writer as *mut Writer);
    match writer.file.seek(SeekFrom::Start(position as u64)) {
        Ok(_) => 1,
        Err(_) => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_file_writer_tell(writer: *mut c_void) -> u32 {
    if writer.is_null() {
        return 0;
    }
    let writer = &mut *(writer as *mut Writer);
    writer.file.stream_position().unwrap_or(0) as u32
}

#[no_mangle]
pub unsafe extern "C" fn xr_file_writer_flush(writer: *mut c_void) -> i32 {
    if writer.is_null() {
        return 0;
    }
    let writer = &mut *(writer as *mut Writer);
    match writer.file.flush() {
        Ok(()) => 1,
        Err(_) => 0,
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::ffi::CString;

    fn temp_path(name: &str) -> PathBuf {
        std::env::temp_dir().join(format!(
            "xr_file_writer_{}_{}.tmp",
            std::process::id(),
            name
        ))
    }

    fn open(path: &PathBuf) -> *mut c_void {
        let path = CString::new(path.to_string_lossy().as_bytes()).unwrap();
        unsafe { xr_file_writer_open(path.as_ptr() as *const i8, 0) }
    }

    #[test]
    fn writes_seeks_and_reads() {
        let path = temp_path("basic");
        let writer = open(&path);
        assert!(!writer.is_null());
        unsafe {
            assert_eq!(
                xr_file_writer_write(writer, b"hello".as_ptr() as *const c_void, 5),
                1
            );
            assert_eq!(xr_file_writer_seek(writer, 1), 1);
            assert_eq!(
                xr_file_writer_write(writer, b"i".as_ptr() as *const c_void, 1),
                1
            );
            assert_eq!(xr_file_writer_tell(writer), 2);
            assert_eq!(xr_file_writer_flush(writer), 1);
            xr_file_writer_close(writer);
        }
        assert_eq!(fs::read(&path).unwrap(), b"hillo");
        let _ = fs::remove_file(path);
    }

    #[test]
    fn zero_length_write_is_success() {
        let path = temp_path("zero");
        let writer = open(&path);
        assert!(!writer.is_null());
        unsafe {
            assert_eq!(xr_file_writer_write(writer, std::ptr::null(), 0), 1);
            xr_file_writer_close(writer);
        }
        let _ = fs::remove_file(path);
    }

    #[test]
    fn exclusive_writer_blocks_second_writer() {
        let path = temp_path("exclusive");
        let path_c = CString::new(path.to_string_lossy().as_bytes()).unwrap();
        let first = unsafe { xr_file_writer_open(path_c.as_ptr() as *const i8, 1) };
        assert!(!first.is_null());
        let second = unsafe { xr_file_writer_open(path_c.as_ptr() as *const i8, 1) };
        assert!(second.is_null());
        unsafe { xr_file_writer_close(first) };
        let _ = fs::remove_file(path);
    }
}
