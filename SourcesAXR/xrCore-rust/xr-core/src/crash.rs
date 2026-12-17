use crate::xr_log::{self, LEVEL_INFO};
use std::ffi::{c_char, c_void, CStr};

#[repr(C)]
struct ExceptionRecord {
    code: u32,
    flags: u32,
    exception_record: *mut ExceptionRecord,
    exception_address: *mut c_void,
    number_parameters: u32,
    information: [usize; 15],
}

#[repr(C)]
struct ExceptionPointers {
    exception_record: *mut ExceptionRecord,
    context_record: *mut c_void,
}

#[cfg(target_arch = "x86_64")]
#[repr(C)]
struct ContextX64 {
    p1_home: u64,
    p2_home: u64,
    p3_home: u64,
    p4_home: u64,
    p5_home: u64,
    p6_home: u64,
    context_flags: u32,
    mx_csr: u32,
    seg_cs: u16,
    seg_ds: u16,
    seg_es: u16,
    seg_fs: u16,
    seg_gs: u16,
    seg_ss: u16,
    eflags: u32,
    dr0: u64,
    dr1: u64,
    dr2: u64,
    dr3: u64,
    dr6: u64,
    dr7: u64,
    rax: u64,
    rcx: u64,
    rdx: u64,
    rbx: u64,
    rsp: u64,
    rbp: u64,
    rsi: u64,
    rdi: u64,
    r8: u64,
    r9: u64,
    r10: u64,
    r11: u64,
    r12: u64,
    r13: u64,
    r14: u64,
    r15: u64,
    rip: u64,
}

#[repr(C)]
struct MemoryStatusEx {
    length: u32,
    memory_load: u32,
    total_phys: u64,
    avail_phys: u64,
    total_page_file: u64,
    avail_page_file: u64,
    total_virtual: u64,
    avail_virtual: u64,
    avail_extended_virtual: u64,
}

#[repr(C)]
struct ProcessMemoryCountersEx {
    cb: u32,
    page_fault_count: u32,
    peak_working_set_size: usize,
    working_set_size: usize,
    quota_peak_paged_pool_usage: usize,
    quota_paged_pool_usage: usize,
    quota_peak_non_paged_pool_usage: usize,
    quota_non_paged_pool_usage: usize,
    pagefile_usage: usize,
    peak_pagefile_usage: usize,
    private_usage: usize,
}

#[repr(C)]
struct ModuleInfo {
    base: *mut c_void,
    size: u32,
    entry_point: *mut c_void,
}

#[link(name = "kernel32")]
extern "system" {
    fn GetCurrentProcess() -> *mut c_void;
    fn GetCurrentProcessId() -> u32;
    fn GetCurrentThreadId() -> u32;
    fn GlobalMemoryStatusEx(buffer: *mut MemoryStatusEx) -> i32;
    fn GetModuleFileNameA(module: *mut c_void, filename: *mut u8, size: u32) -> u32;
}

#[cfg(target_arch = "x86_64")]
#[link(name = "psapi")]
extern "system" {
    fn EnumProcessModules(
        process: *mut c_void,
        modules: *mut *mut c_void,
        size: u32,
        needed: *mut u32,
    ) -> i32;
    fn GetModuleInformation(
        process: *mut c_void,
        module: *mut c_void,
        info: *mut ModuleInfo,
        size: u32,
    ) -> i32;
    fn GetProcessMemoryInfo(
        process: *mut c_void,
        counters: *mut ProcessMemoryCountersEx,
        size: u32,
    ) -> i32;
}

fn log_line(value: String) {
    xr_log::push(LEVEL_INFO, b"engine", value.as_bytes());
}

fn module_is_noise(name: &[u8]) -> bool {
    const NAMES: [&[u8]; 26] = [
        b"kernel32.dll",
        b"ntdll.dll",
        b"kernelbase.dll",
        b"user32.dll",
        b"gdi32.dll",
        b"advapi32.dll",
        b"rpcrt4.dll",
        b"sechost.dll",
        b"ucrtbase.dll",
        b"vcruntime140.dll",
        b"msvcrt.dll",
        b"ws2_32.dll",
        b"imm32.dll",
        b"opengl32.dll",
        b"setupapi.dll",
        b"comdlg32.dll",
        b"combase.dll",
        b"win32u.dll",
        b"winmm.dll",
        b"shcore.dll",
        b"msvcp140.dll",
        b"version.dll",
        b"cryptbase.dll",
        b"bcrypt.dll",
        b"bcryptprimitives.dll",
        b"msctf.dll",
    ];
    NAMES.iter().any(|candidate| {
        candidate.len() == name.len()
            && candidate
                .iter()
                .zip(name.iter())
                .all(|(left, right)| left.eq_ignore_ascii_case(right))
    })
}

#[cfg(target_arch = "x86_64")]
unsafe fn log_registers(context: *const c_void) {
    if context.is_null() {
        return;
    }
    let ctx = &*(context as *const ContextX64);
    log_line("Registers (x64):".to_string());
    log_line(format!(
        "  RIP=0x{:016X} RSP=0x{:016X} RBP=0x{:016X}",
        ctx.rip, ctx.rsp, ctx.rbp
    ));
    log_line(format!(
        "  RAX=0x{:016X} RBX=0x{:016X} RCX=0x{:016X} RDX=0x{:016X}",
        ctx.rax, ctx.rbx, ctx.rcx, ctx.rdx
    ));
    log_line(format!(
        "  RSI=0x{:016X} RDI=0x{:016X} R8=0x{:016X}  R9=0x{:016X}",
        ctx.rsi, ctx.rdi, ctx.r8, ctx.r9
    ));
    log_line(format!(
        "  R10=0x{:016X} R11=0x{:016X} R12=0x{:016X} R13=0x{:016X}",
        ctx.r10, ctx.r11, ctx.r12, ctx.r13
    ));
    log_line(format!("  R14=0x{:016X} R15=0x{:016X}", ctx.r14, ctx.r15));
}

#[cfg(not(target_arch = "x86_64"))]
unsafe fn log_registers(_context: *const c_void) {}

#[cfg(target_arch = "x86_64")]
unsafe fn log_memory() {
    let mut status: MemoryStatusEx = std::mem::zeroed();
    status.length = std::mem::size_of::<MemoryStatusEx>() as u32;
    if GlobalMemoryStatusEx(&mut status) != 0 {
        log_line("Memory:".to_string());
        log_line(format!(
            "  Physical: {} MB total, {} MB available",
            status.total_phys / (1024 * 1024),
            status.avail_phys / (1024 * 1024)
        ));
        log_line(format!(
            "  Virtual:  {} MB total, {} MB available",
            status.total_virtual / (1024 * 1024),
            status.avail_virtual / (1024 * 1024)
        ));
        log_line(format!("  Usage:    {}%", status.memory_load));
    }

    let mut counters: ProcessMemoryCountersEx = std::mem::zeroed();
    counters.cb = std::mem::size_of::<ProcessMemoryCountersEx>() as u32;
    if GetProcessMemoryInfo(GetCurrentProcess(), &mut counters, counters.cb) != 0 {
        log_line("Process Memory:".to_string());
        log_line(format!(
            "  Working Set: {} MB",
            counters.working_set_size / (1024 * 1024)
        ));
        log_line(format!(
            "  Private:     {} MB",
            counters.private_usage / (1024 * 1024)
        ));
    }
}

#[cfg(not(target_arch = "x86_64"))]
unsafe fn log_memory() {}

#[cfg(target_arch = "x86_64")]
unsafe fn log_modules() {
    const MAX_MODULES: usize = 512;
    let process = GetCurrentProcess();
    let mut modules = [std::ptr::null_mut::<c_void>(); MAX_MODULES];
    let mut needed = 0u32;
    if EnumProcessModules(
        process,
        modules.as_mut_ptr(),
        std::mem::size_of_val(&modules) as u32,
        &mut needed,
    ) == 0
    {
        return;
    }

    log_line("Loaded Modules:".to_string());
    let count = (needed as usize / std::mem::size_of::<*mut c_void>()).min(MAX_MODULES);
    for (index, module) in modules.iter().take(count).take(64).enumerate() {
        if module.is_null() {
            continue;
        }
        let mut filename = [0u8; 260];
        if GetModuleFileNameA(*module, filename.as_mut_ptr(), filename.len() as u32) == 0 {
            continue;
        }
        let length = filename
            .iter()
            .position(|byte| *byte == 0)
            .unwrap_or(filename.len());
        let full = &filename[..length];
        let name = full
            .iter()
            .rposition(|byte| *byte == b'\\' || *byte == b'/')
            .map(|pos| &full[pos + 1..])
            .unwrap_or(full);
        if module_is_noise(name) {
            continue;
        }

        let mut info: ModuleInfo = std::mem::zeroed();
        if GetModuleInformation(
            process,
            *module,
            &mut info,
            std::mem::size_of::<ModuleInfo>() as u32,
        ) != 0
        {
            log_line(format!(
                "  [{:2}] {:p} {:<32} base={:p} size={}",
                index,
                *module,
                String::from_utf8_lossy(name),
                info.base,
                info.size
            ));
        }
    }
}

#[cfg(not(target_arch = "x86_64"))]
unsafe fn log_modules() {}

#[no_mangle]
pub unsafe extern "C" fn xr_debug_log_crash_info(
    exception_info: *const c_void,
    shared_strings_ready: i32,
) {
    log_line(format!(
        "[CRASH] LogCrashInfo called, shared_str_initialized={}",
        if shared_strings_ready != 0 { 1 } else { 0 }
    ));
    if shared_strings_ready == 0 || exception_info.is_null() {
        return;
    }

    let pointers = &*(exception_info as *const ExceptionPointers);
    if pointers.exception_record.is_null() {
        return;
    }
    let record = &*pointers.exception_record;
    let code = record.code;
    let address = record.exception_address;

    log_line("==========================================".to_string());
    log_line("CRASH REPORT".to_string());
    log_line("==========================================".to_string());
    let name = CStr::from_ptr(crate::debug::xr_debug_exception_name(code))
        .to_string_lossy()
        .into_owned();
    log_line(format!("Exception : 0x{:08X} ({})", code, name));
    log_line(format!("Address   : {:p}", address));
    log_line(format!("Process ID: {}", GetCurrentProcessId()));
    log_line(format!("Thread ID : {}", GetCurrentThreadId()));

    log_registers(pointers.context_record);

    if code == 0xC0000005 && record.number_parameters >= 2 {
        let operation = match record.information[0] {
            0 => "READ",
            1 => "WRITE",
            _ => "DEP",
        };
        log_line("Access Violation Details:".to_string());
        log_line(format!("  Operation: {}", operation));
        log_line(format!(
            "  Fault Address: {:p}",
            record.information[1] as *const c_char
        ));
    }

    log_memory();
    log_modules();
    log_line("==========================================".to_string());
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn filters_system_modules() {
        assert!(module_is_noise(b"KERNEL32.dll"));
        assert!(module_is_noise(b"ntdll.DLL"));
        assert!(!module_is_noise(b"xrCore.dll"));
    }
}
