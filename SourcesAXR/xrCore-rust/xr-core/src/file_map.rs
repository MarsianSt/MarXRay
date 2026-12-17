use crate::ansi_to_os;
use std::ffi::{c_void, CStr};
use std::os::windows::ffi::OsStrExt;

const INVALID_HANDLE_VALUE: *mut c_void = -1isize as *mut c_void;
const GENERIC_READ: u32 = 0x8000_0000;
const GENERIC_WRITE: u32 = 0x4000_0000;
const FILE_SHARE_READ: u32 = 0x0000_0001;
const FILE_SHARE_WRITE: u32 = 0x0000_0002;
const OPEN_EXISTING: u32 = 3;
const PAGE_READONLY: u32 = 0x02;
const PAGE_READWRITE: u32 = 0x04;
const FILE_MAP_READ: u32 = 0x0004;
const FILE_MAP_WRITE: u32 = 0x0002;
const FILE_MAP_ALL_ACCESS: u32 = 0x000F_001F;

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
    fn CreateFileMappingW(
        file: *mut c_void,
        security_attributes: *mut c_void,
        protect: u32,
        maximum_size_high: u32,
        maximum_size_low: u32,
        name: *const u16,
    ) -> *mut c_void;
    fn MapViewOfFile(
        file_mapping: *mut c_void,
        desired_access: u32,
        file_offset_high: u32,
        file_offset_low: u32,
        number_of_bytes: usize,
    ) -> *mut c_void;
    fn UnmapViewOfFile(base_address: *const c_void) -> i32;
    fn CloseHandle(object: *mut c_void) -> i32;
    fn GetFileSize(file: *mut c_void, size_high: *mut u32) -> u32;
}

fn wide_path(path: &[u8]) -> Vec<u16> {
    let mut out: Vec<u16> = ansi_to_os(path).encode_wide().collect();
    out.push(0);
    out
}

unsafe fn close_handles(file: *mut c_void, mapping: *mut c_void) {
    if !mapping.is_null() && mapping != INVALID_HANDLE_VALUE {
        CloseHandle(mapping);
    }
    if !file.is_null() && file != INVALID_HANDLE_VALUE {
        CloseHandle(file);
    }
}

struct Mapping {
    view: *mut u8,
    file: *mut c_void,
    mapping: *mut c_void,
    size: u32,
}

unsafe fn open_mapping(path: &[u8], write: bool, view: bool, share_write: bool) -> Option<Mapping> {
    let file_name = wide_path(path);
    let access = if write {
        GENERIC_READ | GENERIC_WRITE
    } else {
        GENERIC_READ
    };
    let share = FILE_SHARE_READ | if share_write { FILE_SHARE_WRITE } else { 0 };
    let file = CreateFileW(
        file_name.as_ptr(),
        access,
        share,
        std::ptr::null(),
        OPEN_EXISTING,
        0,
        std::ptr::null_mut(),
    );
    if file == INVALID_HANDLE_VALUE {
        return None;
    }

    let size = GetFileSize(file, std::ptr::null_mut());
    if size == 0 || size == u32::MAX {
        close_handles(file, std::ptr::null_mut());
        return None;
    }

    let mapping = CreateFileMappingW(
        file,
        std::ptr::null_mut(),
        if write { PAGE_READWRITE } else { PAGE_READONLY },
        0,
        0,
        std::ptr::null(),
    );
    if mapping.is_null() || mapping == INVALID_HANDLE_VALUE {
        close_handles(file, mapping);
        return None;
    }

    if !view {
        return Some(Mapping {
            view: std::ptr::null_mut(),
            file,
            mapping,
            size,
        });
    }

    let mapped = MapViewOfFile(
        mapping,
        if write {
            FILE_MAP_ALL_ACCESS
        } else {
            FILE_MAP_READ
        },
        0,
        0,
        0,
    ) as *mut u8;
    if mapped.is_null() {
        close_handles(file, mapping);
        return None;
    }

    Some(Mapping {
        view: mapped,
        file,
        mapping,
        size,
    })
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_create_page_mapping(
    data: *const u8,
    size: u32,
    out_mapping: *mut *mut c_void,
) -> i32 {
    if data.is_null() || size == 0 || out_mapping.is_null() {
        return 0;
    }
    let mapping = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        std::ptr::null_mut(),
        PAGE_READWRITE,
        0,
        size,
        std::ptr::null(),
    );
    if mapping.is_null() || mapping == INVALID_HANDLE_VALUE {
        return 0;
    }
    let view = MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, 0);
    if view.is_null() {
        CloseHandle(mapping);
        return 0;
    }
    std::ptr::copy_nonoverlapping(data, view as *mut u8, size as usize);
    UnmapViewOfFile(view);
    *out_mapping = mapping;
    1
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_close_handle(handle: *mut c_void) {
    if !handle.is_null() && handle != INVALID_HANDLE_VALUE {
        CloseHandle(handle);
    }
}
pub(crate) unsafe fn map_read_view(mapping: *mut c_void, offset: u32, size: usize) -> *mut u8 {
    MapViewOfFile(mapping, FILE_MAP_READ, 0, offset, size) as *mut u8
}

pub(crate) unsafe fn unmap_view(view: *const c_void) {
    if !view.is_null() {
        UnmapViewOfFile(view);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_open_mapping_view(
    path: *const u8,
    write: i32,
    out_size: *mut u32,
    out_file: *mut *mut c_void,
    out_mapping: *mut *mut c_void,
) -> *mut u8 {
    if out_size.is_null() || out_file.is_null() || out_mapping.is_null() || path.is_null() {
        return std::ptr::null_mut();
    }
    let path = CStr::from_ptr(path as *const _).to_bytes();
    let Some(info) = open_mapping(path, write != 0, true, write == 0) else {
        return std::ptr::null_mut();
    };
    *out_size = info.size;
    *out_file = info.file;
    *out_mapping = info.mapping;
    info.view
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_open_mapping(
    path: *const u8,
    out_size: *mut u32,
    out_file: *mut *mut c_void,
    out_mapping: *mut *mut c_void,
) -> i32 {
    if out_size.is_null() || out_file.is_null() || out_mapping.is_null() || path.is_null() {
        return 0;
    }
    let path = CStr::from_ptr(path as *const _).to_bytes();
    let Some(info) = open_mapping(path, false, false, false) else {
        return 0;
    };
    *out_size = info.size;
    *out_file = info.file;
    *out_mapping = info.mapping;
    1
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_close_mapping(file: *mut c_void, mapping: *mut c_void) {
    close_handles(file, mapping);
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_unmap_view(
    view: *const c_void,
    file: *mut c_void,
    mapping: *mut c_void,
) {
    if !view.is_null() {
        UnmapViewOfFile(view);
    }
    close_handles(file, mapping);
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Write;
    use std::path::PathBuf;

    fn temp_file(tag: &str) -> PathBuf {
        let path = std::env::temp_dir().join(format!(
            "xr_file_map_{}_{}_{}.bin",
            tag,
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        std::fs::File::create(&path)
            .unwrap()
            .write_all(b"xray mapping payload")
            .unwrap();
        path
    }

    fn path_bytes(path: &std::path::Path) -> Vec<u8> {
        let mut bytes = crate::os_to_ansi(path.as_os_str());
        bytes.push(0);
        bytes
    }

    #[test]
    fn read_view_sees_file_contents() {
        let path = temp_file("read");
        let path_bytes = path_bytes(&path);
        let mut size = 0u32;
        let mut file = std::ptr::null_mut();
        let mut mapping = std::ptr::null_mut();
        let view = unsafe {
            xr_fs_open_mapping_view(path_bytes.as_ptr(), 0, &mut size, &mut file, &mut mapping)
        };
        assert!(!view.is_null());
        assert_eq!(size, 20);
        let bytes = unsafe { std::slice::from_raw_parts(view, size as usize) };
        assert_eq!(bytes, b"xray mapping payload");
        unsafe { xr_fs_unmap_view(view as *const c_void, file, mapping) };
        let _ = std::fs::remove_file(path);
    }

    #[test]
    fn write_view_updates_file() {
        let path = temp_file("write");
        let path_bytes = path_bytes(&path);
        let mut size = 0u32;
        let mut file = std::ptr::null_mut();
        let mut mapping = std::ptr::null_mut();
        let view = unsafe {
            xr_fs_open_mapping_view(path_bytes.as_ptr(), 1, &mut size, &mut file, &mut mapping)
        };
        assert!(!view.is_null());
        unsafe {
            std::ptr::copy_nonoverlapping(b"XRAY".as_ptr(), view, 4);
            xr_fs_unmap_view(view as *const c_void, file, mapping);
        }
        assert_eq!(std::fs::read(&path).unwrap(), b"XRAY mapping payload");
        let _ = std::fs::remove_file(path);
    }

    #[test]
    fn page_mapping_copies_data() {
        let data = b"page-backed stream payload";
        let mut mapping = std::ptr::null_mut();
        assert_eq!(
            unsafe { xr_fs_create_page_mapping(data.as_ptr(), data.len() as u32, &mut mapping) },
            1
        );
        assert!(!mapping.is_null());
        let view = unsafe { map_read_view(mapping, 0, data.len()) };
        assert!(!view.is_null());
        let bytes = unsafe { std::slice::from_raw_parts(view, data.len()) };
        assert_eq!(bytes, data);
        unsafe {
            unmap_view(view as *const c_void);
            xr_fs_close_handle(mapping);
        }
    }
    #[test]
    fn mapping_handle_without_view() {
        let path = temp_file("handle");
        let path_bytes = path_bytes(&path);
        let mut size = 0u32;
        let mut file = std::ptr::null_mut();
        let mut mapping = std::ptr::null_mut();
        assert_eq!(
            unsafe { xr_fs_open_mapping(path_bytes.as_ptr(), &mut size, &mut file, &mut mapping) },
            1
        );
        assert_eq!(size, 20);
        assert!(!file.is_null());
        assert!(!mapping.is_null());
        unsafe { xr_fs_close_mapping(file, mapping) };
        let _ = std::fs::remove_file(path);
    }
}
