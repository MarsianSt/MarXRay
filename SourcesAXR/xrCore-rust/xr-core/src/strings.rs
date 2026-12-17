#![allow(non_snake_case)]

use crate::alloc::{xr_alloc_free, xr_alloc_malloc};
use crate::ansi_to_os;
use crate::archive::crc32;
use std::collections::HashMap;
use std::ffi::{c_char, c_void, CStr};
use std::path::Path;
use std::ptr;
use std::sync::{Mutex, MutexGuard, OnceLock};

const SHARDS: usize = 64;

#[repr(C, packed(4))]
pub struct StrValue {
    dwReference: u32,
    dwLength: u32,
    dwCRC: u32,
    next: *mut StrValue,
}

struct State {
    values: HashMap<Vec<u8>, usize>,
}

fn shards() -> &'static [Mutex<State>; SHARDS] {
    static SHARDS_STATE: OnceLock<[Mutex<State>; SHARDS]> = OnceLock::new();
    SHARDS_STATE.get_or_init(|| {
        std::array::from_fn(|_| {
            Mutex::new(State {
                values: HashMap::new(),
            })
        })
    })
}

fn lock_shard(index: usize) -> MutexGuard<'static, State> {
    shards()[index]
        .lock()
        .unwrap_or_else(|error| error.into_inner())
}

unsafe fn value_ptr(value: *const StrValue) -> *mut u8 {
    value
        .cast_mut()
        .cast::<u8>()
        .add(std::mem::size_of::<StrValue>())
}

unsafe fn value_slice<'a>(value: *const StrValue) -> &'a [u8] {
    let len = (*value).dwLength as usize;
    std::slice::from_raw_parts(value_ptr(value), len)
}

unsafe fn allocate_value(bytes: &[u8], crc: u32) -> *mut StrValue {
    let size = std::mem::size_of::<StrValue>() + bytes.len() + 1;
    let memory = xr_alloc_malloc(size).cast::<StrValue>();
    if memory.is_null() {
        return ptr::null_mut();
    }
    (*memory).dwReference = 0;
    (*memory).dwLength = bytes.len() as u32;
    (*memory).dwCRC = crc;
    (*memory).next = ptr::null_mut();
    let dest = value_ptr(memory);
    ptr::copy_nonoverlapping(bytes.as_ptr(), dest, bytes.len());
    *dest.add(bytes.len()) = 0;
    memory
}

#[no_mangle]
pub unsafe extern "C" fn xr_str_dock(value: *const c_char) -> *mut StrValue {
    if value.is_null() {
        return ptr::null_mut();
    }
    let bytes = CStr::from_ptr(value).to_bytes();
    let crc = crc32(bytes);
    let index = (crc as usize) % SHARDS;
    let mut state = lock_shard(index);
    if let Some(&existing) = state.values.get(bytes) {
        return existing as *mut StrValue;
    }
    let created = allocate_value(bytes, crc);
    if created.is_null() {
        return ptr::null_mut();
    }
    state.values.insert(bytes.to_vec(), created as usize);
    created
}

#[no_mangle]
pub extern "C" fn xr_str_clean() {
    let mut released = Vec::new();
    for shard in shards() {
        let mut state = shard.lock().unwrap_or_else(|error| error.into_inner());
        state.values.retain(|_, address| {
            let value = *address as *const StrValue;
            let references = unsafe { ptr::read_volatile(ptr::addr_of!((*value).dwReference)) };
            if references == 0 {
                released.push(*address);
                false
            } else {
                true
            }
        });
    }
    for address in released {
        unsafe {
            xr_alloc_free(address as *mut c_void);
        }
    }
}

#[no_mangle]
pub extern "C" fn xr_str_verify() -> bool {
    for shard in shards() {
        let state = shard.lock().unwrap_or_else(|error| error.into_inner());
        for &address in state.values.values() {
            let value = address as *const StrValue;
            let bytes = unsafe { value_slice(value) };
            if unsafe { (*value).dwLength as usize } != bytes.len()
                || crc32(bytes) != unsafe { (*value).dwCRC }
            {
                return false;
            }
            let nul = unsafe { value_ptr(value).add(bytes.len()) };
            if unsafe { *nul } != 0 {
                return false;
            }
        }
    }
    true
}

#[no_mangle]
pub extern "C" fn xr_str_stat_economy() -> u32 {
    let mut counter = -(std::mem::size_of::<usize>() as i64);
    for shard in shards() {
        let state = shard.lock().unwrap_or_else(|error| error.into_inner());
        for &address in state.values.values() {
            let value = address as *const StrValue;
            let references =
                unsafe { ptr::read_volatile(ptr::addr_of!((*value).dwReference)) } as i64;
            let length = unsafe { (*value).dwLength } as i64;
            counter -= std::mem::size_of::<StrValue>() as i64;
            counter += (references - 1) * (length + 1);
        }
    }
    counter as u32
}

#[no_mangle]
pub unsafe extern "C" fn xr_str_dump(path: *const c_char) -> bool {
    if path.is_null() {
        return false;
    }
    let path = CStr::from_ptr(path).to_bytes();
    let mut output = String::new();
    for shard in shards() {
        let state = shard.lock().unwrap_or_else(|error| error.into_inner());
        for &address in state.values.values() {
            let value = address as *const StrValue;
            let bytes = value_slice(value);
            output.push_str(&format!(
                "ref[{:4}]-len[{:3}]-crc[{:8X}] : {}\n",
                (*value).dwReference,
                (*value).dwLength,
                (*value).dwCRC,
                String::from_utf8_lossy(bytes)
            ));
        }
    }
    std::fs::write(Path::new(&ansi_to_os(path)), output).is_ok()
}

pub type StrVisit = unsafe extern "C" fn(*const StrValue, *mut c_void);

pub type StrWrite = unsafe extern "C" fn(*mut c_void, *const u8, usize);

fn dump_line(value: &StrValue, bytes: &[u8]) -> Vec<u8> {
    format!(
        "ref[{:4}]-len[{:3}]-crc[{:8X}] : {}\n",
        value.dwReference,
        value.dwLength,
        value.dwCRC,
        String::from_utf8_lossy(bytes)
    )
    .into_bytes()
}

#[no_mangle]
pub unsafe extern "C" fn xr_str_visit(visit: Option<StrVisit>, context: *mut c_void) {
    let Some(visit) = visit else {
        return;
    };
    let mut snapshot = Vec::new();
    for shard in shards() {
        let state = shard.lock().unwrap_or_else(|error| error.into_inner());
        snapshot.extend(state.values.values().copied());
    }
    for address in snapshot {
        visit(address as *const StrValue, context);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_str_dump_writer(write: Option<StrWrite>, context: *mut c_void) {
    let Some(write) = write else {
        return;
    };
    let mut lines = Vec::new();
    for shard in shards() {
        let state = shard.lock().unwrap_or_else(|error| error.into_inner());
        for &address in state.values.values() {
            let value = address as *const StrValue;
            lines.extend(dump_line(&*value, value_slice(value)));
        }
    }
    if !lines.is_empty() {
        write(context, lines.as_ptr(), lines.len());
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::ffi::CString;

    struct Guard;

    impl Drop for Guard {
        fn drop(&mut self) {
            xr_str_clean();
        }
    }

    #[test]
    fn layout_matches_cpp() {
        assert_eq!(std::mem::size_of::<StrValue>(), 20);
    }

    #[test]
    fn docks_identical_strings() {
        let _lock = crate::threads::test_lock();
        let _guard = Guard;
        let text = CString::new("shared string").unwrap();
        let first = unsafe { xr_str_dock(text.as_ptr()) };
        let second = unsafe { xr_str_dock(text.as_ptr()) };
        assert!(!first.is_null());
        assert_eq!(first, second);
        unsafe {
            assert_eq!((*first).dwLength, 13);
            assert_eq!((*first).dwCRC, crc32(b"shared string"));
            assert_eq!(value_slice(first), b"shared string");
        }
    }

    unsafe extern "C" fn collect_dump(context: *mut c_void, data: *const u8, size: usize) {
        let output = &mut *context.cast::<Vec<u8>>();
        output.extend_from_slice(std::slice::from_raw_parts(data, size));
    }

    #[test]
    fn writer_dump_formats_values() {
        let _lock = crate::threads::test_lock();
        let _guard = Guard;
        let text = CString::new("writer dump value").unwrap();
        unsafe {
            let value = xr_str_dock(text.as_ptr());
            (*value).dwReference = 1;
        }
        let mut output = Vec::new();
        unsafe {
            xr_str_dump_writer(Some(collect_dump), (&mut output as *mut Vec<u8>).cast());
        }
        let output = String::from_utf8_lossy(&output);
        assert!(output.contains("writer dump value"));
        assert!(output.contains("ref[   1]-len[ 17]-crc["));
    }
    #[test]
    fn clean_releases_unreferenced_strings() {
        let _lock = crate::threads::test_lock();
        let _guard = Guard;
        let text = CString::new("temporary").unwrap();
        let value = unsafe { xr_str_dock(text.as_ptr()) };
        unsafe {
            (*value).dwReference = 0;
        }
        xr_str_clean();
        let remaining: usize = shards()
            .iter()
            .map(|shard| {
                shard
                    .lock()
                    .unwrap_or_else(|error| error.into_inner())
                    .values
                    .len()
            })
            .sum();
        assert_eq!(remaining, 0);
    }
}
