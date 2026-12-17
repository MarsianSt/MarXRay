use crate::{current_thread_id, local_time_timestamp};
use std::collections::VecDeque;
use std::ffi::{c_char, c_void, CStr};
use std::fs::{File, OpenOptions};
use std::io::Write;
use std::path::PathBuf;
use std::sync::{Arc, Condvar, Mutex};
use std::thread::JoinHandle;

const MAX_PREINIT_MSGS: usize = 4096;

pub(crate) const LEVEL_INFO: u8 = 0;
const LEVEL_WARNING: u8 = 1;
pub(crate) const LEVEL_ERROR: u8 = 2;
const LEVEL_DEBUG: u8 = 3;

#[derive(Clone)]
struct Msg {
    level: u8,
    module: Vec<u8>,
    text: Vec<u8>,
    timestamp: String,
    thread_id: u32,
}

struct State {
    running: bool,
    queue: VecDeque<Msg>,
    engine_file: Option<File>,
    debug_file: Option<File>,
}

struct Shared {
    state: Mutex<State>,
    cv: Condvar,
}

pub struct Logger {
    shared: Arc<Shared>,
    thread: Option<JoinHandle<()>>,
}

static LOGGER: Mutex<Option<Logger>> = Mutex::new(None);
static PRE_BUFFER: Mutex<VecDeque<Msg>> = Mutex::new(VecDeque::new());
static ENGINE_PATH: Mutex<Vec<u8>> = Mutex::new(Vec::new());
static LOG_CALLBACK: Mutex<Option<LogCallback>> = Mutex::new(None);
static EMPTY_PATH: [u8; 1] = [0];
static HISTORY: Mutex<Vec<Vec<u8>>> = Mutex::new(Vec::new());
type LogEmitter = extern "C" fn(*const u8, usize);
type LogCallback = extern "C" fn(*const c_char);

static EMITTER: Mutex<Option<LogEmitter>> = Mutex::new(None);

#[no_mangle]
pub extern "C" fn xr_log_history_size() -> usize {
    HISTORY.lock().unwrap_or_else(|e| e.into_inner()).len()
}

#[no_mangle]
pub extern "C" fn xr_log_history_at(index: usize) -> *const c_char {
    let history = HISTORY.lock().unwrap_or_else(|e| e.into_inner());
    match history.get(index) {
        Some(line) => line.as_ptr() as *const c_char,
        None => EMPTY_PATH.as_ptr() as *const c_char,
    }
}

#[no_mangle]
pub extern "C" fn xr_log_history_clear() {
    HISTORY.lock().unwrap_or_else(|e| e.into_inner()).clear();
}

#[no_mangle]
pub extern "C" fn xr_log_history_clear_not_free() {
    HISTORY.lock().unwrap_or_else(|e| e.into_inner()).clear();
}

#[no_mangle]
pub unsafe extern "C" fn xr_log_sink(line: *const u8, length: usize) {
    if line.is_null() || length == 0 {
        return;
    }
    let source = core::slice::from_raw_parts(line, length);
    let mut value = source.to_vec();
    value.push(0);
    let ptr = value.as_ptr() as *const c_char;
    HISTORY
        .lock()
        .unwrap_or_else(|e| e.into_inner())
        .push(value);
    let callback = *LOG_CALLBACK.lock().unwrap_or_else(|e| e.into_inner());
    if let Some(callback) = callback {
        callback(ptr);
    }
}

#[no_mangle]
pub extern "C" fn LogSetEmitter(emitter: Option<LogEmitter>) {
    *EMITTER.lock().unwrap_or_else(|e| e.into_inner()) = emitter;
}

#[no_mangle]
pub extern "C" fn LogSetCallback(callback: Option<LogCallback>) -> Option<LogCallback> {
    let mut slot = LOG_CALLBACK.lock().unwrap_or_else(|e| e.into_inner());
    let previous = *slot;
    *slot = callback;
    previous
}

#[no_mangle]
pub extern "C" fn LogGetCallback() -> Option<LogCallback> {
    *LOG_CALLBACK.lock().unwrap_or_else(|e| e.into_inner())
}

fn emit(line: &[u8]) {
    let hook = *EMITTER.lock().unwrap_or_else(|e| e.into_inner());
    if let Some(hook) = hook {
        hook(line.as_ptr(), line.len());
    }
}

unsafe extern "C" {
    fn __local_stdio_printf_options() -> *mut u64;
    fn __stdio_common_vsnprintf_s(
        options: u64,
        buffer: *mut c_char,
        size_of_buffer: usize,
        count: usize,
        format: *const c_char,
        locale: *mut c_void,
        args: *mut c_void,
    ) -> i32;
}

fn open_log_file(path: &[u8], truncate: bool) -> Option<File> {
    if path.is_empty() {
        return None;
    }
    let p = PathBuf::from(crate::ansi_to_os(path));
    let mut opts = OpenOptions::new();
    opts.write(true).create(true);
    if truncate {
        opts.truncate(true);
    } else {
        opts.append(true);
    }
    opts.open(p).ok()
}

fn level_str(level: u8) -> &'static [u8] {
    match level {
        LEVEL_WARNING => b"Warning",
        LEVEL_ERROR => b"Error",
        LEVEL_DEBUG => b"Debug",
        _ => b"Info",
    }
}

fn format_line(msg: &Msg) -> Vec<u8> {
    let mut out = Vec::with_capacity(msg.text.len() + msg.module.len() + 64);
    out.extend_from_slice(b"[");
    out.extend_from_slice(msg.timestamp.as_bytes());
    out.extend_from_slice(b"][");
    out.extend_from_slice(level_str(msg.level));
    out.extend_from_slice(b"][");
    out.extend_from_slice(&msg.module);
    out.extend_from_slice(b"][");
    out.extend_from_slice(msg.thread_id.to_string().as_bytes());
    out.extend_from_slice(b"] ");
    out.extend_from_slice(&msg.text);
    out
}

fn write_locked(state: &mut State, msg: &Msg) -> Vec<u8> {
    let line = format_line(msg);
    if msg.level == LEVEL_INFO || msg.level == LEVEL_ERROR {
        if let Some(file) = state.engine_file.as_mut() {
            let _ = file.write_all(&line);
            let _ = file.write_all(b"\r\n");
            let _ = file.flush();
        }
    }
    if let Some(file) = state.debug_file.as_mut() {
        let _ = file.write_all(&line);
        let _ = file.write_all(b"\r\n");
        let _ = file.flush();
    }
    line
}

fn writer_loop(shared: Arc<Shared>) {
    loop {
        let line = {
            let mut state = shared.state.lock().unwrap_or_else(|e| e.into_inner());
            while state.queue.is_empty() && state.running {
                state = shared.cv.wait(state).unwrap_or_else(|e| e.into_inner());
            }
            if state.queue.is_empty() {
                break;
            }
            let msg = state.queue.pop_front().unwrap();
            write_locked(&mut state, &msg)
        };
        emit(&line);
    }
}

pub fn start(engine_path: &[u8], debug_path: &[u8], truncate: bool) {
    let mut slot = LOGGER.lock().unwrap_or_else(|e| e.into_inner());
    if slot.is_some() {
        return;
    }

    let state = State {
        running: true,
        queue: VecDeque::new(),
        engine_file: open_log_file(engine_path, truncate),
        debug_file: open_log_file(debug_path, truncate),
    };
    let shared = Arc::new(Shared {
        state: Mutex::new(state),
        cv: Condvar::new(),
    });

    let thread = std::thread::Builder::new()
        .name("xr-log-writer".to_string())
        .spawn({
            let shared = shared.clone();
            move || writer_loop(shared)
        })
        .ok();

    {
        let mut pre = PRE_BUFFER.lock().unwrap_or_else(|e| e.into_inner());
        if !pre.is_empty() {
            let mut st = shared.state.lock().unwrap_or_else(|e| e.into_inner());
            st.queue.extend(pre.drain(..));
            shared.cv.notify_all();
        }
    }

    *slot = Some(Logger { shared, thread });
}

pub fn stop() {
    let logger = {
        let mut slot = LOGGER.lock().unwrap_or_else(|e| e.into_inner());
        slot.take()
    };
    let Some(mut logger) = logger else {
        return;
    };
    {
        let mut state = logger
            .shared
            .state
            .lock()
            .unwrap_or_else(|e| e.into_inner());
        state.running = false;
        logger.shared.cv.notify_all();
    }
    if let Some(thread) = logger.thread.take() {
        let _ = thread.join();
    }
    let mut state = logger
        .shared
        .state
        .lock()
        .unwrap_or_else(|e| e.into_inner());
    if let Some(file) = state.engine_file.as_mut() {
        let _ = file.flush();
    }
    if let Some(file) = state.debug_file.as_mut() {
        let _ = file.flush();
    }
    state.engine_file = None;
    state.debug_file = None;
}

pub fn flush() {
    let shared = {
        let slot = LOGGER.lock().unwrap_or_else(|e| e.into_inner());
        match slot.as_ref() {
            Some(logger) => logger.shared.clone(),
            None => return,
        }
    };
    let lines = {
        let mut state = shared.state.lock().unwrap_or_else(|e| e.into_inner());
        let mut lines = Vec::new();
        while let Some(msg) = state.queue.pop_front() {
            lines.push(write_locked(&mut state, &msg));
        }
        if let Some(file) = state.engine_file.as_mut() {
            let _ = file.flush();
        }
        if let Some(file) = state.debug_file.as_mut() {
            let _ = file.flush();
        }
        lines
    };
    for line in lines {
        emit(&line);
    }
}

pub fn engine_path_bytes() -> Vec<u8> {
    ENGINE_PATH
        .lock()
        .unwrap_or_else(|e| e.into_inner())
        .clone()
}

pub fn is_started() -> bool {
    LOGGER.lock().unwrap_or_else(|e| e.into_inner()).is_some()
}

unsafe fn path_bytes(path: *const c_char) -> Vec<u8> {
    if path.is_null() {
        Vec::new()
    } else {
        CStr::from_ptr(path).to_bytes().to_vec()
    }
}

fn store_path(slot: &Mutex<Vec<u8>>, bytes: &[u8]) {
    let mut value = bytes.to_vec();
    value.push(0);
    *slot.lock().unwrap_or_else(|e| e.into_inner()) = value;
}

#[no_mangle]
pub unsafe extern "C" fn LogStart(
    engine_path: *const c_char,
    debug_path: *const c_char,
    truncate: i32,
) {
    let engine = path_bytes(engine_path);
    let debug = path_bytes(debug_path);
    store_path(&ENGINE_PATH, &engine);
    start(&engine, &debug, truncate != 0);
}

#[no_mangle]
pub extern "C" fn LogStop() {
    stop();
}

#[no_mangle]
pub extern "C" fn LogFlush() {
    flush();
}

#[no_mangle]
pub extern "C" fn LogEnginePath() -> *const c_char {
    let path = ENGINE_PATH.lock().unwrap_or_else(|e| e.into_inner());
    if path.is_empty() {
        EMPTY_PATH.as_ptr() as *const c_char
    } else {
        path.as_ptr() as *const c_char
    }
}

unsafe fn log_v(level: u8, module: *const c_char, format: *const c_char, args: *mut c_void) {
    let mut buffer = [0u8; 2048];
    let mut length = 0usize;
    if !format.is_null() && !args.is_null() {
        let options = *__local_stdio_printf_options() | (1u64 << 1);
        let written = __stdio_common_vsnprintf_s(
            options,
            buffer.as_mut_ptr() as *mut c_char,
            buffer.len(),
            buffer.len(),
            format,
            core::ptr::null_mut(),
            args,
        );
        if written > 0 {
            length = (written as usize).min(buffer.len() - 1);
        }
    }
    let text = &buffer[..length];
    let module = if module.is_null() {
        b"Core".as_slice()
    } else {
        CStr::from_ptr(module).to_bytes()
    };
    push(level, module, text);
}

#[no_mangle]
pub unsafe extern "C" fn LogInfo(module: *const c_char, format: *const c_char, args: *mut c_void) {
    log_v(LEVEL_INFO, module, format, args);
}

#[no_mangle]
pub unsafe extern "C" fn LogWarning(
    module: *const c_char,
    format: *const c_char,
    args: *mut c_void,
) {
    log_v(LEVEL_WARNING, module, format, args);
}

#[no_mangle]
pub unsafe extern "C" fn LogError(module: *const c_char, format: *const c_char, args: *mut c_void) {
    log_v(LEVEL_ERROR, module, format, args);
}

#[no_mangle]
pub unsafe extern "C" fn LogDebug(module: *const c_char, format: *const c_char, args: *mut c_void) {
    log_v(LEVEL_DEBUG, module, format, args);
}

#[no_mangle]
pub unsafe extern "C" fn xr_log_push(
    level: u8,
    module: *const u8,
    module_len: usize,
    text: *const u8,
    text_len: usize,
) {
    let module = if module.is_null() || module_len == 0 {
        b"Core".as_slice()
    } else {
        core::slice::from_raw_parts(module, module_len)
    };
    let text = if text.is_null() || text_len == 0 {
        b"".as_slice()
    } else {
        core::slice::from_raw_parts(text, text_len)
    };
    push(level, module, text);
}

pub fn info(module: &[u8], text: &[u8]) {
    push(LEVEL_INFO, module, text);
}

pub fn warning(module: &[u8], text: &[u8]) {
    push(LEVEL_WARNING, module, text);
}

pub fn error(module: &[u8], text: &[u8]) {
    push(LEVEL_ERROR, module, text);
}

pub fn debug(module: &[u8], text: &[u8]) {
    push(LEVEL_DEBUG, module, text);
}

pub fn push(level: u8, module: &[u8], text: &[u8]) {
    let msg = Msg {
        level,
        module: module.to_vec(),
        text: text.to_vec(),
        timestamp: local_time_timestamp(),
        thread_id: current_thread_id(),
    };
    let shared = {
        let slot = LOGGER.lock().unwrap_or_else(|e| e.into_inner());
        slot.as_ref().map(|logger| logger.shared.clone())
    };
    if let Some(shared) = shared {
        let mut state = shared.state.lock().unwrap_or_else(|e| e.into_inner());
        state.queue.push_back(msg);
        shared.cv.notify_one();
    } else {
        let mut pre = PRE_BUFFER.lock().unwrap_or_else(|e| e.into_inner());
        if pre.len() < MAX_PREINIT_MSGS {
            pre.push_back(msg);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::os_to_ansi;

    static TEST_LOCK: Mutex<()> = Mutex::new(());

    struct TempDir(PathBuf);

    impl TempDir {
        fn new(tag: &str) -> Self {
            let mut p = std::env::temp_dir();
            p.push(format!(
                "xr_core_log_test_{}_{}_{}",
                tag,
                std::process::id(),
                std::time::SystemTime::now()
                    .duration_since(std::time::UNIX_EPOCH)
                    .unwrap()
                    .as_nanos()
            ));
            std::fs::create_dir_all(&p).unwrap();
            TempDir(p)
        }
    }

    impl Drop for TempDir {
        fn drop(&mut self) {
            let _ = std::fs::remove_dir_all(&self.0);
        }
    }

    fn read(path: &PathBuf) -> Vec<u8> {
        std::fs::read(path).unwrap_or_default()
    }

    #[test]
    fn preinit_buffer_and_levels() {
        let _guard = TEST_LOCK.lock().unwrap_or_else(|e| e.into_inner());
        let dir = TempDir::new("levels");
        let engine = dir.0.join("latest.log");
        let debug = dir.0.join("debug.log");

        push(LEVEL_INFO, b"Boot", b"before start");
        assert!(!is_started());
        start(
            &os_to_ansi(engine.as_os_str()),
            &os_to_ansi(debug.as_os_str()),
            true,
        );
        assert!(is_started());

        push(LEVEL_INFO, b"Core", b"info line");
        push(LEVEL_WARNING, b"Core", b"warn line");
        push(LEVEL_ERROR, b"Core", b"error line");
        push(LEVEL_DEBUG, b"Core", b"debug line");
        flush();
        stop();
        assert!(!is_started());

        let engine_text = String::from_utf8_lossy(&read(&engine)).into_owned();
        let debug_text = String::from_utf8_lossy(&read(&debug)).into_owned();

        assert!(engine_text.contains("before start"));
        assert!(engine_text.contains("[Info][Core]"));
        assert!(engine_text.contains("info line"));
        assert!(engine_text.contains("[Error][Core]"));
        assert!(engine_text.contains("error line"));
        assert!(!engine_text.contains("warn line"));
        assert!(!engine_text.contains("debug line"));

        assert!(debug_text.contains("warn line"));
        assert!(debug_text.contains("debug line"));
        assert!(debug_text.contains("before start"));
        assert_eq!(debug_text.lines().count(), 5);
        for line in debug_text.lines() {
            assert!(line.starts_with('['));
            assert!(
                line.contains("[Warning]")
                    || line.contains("[Debug]")
                    || line.contains("[Info]")
                    || line.contains("[Error]")
            );
        }
    }

    #[test]
    fn emitter_receives_formatted_lines() {
        let _guard = TEST_LOCK.lock().unwrap_or_else(|e| e.into_inner());
        static CAPTURED: Mutex<Vec<Vec<u8>>> = Mutex::new(Vec::new());
        extern "C" fn capture(line: *const u8, len: usize) {
            let line = if line.is_null() || len == 0 {
                &[][..]
            } else {
                unsafe { core::slice::from_raw_parts(line, len) }
            };
            CAPTURED
                .lock()
                .unwrap_or_else(|e| e.into_inner())
                .push(line.to_vec());
        }
        LogSetEmitter(Some(capture));
        CAPTURED.lock().unwrap_or_else(|e| e.into_inner()).clear();

        let dir = TempDir::new("emitter");
        let engine = dir.0.join("latest.log");
        let debug = dir.0.join("debug.log");
        start(
            &os_to_ansi(engine.as_os_str()),
            &os_to_ansi(debug.as_os_str()),
            true,
        );
        push(LEVEL_INFO, b"Mod", b"emit me");
        flush();
        stop();

        let captured = CAPTURED.lock().unwrap_or_else(|e| e.into_inner());
        let emitted: Vec<&Vec<u8>> = captured
            .iter()
            .filter(|line| line.ends_with(b"] emit me"))
            .collect();
        assert_eq!(emitted.len(), 1);
        LogSetEmitter(None);
    }
}
