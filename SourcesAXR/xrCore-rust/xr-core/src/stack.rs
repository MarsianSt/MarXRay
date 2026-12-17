use std::ffi::{c_char, c_void, CStr, CString};
use std::mem::{size_of, zeroed};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Mutex, Once};

const MAX_STACK_TRACE: usize = 100;
const MAX_STACK_LINE: usize = 4095;
const ADDR_MODE_FLAT: u32 = 3;
const MACHINE_AMD64: u32 = 0x8664;
const SYMOPT_DEFERRED_LOADS: u32 = 0x1;
const SYMOPT_UNDNAME: u32 = 0x2;
const SYMOPT_LOAD_LINES: u32 = 0x10;

static TRACE_LINES: Mutex<Vec<CString>> = Mutex::new(Vec::new());
static SYMBOL_INIT: Once = Once::new();
static SYMBOL_READY: AtomicBool = AtomicBool::new(false);
static EMPTY_LINE: [u8; 1] = [0];

#[repr(C)]
#[derive(Clone, Copy)]
struct Address64 {
    offset: u64,
    segment: u16,
    mode: u32,
}

#[repr(C)]
struct KdHelp64 {
    thread: u64,
    th_callback_stack: u32,
    th_callback_bstore: u32,
    next_callback: u32,
    frame_pointer: u32,
    ki_call_user_mode: u64,
    ke_user_callback_dispatcher: u64,
    system_range_start: u64,
    ki_user_exception_dispatcher: u64,
    stack_base: u64,
    stack_limit: u64,
    build_version: u32,
    retpoline_stub_function_table_size: u32,
    retpoline_stub_function_table: u64,
    retpoline_stub_offset: u32,
    retpoline_stub_size: u32,
    reserved0: [u64; 2],
}

#[repr(C)]
struct StackFrame64 {
    addr_pc: Address64,
    addr_return: Address64,
    addr_frame: Address64,
    addr_stack: Address64,
    addr_b_store: Address64,
    func_table_entry: *mut c_void,
    params: [u64; 4],
    far: i32,
    virtual_frame: i32,
    reserved: [u64; 3],
    kd_help: KdHelp64,
}

#[repr(C)]
struct SymbolInfo {
    size_of_struct: u32,
    type_index: u32,
    reserved: [u64; 2],
    index: u32,
    size: u32,
    mod_base: u64,
    flags: u32,
    value: u64,
    address: u64,
    register: u32,
    scope: u32,
    tag: u32,
    name_len: u32,
    max_name_len: u32,
    name: [u8; 1],
}

#[repr(C)]
struct ImagehlpLine64 {
    size_of_struct: u32,
    key: *mut c_void,
    line_number: u32,
    file_name: *const c_char,
    address: u64,
}

#[repr(C)]
struct ExceptionPointers {
    exception_record: *mut c_void,
    context_record: *mut c_void,
}

#[cfg(target_arch = "x86_64")]
#[repr(C, align(16))]
#[derive(Clone, Copy)]
struct ContextX64 {
    data: [u8; 1232],
}

#[cfg(target_arch = "x86_64")]
impl ContextX64 {
    fn rsp(&self) -> u64 {
        u64::from_ne_bytes(self.data[152..160].try_into().unwrap())
    }

    fn rbp(&self) -> u64 {
        u64::from_ne_bytes(self.data[160..168].try_into().unwrap())
    }

    fn rip(&self) -> u64 {
        u64::from_ne_bytes(self.data[248..256].try_into().unwrap())
    }
}

type ReadProcessMemory =
    unsafe extern "system" fn(*mut c_void, u64, *mut c_void, u32, *mut u32) -> i32;
type FunctionTableAccess = unsafe extern "system" fn(*mut c_void, u64) -> *mut c_void;
type GetModuleBase = unsafe extern "system" fn(*mut c_void, u64) -> u64;
type TranslateAddress = unsafe extern "system" fn(*mut c_void, *mut c_void, *mut Address64) -> i32;

#[link(name = "kernel32")]
extern "system" {
    fn GetCurrentProcess() -> *mut c_void;
    fn GetCurrentThread() -> *mut c_void;
    fn GetModuleFileNameA(module: *mut c_void, filename: *mut u8, size: u32) -> u32;
    #[cfg(test)]
    fn RtlCaptureContext(context: *mut c_void);
    fn RtlCaptureStackBackTrace(
        frames_to_skip: u32,
        frames_to_capture: u32,
        back_trace: *mut *mut c_void,
        back_trace_hash: *mut u32,
    ) -> u16;
}

#[link(name = "dbghelp")]
extern "system" {
    fn SymInitialize(process: *mut c_void, search_path: *const c_char, invade: i32) -> i32;
    fn SymGetOptions() -> u32;
    fn SymSetOptions(options: u32) -> u32;
    fn SymFromAddr(
        process: *mut c_void,
        address: u64,
        displacement: *mut u64,
        symbol: *mut SymbolInfo,
    ) -> i32;
    fn SymGetLineFromAddr64(
        process: *mut c_void,
        address: u64,
        displacement: *mut u32,
        line: *mut ImagehlpLine64,
    ) -> i32;
    fn SymGetModuleBase64(process: *mut c_void, address: u64) -> u64;
    fn SymFunctionTableAccess64(process: *mut c_void, address: u64) -> *mut c_void;
    fn StackWalk64(
        machine_type: u32,
        process: *mut c_void,
        thread: *mut c_void,
        stack_frame: *mut StackFrame64,
        context: *mut c_void,
        read_memory: Option<ReadProcessMemory>,
        function_table: Option<FunctionTableAccess>,
        module_base: Option<GetModuleBase>,
        translate_address: Option<TranslateAddress>,
    ) -> i32;
}

unsafe extern "system" fn function_table_access(process: *mut c_void, address: u64) -> *mut c_void {
    SymFunctionTableAccess64(process, address)
}

unsafe extern "system" fn module_base(process: *mut c_void, address: u64) -> u64 {
    SymGetModuleBase64(process, address)
}

unsafe fn initialize_symbols() {
    let options = SymGetOptions();
    SymSetOptions(options | SYMOPT_DEFERRED_LOADS | SYMOPT_UNDNAME | SYMOPT_LOAD_LINES);

    let mut search_path = [0u8; 260];
    let length = GetModuleFileNameA(
        std::ptr::null_mut(),
        search_path.as_mut_ptr(),
        search_path.len() as u32,
    );
    let mut path_pointer = std::ptr::null();
    if length != 0 {
        let end = (length as usize).min(search_path.len() - 1);
        if let Some(position) = search_path[..end]
            .iter()
            .rposition(|byte| *byte == b'\\' || *byte == b'/')
        {
            search_path[position + 1] = 0;
            path_pointer = search_path.as_ptr() as *const c_char;
        }
    }

    let ok = SymInitialize(GetCurrentProcess(), path_pointer, 1) != 0;
    SYMBOL_READY.store(ok, Ordering::Relaxed);
}

fn symbols_ready() -> bool {
    SYMBOL_INIT.call_once(|| unsafe { initialize_symbols() });
    SYMBOL_READY.load(Ordering::Relaxed)
}

unsafe fn module_name(base: u64) -> Option<String> {
    if base == 0 {
        return None;
    }
    let mut filename = [0u8; 260];
    let length = GetModuleFileNameA(
        base as *mut c_void,
        filename.as_mut_ptr(),
        filename.len() as u32,
    );
    if length == 0 {
        return None;
    }
    let end = (length as usize).min(filename.len());
    let full = &filename[..end];
    let name = full
        .iter()
        .rposition(|byte| *byte == b'\\' || *byte == b'/')
        .map(|position| &full[position + 1..])
        .unwrap_or(full);
    if name.is_empty() {
        None
    } else {
        Some(String::from_utf8_lossy(name).into_owned())
    }
}

unsafe fn format_frame(address: u64, process: *mut c_void) -> CString {
    let mut text = format!("0x{:016X}", address);
    let ready = symbols_ready();

    if ready {
        let base = SymGetModuleBase64(process, address);
        if let Some(name) = module_name(base) {
            text.push(' ');
            text.push_str(&name);
        }

        let mut storage = vec![0u64; 256];
        let symbol = storage.as_mut_ptr() as *mut SymbolInfo;
        (*symbol).size_of_struct = size_of::<SymbolInfo>() as u32;
        (*symbol).max_name_len = 1024;
        let mut displacement = 0u64;
        if SymFromAddr(process, address, &mut displacement, symbol) != 0 {
            let name = CStr::from_ptr((*symbol).name.as_ptr() as *const c_char)
                .to_string_lossy()
                .into_owned();
            if !name.is_empty() {
                text.push_str(", ");
                text.push_str(&name);
                if displacement != 0 {
                    text.push_str(&format!(" + {} byte(s)", displacement));
                }
            }
        }

        let mut line: ImagehlpLine64 = zeroed();
        line.size_of_struct = size_of::<ImagehlpLine64>() as u32;
        let mut line_displacement = 0u32;
        if SymGetLineFromAddr64(process, address, &mut line_displacement, &mut line) != 0
            && !line.file_name.is_null()
        {
            let filename = CStr::from_ptr(line.file_name).to_string_lossy();
            text.push_str(&format!(", {}, {}", filename, line.line_number));
            if line_displacement != 0 {
                text.push_str(&format!(" + {} byte(s)", line_displacement));
            }
        }
    }

    if text.len() > MAX_STACK_LINE {
        text.truncate(MAX_STACK_LINE);
    }

    CString::new(text).unwrap_or_else(|_| CString::new("").unwrap())
}

unsafe fn capture_current() -> Vec<u64> {
    let mut frames = [std::ptr::null_mut::<c_void>(); MAX_STACK_TRACE];
    let count = RtlCaptureStackBackTrace(
        1,
        frames.len() as u32,
        frames.as_mut_ptr(),
        std::ptr::null_mut(),
    );
    frames[..count as usize]
        .iter()
        .map(|frame| *frame as u64)
        .collect()
}

#[cfg(target_arch = "x86_64")]
unsafe fn walk_context(context: *const ContextX64) -> Vec<u64> {
    let context = &*context;
    let mut frame: StackFrame64 = zeroed();
    frame.addr_pc.offset = context.rip();
    frame.addr_pc.mode = ADDR_MODE_FLAT;
    frame.addr_frame.offset = context.rbp();
    frame.addr_frame.mode = ADDR_MODE_FLAT;
    frame.addr_stack.offset = context.rsp();
    frame.addr_stack.mode = ADDR_MODE_FLAT;

    let mut context_copy = *context;
    let process = GetCurrentProcess();
    let thread = GetCurrentThread();
    let mut frames = Vec::with_capacity(MAX_STACK_TRACE);

    loop {
        let ok = StackWalk64(
            MACHINE_AMD64,
            process,
            thread,
            &mut frame,
            &mut context_copy as *mut ContextX64 as *mut c_void,
            None,
            Some(function_table_access),
            Some(module_base),
            None,
        );
        if ok == 0 {
            break;
        }
        let program_counter = frame.addr_pc.offset;
        if program_counter == 0 {
            break;
        }
        frames.push(program_counter);
        if frames.len() >= MAX_STACK_TRACE {
            break;
        }
    }

    if frames.is_empty() {
        frames.push(context.rip());
    }
    frames
}

pub(crate) unsafe fn build_stack_trace(exception_info: *mut c_void) {
    let mut addresses = if exception_info.is_null() {
        capture_current()
    } else {
        let pointers = &*(exception_info as *const ExceptionPointers);
        if pointers.context_record.is_null() {
            capture_current()
        } else {
            #[cfg(target_arch = "x86_64")]
            let frames = walk_context(pointers.context_record as *const ContextX64);
            #[cfg(not(target_arch = "x86_64"))]
            let frames = capture_current();
            frames
        }
    };

    if addresses.is_empty() {
        addresses = capture_current();
    }

    let process = GetCurrentProcess();
    let mut lines = Vec::with_capacity(addresses.len());
    for address in addresses {
        if address != 0 {
            lines.push(format_frame(address, process));
        }
    }

    let mut trace = TRACE_LINES
        .lock()
        .unwrap_or_else(|poisoned| poisoned.into_inner());
    *trace = lines;
}

pub(crate) fn trace_count() -> i32 {
    let trace = TRACE_LINES
        .lock()
        .unwrap_or_else(|poisoned| poisoned.into_inner());
    trace.len() as i32
}

pub(crate) fn trace_line(index: i32) -> *const c_char {
    let trace = TRACE_LINES
        .lock()
        .unwrap_or_else(|poisoned| poisoned.into_inner());
    if index < 0 || index as usize >= trace.len() {
        return EMPTY_LINE.as_ptr() as *const c_char;
    }
    trace[index as usize].as_ptr()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn empty_line_is_nul_terminated() {
        assert_eq!(unsafe { *trace_line(-1) }, 0);
        assert_eq!(unsafe { *trace_line(1000) }, 0);
    }

    #[cfg(target_arch = "x86_64")]
    #[test]
    fn walks_supplied_context() {
        unsafe {
            let mut context: ContextX64 = zeroed();
            RtlCaptureContext(&mut context as *mut ContextX64 as *mut c_void);
            let mut pointers = ExceptionPointers {
                exception_record: std::ptr::null_mut(),
                context_record: &mut context as *mut ContextX64 as *mut c_void,
            };
            build_stack_trace(&mut pointers as *mut ExceptionPointers as *mut c_void);
        }
        assert!(trace_count() > 0);
        let line = trace_line(0);
        assert!(!line.is_null());
        assert!(!unsafe { CStr::from_ptr(line) }.to_bytes().is_empty());
    }

    #[test]
    fn captures_current_stack() {
        unsafe {
            build_stack_trace(std::ptr::null_mut());
        }
        assert!(trace_count() > 0);
        let line = trace_line(0);
        assert!(!line.is_null());
        assert!(!unsafe { CStr::from_ptr(line) }.to_bytes().is_empty());
    }
}
