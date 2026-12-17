//! General purpose allocator for the engine, replacing ptmalloc3/CRT malloc.
//!
//! Design is inspired by mimalloc:
//! - small requests are carved from 64 KiB+ VirtualAlloc segments into
//!   size classes;
//! - every thread keeps a small cache of free blocks (via FLS, so threads
//!   created by C++ flush their caches when they exit);
//! - the global per-class lists are protected by tiny spinlocks;
//! - large requests go straight to VirtualAlloc;
//! - aligned requests up to 512 bytes are carved from padded small blocks
//!   (a 32 byte aligned header is written inside the block), larger
//!   alignments get their own VirtualAlloc mapping.
//!
//! Every block carries a 16 byte header immediately in front of the payload,
//! so `free` does not need to know the allocation size. Header magic detects
//! double frees and pointers from a foreign allocator while the memory is
//! still mapped; VirtualAlloc-backed blocks (large/aligned) are unmapped on
//! free, so a repeated free of those faults instead of aborting.
//!
//! FLS is officially fiber-local, not thread-local. The engine does not use
//! fibers, so the caches are per thread in practice, but a fiber switch would
//! switch caches as well.
//!
//! Small-block segments are retained for the lifetime of the process (like
//! mimalloc's default behaviour); only live/free block lists change over time.

#![allow(clippy::missing_safety_doc)]

#[cfg(not(windows))]
compile_error!("xr_memory requires Windows (VirtualAlloc/FLS)");

use core::alloc::{GlobalAlloc, Layout};
use core::ffi::c_void;
use core::ptr;
use core::sync::atomic::{AtomicBool, AtomicPtr, AtomicUsize, Ordering};
use std::sync::Once;

const MEM_COMMIT: u32 = 0x0000_1000;
const MEM_RESERVE: u32 = 0x0000_2000;
const MEM_RELEASE: u32 = 0x0000_8000;
const PAGE_READWRITE: u32 = 0x04;
const FLS_OUT_OF_INDEXES: u32 = 0xFFFF_FFFF;

pub(crate) const HEADER_SIZE: usize = 16;
pub(crate) const MIN_ALIGN: usize = 16;
const SMALL_MAX: usize = 16_384;
const SEGMENT_GRANULARITY: usize = 0x1_0000;
const SIZE_GRANULARITY: usize = 0x1000;
const TLS_CACHE_MAX: u32 = 48;

pub(crate) const MAGIC_LIVE: u32 = 0x5852_4D41;
pub(crate) const MAGIC_FREED: u32 = 0x4445_4144;

pub(crate) const CLASS_LARGE: u16 = u16::MAX;
const FLAG_ALIGNED: u16 = 0x0001;
const FLAG_MMAP: u16 = 0x0002;

const ALIGNED_HEADER_SIZE: usize = 32;
const MAX_SMALL_ALIGN: usize = 512;
const ALIGNED_SENTINEL: u32 = 0x414C_4E47;

pub(crate) const CLASS_COUNT: usize = 36;
pub(crate) const CLASS_SIZES: [usize; CLASS_COUNT] = [
    16, 32, 48, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 448, 512, 640, 768, 896, 1024,
    1280, 1536, 1792, 2048, 2560, 3072, 3584, 4096, 5120, 6144, 7168, 8192, 10240, 12288, 14336,
    16384,
];

unsafe extern "system" {
    fn VirtualAlloc(
        lp_address: *mut c_void,
        size: usize,
        allocation_type: u32,
        protect: u32,
    ) -> *mut c_void;
    fn VirtualFree(lp_address: *mut c_void, size: usize, free_type: u32) -> i32;
    fn FlsAlloc(callback: Option<unsafe extern "system" fn(*mut c_void)>) -> u32;
    fn FlsGetValue(key: u32) -> *mut c_void;
    fn FlsSetValue(key: u32, value: *mut c_void) -> i32;
}

#[repr(C)]
pub(crate) struct BlockHeader {
    pub(crate) magic: u32,
    pub(crate) class: u16,
    pub(crate) flags: u16,
    pub(crate) capacity: u32,
    pub(crate) aux: u32,
}

#[repr(C)]
struct AlignedHeader {
    magic: u32,
    class: u16,
    flags: u16,
    capacity: u32,
    requested: u32,
    sentinel: u32,
    offset: u32,
    align: u32,
    reserved: u32,
}

pub(crate) struct ClassBin {
    lock: AtomicBool,
    growing: AtomicBool,
    head: AtomicPtr<u8>,
    count: AtomicUsize,
}

impl ClassBin {
    const fn new() -> Self {
        Self {
            lock: AtomicBool::new(false),
            growing: AtomicBool::new(false),
            head: AtomicPtr::new(ptr::null_mut()),
            count: AtomicUsize::new(0),
        }
    }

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
}

pub(crate) static BINS: [ClassBin; CLASS_COUNT] = [const { ClassBin::new() }; CLASS_COUNT];

pub(crate) struct TlsCache {
    heads: [*mut u8; CLASS_COUNT],
    tails: [*mut u8; CLASS_COUNT],
    counts: [u32; CLASS_COUNT],
}

impl TlsCache {
    const fn empty() -> Self {
        Self {
            heads: [ptr::null_mut(); CLASS_COUNT],
            tails: [ptr::null_mut(); CLASS_COUNT],
            counts: [0; CLASS_COUNT],
        }
    }

    unsafe fn pop(&mut self, class: usize) -> *mut u8 {
        let head = self.heads[class];
        if head.is_null() {
            return ptr::null_mut();
        }
        let next = *(head as *mut *mut u8);
        self.heads[class] = next;
        if next.is_null() {
            self.tails[class] = ptr::null_mut();
        }
        self.counts[class] -= 1;
        head
    }

    unsafe fn push(&mut self, class: usize, payload: *mut u8) -> bool {
        if self.counts[class] >= TLS_CACHE_MAX {
            return false;
        }
        if self.heads[class].is_null() {
            self.tails[class] = payload;
        }
        *(payload as *mut *mut u8) = self.heads[class];
        self.heads[class] = payload;
        self.counts[class] += 1;
        true
    }
}

static FLS_KEY: AtomicUsize = AtomicUsize::new(usize::MAX);
static FLS_DISABLED: AtomicBool = AtomicBool::new(false);
static FLS_INIT: Once = Once::new();
static LIVE_BYTES: AtomicUsize = AtomicUsize::new(0);
static LIVE_BLOCKS: AtomicUsize = AtomicUsize::new(0);
static ALLOC_CALLS: AtomicUsize = AtomicUsize::new(0);

std::thread_local! {
    static IN_FLS_DESTRUCTOR: core::cell::Cell<bool> = const { core::cell::Cell::new(false) };
}

#[cold]
pub(crate) fn allocator_abort() -> ! {
    std::process::abort()
}

fn fls_key() -> Option<u32> {
    FLS_INIT.call_once(|| {
        let key = unsafe { FlsAlloc(Some(fls_destructor)) };
        if key == FLS_OUT_OF_INDEXES {
            FLS_DISABLED.store(true, Ordering::Release);
        } else {
            FLS_KEY.store(key as usize, Ordering::Release);
        }
    });
    if FLS_DISABLED.load(Ordering::Acquire) {
        None
    } else {
        Some(FLS_KEY.load(Ordering::Acquire) as u32)
    }
}

pub(crate) unsafe fn tls_cache_mut() -> Option<*mut TlsCache> {
    if IN_FLS_DESTRUCTOR.with(|flag| flag.get()) {
        return None;
    }
    let key = fls_key()?;
    let mut value = FlsGetValue(key) as *mut TlsCache;
    if value.is_null() {
        let raw = VirtualAlloc(
            ptr::null_mut(),
            SIZE_GRANULARITY,
            MEM_COMMIT | MEM_RESERVE,
            PAGE_READWRITE,
        ) as *mut TlsCache;
        if raw.is_null() {
            return None;
        }
        ptr::write(raw, TlsCache::empty());
        if FlsSetValue(key, raw as *mut c_void) == 0 {
            let _ = VirtualFree(raw as *mut c_void, 0, MEM_RELEASE);
            return None;
        }
        value = raw;
    }
    Some(value)
}

unsafe extern "system" fn fls_destructor(value: *mut c_void) {
    if value.is_null() {
        return;
    }
    IN_FLS_DESTRUCTOR.with(|flag| flag.set(true));
    let cache = value as *mut TlsCache;
    for (class, bin) in BINS.iter().enumerate() {
        let head = (*cache).heads[class];
        if !head.is_null() {
            let count = (*cache).counts[class] as usize;
            let tail = (*cache).tails[class];
            bin_push_list_to(bin, head, tail, count);
        }
        (*cache).heads[class] = ptr::null_mut();
        (*cache).tails[class] = ptr::null_mut();
        (*cache).counts[class] = 0;
    }
    let _ = VirtualFree(value, 0, MEM_RELEASE);
    IN_FLS_DESTRUCTOR.with(|flag| flag.set(false));
}

#[inline]
pub(crate) unsafe fn header_of(payload: *mut u8) -> *mut BlockHeader {
    payload.sub(HEADER_SIZE) as *mut BlockHeader
}

#[inline]
pub(crate) fn class_for(size: usize) -> Option<usize> {
    if size > SMALL_MAX {
        return None;
    }
    let mut lo = 0usize;
    let mut hi = CLASS_COUNT;
    while lo < hi {
        let mid = (lo + hi) / 2;
        if CLASS_SIZES[mid] < size {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if lo == CLASS_COUNT {
        None
    } else {
        Some(lo)
    }
}

fn segment_size_for(class: usize) -> usize {
    let span = HEADER_SIZE + CLASS_SIZES[class];
    let want = span.saturating_mul(8).max(SEGMENT_GRANULARITY);
    (want + SEGMENT_GRANULARITY - 1) & !(SEGMENT_GRANULARITY - 1)
}

unsafe fn create_segment(class: usize) -> (*mut u8, *mut u8, usize) {
    let size = segment_size_for(class);
    let base = VirtualAlloc(
        ptr::null_mut(),
        size,
        MEM_COMMIT | MEM_RESERVE,
        PAGE_READWRITE,
    ) as *mut u8;
    if base.is_null() {
        return (ptr::null_mut(), ptr::null_mut(), 0);
    }
    let span = HEADER_SIZE + CLASS_SIZES[class];
    let count = size / span;
    let mut head: *mut u8 = ptr::null_mut();
    let mut tail: *mut u8 = ptr::null_mut();
    let mut i = count;
    while i > 0 {
        i -= 1;
        let block = base.add(i * span);
        let header = block as *mut BlockHeader;
        (*header).magic = MAGIC_FREED;
        (*header).class = class as u16;
        (*header).flags = 0;
        (*header).capacity = CLASS_SIZES[class] as u32;
        (*header).aux = 0;
        let payload = block.add(HEADER_SIZE);
        if i + 1 == count {
            tail = payload;
        }
        *(payload as *mut *mut u8) = head;
        head = payload;
    }
    (head, tail, count)
}

unsafe fn bin_push_single(bin: &ClassBin, payload: *mut u8) {
    bin.lock();
    *(payload as *mut *mut u8) = bin.head.load(Ordering::Relaxed);
    bin.head.store(payload, Ordering::Relaxed);
    bin.count.fetch_add(1, Ordering::Relaxed);
    bin.unlock();
}

unsafe fn bin_push_list_to(bin: &ClassBin, head: *mut u8, tail: *mut u8, count: usize) {
    if head.is_null() || tail.is_null() || count == 0 {
        return;
    }
    bin.lock();
    *(tail as *mut *mut u8) = bin.head.load(Ordering::Relaxed);
    bin.head.store(head, Ordering::Relaxed);
    bin.count.fetch_add(count, Ordering::Relaxed);
    bin.unlock();
}

unsafe fn bin_push_one(class: usize, payload: *mut u8) {
    let bin = &BINS[class];
    bin_push_single(bin, payload);
}

unsafe fn bin_pop_from(bin: &ClassBin) -> *mut u8 {
    bin.lock();
    let head = bin.head.load(Ordering::Relaxed);
    if !head.is_null() {
        bin.head.store(*(head as *mut *mut u8), Ordering::Relaxed);
        bin.count.fetch_sub(1, Ordering::Relaxed);
    }
    bin.unlock();
    head
}

unsafe fn bin_pop(class: usize) -> *mut u8 {
    bin_pop_from(&BINS[class])
}

#[inline]
unsafe fn mark_live(payload: *mut u8, class: usize, requested: usize) {
    let header = header_of(payload);
    (*header).magic = MAGIC_LIVE;
    (*header).capacity = CLASS_SIZES[class] as u32;
    (*header).aux = requested as u32;
}

unsafe fn grow_bin(class: usize, requested: usize) -> *mut u8 {
    let bin = &BINS[class];
    loop {
        if bin
            .growing
            .compare_exchange(false, true, Ordering::Acquire, Ordering::Relaxed)
            .is_ok()
        {
            let (head, tail, count) = create_segment(class);
            if head.is_null() {
                bin.growing.store(false, Ordering::Release);
                return ptr::null_mut();
            }
            let first = head;
            let rest = *(first as *mut *mut u8);
            *(first as *mut *mut u8) = ptr::null_mut();
            if count > 1 {
                bin_push_list_to(bin, rest, tail, count - 1);
            }
            mark_live(first, class, requested);
            bin.growing.store(false, Ordering::Release);
            return first;
        }
        while bin.growing.load(Ordering::Acquire) {
            core::hint::spin_loop();
        }
        let payload = bin_pop(class);
        if !payload.is_null() {
            mark_live(payload, class, requested);
            return payload;
        }
    }
}

unsafe fn alloc_small(class: usize, requested: usize) -> *mut u8 {
    if let Some(cache) = tls_cache_mut() {
        let payload = (*cache).pop(class);
        if !payload.is_null() {
            mark_live(payload, class, requested);
            return payload;
        }
    }
    let payload = bin_pop(class);
    if !payload.is_null() {
        mark_live(payload, class, requested);
        return payload;
    }
    grow_bin(class, requested)
}

unsafe fn alloc_large(size: usize) -> *mut u8 {
    let total = match size
        .checked_add(HEADER_SIZE)
        .and_then(|value| value.checked_add(SIZE_GRANULARITY - 1))
    {
        Some(value) => value & !(SIZE_GRANULARITY - 1),
        None => return ptr::null_mut(),
    };
    if total > u32::MAX as usize {
        return ptr::null_mut();
    }
    let base = VirtualAlloc(
        ptr::null_mut(),
        total,
        MEM_COMMIT | MEM_RESERVE,
        PAGE_READWRITE,
    ) as *mut u8;
    if base.is_null() {
        return ptr::null_mut();
    }
    let header = base as *mut BlockHeader;
    (*header).magic = MAGIC_LIVE;
    (*header).class = CLASS_LARGE;
    (*header).flags = 0;
    (*header).capacity = (total - HEADER_SIZE) as u32;
    (*header).aux = size as u32;
    base.add(HEADER_SIZE)
}

unsafe fn alloc_aligned(size: usize, align: usize) -> *mut u8 {
    if !align.is_power_of_two() || align > (1usize << 30) {
        return ptr::null_mut();
    }
    let min_needed = match size.checked_add(ALIGNED_HEADER_SIZE) {
        Some(value) => value,
        None => return ptr::null_mut(),
    };
    if align <= MAX_SMALL_ALIGN {
        if let Some(mut class) = class_for(min_needed) {
            while class < CLASS_COUNT {
                if CLASS_SIZES[class] < min_needed {
                    break;
                }
                let original = alloc_small(class, size);
                if !original.is_null() {
                    let aligned_address = (original as usize)
                        .checked_add(ALIGNED_HEADER_SIZE)
                        .and_then(|value| value.checked_add(align - 1))
                        .map(|value| value & !(align - 1));
                    if let Some(aligned_address) = aligned_address {
                        let offset = aligned_address - original as usize;
                        let end = offset.checked_add(size);
                        if offset >= ALIGNED_HEADER_SIZE
                            && end.is_some_and(|end| end <= CLASS_SIZES[class])
                        {
                            let payload = aligned_address as *mut u8;
                            let header = payload.sub(ALIGNED_HEADER_SIZE) as *mut AlignedHeader;
                            (*header).magic = MAGIC_LIVE;
                            (*header).class = class as u16;
                            (*header).flags = FLAG_ALIGNED;
                            (*header).capacity = (CLASS_SIZES[class] - offset) as u32;
                            (*header).requested = size as u32;
                            (*header).sentinel = ALIGNED_SENTINEL;
                            (*header).offset = offset as u32;
                            (*header).align = align as u32;
                            (*header).reserved = 0;
                            return payload;
                        }
                    }
                    free_small(class, original);
                }
                class += 1;
            }
        }
    }
    let total = match size
        .checked_add(align)
        .and_then(|value| value.checked_add(ALIGNED_HEADER_SIZE))
        .and_then(|value| value.checked_add(64))
        .and_then(|value| value.checked_add(SIZE_GRANULARITY - 1))
    {
        Some(value) => value & !(SIZE_GRANULARITY - 1),
        None => return ptr::null_mut(),
    };
    if total > u32::MAX as usize {
        return ptr::null_mut();
    }
    let raw = VirtualAlloc(
        ptr::null_mut(),
        total,
        MEM_COMMIT | MEM_RESERVE,
        PAGE_READWRITE,
    ) as *mut u8;
    if raw.is_null() {
        return ptr::null_mut();
    }
    let payload_address = match (raw as usize)
        .checked_add(ALIGNED_HEADER_SIZE)
        .and_then(|value| value.checked_add(align - 1))
    {
        Some(value) => value & !(align - 1),
        None => {
            let _ = VirtualFree(raw as *mut c_void, 0, MEM_RELEASE);
            return ptr::null_mut();
        }
    };
    let end = match payload_address.checked_add(size) {
        Some(value) => value,
        None => {
            let _ = VirtualFree(raw as *mut c_void, 0, MEM_RELEASE);
            return ptr::null_mut();
        }
    };
    let raw_address = raw as usize;
    let raw_end = match raw_address.checked_add(total) {
        Some(value) => value,
        None => {
            let _ = VirtualFree(raw as *mut c_void, 0, MEM_RELEASE);
            return ptr::null_mut();
        }
    };
    let offset = match payload_address.checked_sub(raw_address) {
        Some(value) => value,
        None => {
            let _ = VirtualFree(raw as *mut c_void, 0, MEM_RELEASE);
            return ptr::null_mut();
        }
    };
    if offset < ALIGNED_HEADER_SIZE || end > raw_end {
        let _ = VirtualFree(raw as *mut c_void, 0, MEM_RELEASE);
        return ptr::null_mut();
    }
    let payload = payload_address as *mut u8;
    let header = payload.sub(ALIGNED_HEADER_SIZE) as *mut AlignedHeader;
    (*header).magic = MAGIC_LIVE;
    (*header).class = CLASS_LARGE;
    (*header).flags = FLAG_ALIGNED | FLAG_MMAP;
    (*header).capacity = (total - offset) as u32;
    (*header).requested = size as u32;
    (*header).sentinel = ALIGNED_SENTINEL;
    (*header).offset = offset as u32;
    (*header).align = align as u32;
    (*header).reserved = 0;
    payload
}

pub(crate) unsafe fn alloc_impl(size: usize, align: usize) -> *mut u8 {
    let size = size.max(1);
    if align > MIN_ALIGN {
        return alloc_aligned(size, align);
    }
    match class_for(size) {
        Some(class) => alloc_small(class, size),
        None => alloc_large(size),
    }
}

unsafe fn flush_half(cache: *mut TlsCache, class: usize) {
    let total = (*cache).counts[class];
    if total == 0 {
        return;
    }
    let keep = total / 2;
    let flush_count = (total - keep) as usize;
    let mut head = (*cache).heads[class];
    let mut last = ptr::null_mut::<u8>();
    let mut walked = 0usize;
    while walked < flush_count && !head.is_null() {
        last = head;
        head = *(head as *mut *mut u8);
        walked += 1;
    }
    if !last.is_null() {
        *(last as *mut *mut u8) = ptr::null_mut();
        let flush_head = (*cache).heads[class];
        (*cache).heads[class] = head;
        (*cache).counts[class] = total - walked as u32;
        if head.is_null() {
            (*cache).tails[class] = ptr::null_mut();
        }
        bin_push_list_to(&BINS[class], flush_head, last, walked);
    }
}

unsafe fn free_small(class: usize, payload: *mut u8) {
    let header = header_of(payload);
    (*header).magic = MAGIC_FREED;
    if let Some(cache) = tls_cache_mut() {
        if (*cache).push(class, payload) {
            return;
        }
        flush_half(cache, class);
        if (*cache).push(class, payload) {
            return;
        }
    }
    bin_push_one(class, payload);
}

pub(crate) unsafe fn free_impl(payload: *mut u8) {
    if payload.is_null() {
        return;
    }
    let marker = *(payload.sub(HEADER_SIZE) as *const u32);
    if marker == ALIGNED_SENTINEL {
        let header = payload.sub(ALIGNED_HEADER_SIZE) as *mut AlignedHeader;
        if (*header).magic != MAGIC_LIVE {
            allocator_abort();
        }
        (*header).magic = MAGIC_FREED;
        let offset = (*header).offset as usize;
        if offset < ALIGNED_HEADER_SIZE {
            allocator_abort();
        }
        let raw = payload.sub(offset);
        if (*header).flags & FLAG_MMAP != 0 {
            let _ = VirtualFree(raw as *mut c_void, 0, MEM_RELEASE);
        } else {
            let class = (*header).class as usize;
            if class >= CLASS_COUNT {
                allocator_abort();
            }
            free_small(class, raw);
        }
        return;
    }
    if marker != MAGIC_LIVE {
        allocator_abort();
    }
    let header = header_of(payload);
    let class = (*header).class;
    if class == CLASS_LARGE {
        (*header).magic = MAGIC_FREED;
        let _ = VirtualFree(payload.sub(HEADER_SIZE) as *mut c_void, 0, MEM_RELEASE);
        return;
    }
    let class = class as usize;
    if class >= CLASS_COUNT {
        allocator_abort();
    }
    free_small(class, payload);
}

pub(crate) unsafe fn realloc_impl(payload: *mut u8, new_size: usize) -> *mut u8 {
    if payload.is_null() {
        return alloc_impl(new_size, MIN_ALIGN);
    }
    if new_size == 0 {
        free_impl(payload);
        return ptr::null_mut();
    }
    let marker = *(payload.sub(HEADER_SIZE) as *const u32);
    if marker == ALIGNED_SENTINEL {
        let header = payload.sub(ALIGNED_HEADER_SIZE) as *mut AlignedHeader;
        if (*header).magic != MAGIC_LIVE {
            allocator_abort();
        }
        let capacity = (*header).capacity as usize;
        if new_size <= capacity {
            (*header).requested = new_size as u32;
            return payload;
        }
        let requested = (*header).requested as usize;
        let align = (*header).align as usize;
        let new_payload = alloc_aligned(new_size, align);
        if new_payload.is_null() {
            return ptr::null_mut();
        }
        let copy_size = core::cmp::min(requested, new_size);
        ptr::copy_nonoverlapping(payload, new_payload, copy_size);
        free_impl(payload);
        return new_payload;
    }
    if marker != MAGIC_LIVE {
        allocator_abort();
    }
    let header = header_of(payload);
    let capacity = (*header).capacity as usize;
    if new_size <= capacity {
        (*header).aux = new_size as u32;
        return payload;
    }
    let requested = (*header).aux as usize;
    let new_payload = alloc_impl(new_size, MIN_ALIGN);
    if new_payload.is_null() {
        return ptr::null_mut();
    }
    let copy_size = core::cmp::min(requested, new_size);
    ptr::copy_nonoverlapping(payload, new_payload, copy_size);
    free_impl(payload);
    new_payload
}

pub(crate) unsafe fn usable_size_impl(payload: *mut u8) -> usize {
    if payload.is_null() {
        return 0;
    }
    let marker = *(payload.sub(HEADER_SIZE) as *const u32);
    if marker == ALIGNED_SENTINEL {
        let header = payload.sub(ALIGNED_HEADER_SIZE) as *const AlignedHeader;
        if (*header).magic != MAGIC_LIVE {
            return 0;
        }
        return (*header).capacity as usize;
    }
    if marker != MAGIC_LIVE {
        return 0;
    }
    let header = header_of(payload);
    (*header).capacity as usize
}

unsafe fn requested_size_impl(payload: *mut u8) -> usize {
    if payload.is_null() {
        return 0;
    }
    let marker = *(payload.sub(HEADER_SIZE) as *const u32);
    if marker == ALIGNED_SENTINEL {
        let header = payload.sub(ALIGNED_HEADER_SIZE) as *const AlignedHeader;
        if (*header).magic != MAGIC_LIVE {
            return 0;
        }
        return (*header).requested as usize;
    }
    if marker != MAGIC_LIVE {
        return 0;
    }
    let header = header_of(payload);
    (*header).aux as usize
}

#[inline]
fn record_alloc(size: usize) {
    LIVE_BYTES.fetch_add(size.max(1), Ordering::Relaxed);
    LIVE_BLOCKS.fetch_add(1, Ordering::Relaxed);
}

#[inline]
fn record_free(size: usize) {
    LIVE_BYTES.fetch_sub(size, Ordering::Relaxed);
    LIVE_BLOCKS.fetch_sub(1, Ordering::Relaxed);
}

#[inline]
fn record_call() {
    ALLOC_CALLS.fetch_add(1, Ordering::Relaxed);
}

#[inline]
fn record_realloc(old_size: usize, new_size: usize) {
    if new_size >= old_size {
        LIVE_BYTES.fetch_add(new_size - old_size, Ordering::Relaxed);
    } else {
        LIVE_BYTES.fetch_sub(old_size - new_size, Ordering::Relaxed);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_alloc_malloc(size: usize) -> *mut c_void {
    record_call();
    let size = size.max(1);
    let payload = alloc_impl(size, MIN_ALIGN);
    if !payload.is_null() {
        record_alloc(size);
    }
    payload as *mut c_void
}

#[no_mangle]
pub unsafe extern "C" fn xr_alloc_free(payload: *mut c_void) {
    record_call();
    let size = requested_size_impl(payload as *mut u8);
    free_impl(payload as *mut u8);
    if size != 0 {
        record_free(size);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_alloc_realloc(payload: *mut c_void, size: usize) -> *mut c_void {
    record_call();
    let old_size = requested_size_impl(payload as *mut u8);
    if !payload.is_null() && size == 0 {
        realloc_impl(payload as *mut u8, 0);
        if old_size != 0 {
            record_free(old_size);
        }
        return ptr::null_mut();
    }
    let new_size = size.max(1);
    let result = realloc_impl(payload as *mut u8, new_size);
    if result.is_null() {
        return ptr::null_mut();
    }
    if payload.is_null() {
        record_alloc(new_size);
    } else if old_size != 0 {
        record_realloc(old_size, new_size);
    }
    result as *mut c_void
}

#[no_mangle]
pub unsafe extern "C" fn xr_alloc_calloc(count: usize, size: usize) -> *mut c_void {
    record_call();
    let total = match count.checked_mul(size) {
        Some(value) => value,
        None => return ptr::null_mut(),
    };
    let total = total.max(1);
    let payload = alloc_impl(total, MIN_ALIGN);
    if !payload.is_null() {
        ptr::write_bytes(payload, 0, total);
        record_alloc(total);
    }
    payload as *mut c_void
}

#[no_mangle]
pub unsafe extern "C" fn xr_alloc_usable_size(payload: *mut c_void) -> usize {
    usable_size_impl(payload as *mut u8)
}

#[no_mangle]
pub unsafe extern "C" fn xr_alloc_usage(used: *mut u32, blocks: *mut u32) -> u32 {
    let bytes = LIVE_BYTES.load(Ordering::Relaxed);
    let count = LIVE_BLOCKS.load(Ordering::Relaxed);
    if !used.is_null() {
        *used = bytes.min(u32::MAX as usize) as u32;
    }
    if !blocks.is_null() {
        *blocks = count.min(u32::MAX as usize) as u32;
    }
    bytes.min(u32::MAX as usize) as u32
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

pub struct XrAllocator;

unsafe impl GlobalAlloc for XrAllocator {
    unsafe fn alloc(&self, layout: Layout) -> *mut u8 {
        record_call();
        let size = layout.size().max(1);
        let payload = alloc_impl(size, layout.align());
        if !payload.is_null() {
            record_alloc(size);
        }
        payload
    }

    unsafe fn dealloc(&self, ptr: *mut u8, _layout: Layout) {
        record_call();
        let size = requested_size_impl(ptr);
        free_impl(ptr);
        if size != 0 {
            record_free(size);
        }
    }

    unsafe fn alloc_zeroed(&self, layout: Layout) -> *mut u8 {
        record_call();
        let size = layout.size().max(1);
        let payload = alloc_impl(size, layout.align());
        if !payload.is_null() {
            ptr::write_bytes(payload, 0, size);
            record_alloc(size);
        }
        payload
    }
}

#[global_allocator]
static GLOBAL_ALLOCATOR: XrAllocator = XrAllocator;

#[cfg(test)]
mod tests {
    use super::*;

    fn pattern(size: usize, seed: u8) -> Vec<u8> {
        (0..size)
            .map(|i| (i as u8).wrapping_mul(31) ^ seed)
            .collect()
    }

    #[test]
    fn alloc_free_roundtrip() {
        for size in [1usize, 15, 16, 17, 63, 64, 4096, 16384, 16385, 100_000] {
            unsafe {
                let payload = alloc_impl(size, MIN_ALIGN);
                assert!(!payload.is_null(), "size {size}");
                assert_eq!(payload as usize % MIN_ALIGN, 0);
                assert!(usable_size_impl(payload) >= size);
                ptr::write_bytes(payload, 0xAB, size);
                assert_eq!(*payload, 0xAB);
                free_impl(payload);
            }
        }
    }

    #[test]
    fn realloc_preserves_prefix() {
        unsafe {
            let mut payload = alloc_impl(100, MIN_ALIGN);
            let first = pattern(100, 7);
            ptr::copy_nonoverlapping(first.as_ptr(), payload, first.len());
            payload = realloc_impl(payload, 5000);
            assert!(!payload.is_null());
            for (i, byte) in first.iter().enumerate() {
                assert_eq!(*payload.add(i), *byte);
            }
            payload = realloc_impl(payload, 20);
            assert!(!payload.is_null());
            for (i, byte) in first[..20].iter().enumerate() {
                assert_eq!(*payload.add(i), *byte);
            }
            free_impl(payload);
        }
    }

    #[test]
    fn aligned_realloc_keeps_alignment_and_prefix() {
        unsafe {
            let mut payload = alloc_impl(100, 64);
            assert_eq!(payload as usize % 64, 0);
            let first = pattern(100, 11);
            ptr::copy_nonoverlapping(first.as_ptr(), payload, first.len());
            payload = realloc_impl(payload, 5000);
            assert!(!payload.is_null());
            assert_eq!(payload as usize % 64, 0);
            assert!(usable_size_impl(payload) >= 5000);
            for (i, byte) in first.iter().enumerate() {
                assert_eq!(*payload.add(i), *byte);
            }
            free_impl(payload);
        }
    }

    #[test]
    fn aligned_in_place_realloc_keeps_usable_size() {
        unsafe {
            let mut payload = alloc_impl(100, 64);
            let first = pattern(100, 3);
            ptr::copy_nonoverlapping(first.as_ptr(), payload, first.len());
            let usable = usable_size_impl(payload);
            assert!(usable >= 100);
            payload = realloc_impl(payload, 50);
            assert!(!payload.is_null());
            assert_eq!(usable_size_impl(payload), usable);
            let target = core::cmp::min(usable, 90);
            payload = realloc_impl(payload, target);
            assert!(!payload.is_null());
            for (i, byte) in first[..50].iter().enumerate() {
                assert_eq!(*payload.add(i), *byte);
            }
            free_impl(payload);
        }
    }

    #[test]
    fn single_push_does_not_read_stale_links() {
        let bin = ClassBin::new();
        unsafe {
            let mut storage = [0xAAu8; 64];
            let payload = storage.as_mut_ptr();
            bin_push_single(&bin, payload);
            assert_eq!(bin_pop_from(&bin), payload);
        }
    }

    #[test]
    fn calloc_is_zeroed() {
        unsafe {
            let payload = xr_alloc_calloc(123, 7) as *mut u8;
            assert!(!payload.is_null());
            for i in 0..123 * 7 {
                assert_eq!(*payload.add(i), 0);
            }
            xr_alloc_free(payload as *mut c_void);
        }
    }

    #[test]
    fn aligned_allocations() {
        for align in [32usize, 64, 128, 4096] {
            for size in [1usize, 100, 5000, 40_000] {
                unsafe {
                    let payload = alloc_impl(size, align);
                    assert!(!payload.is_null(), "align {align} size {size}");
                    assert_eq!(payload as usize % align, 0);
                    ptr::write_bytes(payload, 0x5A, size);
                    free_impl(payload);
                }
            }
        }
    }

    #[test]
    fn threaded_stress() {
        let mut handles = Vec::new();
        for thread_index in 0..8u64 {
            handles.push(std::thread::spawn(move || {
                let mut seed = 0x1234_5678_9ABC_DEF1u64 ^ thread_index;
                let mut live: Vec<(*mut u8, usize, u8, usize)> = Vec::new();
                for step in 0..20_000usize {
                    seed = seed
                        .wrapping_mul(6_364_136_223_846_793_005)
                        .wrapping_add(1_442_695_040_888_963_407);
                    let random = (seed >> 33) as usize;
                    let reallocate = step % 4 == 0 && !live.is_empty();
                    if reallocate {
                        let index = random % live.len();
                        let (payload, old_size, seed_byte, align) = live[index];
                        let new_size = 1 + (random % 34_000);
                        let new_payload = unsafe { realloc_impl(payload, new_size) };
                        if !new_payload.is_null() {
                            assert_eq!(new_payload as usize % align, 0);
                            let checked = core::cmp::min(old_size, new_size);
                            unsafe {
                                for i in 0..checked.min(64) {
                                    assert_eq!(*new_payload.add(i), seed_byte);
                                }
                                ptr::write_bytes(new_payload, seed_byte, new_size);
                            }
                            live[index] = (new_payload, new_size, seed_byte, align);
                        }
                    } else if live.len() < 48 && (!random.is_multiple_of(3) || live.is_empty()) {
                        let size = 1 + (random % 34_000);
                        let seed_byte = (random & 0xFF) as u8;
                        let align = [MIN_ALIGN, 32, 64, 128][random % 4];
                        unsafe {
                            let payload = alloc_impl(size, align);
                            assert!(!payload.is_null());
                            assert_eq!(payload as usize % align, 0);
                            ptr::write_bytes(payload, seed_byte, size);
                            live.push((payload, size, seed_byte, align));
                        }
                    } else {
                        let index = random % live.len();
                        let (payload, size, seed_byte, _) = live.swap_remove(index);
                        unsafe {
                            for i in 0..size.min(64) {
                                assert_eq!(*payload.add(i), seed_byte);
                            }
                            free_impl(payload);
                        }
                    }
                }
                for (payload, _, _, _) in live {
                    unsafe { free_impl(payload) };
                }
            }));
        }
        for handle in handles {
            handle.join().unwrap();
        }
    }
    #[test]
    fn double_free_aborts_in_subprocess() {
        if std::env::var_os("XR_ALLOC_DOUBLE_FREE_CHILD").is_some() {
            unsafe {
                let payload = alloc_impl(64, MIN_ALIGN);
                assert!(!payload.is_null());
                free_impl(payload);
                free_impl(payload);
            }
            return;
        }
        let exe = std::env::current_exe().expect("current test binary");
        let status = std::process::Command::new(exe)
            .args([
                "--exact",
                "alloc::xr_memory::tests::double_free_aborts_in_subprocess",
                "--nocapture",
            ])
            .env("XR_ALLOC_DOUBLE_FREE_CHILD", "1")
            .status()
            .expect("spawn child test binary");
        assert!(!status.success(), "double free did not abort the child");
    }

    #[test]
    fn global_allocator_through_std_api() {
        use std::alloc::{alloc, dealloc, realloc, Layout};
        unsafe {
            let layout = Layout::from_size_align(200, 32).unwrap();
            let payload = alloc(layout);
            assert!(!payload.is_null());
            assert_eq!(payload as usize % 32, 0);
            ptr::write_bytes(payload, 0x42, 200);
            let new_layout = Layout::from_size_align(6000, 32).unwrap();
            let payload = realloc(payload, layout, 6000);
            assert!(!payload.is_null());
            assert_eq!(payload as usize % 32, 0);
            for i in 0..200 {
                assert_eq!(*payload.add(i), 0x42);
            }
            dealloc(payload, new_layout);
        }
    }
    #[test]
    fn huge_allocation() {
        unsafe {
            let payload = alloc_impl(8 * 1024 * 1024, MIN_ALIGN);
            assert!(!payload.is_null());
            ptr::write_bytes(payload, 0x77, 8 * 1024 * 1024);
            assert_eq!(*payload.add(8 * 1024 * 1024 - 1), 0x77);
            free_impl(payload);
        }
    }
}
