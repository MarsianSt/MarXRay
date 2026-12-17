use std::ffi::{c_char, c_void, CStr, CString};
use std::sync::atomic::{AtomicBool, AtomicPtr, Ordering};

use crate::xr_log::{self, LEVEL_INFO};

type ExceptionFilter = unsafe extern "system" fn(*mut c_void) -> i32;
type NewHandler = unsafe extern "C" fn(usize) -> i32;
type InvalidParameterHandler = unsafe extern "C" fn(*const u16, *const u16, *const u16, u32, usize);
type SignalHandler = unsafe extern "C" fn(i32);
type PureCallHandler = unsafe extern "C" fn();

static ERROR_AFTER_DIALOG: AtomicBool = AtomicBool::new(false);
static PREVIOUS_FILTER: AtomicPtr<c_void> = AtomicPtr::new(std::ptr::null_mut());
static CRASH_HANDLER: AtomicPtr<c_void> = AtomicPtr::new(std::ptr::null_mut());
static ON_DIALOG: AtomicPtr<c_void> = AtomicPtr::new(std::ptr::null_mut());
static mut ERROR_TEXT: [c_char; 1024] = [0; 1024];

#[link(name = "kernel32")]
extern "system" {
    fn GetCommandLineA() -> *const c_char;
    fn IsDebuggerPresent() -> i32;
    fn DebugBreak();
    fn TerminateProcess(handle: *mut c_void, code: u32) -> i32;
    fn GetCurrentProcess() -> *mut c_void;
    fn GetCurrentProcessId() -> u32;
    fn GetCurrentThreadId() -> u32;
    fn GetLastError() -> u32;
    fn FormatMessageA(
        flags: u32,
        source: *const c_void,
        message_id: u32,
        language_id: u32,
        buffer: *mut c_char,
        size: u32,
        args: *const *const c_char,
    ) -> u32;
    fn GetModuleFileNameA(module: *mut c_void, filename: *mut u8, size: u32) -> u32;
    fn LoadLibraryA(name: *const c_char) -> *mut c_void;
    fn GetProcAddress(module: *mut c_void, name: *const c_char) -> *mut c_void;
    fn FreeLibrary(module: *mut c_void) -> i32;
    fn CreateFileA(
        name: *const c_char,
        access: u32,
        share: u32,
        security: *const c_void,
        creation: u32,
        flags: u32,
        template: *mut c_void,
    ) -> *mut c_void;
    fn CloseHandle(handle: *mut c_void) -> i32;
    fn GetProcessHeap() -> *mut c_void;
    fn SetUnhandledExceptionFilter(filter: Option<ExceptionFilter>) -> Option<ExceptionFilter>;
}

#[link(name = "advapi32")]
extern "system" {
    fn GetUserNameA(buffer: *mut c_char, size: *mut u32) -> i32;
}

#[link(name = "user32")]
extern "system" {
    fn MessageBoxA(
        window: *mut c_void,
        text: *const c_char,
        caption: *const c_char,
        flags: u32,
    ) -> i32;
}

#[link(name = "shell32")]
extern "system" {
    fn ShellExecuteA(
        window: *mut c_void,
        operation: *const c_char,
        file: *const c_char,
        parameters: *const c_char,
        directory: *const c_char,
        show: i32,
    ) -> *mut c_void;
}

#[link(name = "ucrt")]
extern "C" {
    fn signal(signal: i32, handler: Option<SignalHandler>) -> Option<SignalHandler>;
    fn _set_abort_behavior(flags: u32, mask: u32) -> u32;
    fn _set_invalid_parameter_handler(
        handler: Option<InvalidParameterHandler>,
    ) -> Option<InvalidParameterHandler>;
    fn _set_new_mode(mode: i32) -> i32;
    fn _set_new_handler(handler: Option<NewHandler>) -> Option<NewHandler>;
    fn _set_purecall_handler(handler: Option<PureCallHandler>) -> Option<PureCallHandler>;
    fn _get_heap_handle() -> *mut c_void;
}

#[cfg(not(test))]
extern "C" {
    fn xr_shared_str_ready() -> i32;
    fn xr_debug_full_memory_stats_available() -> i32;
    fn xr_debug_call_full_memory_stats();
    fn xr_debug_clear_bug_report_file();
}

#[cfg(test)]
unsafe fn xr_shared_str_ready() -> i32 {
    0
}

#[cfg(test)]
unsafe fn xr_debug_full_memory_stats_available() -> i32 {
    0
}

#[cfg(test)]
unsafe fn xr_debug_call_full_memory_stats() {}

#[cfg(test)]
unsafe fn xr_debug_clear_bug_report_file() {}

#[repr(C)]
struct MiniDumpExceptionInformation {
    thread_id: u32,
    exception_pointers: *mut c_void,
    client_pointers: i32,
}

type MiniDumpWriteDumpFn = unsafe extern "system" fn(
    process: *mut c_void,
    process_id: u32,
    file: *mut c_void,
    dump_type: u32,
    exception_param: *const MiniDumpExceptionInformation,
    user_stream_param: *const c_void,
    callback_param: *const c_void,
) -> i32;

const MB_OK: u32 = 0;
const MB_CANCELTRYCONTINUE: u32 = 6;
const MB_ICONERROR: u32 = 0x10;
const MB_SYSTEMMODAL: u32 = 0x1000;
const IDCANCEL: i32 = 2;
const IDTRYAGAIN: i32 = 4;
const IDCONTINUE: i32 = 11;
const EXCEPTION_CONTINUE_SEARCH: i32 = 0;
const FORMAT_MESSAGE_FROM_SYSTEM: u32 = 0x1000;
const FORMAT_MESSAGE_IGNORE_INSERTS: u32 = 0x200;
const GENERIC_WRITE: u32 = 0x40000000;
const FILE_SHARE_WRITE: u32 = 0x2;
const CREATE_ALWAYS: u32 = 2;
const FILE_ATTRIBUTE_NORMAL: u32 = 0x80;
const SW_SHOWNORMAL: i32 = 1;
const SIGINT: i32 = 2;
const SIGILL: i32 = 4;
const SIGABRT_COMPAT: i32 = 6;
const SIGFPE: i32 = 8;
const SIGTERM: i32 = 15;
const SIGABRT: i32 = 22;

unsafe fn log_bytes(text: &[u8]) {
    xr_log::push(LEVEL_INFO, b"engine", text);
}

unsafe fn log_line(text: &str) {
    log_bytes(text.as_bytes());
}

unsafe fn log_c(text: *const c_char) {
    if text.is_null() {
        log_bytes(b"");
    } else {
        log_bytes(CStr::from_ptr(text).to_bytes());
    }
}

unsafe fn shared_ready() -> bool {
    xr_shared_str_ready() != 0
}

unsafe fn command_line_has(needle: &[u8]) -> bool {
    if needle.is_empty() {
        return true;
    }
    let line = GetCommandLineA();
    if line.is_null() {
        return false;
    }
    let bytes = CStr::from_ptr(line).to_bytes();
    bytes
        .windows(needle.len())
        .any(|window| window.eq_ignore_ascii_case(needle))
}

unsafe fn c_string_len(text: *const c_char, capacity: usize) -> usize {
    if text.is_null() || capacity == 0 {
        return 0;
    }
    let mut length = 0;
    while length < capacity - 1 && *text.add(length) != 0 {
        length += 1;
    }
    length
}

unsafe fn append_text(dest: *mut c_char, capacity: usize, text: &[u8]) -> usize {
    if dest.is_null() || capacity == 0 {
        return 0;
    }
    let length = c_string_len(dest, capacity);
    let room = capacity - 1 - length;
    let count = text.len().min(room);
    if count != 0 {
        std::ptr::copy_nonoverlapping(text.as_ptr(), dest.add(length) as *mut u8, count);
    }
    *dest.add(length + count) = 0;
    length + count
}

unsafe fn copy_clipboard(text: &[u8]) {
    crate::clipboard::xr_clipboard_copy(text.as_ptr(), text.len());
}

unsafe fn call_crash_handler() {
    let handler = CRASH_HANDLER.load(Ordering::SeqCst);
    if !handler.is_null() {
        let function: unsafe extern "C" fn() = std::mem::transmute(handler);
        function();
    }
}

unsafe fn call_on_dialog(before: bool) {
    let dialog = ON_DIALOG.load(Ordering::SeqCst);
    if !dialog.is_null() {
        let function: unsafe extern "C" fn(bool) = std::mem::transmute(dialog);
        function(before);
    }
}

unsafe fn show_log_if_requested() {
    if !command_line_has(b"-show_log") {
        return;
    }
    let path = xr_log::LogEnginePath();
    if path.is_null() || *path == 0 {
        return;
    }
    ShellExecuteA(
        std::ptr::null_mut(),
        b"open\0".as_ptr() as *const c_char,
        path,
        std::ptr::null(),
        std::ptr::null(),
        SW_SHOWNORMAL,
    );
}

unsafe fn debug_invoke() {
    if cfg!(debug_assertions) || IsDebuggerPresent() != 0 {
        DebugBreak();
    } else {
        TerminateProcess(GetCurrentProcess(), 1);
    }
}

unsafe fn build_stack(exception_info: *mut c_void) {
    crate::stack::build_stack_trace(exception_info);
}

unsafe fn format_last_error(dest: *mut c_char, capacity: usize) {
    if dest.is_null() || capacity == 0 {
        return;
    }
    let code = GetLastError();
    if code == 0 {
        *dest = 0;
        return;
    }
    let mut raw = [0i8; 1024];
    let length = FormatMessageA(
        FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        std::ptr::null(),
        code,
        0,
        raw.as_mut_ptr(),
        raw.len() as u32,
        std::ptr::null(),
    );
    if length == 0 {
        raw[0] = 0;
    }
    crate::debug::xr_debug_format_error_message(code, raw.as_ptr(), dest, capacity);
}

unsafe fn gather_info(
    expression: *const c_char,
    description: *const c_char,
    argument0: *const c_char,
    argument1: *const c_char,
    file: *const c_char,
    line: i32,
    function: *const c_char,
    dest: *mut c_char,
    capacity: usize,
) {
    for pass in 0..2 {
        crate::debug::xr_debug_gather_info(
            expression,
            description,
            argument0,
            argument1,
            file,
            line,
            function,
            pass,
            dest,
            capacity,
        );
        if pass == 0 && shared_ready() {
            log_c(dest);
            xr_log::flush();
        }
    }

    if IsDebuggerPresent() == 0 && !command_line_has(b"-no_call_stack_assert") {
        if shared_ready() {
            log_bytes(b"stack trace:\n");
        }
        append_text(dest, capacity, b"stack trace:\r\n\r\n");
        build_stack(std::ptr::null_mut());
        let count = crate::stack::trace_count();
        for index in 2..count {
            let line = crate::stack::trace_line(index);
            if line.is_null() {
                continue;
            }
            if shared_ready() {
                log_c(line);
            }
            append_text(dest, capacity, CStr::from_ptr(line).to_bytes());
            append_text(dest, capacity, b"\r\n");
        }
        if shared_ready() {
            xr_log::flush();
        }
        let length = c_string_len(dest, capacity);
        if length != 0 {
            copy_clipboard(std::slice::from_raw_parts(dest as *const u8, length));
        }
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_debug_initialize() {
    CRASH_HANDLER.store(std::ptr::null_mut(), Ordering::SeqCst);
    ON_DIALOG.store(std::ptr::null_mut(), Ordering::SeqCst);
    xr_debug_clear_bug_report_file();

    _set_abort_behavior(0, 1 | 2);
    signal(SIGABRT, Some(abort_handler));
    signal(SIGABRT_COMPAT, Some(abort_handler));
    signal(SIGFPE, Some(floating_point_handler));
    signal(SIGILL, Some(illegal_instruction_handler));
    signal(SIGINT, None);
    signal(SIGTERM, Some(termination_handler));
    _set_invalid_parameter_handler(Some(invalid_parameter_handler));
    _set_new_mode(1);
    _set_new_handler(Some(out_of_memory_handler));
    _set_purecall_handler(Some(pure_call_handler));

    let previous = SetUnhandledExceptionFilter(Some(unhandled_filter));
    let pointer = previous
        .map(|filter| filter as *const () as *mut c_void)
        .unwrap_or(std::ptr::null_mut());
    PREVIOUS_FILTER.store(pointer, Ordering::SeqCst);
}

#[no_mangle]
pub unsafe extern "C" fn xr_debug_destroy() {
    CRASH_HANDLER.store(std::ptr::null_mut(), Ordering::SeqCst);
    ON_DIALOG.store(std::ptr::null_mut(), Ordering::SeqCst);
    let previous = PREVIOUS_FILTER.swap(std::ptr::null_mut(), Ordering::SeqCst);
    if !previous.is_null() {
        let filter: ExceptionFilter = std::mem::transmute(previous);
        SetUnhandledExceptionFilter(Some(filter));
    }
}

#[no_mangle]
pub extern "C" fn xr_debug_set_crashhandler(handler: Option<unsafe extern "C" fn()>) {
    let pointer = handler
        .map(|function| function as *const () as *mut c_void)
        .unwrap_or(std::ptr::null_mut());
    CRASH_HANDLER.store(pointer, Ordering::SeqCst);
}

#[no_mangle]
pub extern "C" fn xr_debug_set_on_dialog(handler: Option<unsafe extern "C" fn(bool)>) {
    let pointer = handler
        .map(|function| function as *const () as *mut c_void)
        .unwrap_or(std::ptr::null_mut());
    ON_DIALOG.store(pointer, Ordering::SeqCst);
}

#[no_mangle]
pub unsafe extern "C" fn xr_debug_error_string(code: i32) -> *const c_char {
    let buffer = std::ptr::addr_of_mut!(ERROR_TEXT) as *mut c_char;
    let length = FormatMessageA(
        FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        std::ptr::null(),
        code as u32,
        0,
        buffer,
        1023,
        std::ptr::null(),
    );
    if length == 0 {
        *buffer = 0;
    } else {
        *buffer.add(length as usize) = 0;
    }
    buffer
}

#[no_mangle]
pub unsafe extern "C" fn xr_debug_log_stack_trace(
    header: *const c_char,
    skip: i32,
    require_shared: i32,
) {
    if require_shared != 0 && !shared_ready() {
        return;
    }
    build_stack(std::ptr::null_mut());
    if !header.is_null() {
        log_c(header);
    }
    let count = crate::stack::trace_count();
    for index in skip.max(0)..count {
        let line = crate::stack::trace_line(index);
        if !line.is_null() {
            log_c(line);
        }
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_debug_gather_info_stack(
    expression: *const c_char,
    description: *const c_char,
    argument0: *const c_char,
    argument1: *const c_char,
    file: *const c_char,
    line: i32,
    function: *const c_char,
    dest: *mut c_char,
    capacity: usize,
) {
    gather_info(
        expression,
        description,
        argument0,
        argument1,
        file,
        line,
        function,
        dest,
        capacity,
    );
}

#[no_mangle]
pub unsafe extern "C" fn xr_debug_backend(
    expression: *const c_char,
    description: *const c_char,
    argument0: *const c_char,
    argument1: *const c_char,
    file: *const c_char,
    line: i32,
    function: *const c_char,
    ignore_always: *mut bool,
) {
    ERROR_AFTER_DIALOG.store(true, Ordering::SeqCst);

    let mut assertion_info = [0 as c_char; 4096];
    gather_info(
        expression,
        description,
        argument0,
        argument1,
        file,
        line,
        function,
        assertion_info.as_mut_ptr(),
        assertion_info.len(),
    );

    append_text(
        assertion_info.as_mut_ptr(),
        assertion_info.len(),
        b"\r\nPress CANCEL to abort execution\r\n\r\n",
    );
    append_text(
        assertion_info.as_mut_ptr(),
        assertion_info.len(),
        b"Press TRY AGAIN to continue execution\r\n",
    );
    append_text(
        assertion_info.as_mut_ptr(),
        assertion_info.len(),
        b"Press CONTINUE to continue execution and ignore all the errors of this type\r\n\r\n",
    );

    call_crash_handler();
    call_on_dialog(true);
    xr_log::flush();

    let result = MessageBoxA(
        std::ptr::null_mut(),
        assertion_info.as_ptr(),
        b"Fatal Error\0".as_ptr() as *const c_char,
        MB_CANCELTRYCONTINUE | MB_ICONERROR | MB_SYSTEMMODAL,
    );

    match result {
        IDCANCEL => {
            show_log_if_requested();
            debug_invoke();
        }
        IDTRYAGAIN => {
            ERROR_AFTER_DIALOG.store(false, Ordering::SeqCst);
        }
        IDCONTINUE => {
            ERROR_AFTER_DIALOG.store(false, Ordering::SeqCst);
            if !ignore_always.is_null() {
                *ignore_always = true;
            }
        }
        _ => DebugBreak(),
    }

    call_on_dialog(false);
}

#[no_mangle]
pub unsafe extern "C" fn xr_debug_do_exit(message: *const c_char) {
    xr_log::flush();
    MessageBoxA(
        std::ptr::null_mut(),
        message,
        b"Error\0".as_ptr() as *const c_char,
        MB_OK | MB_ICONERROR | MB_SYSTEMMODAL,
    );
    show_log_if_requested();
    TerminateProcess(GetCurrentProcess(), 1);
}

unsafe fn handler_base(reason: &str, function: &str, line: i32) {
    let expression = CString::new("error handler is invoked!").unwrap_or_default();
    let description = CString::new(reason).unwrap_or_default();
    let file = CString::new("xrDebugNew.cpp").unwrap_or_default();
    let function = CString::new(function).unwrap_or_default();
    let mut ignore_always = false;
    xr_debug_backend(
        expression.as_ptr(),
        description.as_ptr(),
        std::ptr::null(),
        std::ptr::null(),
        file.as_ptr(),
        line,
        function.as_ptr(),
        &mut ignore_always,
    );
}

unsafe extern "C" fn pure_call_handler() {
    handler_base("pure virtual function call", "pure_call_handler", 700);
}

unsafe extern "C" fn abort_handler(_signal: i32) {
    handler_base("application is aborting", "abort_handler", 710);
}

unsafe extern "C" fn floating_point_handler(_signal: i32) {
    handler_base("floating point error", "floating_point_handler", 715);
}

unsafe extern "C" fn illegal_instruction_handler(_signal: i32) {
    handler_base("illegal instruction", "illegal_instruction_handler", 720);
}

unsafe extern "C" fn termination_handler(_signal: i32) {
    handler_base("termination with exit code 3", "termination_handler", 730);
}

unsafe fn wide_to_utf8(value: *const u16) -> String {
    if value.is_null() {
        return String::new();
    }
    let mut length = 0;
    while *value.add(length) != 0 {
        length += 1;
    }
    String::from_utf16_lossy(std::slice::from_raw_parts(value, length))
}

unsafe extern "C" fn invalid_parameter_handler(
    expression: *const u16,
    function: *const u16,
    file: *const u16,
    line: u32,
    _reserved: usize,
) {
    let expression = CString::new(wide_to_utf8(expression)).unwrap_or_default();
    let file_missing = file.is_null();
    let function = if function.is_null() {
        CString::new("invalid_parameter_handler").unwrap_or_default()
    } else {
        CString::new(wide_to_utf8(function)).unwrap_or_default()
    };
    let file = if file_missing {
        CString::new("xrDebugNew.cpp").unwrap_or_default()
    } else {
        CString::new(wide_to_utf8(file)).unwrap_or_default()
    };
    let line = if file_missing { 682 } else { line as i32 };
    let mut ignore_always = false;
    xr_debug_backend(
        b"error handler is invoked!\0".as_ptr() as *const c_char,
        expression.as_ptr(),
        std::ptr::null(),
        std::ptr::null(),
        file.as_ptr(),
        line,
        function.as_ptr(),
        &mut ignore_always,
    );
}

unsafe extern "C" fn out_of_memory_handler(size: usize) -> i32 {
    if xr_debug_full_memory_stats_available() != 0 {
        xr_debug_call_full_memory_stats();
    } else {
        crate::alloc::xr_alloc_compact();
        let crt_heap = crate::memory_usage::mem_usage_impl(
            _get_heap_handle(),
            std::ptr::null_mut(),
            std::ptr::null_mut(),
        );
        let process_heap = crate::memory_usage::mem_usage_impl(
            GetProcessHeap(),
            std::ptr::null_mut(),
            std::ptr::null_mut(),
        );
        let eco_strings = crate::strings::xr_str_stat_economy();
        let eco_smem = crate::shared_mem::xr_smem_stat_economy();
        log_line(&format!(
            "* [x-ray]: crt heap[{} K], process heap[{} K]",
            crt_heap / 1024,
            process_heap / 1024
        ));
        log_line(&format!(
            "* [x-ray]: economy: strings[{} K], smem[{} K]",
            eco_strings / 1024,
            eco_smem / 1024
        ));
    }

    let message = CString::new(format!("Out of memory. Memory request: {} K", size / 1024))
        .unwrap_or_default();
    let mut ignore_always = true;
    xr_debug_backend(
        b"fatal error\0".as_ptr() as *const c_char,
        b"<no expression>\0".as_ptr() as *const c_char,
        message.as_ptr(),
        std::ptr::null(),
        b"xrDebugNew.cpp\0".as_ptr() as *const c_char,
        288,
        b"out_of_memory_handler\0".as_ptr() as *const c_char,
        &mut ignore_always,
    );
    1
}

unsafe fn previous_filter(exception_info: *mut c_void) {
    let previous = PREVIOUS_FILTER.load(Ordering::SeqCst);
    if !previous.is_null() {
        let filter: ExceptionFilter = std::mem::transmute(previous);
        filter(exception_info);
    }
}

unsafe fn report_fault(exception_info: *mut c_void) {
    let module = LoadLibraryA(b"faultrep.dll\0".as_ptr() as *const c_char);
    if module.is_null() {
        return;
    }
    let procedure = GetProcAddress(module, b"ReportFault\0".as_ptr() as *const c_char);
    if !procedure.is_null() {
        let function: unsafe extern "system" fn(*mut c_void, u32) -> u32 =
            std::mem::transmute(procedure);
        function(exception_info, 0);
    }
    FreeLibrary(module);
}

fn split_parent(path: &[u8]) -> (&[u8], &[u8]) {
    match path
        .iter()
        .rposition(|byte| *byte == b'\\' || *byte == b'/')
    {
        Some(index) => (&path[..index + 1], &path[index + 1..]),
        None => (b"", path),
    }
}

fn file_stem(name: &[u8]) -> &[u8] {
    let start = name
        .iter()
        .rposition(|byte| *byte == b'\\' || *byte == b'/')
        .map(|index| index + 1)
        .unwrap_or(0);
    let name = &name[start..];
    match name.iter().rposition(|byte| *byte == b'.') {
        Some(index) if index != 0 => &name[..index],
        _ => name,
    }
}

unsafe fn user_name() -> Vec<u8> {
    let mut buffer = [0u8; 256];
    let mut size = buffer.len() as u32;
    if GetUserNameA(buffer.as_mut_ptr() as *mut c_char, &mut size) == 0 {
        return b"user".to_vec();
    }
    let length = buffer.iter().position(|byte| *byte == 0).unwrap_or(0);
    if length == 0 {
        b"user".to_vec()
    } else {
        buffer[..length].to_vec()
    }
}

unsafe fn save_mini_dump(exception_info: *mut c_void) {
    let mut executable = [0u8; 260];
    let executable_length = GetModuleFileNameA(
        std::ptr::null_mut(),
        executable.as_mut_ptr(),
        executable.len() as u32,
    ) as usize;
    let executable_bytes =
        std::slice::from_raw_parts(executable.as_ptr(), executable_length.min(executable.len()));
    let (executable_dir, executable_name) = split_parent(executable_bytes);

    let mut dbghelp = executable_dir.to_vec();
    dbghelp.extend_from_slice(b"DBGHELP.DLL\0");
    let mut module = LoadLibraryA(dbghelp.as_ptr() as *const c_char);
    if module.is_null() {
        module = LoadLibraryA(b"DBGHELP.DLL\0".as_ptr() as *const c_char);
    }
    if module.is_null() {
        log_line("Failed to save dump file: DBGHELP.DLL not found");
        return;
    }

    let procedure = GetProcAddress(module, b"MiniDumpWriteDump\0".as_ptr() as *const c_char);
    if procedure.is_null() {
        log_line("Failed to save dump file: DBGHELP.DLL too old");
        FreeLibrary(module);
        return;
    }

    let app = file_stem(executable_name);
    let app = if app.is_empty() {
        b"application".as_slice()
    } else {
        app
    };
    let user = user_name();
    let timestamp = crate::timestamp();
    let mut filename = Vec::with_capacity(app.len() + user.len() + timestamp.len() + 8);
    filename.extend_from_slice(app);
    filename.push(b'_');
    filename.extend_from_slice(&user);
    filename.push(b'_');
    filename.extend_from_slice(&timestamp);
    filename.extend_from_slice(b".mdmp");

    let log_path = xr_log::engine_path_bytes();
    let (log_dir, _) = split_parent(&log_path);
    let directory = if log_dir.is_empty() {
        b"logs/".as_slice()
    } else {
        log_dir
    };
    let mut path = Vec::with_capacity(directory.len() + filename.len() + 1);
    path.extend_from_slice(directory);
    path.extend_from_slice(&filename);
    path.push(0);

    let mut handle = CreateFileA(
        path.as_ptr() as *const c_char,
        GENERIC_WRITE,
        FILE_SHARE_WRITE,
        std::ptr::null(),
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        std::ptr::null_mut(),
    );
    if handle as isize == -1 {
        path = filename.clone();
        path.push(0);
        handle = CreateFileA(
            path.as_ptr() as *const c_char,
            GENERIC_WRITE,
            FILE_SHARE_WRITE,
            std::ptr::null(),
            CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            std::ptr::null_mut(),
        );
    }

    if handle as isize == -1 {
        let error = GetLastError();
        log_line(&format!(
            "Failed to create dump file '{}' (error {})",
            String::from_utf8_lossy(&filename),
            error
        ));
        FreeLibrary(module);
        return;
    }

    let information = MiniDumpExceptionInformation {
        thread_id: GetCurrentThreadId(),
        exception_pointers: exception_info,
        client_pointers: 0,
    };
    let dump: MiniDumpWriteDumpFn = std::mem::transmute(procedure);
    let result = dump(
        GetCurrentProcess(),
        GetCurrentProcessId(),
        handle,
        MINIDUMP_NORMAL | MINIDUMP_FILTER_MEMORY | MINIDUMP_SCAN_MEMORY,
        &information,
        std::ptr::null(),
        std::ptr::null(),
    );
    CloseHandle(handle);

    if result != 0 {
        log_line(&format!(
            "Saved dump file to '{}'",
            String::from_utf8_lossy(&filename)
        ));
    } else {
        let error = GetLastError();
        log_line(&format!(
            "Failed to save dump file to '{}' (error {})",
            String::from_utf8_lossy(&filename),
            error
        ));
    }
    FreeLibrary(module);
}

const MINIDUMP_NORMAL: u32 = 0;
const MINIDUMP_FILTER_MEMORY: u32 = 0x2;
const MINIDUMP_SCAN_MEMORY: u32 = 0x4;

unsafe extern "system" fn unhandled_filter(exception_info: *mut c_void) -> i32 {
    xr_log::flush();
    log_line("[CRASH] UnhandledFilter called!");

    let mut error_message = [0 as c_char; 256];
    format_last_error(error_message.as_mut_ptr(), error_message.len());

    crate::crash::xr_debug_log_crash_info(exception_info, if shared_ready() { 1 } else { 0 });

    if !ERROR_AFTER_DIALOG.load(Ordering::SeqCst) && !command_line_has(b"-no_call_stack_assert") {
        build_stack(exception_info);
        if shared_ready() {
            log_bytes(b"stack trace:\n");
        }

        let debugger = IsDebuggerPresent() != 0;
        let mut clipboard = Vec::new();
        if !debugger {
            clipboard.extend_from_slice(b"stack trace:\r\n\r\n");
        }

        let count = crate::stack::trace_count();
        for index in 0..count {
            let line = crate::stack::trace_line(index);
            if line.is_null() {
                continue;
            }
            if shared_ready() {
                log_c(line);
            }
            clipboard.extend_from_slice(CStr::from_ptr(line).to_bytes());
            clipboard.extend_from_slice(b"\r\n");
        }

        let error_length = c_string_len(error_message.as_ptr(), error_message.len());
        if error_length != 0 {
            let error_bytes =
                std::slice::from_raw_parts(error_message.as_ptr() as *const u8, error_length);
            if shared_ready() {
                log_bytes(b"\r\n");
                log_bytes(error_bytes);
            }
            clipboard.extend_from_slice(error_bytes);
            clipboard.extend_from_slice(b"\r\n");
        }

        if !debugger && !clipboard.is_empty() {
            copy_clipboard(&clipboard);
        }
    }

    if shared_ready() {
        xr_log::flush();
    }

    if !ERROR_AFTER_DIALOG.load(Ordering::SeqCst) {
        call_on_dialog(true);
        save_mini_dump(exception_info);
        MessageBoxA(
            std::ptr::null_mut(),
            b"Fatal error occured\n\nPress OK to abort program execution\0".as_ptr()
                as *const c_char,
            b"Fatal error\0".as_ptr() as *const c_char,
            MB_OK | MB_ICONERROR | MB_SYSTEMMODAL,
        );
        show_log_if_requested();
    }

    report_fault(exception_info);

    if PREVIOUS_FILTER.load(Ordering::SeqCst).is_null() {
        call_on_dialog(false);
        return EXCEPTION_CONTINUE_SEARCH;
    }

    previous_filter(exception_info);
    call_on_dialog(false);
    EXCEPTION_CONTINUE_SEARCH
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn splits_windows_paths() {
        assert_eq!(
            split_parent(b"C:\\Games\\xr_3da.exe"),
            (b"C:\\Games\\".as_slice(), b"xr_3da.exe".as_slice())
        );
        assert_eq!(
            split_parent(b"latest.log"),
            (b"".as_slice(), b"latest.log".as_slice())
        );
    }

    #[test]
    fn extracts_file_stems() {
        assert_eq!(file_stem(b"C:\\Games\\xr_3da.exe"), b"xr_3da".as_slice());
        assert_eq!(file_stem(b"latest.log"), b"latest".as_slice());
        assert_eq!(file_stem(b".hidden"), b".hidden".as_slice());
    }
}
