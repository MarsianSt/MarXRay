#![allow(clippy::missing_safety_doc)]
use core::ffi::c_void;
use std::ptr;
use std::sync::atomic::{AtomicBool, AtomicU32, AtomicUsize, Ordering};
use std::sync::{Arc, Mutex};

use super::pool;

pub type JobFn = extern "C" fn(user: *mut c_void, graph: *mut JobGraph, thread: u32);
pub type JobDoneFn = extern "C" fn(user: *mut c_void);

enum Body {
    Rust(Box<dyn FnOnce(&JobContext) + Send + 'static>),
    C {
        user: *mut c_void,
        func: JobFn,
        done: Option<JobDoneFn>,
        graph: *mut JobGraph,
    },
}

unsafe impl Send for Body {}

pub struct Node {
    body: Mutex<Option<Body>>,
    deps: AtomicU32,
    dependents: Mutex<Vec<Arc<Node>>>,
    submitted: AtomicBool,
    started: AtomicBool,
    done: AtomicBool,
}

impl Node {
    fn new(body: Body) -> Arc<Self> {
        Arc::new(Self {
            body: Mutex::new(Some(body)),
            deps: AtomicU32::new(0),
            dependents: Mutex::new(Vec::new()),
            submitted: AtomicBool::new(false),
            started: AtomicBool::new(false),
            done: AtomicBool::new(false),
        })
    }
}

struct GraphState {
    nodes: Vec<Arc<Node>>,
    started: bool,
}

struct GraphInner {
    state: Mutex<GraphState>,
    outstanding: AtomicUsize,
}

pub struct JobGraph {
    inner: Arc<GraphInner>,
}

#[derive(Clone)]
pub struct JobHandle {
    node: Arc<Node>,
}

impl JobHandle {
    pub fn is_done(&self) -> bool {
        self.node.done.load(Ordering::Acquire)
    }
}

pub struct JobContext {
    inner: Arc<GraphInner>,
}

fn lock<T>(mutex: &Mutex<T>) -> std::sync::MutexGuard<'_, T> {
    mutex.lock().unwrap_or_else(|e| e.into_inner())
}

fn submit_node(inner: &Arc<GraphInner>, node: Arc<Node>) {
    let inner = Arc::clone(inner);
    pool::submit(Box::new(move || execute_node(inner, node)));
}

fn execute_node(inner: Arc<GraphInner>, node: Arc<Node>) {
    if node.started.swap(true, Ordering::AcqRel) {
        return;
    }
    let body = lock(&node.body).take();
    if let Some(body) = body {
        let context = JobContext {
            inner: Arc::clone(&inner),
        };
        match body {
            Body::Rust(func) => func(&context),
            Body::C {
                user,
                func,
                done,
                graph,
            } => {
                func(user, graph, pool::current_worker());
                if let Some(done) = done {
                    done(user);
                }
            }
        }
    }
    node.done.store(true, Ordering::Release);
    let ready = {
        let _state = lock(&inner.state);
        let mut dependents = lock(&node.dependents);
        let mut ready = Vec::new();
        for dependent in dependents.drain(..) {
            if dependent.deps.fetch_sub(1, Ordering::AcqRel) == 1 {
                dependent.submitted.store(true, Ordering::Release);
                ready.push(dependent);
            }
        }
        ready
    };
    for dependent in ready {
        submit_node(&inner, dependent);
    }
    inner.outstanding.fetch_sub(1, Ordering::AcqRel);
    pool::notify_all();
}

impl JobGraph {
    pub fn new() -> Self {
        Self {
            inner: Arc::new(GraphInner {
                state: Mutex::new(GraphState {
                    nodes: Vec::new(),
                    started: false,
                }),
                outstanding: AtomicUsize::new(0),
            }),
        }
    }

    pub fn add_job<F>(&self, func: F) -> JobHandle
    where
        F: FnOnce(&JobContext) + Send + 'static,
    {
        self.add_node(Body::Rust(Box::new(func)), None)
    }

    pub fn add_job_after<F>(&self, dependency: &JobHandle, func: F) -> JobHandle
    where
        F: FnOnce(&JobContext) + Send + 'static,
    {
        self.add_node(Body::Rust(Box::new(func)), Some(&dependency.node))
    }

    fn add_node(&self, body: Body, dependency: Option<&Arc<Node>>) -> JobHandle {
        let node = Node::new(body);
        self.inner.outstanding.fetch_add(1, Ordering::AcqRel);
        let submit = {
            let mut state = lock(&self.inner.state);
            state.nodes.push(Arc::clone(&node));
            match dependency {
                Some(dependency) => {
                    if dependency.done.load(Ordering::Acquire) {
                        state.started
                    } else {
                        node.deps.fetch_add(1, Ordering::AcqRel);
                        lock(&dependency.dependents).push(Arc::clone(&node));
                        false
                    }
                }
                None => state.started,
            }
        };
        if submit {
            node.submitted.store(true, Ordering::Release);
            submit_node(&self.inner, Arc::clone(&node));
        }
        JobHandle { node }
    }

    pub fn add_dependency(&self, job: &JobHandle, dependency: &JobHandle) -> bool {
        if Arc::ptr_eq(&job.node, &dependency.node) {
            return false;
        }
        if job.node.submitted.load(Ordering::Acquire) || job.node.started.load(Ordering::Acquire) {
            return false;
        }
        if dependency.node.done.load(Ordering::Acquire) {
            return true;
        }
        let _state = lock(&self.inner.state);
        if dependency.node.done.load(Ordering::Acquire) {
            return true;
        }
        job.node.deps.fetch_add(1, Ordering::AcqRel);
        lock(&dependency.node.dependents).push(Arc::clone(&job.node));
        true
    }

    pub fn run(&self) {
        let ready = {
            let mut state = lock(&self.inner.state);
            if state.started {
                return;
            }
            state.started = true;
            let mut ready = Vec::new();
            for node in &state.nodes {
                if node.deps.load(Ordering::Acquire) == 0 && !node.submitted.load(Ordering::Acquire)
                {
                    node.submitted.store(true, Ordering::Release);
                    ready.push(Arc::clone(node));
                }
            }
            ready
        };
        for node in ready {
            submit_node(&self.inner, node);
        }
    }

    pub fn is_complete(&self) -> bool {
        self.inner.outstanding.load(Ordering::Acquire) == 0
    }

    pub fn wait(&self) {
        self.run();
        let inner = &self.inner;
        pool::wait_run(|| inner.outstanding.load(Ordering::Acquire) == 0);
    }

    pub fn wait_job(&self, job: &JobHandle) {
        self.run();
        let done = &job.node.done;
        pool::wait_run(|| done.load(Ordering::Acquire));
    }

    fn node_from_ptr(&self, ptr: *const Node) -> Option<Arc<Node>> {
        if ptr.is_null() {
            return None;
        }
        let state = lock(&self.inner.state);
        state
            .nodes
            .iter()
            .find(|node| Arc::as_ptr(node) == ptr)
            .cloned()
    }
}

impl Default for JobGraph {
    fn default() -> Self {
        Self::new()
    }
}

impl JobContext {
    pub fn spawn<F>(&self, func: F) -> JobHandle
    where
        F: FnOnce(&JobContext) + Send + 'static,
    {
        self.graph().add_job(func)
    }

    pub fn spawn_after<F>(&self, dependency: &JobHandle, func: F) -> JobHandle
    where
        F: FnOnce(&JobContext) + Send + 'static,
    {
        self.graph().add_job_after(dependency, func)
    }

    pub fn add_dependency(&self, job: &JobHandle, dependency: &JobHandle) -> bool {
        self.graph().add_dependency(job, dependency)
    }

    pub fn wait(&self, job: &JobHandle) {
        let done = &job.node.done;
        pool::wait_run(|| done.load(Ordering::Acquire));
    }

    fn graph(&self) -> JobGraph {
        JobGraph {
            inner: Arc::clone(&self.inner),
        }
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_job_graph_create() -> *mut JobGraph {
    Box::into_raw(Box::new(JobGraph::new()))
}

#[no_mangle]
pub unsafe extern "C" fn xr_job_graph_destroy(graph: *mut JobGraph) {
    if graph.is_null() {
        return;
    }
    let graph = unsafe { Box::from_raw(graph) };
    graph.wait();
}

#[no_mangle]
pub unsafe extern "C" fn xr_job_graph_run(graph: *mut JobGraph) {
    if let Some(graph) = unsafe { graph.as_ref() } {
        graph.run();
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_job_graph_wait(graph: *mut JobGraph) {
    if let Some(graph) = unsafe { graph.as_ref() } {
        graph.wait();
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_job_graph_is_complete(graph: *mut JobGraph) -> i32 {
    match unsafe { graph.as_ref() } {
        Some(graph) => i32::from(graph.is_complete()),
        None => 1,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_job_graph_add(
    graph: *mut JobGraph,
    user: *mut c_void,
    func: Option<JobFn>,
    done: Option<JobDoneFn>,
) -> *const Node {
    let graph_ptr = graph;
    let (Some(graph), Some(func)) = (unsafe { graph.as_ref() }, func) else {
        return ptr::null();
    };
    let body = Body::C {
        user,
        func,
        done,
        graph: graph_ptr,
    };
    Arc::as_ptr(&graph.add_node(body, None).node)
}

#[no_mangle]
pub unsafe extern "C" fn xr_job_graph_add_after(
    graph: *mut JobGraph,
    user: *mut c_void,
    func: Option<JobFn>,
    done: Option<JobDoneFn>,
    dependency: *const Node,
) -> *const Node {
    let graph_ptr = graph;
    let (Some(graph), Some(func)) = (unsafe { graph.as_ref() }, func) else {
        return ptr::null();
    };
    let Some(dependency) = graph.node_from_ptr(dependency) else {
        return ptr::null();
    };
    let body = Body::C {
        user,
        func,
        done,
        graph: graph_ptr,
    };
    Arc::as_ptr(&graph.add_node(body, Some(&dependency)).node)
}

#[no_mangle]
pub unsafe extern "C" fn xr_job_graph_depend(
    graph: *mut JobGraph,
    job: *const Node,
    dependency: *const Node,
) -> i32 {
    let Some(graph) = (unsafe { graph.as_ref() }) else {
        return 0;
    };
    let (Some(job), Some(dependency)) = (graph.node_from_ptr(job), graph.node_from_ptr(dependency))
    else {
        return 0;
    };
    i32::from(graph.add_dependency(&JobHandle { node: job }, &JobHandle { node: dependency }))
}

#[no_mangle]
pub unsafe extern "C" fn xr_job_is_done(job: *const Node) -> i32 {
    let done = match unsafe { job.as_ref() } {
        Some(job) => job.done.load(Ordering::Acquire),
        None => true,
    };
    i32::from(done)
}

#[no_mangle]
pub unsafe extern "C" fn xr_job_wait(graph: *mut JobGraph, job: *const Node) {
    let Some(graph) = (unsafe { graph.as_ref() }) else {
        return;
    };
    if let Some(node) = graph.node_from_ptr(job) {
        graph.wait_job(&JobHandle { node });
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::threads::test_lock;
    use std::sync::atomic::AtomicUsize;

    #[test]
    fn chain_runs_in_dependency_order() {
        let _guard = test_lock();
        pool::initialize(2);
        let order = Arc::new(Mutex::new(Vec::new()));
        let graph = JobGraph::new();
        let first = {
            let order = Arc::clone(&order);
            graph.add_job(move |_| order.lock().unwrap_or_else(|e| e.into_inner()).push(1))
        };
        let second = {
            let order = Arc::clone(&order);
            graph.add_job(move |_| order.lock().unwrap_or_else(|e| e.into_inner()).push(2))
        };
        let third = {
            let order = Arc::clone(&order);
            graph.add_job(move |_| order.lock().unwrap_or_else(|e| e.into_inner()).push(3))
        };
        assert!(graph.add_dependency(&second, &first));
        assert!(graph.add_dependency(&third, &second));
        graph.wait();
        assert!(graph.is_complete());
        assert_eq!(
            *order.lock().unwrap_or_else(|e| e.into_inner()),
            vec![1, 2, 3]
        );
        pool::shutdown();
    }

    #[test]
    fn diamond_runs_dependencies_before_dependents() {
        let _guard = test_lock();
        pool::initialize(3);
        let flags = Arc::new((
            AtomicBool::new(false),
            AtomicBool::new(false),
            AtomicBool::new(false),
        ));
        let graph = JobGraph::new();
        let root = {
            let flags = Arc::clone(&flags);
            graph.add_job(move |_| flags.0.store(true, Ordering::SeqCst))
        };
        let left = {
            let flags = Arc::clone(&flags);
            graph.add_job(move |_| {
                assert!(flags.0.load(Ordering::SeqCst));
                flags.1.store(true, Ordering::SeqCst);
            })
        };
        let right = {
            let flags = Arc::clone(&flags);
            graph.add_job(move |_| {
                assert!(flags.0.load(Ordering::SeqCst));
                flags.2.store(true, Ordering::SeqCst);
            })
        };
        let join = {
            let flags = Arc::clone(&flags);
            graph.add_job(move |_| {
                assert!(flags.1.load(Ordering::SeqCst));
                assert!(flags.2.load(Ordering::SeqCst));
            })
        };
        assert!(graph.add_dependency(&left, &root));
        assert!(graph.add_dependency(&right, &root));
        assert!(graph.add_dependency(&join, &left));
        assert!(graph.add_dependency(&join, &right));
        graph.wait();
        assert!(join.is_done());
        pool::shutdown();
    }

    #[test]
    fn job_spawns_and_waits_for_child() {
        let _guard = test_lock();
        pool::initialize(2);
        let sum = Arc::new(AtomicUsize::new(0));
        let graph = JobGraph::new();
        let root = {
            let sum = Arc::clone(&sum);
            graph.add_job(move |context| {
                let child_sum = Arc::clone(&sum);
                let child = context.spawn(move |_| {
                    child_sum.fetch_add(7, Ordering::SeqCst);
                });
                context.wait(&child);
                sum.fetch_add(1, Ordering::SeqCst);
            })
        };
        graph.wait();
        assert!(root.is_done());
        assert_eq!(sum.load(Ordering::SeqCst), 8);
        pool::shutdown();
    }

    #[test]
    fn parallel_roots_use_several_workers() {
        let _guard = test_lock();
        pool::initialize(4);
        let active = Arc::new(AtomicUsize::new(0));
        let max_active = Arc::new(AtomicUsize::new(0));
        let graph = JobGraph::new();
        for _ in 0..8 {
            let active = Arc::clone(&active);
            let max_active = Arc::clone(&max_active);
            graph.add_job(move |_| {
                let current = active.fetch_add(1, Ordering::SeqCst) + 1;
                max_active.fetch_max(current, Ordering::SeqCst);
                std::thread::sleep(std::time::Duration::from_millis(20));
                active.fetch_sub(1, Ordering::SeqCst);
            });
        }
        graph.wait();
        assert!(max_active.load(Ordering::SeqCst) >= 2);
        pool::shutdown();
    }

    #[test]
    fn dependency_rejected_after_submit() {
        let _guard = test_lock();
        pool::initialize(2);
        let graph = JobGraph::new();
        let first = graph.add_job(|_| {});
        let second = graph.add_job(|_| {});
        graph.run();
        assert!(!graph.add_dependency(&second, &first));
        graph.wait();
        pool::shutdown();
    }

    #[test]
    fn wait_job_returns_when_job_done() {
        let _guard = test_lock();
        pool::initialize(2);
        let graph = JobGraph::new();
        let slow = graph.add_job(|_| std::thread::sleep(std::time::Duration::from_millis(30)));
        graph.run();
        assert!(!slow.is_done());
        graph.wait_job(&slow);
        assert!(slow.is_done());
        graph.wait();
        pool::shutdown();
    }

    #[test]
    fn add_after_orders_dynamic_job() {
        let _guard = test_lock();
        pool::initialize(2);
        let order = Arc::new(Mutex::new(Vec::new()));
        let graph = JobGraph::new();
        let first = {
            let order = Arc::clone(&order);
            graph.add_job(move |_| {
                std::thread::sleep(std::time::Duration::from_millis(10));
                order.lock().unwrap_or_else(|e| e.into_inner()).push(1);
            })
        };
        let second = {
            let order = Arc::clone(&order);
            graph.add_job_after(&first, move |_| {
                order.lock().unwrap_or_else(|e| e.into_inner()).push(2);
            })
        };
        graph.wait();
        assert!(second.is_done());
        assert_eq!(*order.lock().unwrap_or_else(|e| e.into_inner()), vec![1, 2]);
        pool::shutdown();
    }

    #[test]
    fn empty_graph_is_complete() {
        let _guard = test_lock();
        let graph = JobGraph::new();
        assert!(graph.is_complete());
        graph.wait();
        assert!(graph.is_complete());
    }
}
