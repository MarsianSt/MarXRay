#![allow(non_snake_case)]

use crate::alloc::{xr_alloc_free, xr_alloc_malloc};
use crate::ansi_to_os;
use std::collections::HashMap;
use std::ffi::{c_char, c_void, CStr};
use std::path::Path;
use std::ptr;
use std::sync::{Mutex, MutexGuard, OnceLock};

const SHARDS: usize = 64;

#[repr(C)]
pub struct SmemValue {
    dwReference: u32,
    dwCRC: u32,
    dwLength: u32,
    _align_16: u32,
}

type Bucket = Vec<(Vec<u8>, usize)>;

struct State {
    buckets: HashMap<(u32, u32), Bucket>,
}

fn shards() -> &'static [Mutex<State>; SHARDS] {
    static SHARDS_STATE: OnceLock<[Mutex<State>; SHARDS]> = OnceLock::new();
    SHARDS_STATE.get_or_init(|| {
        std::array::from_fn(|_| {
            Mutex::new(State {
                buckets: HashMap::new(),
            })
        })
    })
}

fn lock_shard(index: usize) -> MutexGuard<'static, State> {
    shards()[index]
        .lock()
        .unwrap_or_else(|error| error.into_inner())
}

unsafe fn value_ptr(value: *const SmemValue) -> *mut u8 {
    value
        .cast_mut()
        .cast::<u8>()
        .add(std::mem::size_of::<SmemValue>())
}

unsafe fn allocate_value(crc: u32, length: u32, bytes: &[u8]) -> *mut SmemValue {
    let size = std::mem::size_of::<SmemValue>() + bytes.len();
    let memory = xr_alloc_malloc(size).cast::<SmemValue>();
    if memory.is_null() {
        return ptr::null_mut();
    }
    (*memory).dwReference = 0;
    (*memory).dwCRC = crc;
    (*memory).dwLength = length;
    (*memory)._align_16 = 0;
    ptr::copy_nonoverlapping(bytes.as_ptr(), value_ptr(memory), bytes.len());
    memory
}

#[no_mangle]
pub unsafe extern "C" fn xr_smem_dock(
    crc: u32,
    length: u32,
    data: *const c_void,
) -> *mut SmemValue {
    if data.is_null() || length == 0 {
        return ptr::null_mut();
    }
    let bytes = std::slice::from_raw_parts(data.cast::<u8>(), length as usize);
    let index = (crc as usize) % SHARDS;
    let mut state = lock_shard(index);
    if let Some(bucket) = state.buckets.get(&(crc, length)) {
        for (candidate, address) in bucket {
            if candidate.as_slice() == bytes {
                return *address as *mut SmemValue;
            }
        }
    }
    let created = allocate_value(crc, length, bytes);
    if created.is_null() {
        return ptr::null_mut();
    }
    state
        .buckets
        .entry((crc, length))
        .or_default()
        .push((bytes.to_vec(), created as usize));
    created
}

#[no_mangle]
pub extern "C" fn xr_smem_clean() {
    let mut released = Vec::new();
    for shard in shards() {
        let mut state = shard.lock().unwrap_or_else(|error| error.into_inner());
        state.buckets.retain(|_, bucket| {
            bucket.retain(|(_, address)| {
                let value = *address as *const SmemValue;
                let references = unsafe { ptr::read_volatile(ptr::addr_of!((*value).dwReference)) };
                if references == 0 {
                    released.push(*address);
                    false
                } else {
                    true
                }
            });
            !bucket.is_empty()
        });
    }
    for address in released {
        unsafe {
            xr_alloc_free(address as *mut c_void);
        }
    }
}

#[no_mangle]
pub extern "C" fn xr_smem_stat_economy() -> u32 {
    let mut counter = 0i64;
    for shard in shards() {
        let state = shard.lock().unwrap_or_else(|error| error.into_inner());
        for bucket in state.buckets.values() {
            for (_, address) in bucket {
                let value = *address as *const SmemValue;
                let references =
                    unsafe { ptr::read_volatile(ptr::addr_of!((*value).dwReference)) } as i64;
                let length = unsafe { (*value).dwLength } as i64;
                counter -= std::mem::size_of::<SmemValue>() as i64;
                counter += (references - 1) * length;
            }
        }
    }
    (counter / 1024) as u32
}

#[no_mangle]
pub unsafe extern "C" fn xr_smem_dump(path: *const c_char) -> bool {
    if path.is_null() {
        return false;
    }
    let path = CStr::from_ptr(path).to_bytes();
    let mut output = String::new();
    for shard in shards() {
        let state = shard.lock().unwrap_or_else(|error| error.into_inner());
        for bucket in state.buckets.values() {
            for (_, address) in bucket {
                let value = *address as *const SmemValue;
                output.push_str(&format!(
                    "{:4} : crc[{:6x}], {} bytes\n",
                    (*value).dwReference,
                    (*value).dwCRC,
                    (*value).dwLength
                ));
            }
        }
    }
    std::fs::write(Path::new(&ansi_to_os(path)), output).is_ok()
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::archive::crc32;

    struct Guard;

    impl Drop for Guard {
        fn drop(&mut self) {
            xr_smem_clean();
        }
    }

    #[test]
    fn layout_matches_cpp() {
        assert_eq!(std::mem::size_of::<SmemValue>(), 16);
    }

    #[test]
    fn docks_identical_data() {
        let _lock = crate::threads::test_lock();
        let _guard = Guard;
        let payload = [1u8, 2, 3, 4, 5];
        let crc = crc32(&payload);
        let first = unsafe { xr_smem_dock(crc, payload.len() as u32, payload.as_ptr().cast()) };
        let second = unsafe { xr_smem_dock(crc, payload.len() as u32, payload.as_ptr().cast()) };
        assert!(!first.is_null());
        assert_eq!(first, second);
        unsafe {
            assert_eq!((*first).dwLength, payload.len() as u32);
            assert_eq!((*first).dwCRC, crc);
            assert_eq!(
                std::slice::from_raw_parts(value_ptr(first), payload.len()),
                payload
            );
        }
    }
}
