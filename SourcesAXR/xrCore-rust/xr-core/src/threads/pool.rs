use std::cell::Cell;
use std::collections::VecDeque;
use std::sync::atomic::{AtomicBool, AtomicU32, AtomicUsize, Ordering};
use std::sync::{Condvar, Mutex, OnceLock};
use std::thread::{self, JoinHandle};

pub(crate) type Work = Box<dyn FnOnce() + Send + 'static>;

struct Pool {
    queue: Mutex<VecDeque<Work>>,
    cv: Condvar,
    done_cv: Condvar,
    active: AtomicUsize,
    running: AtomicBool,
    workers: Mutex<Vec<JoinHandle<()>>>,
    count: AtomicU32,
}

impl Pool {
    fn new() -> Self {
        Self {
            queue: Mutex::new(VecDeque::new()),
            cv: Condvar::new(),
            done_cv: Condvar::new(),
            active: AtomicUsize::new(0),
            running: AtomicBool::new(false),
            workers: Mutex::new(Vec::new()),
            count: AtomicU32::new(0),
        }
    }
}

fn pool() -> &'static Pool {
    static POOL: OnceLock<Pool> = OnceLock::new();
    POOL.get_or_init(Pool::new)
}

fn lock<T>(mutex: &Mutex<T>) -> std::sync::MutexGuard<'_, T> {
    mutex.lock().unwrap_or_else(|e| e.into_inner())
}

thread_local! {
    static DEPTH: Cell<u32> = const { Cell::new(0) };
    static WORKER_ID: Cell<u32> = const { Cell::new(0) };
}

fn run_work(work: Work) {
    let _active = ActiveGuard::new();
    DEPTH.with(|depth| depth.set(depth.get() + 1));
    work();
    DEPTH.with(|depth| depth.set(depth.get() - 1));
}

struct ActiveGuard;

impl ActiveGuard {
    fn new() -> Self {
        pool().active.fetch_add(1, Ordering::AcqRel);
        Self
    }
}

impl Drop for ActiveGuard {
    fn drop(&mut self) {
        let p = pool();
        let _queue = lock(&p.queue);
        p.active.fetch_sub(1, Ordering::AcqRel);
        p.done_cv.notify_all();
    }
}

fn worker_loop() {
    let p = pool();
    loop {
        let work = {
            let mut queue = lock(&p.queue);
            loop {
                if !p.running.load(Ordering::Acquire) {
                    return;
                }
                if let Some(work) = queue.pop_front() {
                    break work;
                }
                queue = p.cv.wait(queue).unwrap_or_else(|e| e.into_inner());
            }
        };
        run_work(work);
    }
}

pub fn initialize(workers: u32) {
    let p = pool();
    shutdown();
    p.running.store(true, Ordering::Release);
    let count = workers.max(1);
    p.count.store(count, Ordering::Release);
    let mut handles = Vec::with_capacity(count as usize);
    for id in 1..=count {
        let handle = thread::Builder::new()
            .name(format!("xr-worker-{id}"))
            .spawn(move || {
                WORKER_ID.with(|cell| cell.set(id));
                worker_loop();
            })
            .expect("spawn xr pool worker");
        handles.push(handle);
    }
    *lock(&p.workers) = handles;
}

pub fn shutdown() {
    let p = pool();
    p.running.store(false, Ordering::Release);
    {
        let _queue = lock(&p.queue);
        p.cv.notify_all();
        p.done_cv.notify_all();
    }
    let current = thread::current().id();
    let mut workers = lock(&p.workers);
    for handle in workers.drain(..) {
        if handle.thread().id() != current {
            let _ = handle.join();
        }
    }
    p.count.store(0, Ordering::Release);
}

pub fn is_running() -> bool {
    pool().running.load(Ordering::Acquire)
}

pub fn num_workers() -> u32 {
    pool().count.load(Ordering::Acquire)
}

pub fn submit(work: Work) {
    let p = pool();
    lock(&p.queue).push_back(work);
    p.cv.notify_one();
}

pub fn notify_all() {
    let p = pool();
    let _queue = lock(&p.queue);
    p.cv.notify_all();
}

pub fn is_inside() -> bool {
    DEPTH.with(|depth| depth.get() > 0)
}

pub fn current_worker() -> u32 {
    WORKER_ID.with(|cell| cell.get())
}

pub fn wait_run<F: Fn() -> bool>(done: F) {
    let p = pool();
    loop {
        if done() {
            return;
        }
        let mut queue = lock(&p.queue);
        loop {
            if done() {
                return;
            }
            if let Some(work) = queue.pop_front() {
                drop(queue);
                run_work(work);
                break;
            }
            if p.active.load(Ordering::Acquire) == 0 {
                queue = p.cv.wait(queue).unwrap_or_else(|e| e.into_inner());
            } else {
                queue = p.done_cv.wait(queue).unwrap_or_else(|e| e.into_inner());
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::threads::test_lock;
    use std::sync::atomic::AtomicUsize;
    use std::sync::Arc;

    #[test]
    fn submitted_work_runs_on_pool() {
        let _guard = test_lock();
        initialize(2);
        assert_eq!(num_workers(), 2);
        let counter = Arc::new(AtomicUsize::new(0));
        let inside = Arc::new(AtomicBool::new(false));
        for _ in 0..64 {
            let counter = Arc::clone(&counter);
            let inside = Arc::clone(&inside);
            submit(Box::new(move || {
                inside.store(is_inside(), Ordering::SeqCst);
                counter.fetch_add(1, Ordering::SeqCst);
            }));
        }
        wait_run(|| counter.load(Ordering::SeqCst) == 64);
        assert!(inside.load(Ordering::SeqCst));
        assert!(!is_inside());
        shutdown();
        assert_eq!(num_workers(), 0);
        assert!(!is_running());
    }

    #[test]
    fn wait_run_wakes_when_active_work_finishes() {
        let _guard = test_lock();
        initialize(4);
        let counter = Arc::new(AtomicUsize::new(0));
        for _ in 0..4 {
            let counter = Arc::clone(&counter);
            submit(Box::new(move || {
                std::thread::sleep(std::time::Duration::from_millis(60));
                counter.fetch_add(1, Ordering::AcqRel);
            }));
        }
        std::thread::sleep(std::time::Duration::from_millis(15));
        wait_run(|| counter.load(Ordering::Acquire) == 4);
        assert_eq!(counter.load(Ordering::Acquire), 4);
        shutdown();
    }

    #[test]
    fn wait_run_executes_without_workers() {
        let _guard = test_lock();
        shutdown();
        let counter = Arc::new(AtomicUsize::new(0));
        for _ in 0..8 {
            let counter = Arc::clone(&counter);
            submit(Box::new(move || {
                counter.fetch_add(1, Ordering::SeqCst);
            }));
        }
        wait_run(|| counter.load(Ordering::SeqCst) == 8);
        assert_eq!(counter.load(Ordering::SeqCst), 8);
    }
}
