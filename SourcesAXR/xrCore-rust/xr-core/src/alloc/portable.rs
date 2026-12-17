use core::ffi::c_void;
use core::ptr;
use core::sync::atomic::{AtomicUsize, Ordering};

unsafe extern "C" {
    fn malloc(size: usize) -> *mut c_void;
    fn calloc(count: usize, size: usize) -> *mut c_void;
    fn realloc(memory: *mut c_void, size: usize) -> *mut c_void;
    fn free(memory: *mut c_void);
    fn malloc_usable_size(memory: *mut c_void) -> usize;
}

static LIVE_BYTES: AtomicUsize = AtomicUsize::new(0);
static LIVE_BLOCKS: AtomicUsize = AtomicUsize::new(0);
static ALLOC_CALLS: AtomicUsize = AtomicUsize::new(0);

#[no_mangle]
pub unsafe extern "C" fn xr_alloc_malloc(size: usize) -> *mut c_void {
    ALLOC_CALLS.fetch_add(1, Ordering::Relaxed);
    let size = size.max(1);
    let memory = malloc(size);
    if !memory.is_null() {
        LIVE_BYTES.fetch_add(size, Ordering::Relaxed);
        LIVE_BLOCKS.fetch_add(1, Ordering::Relaxed);
    }
    memory
}

#[no_mangle]
pub unsafe extern "C" fn xr_alloc_free(memory: *mut c_void) {
    ALLOC_CALLS.fetch_add(1, Ordering::Relaxed);
    if memory.is_null() {
        return;
    }
    let size = malloc_usable_size(memory);
    free(memory);
    if size != 0 {
        let bytes = LIVE_BYTES.load(Ordering::Relaxed);
        LIVE_BYTES.store(bytes.saturating_sub(size), Ordering::Relaxed);
        let blocks = LIVE_BLOCKS.load(Ordering::Relaxed);
        LIVE_BLOCKS.store(blocks.saturating_sub(1), Ordering::Relaxed);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_alloc_realloc(memory: *mut c_void, size: usize) -> *mut c_void {
    ALLOC_CALLS.fetch_add(1, Ordering::Relaxed);
    if !memory.is_null() && size == 0 {
        xr_alloc_free(memory);
        return ptr::null_mut();
    }
    let old_size = if memory.is_null() {
        0
    } else {
        malloc_usable_size(memory)
    };
    let size = size.max(1);
    let result = realloc(memory, size);
    if result.is_null() {
        return ptr::null_mut();
    }
    if memory.is_null() {
        LIVE_BYTES.fetch_add(size, Ordering::Relaxed);
        LIVE_BLOCKS.fetch_add(1, Ordering::Relaxed);
    } else if size >= old_size {
        LIVE_BYTES.fetch_add(size - old_size, Ordering::Relaxed);
    } else {
        let bytes = LIVE_BYTES.load(Ordering::Relaxed);
        LIVE_BYTES.store(bytes.saturating_sub(old_size - size), Ordering::Relaxed);
    }
    result
}

#[no_mangle]
pub unsafe extern "C" fn xr_alloc_calloc(count: usize, size: usize) -> *mut c_void {
    ALLOC_CALLS.fetch_add(1, Ordering::Relaxed);
    let total = match count.checked_mul(size) {
        Some(value) => value.max(1),
        None => return ptr::null_mut(),
    };
    let memory = calloc(1, total);
    if !memory.is_null() {
        LIVE_BYTES.fetch_add(total, Ordering::Relaxed);
        LIVE_BLOCKS.fetch_add(1, Ordering::Relaxed);
    }
    memory
}

#[no_mangle]
pub unsafe extern "C" fn xr_alloc_usable_size(memory: *mut c_void) -> usize {
    if memory.is_null() {
        0
    } else {
        malloc_usable_size(memory)
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_alloc_usage(used: *mut u32, blocks: *mut u32) -> u32 {
    let bytes = LIVE_BYTES.load(Ordering::Relaxed).min(u32::MAX as usize) as u32;
    if !used.is_null() {
        *used = bytes;
    }
    if !blocks.is_null() {
        *blocks = LIVE_BLOCKS.load(Ordering::Relaxed).min(u32::MAX as usize) as u32;
    }
    bytes
}

#[no_mangle]
pub extern "C" fn xr_alloc_calls() -> u32 {
    ALLOC_CALLS.load(Ordering::Relaxed).min(u32::MAX as usize) as u32
}

#[no_mangle]
pub extern "C" fn xr_alloc_reset_calls() {
    ALLOC_CALLS.store(0, Ordering::Relaxed);
}

#[no_mangle]
pub extern "C" fn xr_alloc_compact() {}
