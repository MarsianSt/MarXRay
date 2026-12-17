use std::collections::BTreeMap;
use std::ffi::{c_void, CStr};
use std::sync::{OnceLock, RwLock, RwLockReadGuard, RwLockWriteGuard};

#[derive(Clone, Copy)]
struct PathEntry {
    path: usize,
    state: usize,
}

fn registry() -> &'static RwLock<BTreeMap<Vec<u8>, PathEntry>> {
    static REGISTRY: OnceLock<RwLock<BTreeMap<Vec<u8>, PathEntry>>> = OnceLock::new();
    REGISTRY.get_or_init(|| RwLock::new(BTreeMap::new()))
}

fn read_registry() -> RwLockReadGuard<'static, BTreeMap<Vec<u8>, PathEntry>> {
    registry().read().unwrap_or_else(|e| e.into_inner())
}

fn write_registry() -> RwLockWriteGuard<'static, BTreeMap<Vec<u8>, PathEntry>> {
    registry().write().unwrap_or_else(|e| e.into_inner())
}

unsafe fn c_bytes<'a>(value: *const u8) -> &'a [u8] {
    if value.is_null() {
        &[]
    } else {
        CStr::from_ptr(value as *const std::os::raw::c_char).to_bytes()
    }
}

fn copy_bytes(bytes: &[u8], out: *mut u8, capacity: usize) {
    if out.is_null() || capacity == 0 {
        return;
    }
    unsafe {
        let count = bytes.len().min(capacity - 1);
        if count > 0 {
            std::ptr::copy_nonoverlapping(bytes.as_ptr(), out, count);
        }
        *out.add(count) = 0;
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_path_insert(
    alias: *const u8,
    path: *mut c_void,
    state: *mut c_void,
) -> i32 {
    if alias.is_null() || path.is_null() || state.is_null() {
        return 0;
    }
    let alias = c_bytes(alias).to_vec();
    let mut registry = write_registry();
    if registry.contains_key(&alias) {
        return 0;
    }
    registry.insert(
        alias,
        PathEntry {
            path: path as usize,
            state: state as usize,
        },
    );
    1
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_path_contains(alias: *const u8) -> i32 {
    if alias.is_null() {
        return 0;
    }
    i32::from(read_registry().contains_key(c_bytes(alias)))
}

pub(crate) fn get_value(alias: &[u8]) -> Option<*mut c_void> {
    read_registry()
        .get(alias)
        .map(|entry| entry.path as *mut c_void)
}

pub(crate) fn get_state(alias: &[u8]) -> Option<*mut c_void> {
    read_registry()
        .get(alias)
        .map(|entry| entry.state as *mut c_void)
}

#[cfg(test)]
pub(crate) fn test_guard() -> std::sync::MutexGuard<'static, ()> {
    static LOCK: OnceLock<std::sync::Mutex<()>> = OnceLock::new();
    LOCK.get_or_init(|| std::sync::Mutex::new(()))
        .lock()
        .unwrap_or_else(|e| e.into_inner())
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_path_get(alias: *const u8) -> *mut c_void {
    if alias.is_null() {
        return std::ptr::null_mut();
    }
    get_value(c_bytes(alias)).unwrap_or(std::ptr::null_mut())
}

pub(crate) fn path_count() -> usize {
    read_registry().len()
}

#[no_mangle]
pub extern "C" fn xr_locator_path_count() -> usize {
    path_count()
}

#[no_mangle]
pub extern "C" fn xr_locator_path_ptr_at(index: usize) -> *mut c_void {
    read_registry()
        .values()
        .nth(index)
        .map_or(std::ptr::null_mut(), |entry| entry.path as *mut c_void)
}

#[no_mangle]
pub extern "C" fn xr_locator_path_reset() {
    write_registry().clear();
}

pub type PathVisit = Option<unsafe extern "C" fn(*mut c_void, *mut c_void)>;

#[no_mangle]
pub unsafe extern "C" fn xr_locator_path_visit(visit: PathVisit, context: *mut c_void) -> usize {
    let paths: Vec<*mut c_void> = read_registry()
        .values()
        .map(|entry| entry.path as *mut c_void)
        .collect();
    if let Some(visit) = visit {
        for path in &paths {
            visit(context, *path);
        }
    }
    paths.len()
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_setup_fs_path(
    fs_name: *const u8,
    out: *mut u8,
    capacity: usize,
) {
    let fs_name = c_bytes(fs_name);
    let end = fs_name
        .iter()
        .rposition(|&c| c == b'\\' || c == b'/')
        .map_or(0, |pos| pos + 1);
    copy_bytes(&fs_name[..end], out, capacity);
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::ffi::CString;

    fn test_lock() -> std::sync::MutexGuard<'static, ()> {
        test_guard()
    }

    fn c_string(value: &[u8]) -> CString {
        CString::new(value).unwrap()
    }

    #[test]
    fn registry_insert_lookup_and_duplicates() {
        let _guard = test_lock();
        xr_locator_path_reset();
        let alias = c_string(b"$test$");
        let alias_dup = c_string(b"$test$");
        let other = c_string(b"$other$");
        let first = 0x1111usize as *mut c_void;
        let first_state = 0x3333usize as *mut c_void;
        let second = 0x2222usize as *mut c_void;
        let second_state = 0x4444usize as *mut c_void;
        unsafe {
            assert_eq!(
                xr_locator_path_insert(alias.as_ptr() as *const u8, first, first_state),
                1
            );
            assert_eq!(
                xr_locator_path_insert(alias_dup.as_ptr() as *const u8, second, second_state),
                0
            );
            assert_eq!(xr_locator_path_get(alias.as_ptr() as *const u8), first);
            assert_eq!(get_state(b"$test$"), Some(first_state));
            assert_eq!(xr_locator_path_count(), 1);
            assert_eq!(xr_locator_path_ptr_at(0), first);
            assert!(xr_locator_path_get(other.as_ptr() as *const u8).is_null());
        }
        xr_locator_path_reset();
        assert_eq!(xr_locator_path_count(), 0);
    }

    #[test]
    fn registry_is_case_sensitive() {
        let _guard = test_lock();
        xr_locator_path_reset();
        let lower = c_string(b"$alias$");
        let upper = c_string(b"$ALIAS$");
        unsafe {
            assert_eq!(
                xr_locator_path_insert(
                    lower.as_ptr() as *const u8,
                    1usize as *mut c_void,
                    2usize as *mut c_void
                ),
                1
            );
            assert_eq!(xr_locator_path_contains(upper.as_ptr() as *const u8), 0);
        }
        xr_locator_path_reset();
    }

    #[test]
    fn path_visit_reports_registered_values() {
        unsafe extern "C" fn collect(context: *mut c_void, path: *mut c_void) {
            let paths = &mut *(context as *mut Vec<usize>);
            paths.push(path as usize);
        }

        let _guard = test_lock();
        xr_locator_path_reset();
        let alias = c_string(b"$visit$");
        unsafe {
            assert_eq!(
                xr_locator_path_insert(
                    alias.as_ptr() as *const u8,
                    0x5555usize as *mut c_void,
                    0x6666usize as *mut c_void
                ),
                1
            );
            let mut paths = Vec::new();
            let count =
                xr_locator_path_visit(Some(collect), &mut paths as *mut Vec<usize> as *mut c_void);
            assert_eq!(count, 1);
            assert_eq!(paths, vec![0x5555usize]);
        }
        xr_locator_path_reset();
    }

    #[test]
    fn setup_fs_path_keeps_directory_with_separator() {
        let source = c_string(b"C:\\Games\\XRay\\fsgame.ltx");
        let mut out = [0u8; 64];
        unsafe {
            xr_locator_setup_fs_path(source.as_ptr() as *const u8, out.as_mut_ptr(), out.len());
            assert_eq!(
                CStr::from_ptr(out.as_ptr() as *const _).to_bytes(),
                b"C:\\Games\\XRay\\"
            );
        }
    }

    #[test]
    fn setup_fs_path_accepts_forward_slash_and_missing_separator() {
        let slash = c_string(b"C:/Games/XRay/enable.ltx");
        let plain = c_string(b"fsgame.ltx");
        let mut out = [0u8; 64];
        unsafe {
            xr_locator_setup_fs_path(slash.as_ptr() as *const u8, out.as_mut_ptr(), out.len());
            assert_eq!(
                CStr::from_ptr(out.as_ptr() as *const _).to_bytes(),
                b"C:/Games/XRay/"
            );
            xr_locator_setup_fs_path(plain.as_ptr() as *const u8, out.as_mut_ptr(), out.len());
            assert_eq!(out[0], 0);
        }
    }
}
