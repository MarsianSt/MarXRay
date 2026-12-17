use crate::alloc::xr_alloc_free;
use crate::file_map::{xr_fs_open_mapping_view, xr_fs_unmap_view};
use crate::fs::xr_fs_read_file_alloc;
use std::ffi::c_void;

struct ReaderSource {
    data: *mut u8,
    size: u32,
    file: *mut c_void,
    mapping: *mut c_void,
}

impl ReaderSource {
    fn mapped(&self) -> bool {
        !self.mapping.is_null()
    }
}

unsafe fn source_from_heap(path: *const u8) -> Option<ReaderSource> {
    let mut size = 0u32;
    let data = xr_fs_read_file_alloc(path, &mut size);
    if data.is_null() {
        return None;
    }
    Some(ReaderSource {
        data,
        size,
        file: std::ptr::null_mut(),
        mapping: std::ptr::null_mut(),
    })
}

unsafe fn source_from_mapping(path: *const u8) -> Option<ReaderSource> {
    let mut size = 0u32;
    let mut file = std::ptr::null_mut();
    let mut mapping = std::ptr::null_mut();
    let data = xr_fs_open_mapping_view(path, 0, &mut size, &mut file, &mut mapping);
    if data.is_null() {
        if !mapping.is_null() || !file.is_null() {
            xr_fs_unmap_view(std::ptr::null(), file, mapping);
        }
        return None;
    }
    Some(ReaderSource {
        data,
        size,
        file,
        mapping,
    })
}

#[no_mangle]
pub unsafe extern "C" fn xr_reader_source_open(
    path: *const u8,
    size_hint: u32,
    mapped_threshold: u32,
) -> *mut c_void {
    if path.is_null() {
        return std::ptr::null_mut();
    }

    let source = if size_hint >= mapped_threshold {
        source_from_mapping(path).or_else(|| source_from_heap(path))
    } else {
        source_from_heap(path)
    };

    match source {
        Some(source) => Box::into_raw(Box::new(source)) as *mut c_void,
        None => std::ptr::null_mut(),
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_reader_source_data(source: *mut c_void) -> *mut u8 {
    if source.is_null() {
        return std::ptr::null_mut();
    }
    (*(source as *mut ReaderSource)).data
}

#[no_mangle]
pub unsafe extern "C" fn xr_reader_source_size(source: *mut c_void) -> u32 {
    if source.is_null() {
        return 0;
    }
    (*(source as *mut ReaderSource)).size
}

#[no_mangle]
pub unsafe extern "C" fn xr_reader_source_own(data: *mut u8, size: u32) -> *mut c_void {
    if data.is_null() {
        return std::ptr::null_mut();
    }
    Box::into_raw(Box::new(ReaderSource {
        data,
        size,
        file: std::ptr::null_mut(),
        mapping: std::ptr::null_mut(),
    })) as *mut c_void
}

#[no_mangle]
pub unsafe extern "C" fn xr_reader_source_mapped(source: *mut c_void) -> i32 {
    if source.is_null() {
        return 0;
    }
    i32::from((*(source as *mut ReaderSource)).mapped())
}

#[no_mangle]
pub unsafe extern "C" fn xr_reader_source_destroy(source: *mut c_void) {
    if source.is_null() {
        return;
    }
    let source = Box::from_raw(source as *mut ReaderSource);
    if source.mapped() {
        xr_fs_unmap_view(source.data.cast(), source.file, source.mapping);
    } else {
        xr_alloc_free(source.data.cast());
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::ffi::CString;
    use std::path::PathBuf;

    fn temp_path(name: &str) -> PathBuf {
        std::env::temp_dir().join(format!(
            "xr_reader_source_{}_{}.tmp",
            std::process::id(),
            name
        ))
    }

    fn open(path: &PathBuf, size_hint: u32, threshold: u32) -> *mut c_void {
        let path = CString::new(path.to_string_lossy().as_bytes()).unwrap();
        unsafe { xr_reader_source_open(path.as_ptr() as *const u8, size_hint, threshold) }
    }

    #[test]
    fn small_file_is_loaded_into_xr_heap() {
        let path = temp_path("small");
        std::fs::write(&path, b"payload").unwrap();
        let source = open(&path, 7, 16 * 1024);
        assert!(!source.is_null());
        unsafe {
            assert_eq!(xr_reader_source_mapped(source), 0);
            assert_eq!(xr_reader_source_size(source), 7);
            let data = std::slice::from_raw_parts(xr_reader_source_data(source), 7);
            assert_eq!(data, b"payload");
            xr_reader_source_destroy(source);
        }
        let _ = std::fs::remove_file(path);
    }

    #[test]
    fn large_file_is_mapped_and_readable() {
        let path = temp_path("mapped");
        let payload = vec![0x5au8; 4096];
        std::fs::write(&path, &payload).unwrap();
        let source = open(&path, payload.len() as u32, 16);
        assert!(!source.is_null());
        unsafe {
            assert_eq!(xr_reader_source_mapped(source), 1);
            assert_eq!(xr_reader_source_size(source), payload.len() as u32);
            let data = std::slice::from_raw_parts(xr_reader_source_data(source), payload.len());
            assert_eq!(data, payload);
            xr_reader_source_destroy(source);
        }
        let _ = std::fs::remove_file(path);
    }

    #[test]
    fn failed_mapping_falls_back_to_heap() {
        let path = temp_path("empty");
        std::fs::write(&path, b"").unwrap();
        let source = open(&path, 0, 0);
        assert!(!source.is_null());
        unsafe {
            assert_eq!(xr_reader_source_mapped(source), 0);
            assert_eq!(xr_reader_source_size(source), 0);
            assert!(!xr_reader_source_data(source).is_null());
            xr_reader_source_destroy(source);
        }
        let _ = std::fs::remove_file(path);
    }

    #[test]
    fn owned_payload_source_takes_memory() {
        let data = unsafe { crate::alloc::xr_alloc_malloc(5) as *mut u8 };
        assert!(!data.is_null());
        unsafe {
            std::ptr::copy_nonoverlapping(b"hello".as_ptr(), data, 5);
            let source = xr_reader_source_own(data, 5);
            assert!(!source.is_null());
            assert_eq!(xr_reader_source_mapped(source), 0);
            assert_eq!(xr_reader_source_size(source), 5);
            assert_eq!(
                std::slice::from_raw_parts(xr_reader_source_data(source), 5),
                b"hello"
            );
            xr_reader_source_destroy(source);
        }
    }

    #[test]
    fn missing_file_returns_null() {
        let path = temp_path("missing");
        let _ = std::fs::remove_file(&path);
        assert!(open(&path, 0, 16).is_null());
    }
}
