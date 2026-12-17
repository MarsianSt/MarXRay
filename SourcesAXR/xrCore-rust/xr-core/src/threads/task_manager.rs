use core::ffi::c_void;
use std::mem;
use std::sync::atomic::{AtomicU32, AtomicUsize, Ordering};
use std::sync::{Arc, Mutex, OnceLock};

use super::pool;

pub type SimpleFn = unsafe extern "C" fn(user: *mut c_void, thread: u32);
pub type RangeFn = unsafe extern "C" fn(user: *mut c_void, start: u32, end: u32, thread: u32);
pub type DoneFn = unsafe extern "C" fn(user: *mut c_void);

enum JobKind {
    Simple(SimpleFn),
    Range {
        func: RangeFn,
        set_size: u32,
        min_range: u32,
    },
}

struct Job {
    kind: JobKind,
    user: *mut c_void,
    done: Option<DoneFn>,
    after: Mutex<Option<Arc<Job>>>,
    outstanding: AtomicUsize,
    next: AtomicU32,
}

unsafe impl Send for Job {}
unsafe impl Sync for Job {}

impl Job {
    fn simple(user: *mut c_void, func: SimpleFn, done: Option<DoneFn>) -> Arc<Self> {
        Arc::new(Self {
            kind: JobKind::Simple(func),
            user,
            done,
            after: Mutex::new(None),
            outstanding: AtomicUsize::new(1),
            next: AtomicU32::new(0),
        })
    }

    fn range(
        user: *mut c_void,
        func: RangeFn,
        set_size: u32,
        min_range: u32,
        done: Option<DoneFn>,
    ) -> Arc<Self> {
        Arc::new(Self {
            kind: JobKind::Range {
                func,
                set_size,
                min_range,
            },
            user,
            done,
            after: Mutex::new(None),
            outstanding: AtomicUsize::new(1),
            next: AtomicU32::new(0),
        })
    }
}

struct TaskState {
    pending: AtomicUsize,
    deferred: Mutex<Vec<(usize, DoneFn)>>,
}

impl TaskState {
    fn new() -> Self {
        Self {
            pending: AtomicUsize::new(0),
            deferred: Mutex::new(Vec::new()),
        }
    }
}

fn state() -> &'static TaskState {
    static STATE: OnceLock<TaskState> = OnceLock::new();
    STATE.get_or_init(TaskState::new)
}

fn lock<T>(mutex: &Mutex<T>) -> std::sync::MutexGuard<'_, T> {
    mutex.lock().unwrap_or_else(|e| e.into_inner())
}

fn push_item(job: Arc<Job>) {
    pool::submit(Box::new(move || run_item(job)));
}

fn run_item(job: Arc<Job>) {
    let thread = pool::current_worker();
    match &job.kind {
        JobKind::Simple(func) => unsafe { func(job.user, thread) },
        JobKind::Range {
            func,
            set_size,
            min_range,
        } => {
            let start = job.next.fetch_add(*min_range, Ordering::Relaxed);
            if start < *set_size {
                let end = start.saturating_add(*min_range).min(*set_size);
                if job.next.load(Ordering::Relaxed) < *set_size {
                    job.outstanding.fetch_add(1, Ordering::AcqRel);
                    push_item(Arc::clone(&job));
                }
                unsafe { func(job.user, start, end, thread) };
            }
        }
    }
    if job.outstanding.fetch_sub(1, Ordering::AcqRel) == 1 {
        complete_job(&job);
    }
}

fn complete_job(job: &Arc<Job>) {
    let after = lock(&job.after).take();
    if let Some(next) = after {
        push_item(next);
    }
    if let Some(done) = job.done {
        lock(&state().deferred).push((job.user as usize, done));
    }
    if state().pending.fetch_sub(1, Ordering::AcqRel) == 1 {
        pool::notify_all();
    }
}

fn flush_deferred() {
    let items = {
        let mut deferred = lock(&state().deferred);
        if deferred.is_empty() {
            return;
        }
        mem::take(&mut *deferred)
    };
    for (user, done) in items {
        unsafe { done(user as *mut c_void) };
    }
}

pub fn initialize(workers: u32) {
    wait_all();
    let workers = if workers == 0 {
        std::thread::available_parallelism()
            .map(|n| n.get() as u32)
            .unwrap_or(1)
            .saturating_sub(2)
            .max(1)
    } else {
        workers
    };
    pool::initialize(workers);
}

pub fn destroy() {
    wait_all();
    pool::shutdown();
}

pub fn is_running() -> bool {
    pool::is_running()
}

pub fn is_inside() -> bool {
    pool::is_inside()
}

pub fn num_threads() -> u32 {
    pool::num_workers()
}

pub fn wait_all() {
    let st = state();
    pool::wait_run(|| st.pending.load(Ordering::Acquire) == 0);
    flush_deferred();
}

fn add_impl(user: *mut c_void, func: SimpleFn, done: Option<DoneFn>) {
    let job = Job::simple(user, func, done);
    state().pending.fetch_add(1, Ordering::AcqRel);
    push_item(job);
}

fn add_range_impl(
    user: *mut c_void,
    func: RangeFn,
    set_size: u32,
    min_range: u32,
    done: Option<DoneFn>,
) {
    let job = Job::range(user, func, set_size, min_range.max(1), done);
    state().pending.fetch_add(1, Ordering::AcqRel);
    push_item(job);
}

fn add_with_completion_impl(
    main_user: *mut c_void,
    main_func: SimpleFn,
    main_done: Option<DoneFn>,
    callback_user: *mut c_void,
    callback_func: SimpleFn,
    callback_done: Option<DoneFn>,
) {
    let callback = Job::simple(callback_user, callback_func, callback_done);
    let main = Job::simple(main_user, main_func, main_done);
    *lock(&main.after) = Some(callback);
    state().pending.fetch_add(2, Ordering::AcqRel);
    push_item(main);
}

#[no_mangle]
pub extern "C" fn xr_task_initialize(workers: u32) {
    initialize(workers);
}

#[no_mangle]
pub extern "C" fn xr_task_destroy() {
    destroy();
}

#[no_mangle]
pub extern "C" fn xr_task_is_running() -> i32 {
    i32::from(is_running())
}

#[no_mangle]
pub extern "C" fn xr_task_is_inside() -> i32 {
    i32::from(is_inside())
}

#[no_mangle]
pub extern "C" fn xr_task_add(user: *mut c_void, func: SimpleFn, done: Option<DoneFn>) {
    add_impl(user, func, done);
}

#[no_mangle]
pub extern "C" fn xr_task_add_range(
    user: *mut c_void,
    func: RangeFn,
    set_size: u32,
    min_range: u32,
    done: Option<DoneFn>,
) {
    add_range_impl(user, func, set_size, min_range, done);
}

#[no_mangle]
pub extern "C" fn xr_task_add_with_completion(
    main_user: *mut c_void,
    main_func: SimpleFn,
    main_done: Option<DoneFn>,
    callback_user: *mut c_void,
    callback_func: SimpleFn,
    callback_done: Option<DoneFn>,
) {
    add_with_completion_impl(
        main_user,
        main_func,
        main_done,
        callback_user,
        callback_func,
        callback_done,
    );
}

#[no_mangle]
pub extern "C" fn xr_task_wait_all() {
    wait_all();
}

#[no_mangle]
pub extern "C" fn xr_task_num_threads() -> u32 {
    num_threads()
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::threads::test_lock;
    use std::ptr;
    use std::sync::atomic::AtomicU8;

    static ORDER: AtomicUsize = AtomicUsize::new(0);
    static INSIDE: AtomicU8 = AtomicU8::new(0);
    static ACTIVE: AtomicUsize = AtomicUsize::new(0);
    static MAX_ACTIVE: AtomicUsize = AtomicUsize::new(0);

    extern "C" fn count_simple(user: *mut c_void, _thread: u32) {
        unsafe { (*(user as *const AtomicUsize)).fetch_add(1, Ordering::SeqCst) };
    }

    extern "C" fn main_order(_user: *mut c_void, _thread: u32) {
        ORDER.store(1, Ordering::SeqCst);
    }

    extern "C" fn callback_order(_user: *mut c_void, _thread: u32) {
        if ORDER.load(Ordering::SeqCst) == 1 {
            ORDER.store(2, Ordering::SeqCst);
        }
    }

    extern "C" fn inside_probe(_user: *mut c_void, _thread: u32) {
        INSIDE.store(u8::from(is_inside()), Ordering::SeqCst);
    }

    struct HitSink {
        hits: Vec<AtomicU8>,
    }

    extern "C" fn fill_hits(user: *mut c_void, start: u32, end: u32, _thread: u32) {
        let sink = unsafe { &*(user as *const HitSink) };
        for i in start..end {
            sink.hits[i as usize].fetch_add(1, Ordering::SeqCst);
        }
    }

    extern "C" fn concurrency_probe(_user: *mut c_void, _start: u32, _end: u32, _thread: u32) {
        let active = ACTIVE.fetch_add(1, Ordering::SeqCst) + 1;
        MAX_ACTIVE.fetch_max(active, Ordering::SeqCst);
        std::thread::sleep(std::time::Duration::from_millis(20));
        ACTIVE.fetch_sub(1, Ordering::SeqCst);
    }

    #[derive(Default)]
    struct RangeNote {
        calls: AtomicUsize,
        covered: AtomicUsize,
    }

    extern "C" fn note_range(user: *mut c_void, start: u32, end: u32, _thread: u32) {
        let note = unsafe { &*(user as *const RangeNote) };
        note.calls.fetch_add(1, Ordering::SeqCst);
        note.covered
            .fetch_add((end - start) as usize, Ordering::SeqCst);
    }

    #[test]
    fn simple_tasks_all_run() {
        let _guard = test_lock();
        xr_task_initialize(2);
        assert!(is_running());
        let counter = AtomicUsize::new(0);
        let user = &counter as *const AtomicUsize as *mut c_void;
        for _ in 0..100 {
            xr_task_add(user, count_simple, None);
        }
        xr_task_wait_all();
        assert_eq!(counter.load(Ordering::SeqCst), 100);
        xr_task_destroy();
        assert!(!is_running());
    }

    #[test]
    fn range_splits_cover_every_index_once() {
        let _guard = test_lock();
        xr_task_initialize(3);
        let sink = HitSink {
            hits: (0..1000).map(|_| AtomicU8::new(0)).collect(),
        };
        let user = &sink as *const HitSink as *mut c_void;
        xr_task_add_range(user, fill_hits, 1000, 7, None);
        xr_task_wait_all();
        for (i, hit) in sink.hits.iter().enumerate() {
            assert_eq!(hit.load(Ordering::SeqCst), 1, "index {i}");
        }
        xr_task_destroy();
    }

    #[test]
    fn min_range_above_set_size_runs_once() {
        let _guard = test_lock();
        xr_task_initialize(2);
        let note = RangeNote::default();
        let user = &note as *const RangeNote as *mut c_void;
        xr_task_add_range(user, note_range, 1, 8, None);
        xr_task_wait_all();
        assert_eq!(note.calls.load(Ordering::SeqCst), 1);
        assert_eq!(note.covered.load(Ordering::SeqCst), 1);
        xr_task_destroy();
    }

    #[test]
    fn range_chunks_run_in_parallel() {
        let _guard = test_lock();
        ACTIVE.store(0, Ordering::SeqCst);
        MAX_ACTIVE.store(0, Ordering::SeqCst);
        xr_task_initialize(4);
        xr_task_add_range(ptr::null_mut(), concurrency_probe, 8, 1, None);
        xr_task_wait_all();
        assert!(
            MAX_ACTIVE.load(Ordering::SeqCst) >= 2,
            "range chunks executed sequentially"
        );
        xr_task_destroy();
    }

    #[test]
    fn completion_runs_after_main() {
        let _guard = test_lock();
        ORDER.store(0, Ordering::SeqCst);
        xr_task_initialize(1);
        xr_task_add_with_completion(
            ptr::null_mut(),
            main_order,
            None,
            ptr::null_mut(),
            callback_order,
            None,
        );
        xr_task_wait_all();
        assert_eq!(ORDER.load(Ordering::SeqCst), 2);
        xr_task_destroy();
    }

    #[test]
    fn is_inside_reports_only_inside_tasks() {
        let _guard = test_lock();
        INSIDE.store(0, Ordering::SeqCst);
        assert!(!is_inside());
        xr_task_initialize(1);
        xr_task_add(ptr::null_mut(), inside_probe, None);
        xr_task_wait_all();
        assert_eq!(INSIDE.load(Ordering::SeqCst), 1);
        assert!(!is_inside());
        xr_task_destroy();
    }

    #[test]
    fn lifecycle_supports_reinitialize() {
        let _guard = test_lock();
        xr_task_initialize(1);
        assert_eq!(num_threads(), 1);
        xr_task_destroy();
        xr_task_initialize(3);
        assert_eq!(num_threads(), 3);
        let counter = AtomicUsize::new(0);
        let user = &counter as *const AtomicUsize as *mut c_void;
        for _ in 0..10 {
            xr_task_add(user, count_simple, None);
        }
        xr_task_wait_all();
        assert_eq!(counter.load(Ordering::SeqCst), 10);
        xr_task_destroy();
    }
}
