use std::ffi::{c_char, c_void, CStr, CString};
use std::sync::{Mutex, OnceLock};

pub type OpenFileLog = unsafe extern "C" fn(*const c_char);

struct OpenFile {
    name: Vec<u8>,
    reader: usize,
    kind: i32,
    used: u32,
}

fn registry() -> &'static Mutex<Vec<OpenFile>> {
    static REGISTRY: OnceLock<Mutex<Vec<OpenFile>>> = OnceLock::new();
    REGISTRY.get_or_init(|| Mutex::new(Vec::new()))
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_open_file_register(
    reader: *mut c_void,
    name: *const c_char,
    kind: i32,
) -> i32 {
    if name.is_null() {
        return 0;
    }
    let name = CStr::from_ptr(name).to_bytes().to_vec();
    let mut files = registry().lock().unwrap();
    let duplicate = files
        .iter()
        .any(|entry| entry.reader != 0 && entry.name == name);
    let entry = match files
        .iter_mut()
        .find(|entry| entry.reader == 0 && entry.name == name)
    {
        Some(entry) => entry,
        None => {
            files.push(OpenFile {
                name,
                reader: 0,
                kind: 0,
                used: 0,
            });
            files.last_mut().unwrap()
        }
    };
    entry.reader = reader as usize;
    entry.kind = kind;
    entry.used = entry.used.saturating_add(1);
    i32::from(duplicate)
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_open_file_unregister(reader: *mut c_void, kind: i32) -> i32 {
    let reader = reader as usize;
    let mut files = registry().lock().unwrap();
    if let Some(entry) = files
        .iter_mut()
        .find(|entry| entry.reader == reader && entry.kind == kind)
    {
        entry.reader = 0;
        entry.kind = 0;
        1
    } else {
        0
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_open_file_dump(mode: i32, log: Option<OpenFileLog>) {
    let Some(log) = log else {
        return;
    };
    let files = registry().lock().unwrap();
    let emit = |line: String| {
        if let Ok(line) = CString::new(line) {
            log(line.as_ptr());
        }
    };
    if mode == 1 {
        let mut shown = false;
        for entry in files.iter().filter(|entry| entry.reader != 0) {
            if !shown {
                emit("----opened files".to_string());
                shown = true;
            }
            emit(format!(
                "[{}] fname:{}",
                entry.used,
                String::from_utf8_lossy(&entry.name)
            ));
        }
        if shown {
            emit(format!("----total count={}", files.len()));
        }
    } else {
        emit("----un-used".to_string());
        for entry in files.iter().filter(|entry| entry.reader == 0) {
            emit(format!(
                "[{}] fname:{}",
                entry.used,
                String::from_utf8_lossy(&entry.name)
            ));
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn register_and_unregister_roundtrip() {
        let name = CString::new("open_file_registry_test").unwrap();
        let first = 0x1234usize as *mut c_void;
        let second = 0x5678usize as *mut c_void;
        unsafe {
            assert_eq!(
                xr_locator_open_file_register(first, name.as_ptr() as *const c_char, 0),
                0
            );
            assert_eq!(
                xr_locator_open_file_register(second, name.as_ptr() as *const c_char, 0),
                1
            );
            assert_eq!(xr_locator_open_file_unregister(first, 0), 1);
            assert_eq!(xr_locator_open_file_unregister(second, 0), 1);
        }
    }
}
