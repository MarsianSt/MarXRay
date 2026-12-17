use crate::xr_log::{self, LEVEL_ERROR, LEVEL_INFO};
use std::ffi::c_void;
use std::sync::OnceLock;

const MEM_COMMIT: u32 = 0x1000;
const MEM_RESERVE: u32 = 0x2000;
const MEM_FREE: u32 = 0x10000;
const PROCESS_HEAP_REGION: u16 = 0x0001;
const PROCESS_HEAP_UNCOMMITTED_RANGE: u16 = 0x0002;
const PROCESS_HEAP_ENTRY_BUSY: u16 = 0x0004;
const ERROR_CALL_NOT_IMPLEMENTED: u32 = 120;
const ERROR_NO_MORE_ITEMS: u32 = 259;

#[repr(C)]
struct MemoryBasicInformation {
    base_address: *mut c_void,
    allocation_base: *mut c_void,
    allocation_protect: u32,
    partition_id: u16,
    padding: u16,
    region_size: usize,
    state: u32,
    protect: u32,
    memory_type: u32,
}

#[repr(C)]
struct ProcessHeapEntry {
    lp_data: *mut c_void,
    cb_data: u32,
    cb_overhead: u8,
    i_region_index: u8,
    w_flags: u16,
    data: [u8; 24],
}

#[link(name = "kernel32")]
extern "system" {
    fn VirtualQuery(
        address: *const c_void,
        buffer: *mut MemoryBasicInformation,
        length: usize,
    ) -> usize;
    fn HeapWalk(heap: *mut c_void, entry: *mut ProcessHeapEntry) -> i32;
    fn HeapValidate(heap: *mut c_void, flags: u32, block: *const c_void) -> i32;
    fn GetLastError() -> u32;
}

#[cfg(test)]
#[link(name = "kernel32")]
extern "system" {
    fn HeapCreate(flags: u32, initial_size: usize, maximum_size: usize) -> *mut c_void;
    fn HeapAlloc(heap: *mut c_void, flags: u32, bytes: usize) -> *mut c_void;
    fn HeapFree(heap: *mut c_void, flags: u32, memory: *mut c_void) -> i32;
    fn HeapDestroy(heap: *mut c_void) -> i32;
}

fn query_vminfo() -> (usize, usize, usize) {
    let mut free = 0usize;
    let mut reserved = 0usize;
    let mut committed = 0usize;
    let mut address: *const c_void = std::ptr::null();

    loop {
        let mut info: MemoryBasicInformation = unsafe { std::mem::zeroed() };
        let written = unsafe {
            VirtualQuery(
                address,
                &mut info,
                std::mem::size_of::<MemoryBasicInformation>(),
            )
        };
        if written == 0 {
            break;
        }

        match info.state {
            MEM_FREE => free += info.region_size,
            MEM_RESERVE => reserved += info.region_size,
            MEM_COMMIT => committed += info.region_size,
            _ => {}
        }

        if info.region_size == 0 {
            break;
        }
        address = info.base_address.wrapping_add(info.region_size) as *const c_void;
    }

    (free, reserved, committed)
}

fn fatal(message: &str) -> ! {
    xr_log::push(LEVEL_ERROR, b"engine", message.as_bytes());
    xr_log::flush();
    std::process::abort()
}

fn heap_usage(heap: *mut c_void) -> (u32, u32, u32) {
    let mut total = 0u32;
    let mut used = 0u32;
    let mut free = 0u32;
    let mut first = true;
    let mut entry: ProcessHeapEntry = unsafe { std::mem::zeroed() };

    loop {
        if unsafe { HeapWalk(heap, &mut entry) } == 0 {
            let error = unsafe { GetLastError() };
            if error == ERROR_NO_MORE_ITEMS || error == ERROR_CALL_NOT_IMPLEMENTED {
                break;
            }
            fatal(if first {
                "bad start of heap"
            } else {
                "bad node in heap"
            });
        }
        first = false;

        if entry.w_flags & (PROCESS_HEAP_REGION | PROCESS_HEAP_UNCOMMITTED_RANGE) != 0 {
            continue;
        }

        if entry.w_flags & PROCESS_HEAP_ENTRY_BUSY != 0 {
            if unsafe { HeapValidate(heap, 0, entry.lp_data) } == 0 {
                fatal("bad node in heap");
            }
            total = total.wrapping_add(entry.cb_data);
            used = used.wrapping_add(1);
        } else {
            free = free.wrapping_add(1);
        }
    }

    (total, used, free)
}

#[no_mangle]
pub unsafe extern "C" fn vminfo(free: *mut usize, reserved: *mut usize, committed: *mut usize) {
    let (current_free, current_reserved, current_committed) = query_vminfo();
    if !free.is_null() {
        *free = current_free;
    }
    if !reserved.is_null() {
        *reserved = current_reserved;
    }
    if !committed.is_null() {
        *committed = current_committed;
    }
}

#[no_mangle]
pub extern "C" fn log_vminfo() {
    let (free, reserved, committed) = query_vminfo();
    let line = format!(
        "* [win32]: free[{} K], reserved[{} K], committed[{} K]",
        free / 1024,
        reserved / 1024,
        committed / 1024
    );
    xr_log::push(LEVEL_INFO, b"engine", line.as_bytes());
}

#[no_mangle]
pub unsafe extern "C" fn mem_usage_impl(
    heap_handle: *mut c_void,
    blocks_used: *mut u32,
    blocks_free: *mut u32,
) -> u32 {
    static NO_MEMORY_USAGE: OnceLock<bool> = OnceLock::new();
    let disabled = *NO_MEMORY_USAGE.get_or_init(|| {
        std::env::args_os().any(|arg| arg.to_string_lossy().contains("-no_memory_usage"))
    });
    if disabled {
        return 0;
    }

    let (total, used, free) = heap_usage(heap_handle);
    if !blocks_free.is_null() {
        *blocks_free = 1024u32.wrapping_mul(free);
    }
    if !blocks_used.is_null() {
        *blocks_used = 1024u32.wrapping_mul(used);
    }
    total
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn virtual_memory_totals_are_nonzero() {
        let (free, reserved, committed) = query_vminfo();
        assert!(free > 0);
        assert!(reserved + committed > 0);
    }

    #[test]
    fn c_abi_vminfo_writes_outputs() {
        let mut free = 0usize;
        let mut reserved = 0usize;
        let mut committed = 0usize;
        unsafe { vminfo(&mut free, &mut reserved, &mut committed) };
        assert!(free > 0);
        assert!(reserved + committed > 0);
    }

    #[test]
    fn mem_usage_reads_private_heap() {
        unsafe {
            let heap = HeapCreate(0, 0, 0);
            assert!(!heap.is_null());
            let block = HeapAlloc(heap, 0, 64);
            assert!(!block.is_null());

            let mut used = 0u32;
            let mut free = 0u32;
            let total = mem_usage_impl(heap, &mut used, &mut free);
            assert!(total >= 64);
            assert!(used >= 1024);

            HeapFree(heap, 0, block);
            HeapDestroy(heap);
        }
    }
}
