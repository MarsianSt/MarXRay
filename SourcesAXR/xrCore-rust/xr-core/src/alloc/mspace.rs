//! Arena-style allocators backing Lua and collision arenas.
//!
//! Dynamic arenas delegate to the global heap. Fixed arenas carve blocks out
//! of a caller supplied region with size classes and free lists.

#![allow(clippy::missing_safety_doc)]

use core::ffi::c_void;
use core::ptr;
use core::sync::atomic::{AtomicBool, Ordering};

use super::xr_memory::{
    alloc_impl, allocator_abort, class_for, free_impl, header_of, realloc_impl, usable_size_impl,
    BlockHeader, CLASS_COUNT, CLASS_LARGE, CLASS_SIZES, HEADER_SIZE, MAGIC_FREED, MAGIC_LIVE,
    MIN_ALIGN,
};

pub struct XrMspace {
    lock: AtomicBool,
    fixed: bool,
    base: *mut u8,
    size: usize,
    cursor: usize,
    free_small: [*mut u8; CLASS_COUNT],
    free_large: *mut u8,
    allocated: usize,
}

impl XrMspace {
    fn lock(&self) {
        while self
            .lock
            .compare_exchange_weak(false, true, Ordering::Acquire, Ordering::Relaxed)
            .is_err()
        {
            core::hint::spin_loop();
        }
    }

    fn unlock(&self) {
        self.lock.store(false, Ordering::Release);
    }

    unsafe fn fixed_malloc(&mut self, size: usize) -> *mut u8 {
        let size = size.max(1);
        if let Some(class) = class_for(size) {
            let head = self.free_small[class];
            if !head.is_null() {
                self.free_small[class] = *(head as *mut *mut u8);
                let header = header_of(head);
                (*header).magic = MAGIC_LIVE;
                (*header).aux = size as u32;
                self.allocated += (*header).capacity as usize;
                return head;
            }
            let span = HEADER_SIZE + CLASS_SIZES[class];
            let end = match self.cursor.checked_add(span) {
                Some(end) => end,
                None => return ptr::null_mut(),
            };
            if end > self.size {
                return ptr::null_mut();
            }
            let block = self.base.add(self.cursor);
            self.cursor = end;
            let header = block as *mut BlockHeader;
            (*header).magic = MAGIC_LIVE;
            (*header).class = class as u16;
            (*header).flags = 0;
            (*header).capacity = CLASS_SIZES[class] as u32;
            (*header).aux = size as u32;
            self.allocated += CLASS_SIZES[class];
            return block.add(HEADER_SIZE);
        }

        let mut previous: *mut u8 = ptr::null_mut();
        let mut current = self.free_large;
        while !current.is_null() {
            let header = header_of(current);
            if (*header).capacity as usize >= size {
                let next = *(current as *mut *mut u8);
                if previous.is_null() {
                    self.free_large = next;
                } else {
                    *(previous as *mut *mut u8) = next;
                }
                (*header).magic = MAGIC_LIVE;
                (*header).aux = size as u32;
                self.allocated += (*header).capacity as usize;
                return current;
            }
            previous = current;
            current = *(current as *mut *mut u8);
        }

        let payload_size = (size + 15) & !15;
        let span = match HEADER_SIZE.checked_add(payload_size) {
            Some(span) => span,
            None => return ptr::null_mut(),
        };
        let end = match self.cursor.checked_add(span) {
            Some(end) => end,
            None => return ptr::null_mut(),
        };
        if end > self.size {
            return ptr::null_mut();
        }
        let block = self.base.add(self.cursor);
        self.cursor = end;
        let header = block as *mut BlockHeader;
        (*header).magic = MAGIC_LIVE;
        (*header).class = CLASS_LARGE;
        (*header).flags = 0;
        (*header).capacity = payload_size as u32;
        (*header).aux = size as u32;
        self.allocated += payload_size;
        block.add(HEADER_SIZE)
    }

    unsafe fn fixed_free(&mut self, payload: *mut u8) {
        if payload.is_null() {
            return;
        }
        let header = header_of(payload);
        if (*header).magic != MAGIC_LIVE {
            allocator_abort();
        }
        (*header).magic = MAGIC_FREED;
        self.allocated = self.allocated.saturating_sub((*header).capacity as usize);
        if (*header).class == CLASS_LARGE {
            *(payload as *mut *mut u8) = self.free_large;
            self.free_large = payload;
        } else {
            let class = (*header).class as usize;
            if class >= CLASS_COUNT {
                allocator_abort();
            }
            *(payload as *mut *mut u8) = self.free_small[class];
            self.free_small[class] = payload;
        }
    }

    unsafe fn fixed_realloc(&mut self, payload: *mut u8, size: usize) -> *mut u8 {
        if payload.is_null() {
            return self.fixed_malloc(size);
        }
        if size == 0 {
            self.fixed_free(payload);
            return ptr::null_mut();
        }
        let header = header_of(payload);
        if (*header).magic != MAGIC_LIVE {
            allocator_abort();
        }
        let capacity = (*header).capacity as usize;
        if capacity >= size {
            (*header).aux = size as u32;
            return payload;
        }
        let requested = (*header).aux as usize;
        let new_payload = self.fixed_malloc(size);
        if new_payload.is_null() {
            return ptr::null_mut();
        }
        let copy_size = core::cmp::min(requested, size);
        ptr::copy_nonoverlapping(payload, new_payload, copy_size);
        self.fixed_free(payload);
        new_payload
    }

    unsafe fn dynamic_malloc(&mut self, size: usize) -> *mut u8 {
        let payload = alloc_impl(size, MIN_ALIGN);
        if !payload.is_null() {
            self.allocated += usable_size_impl(payload);
        }
        payload
    }

    unsafe fn dynamic_free(&mut self, payload: *mut u8) {
        if payload.is_null() {
            return;
        }
        let size = usable_size_impl(payload);
        free_impl(payload);
        self.allocated = self.allocated.saturating_sub(size);
    }

    unsafe fn dynamic_realloc(&mut self, payload: *mut u8, size: usize) -> *mut u8 {
        if payload.is_null() {
            return self.dynamic_malloc(size);
        }
        if size == 0 {
            self.dynamic_free(payload);
            return ptr::null_mut();
        }
        let old_size = usable_size_impl(payload);
        let new_payload = realloc_impl(payload, size);
        if new_payload.is_null() {
            return ptr::null_mut();
        }
        if new_payload != payload {
            self.allocated = self
                .allocated
                .saturating_sub(old_size)
                .saturating_add(usable_size_impl(new_payload));
        }
        new_payload
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_mspace_create(_capacity: usize) -> *mut XrMspace {
    Box::into_raw(Box::new(XrMspace {
        lock: AtomicBool::new(false),
        fixed: false,
        base: ptr::null_mut(),
        size: 0,
        cursor: 0,
        free_small: [ptr::null_mut(); CLASS_COUNT],
        free_large: ptr::null_mut(),
        allocated: 0,
    }))
}

#[no_mangle]
pub unsafe extern "C" fn xr_mspace_create_with_base(
    base: *mut c_void,
    capacity: usize,
) -> *mut XrMspace {
    if base.is_null() || capacity <= HEADER_SIZE + MIN_ALIGN {
        return ptr::null_mut();
    }
    let raw = base as usize;
    let aligned = (raw + 15) & !15;
    let pad = aligned - raw;
    let size = capacity - pad;
    if size < HEADER_SIZE + MIN_ALIGN {
        return ptr::null_mut();
    }
    Box::into_raw(Box::new(XrMspace {
        lock: AtomicBool::new(false),
        fixed: true,
        base: aligned as *mut u8,
        size,
        cursor: 0,
        free_small: [ptr::null_mut(); CLASS_COUNT],
        free_large: ptr::null_mut(),
        allocated: 0,
    }))
}

#[no_mangle]
pub unsafe extern "C" fn xr_mspace_destroy(msp: *mut XrMspace) -> usize {
    if msp.is_null() {
        return 0;
    }
    let allocated = (*msp).allocated;
    drop(Box::from_raw(msp));
    allocated
}

#[no_mangle]
pub unsafe extern "C" fn xr_mspace_malloc(msp: *mut XrMspace, size: usize) -> *mut c_void {
    if msp.is_null() {
        return ptr::null_mut();
    }
    let msp = &mut *msp;
    msp.lock();
    let payload = if msp.fixed {
        msp.fixed_malloc(size)
    } else {
        msp.dynamic_malloc(size)
    };
    msp.unlock();
    payload as *mut c_void
}

#[no_mangle]
pub unsafe extern "C" fn xr_mspace_realloc(
    msp: *mut XrMspace,
    payload: *mut c_void,
    size: usize,
) -> *mut c_void {
    if msp.is_null() {
        return ptr::null_mut();
    }
    let msp = &mut *msp;
    msp.lock();
    let result = if msp.fixed {
        msp.fixed_realloc(payload as *mut u8, size)
    } else {
        msp.dynamic_realloc(payload as *mut u8, size)
    };
    msp.unlock();
    result as *mut c_void
}

#[no_mangle]
pub unsafe extern "C" fn xr_mspace_calloc(
    msp: *mut XrMspace,
    count: usize,
    size: usize,
) -> *mut c_void {
    let total = match count.checked_mul(size) {
        Some(value) => value,
        None => return ptr::null_mut(),
    };
    let payload = xr_mspace_malloc(msp, total.max(1)) as *mut u8;
    if !payload.is_null() {
        ptr::write_bytes(payload, 0, total);
    }
    payload as *mut c_void
}

#[no_mangle]
pub unsafe extern "C" fn xr_mspace_free(msp: *mut XrMspace, payload: *mut c_void) {
    if msp.is_null() || payload.is_null() {
        return;
    }
    let msp = &mut *msp;
    msp.lock();
    if msp.fixed {
        msp.fixed_free(payload as *mut u8);
    } else {
        msp.dynamic_free(payload as *mut u8);
    }
    msp.unlock();
}

#[no_mangle]
pub unsafe extern "C" fn xr_mspace_allocated_size(msp: *mut XrMspace) -> usize {
    if msp.is_null() {
        return 0;
    }
    let msp = &*msp;
    msp.lock();
    let allocated = msp.allocated;
    msp.unlock();
    allocated
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn fixed_arena_roundtrip() {
        let mut storage = vec![0u8; 1 << 20];
        unsafe {
            let msp =
                xr_mspace_create_with_base(storage.as_mut_ptr() as *mut c_void, storage.len());
            assert!(!msp.is_null());
            let mut block = xr_mspace_malloc(msp, 100) as *mut u8;
            assert!(!block.is_null());
            assert_eq!(block as usize % 16, 0);
            ptr::write_bytes(block, 0x33, 100);
            block = xr_mspace_realloc(msp, block as *mut c_void, 9000) as *mut u8;
            assert!(!block.is_null());
            assert_eq!(*block, 0x33);
            let before = xr_mspace_allocated_size(msp);
            xr_mspace_free(msp, block as *mut c_void);
            assert!(xr_mspace_allocated_size(msp) < before);
            xr_mspace_destroy(msp);
        }
    }

    #[test]
    fn fixed_arena_sees_bounds() {
        let mut storage = vec![0u8; 4096];
        unsafe {
            let msp =
                xr_mspace_create_with_base(storage.as_mut_ptr() as *mut c_void, storage.len());
            assert!(!msp.is_null());
            assert!(xr_mspace_malloc(msp, 1 << 20).is_null());
            xr_mspace_destroy(msp);
        }
    }

    #[test]
    fn dynamic_arena_roundtrip() {
        unsafe {
            let msp = xr_mspace_create(0);
            assert!(!msp.is_null());
            let payload = xr_mspace_malloc(msp, 777) as *mut u8;
            assert!(!payload.is_null());
            ptr::write_bytes(payload, 0x5C, 777);
            assert!(xr_mspace_allocated_size(msp) >= 777);
            let payload = xr_mspace_realloc(msp, payload as *mut c_void, 20000) as *mut u8;
            assert!(!payload.is_null());
            assert_eq!(*payload, 0x5C);
            xr_mspace_free(msp, payload as *mut c_void);
            assert_eq!(xr_mspace_allocated_size(msp), 0);
            xr_mspace_destroy(msp);
        }
    }
}
