#[derive(Default)]
pub struct CpuIdInfo {
    pub features: u32,
    pub is_amd: bool,
    pub is_intel: bool,
    pub family: u8,
    pub model: u8,
    pub stepping: u8,
    pub vendor: Vec<u8>,
    pub model_name: Vec<u8>,
}

const MMX: u32 = 1 << 0;
const MMX_EXT: u32 = 1 << 1;
const SSE: u32 = 1 << 2;
const SSE2: u32 = 1 << 3;
const SSE3: u32 = 1 << 4;
const SSSE3: u32 = 1 << 5;
const SSE41: u32 = 1 << 6;
const SSE4A: u32 = 1 << 7;
const SSE42: u32 = 1 << 8;
const AVX: u32 = 1 << 9;
const AVX2: u32 = 1 << 10;
const AVX512F: u32 = 1 << 11;
const AVX512PF: u32 = 1 << 12;
const AVX512ER: u32 = 1 << 13;
const AVX512CD: u32 = 1 << 14;
const AMD_3DNOW: u32 = 1 << 15;
const AMD_3DNOW_EXT: u32 = 1 << 16;
const MWAIT: u32 = 1 << 17;
const HT: u32 = 1 << 18;
const TM2: u32 = 1 << 19;
const AES: u32 = 1 << 20;
const EST: u32 = 1 << 21;
const VMX: u32 = 1 << 22;
const AMD: u32 = 1 << 23;
const XFSR: u32 = 1 << 24;

fn set_feature(features: &mut u32, enabled: bool, feature: u32) {
    if enabled {
        *features |= feature;
    }
}

fn bit(value: u32, index: u32) -> bool {
    value & (1 << index) != 0
}

fn clean_dups(bytes: &[u8], duplicate: u8) -> Vec<u8> {
    if bytes.is_empty() || bytes[0] == 0 {
        return Vec::new();
    }
    let mut result = bytes.to_vec();
    let mut dst = 0;
    for src in 1..result.len() {
        let byte = result[src];
        if byte == 0 {
            break;
        }
        if byte == duplicate && result[dst] == duplicate {
            continue;
        }
        dst += 1;
        result[dst] = byte;
    }
    result.truncate(dst + 1);
    result
}

#[cfg(target_arch = "x86_64")]
pub fn query() -> CpuIdInfo {
    use std::arch::x86_64::{__cpuid, __cpuid_count};

    let basic = __cpuid(0);
    let basic_max = basic.eax;
    let mut leaves = Vec::with_capacity(basic_max as usize + 1);
    for leaf in 0..=basic_max {
        leaves.push(__cpuid_count(leaf as u32, 0));
    }

    let leaf0 = leaves[0];
    let mut vendor_bytes = Vec::with_capacity(12);
    vendor_bytes.extend_from_slice(&leaf0.ebx.to_le_bytes());
    vendor_bytes.extend_from_slice(&leaf0.edx.to_le_bytes());
    vendor_bytes.extend_from_slice(&leaf0.ecx.to_le_bytes());

    let mut info = CpuIdInfo::default();
    info.is_amd = vendor_bytes.as_slice() == b"AuthenticAMD";
    info.is_intel = vendor_bytes.as_slice() == b"GenuineIntel";
    info.vendor = clean_dups(&vendor_bytes, b' ');

    let mut f1_ecx = 0u32;
    let mut f1_edx = 0u32;
    let mut f1_ebx = 0u32;
    if basic_max >= 1 {
        f1_ecx = leaves[1].ecx as u32;
        f1_edx = leaves[1].edx as u32;
    }
    if basic_max >= 7 {
        f1_ebx = leaves[7].ebx as u32;
    }

    let extended = __cpuid(0x8000_0000);
    let extended_max = extended.eax as u32;
    let mut extended_leaves = Vec::new();
    if extended_max >= 0x8000_0000 {
        for leaf in 0x8000_0000..=extended_max {
            extended_leaves.push(__cpuid_count(leaf, 0));
        }
    }

    let mut f81_edx = 0u32;
    if extended_max >= 0x8000_0001 && extended_leaves.len() > 1 {
        f81_edx = extended_leaves[1].edx as u32;
    }

    let mut model_bytes = [0u8; 48];
    if extended_max >= 0x8000_0004 && extended_leaves.len() > 4 {
        for index in 0..3 {
            let leaf = extended_leaves[index + 2];
            let offset = index * 16;
            model_bytes[offset..offset + 4].copy_from_slice(&leaf.eax.to_le_bytes());
            model_bytes[offset + 4..offset + 8].copy_from_slice(&leaf.ebx.to_le_bytes());
            model_bytes[offset + 8..offset + 12].copy_from_slice(&leaf.ecx.to_le_bytes());
            model_bytes[offset + 12..offset + 16].copy_from_slice(&leaf.edx.to_le_bytes());
        }
    }
    info.model_name = clean_dups(&model_bytes, b' ');

    let last_extended = extended_leaves.last().copied().unwrap_or(extended);
    let last_eax = last_extended.eax as u32;
    let last_ecx = last_extended.ecx as u32;

    set_feature(&mut info.features, bit(f1_edx, 23), MMX);
    if info.is_amd {
        set_feature(&mut info.features, true, AMD);
        set_feature(&mut info.features, bit(f81_edx, 31), AMD_3DNOW);
        set_feature(&mut info.features, bit(f81_edx, 30), AMD_3DNOW_EXT);
        set_feature(&mut info.features, bit(f1_ecx, 6), SSE4A);
        set_feature(&mut info.features, bit(f81_edx, 22), MMX_EXT);
    }

    set_feature(&mut info.features, bit(f81_edx, 28), HT);
    set_feature(&mut info.features, bit(f1_ecx, 25), AES);
    set_feature(&mut info.features, bit(f1_ecx, 8), TM2);
    set_feature(&mut info.features, bit(f1_ecx, 7), EST);
    set_feature(&mut info.features, bit(f1_ecx, 5), VMX);
    set_feature(&mut info.features, bit(f1_edx, 24), XFSR);

    set_feature(&mut info.features, bit(f1_edx, 25), SSE);
    set_feature(&mut info.features, bit(f1_edx, 26), SSE2);
    set_feature(&mut info.features, bit(f1_ecx, 0), SSE3);
    set_feature(&mut info.features, bit(f1_ecx, 9), SSSE3);
    set_feature(&mut info.features, bit(f1_ecx, 19), SSE41);
    set_feature(&mut info.features, bit(f1_ecx, 20), SSE42);

    set_feature(&mut info.features, bit(f1_ecx, 28), AVX);
    set_feature(&mut info.features, bit(f1_ebx, 5), AVX2);
    set_feature(&mut info.features, bit(f1_ebx, 16), AVX512F);
    set_feature(&mut info.features, bit(f1_ebx, 26), AVX512PF);
    set_feature(&mut info.features, bit(f1_ebx, 27), AVX512ER);
    set_feature(&mut info.features, bit(f1_ebx, 28), AVX512CD);
    set_feature(&mut info.features, bit(last_ecx, 3), MWAIT);

    info.family = ((last_eax >> 8) & 0xf) as u8;
    info.model = ((last_eax >> 4) & 0xf) as u8;
    info.stepping = (last_eax & 0xf) as u8;
    info
}

#[cfg(not(target_arch = "x86_64"))]
pub fn query() -> CpuIdInfo {
    CpuIdInfo::default()
}

#[repr(C)]
pub struct ProcessorInfoFfi {
    pub features: u32,
    pub family: u8,
    pub model: u8,
    pub stepping: u8,
    pub is_amd: u8,
    pub is_intel: u8,
    pub n_cores: u32,
    pub n_threads: u32,
    pub affinity_mask: u32,
    pub vendor: [u8; 32],
    pub model_name: [u8; 64],
}

#[cfg(windows)]
mod win32 {
    #[repr(C)]
    struct SystemInfo {
        processor_architecture: u16,
        reserved: u16,
        page_size: u32,
        minimum_application_address: *mut core::ffi::c_void,
        maximum_application_address: *mut core::ffi::c_void,
        active_processor_mask: usize,
        number_of_processors: u32,
        processor_type: u32,
        allocation_granularity: u32,
        processor_level: u16,
        processor_revision: u16,
    }

    #[repr(C)]
    struct LogicalProcessorInformation {
        processor_mask: usize,
        relationship: u32,
        padding: [u8; 20],
    }

    const RELATION_PROCESSOR_CORE: u32 = 0;

    #[link(name = "kernel32")]
    extern "system" {
        fn GetCurrentProcess() -> *mut core::ffi::c_void;
        fn GetProcessAffinityMask(
            process: *mut core::ffi::c_void,
            process_affinity_mask: *mut usize,
            system_affinity_mask: *mut usize,
        ) -> i32;
        fn GetSystemInfo(system_info: *mut SystemInfo);
        fn GetLogicalProcessorInformation(
            buffer: *mut LogicalProcessorInformation,
            returned_length: *mut u32,
        ) -> i32;
        fn QueryPerformanceCounter(counter: *mut i64) -> i32;
        fn QueryPerformanceFrequency(frequency: *mut i64) -> i32;
        fn SetPriorityClass(process: *mut core::ffi::c_void, priority_class: u32) -> i32;
    }

    #[cfg(target_arch = "x86_64")]
    pub fn detect_timers() -> (u64, u64) {
        use std::arch::x86_64::_rdtsc;

        unsafe {
            const REALTIME_PRIORITY_CLASS: u32 = 0x0000_0100;
            const NORMAL_PRIORITY_CLASS: u32 = 0x0000_0020;

            SetPriorityClass(GetCurrentProcess(), REALTIME_PRIORITY_CLASS);

            let start = _rdtsc();
            while _rdtsc().wrapping_sub(start) < 1000 {}
            let mut clk_per_second = _rdtsc().wrapping_sub(start);

            let mut overhead = 0u64;
            for _ in 0..256 {
                let inner_start = _rdtsc();
                overhead = overhead.wrapping_add(_rdtsc().wrapping_sub(inner_start));
            }
            clk_per_second = clk_per_second.wrapping_sub(overhead / 256);

            let mut frequency = 0i64;
            QueryPerformanceFrequency(&mut frequency);

            SetPriorityClass(GetCurrentProcess(), NORMAL_PRIORITY_CLASS);

            (frequency as u64, clk_per_second)
        }
    }

    #[cfg(not(target_arch = "x86_64"))]
    pub fn detect_timers() -> (u64, u64) {
        (0, 0)
    }

    pub fn qpc() -> u64 {
        unsafe {
            let mut value = 0i64;
            QueryPerformanceCounter(&mut value);
            value as u64
        }
    }

    pub fn query_topology() -> (u32, u32, u32) {
        unsafe {
            let mut process_mask: usize = 0;
            let mut system_mask: usize = 0;
            GetProcessAffinityMask(GetCurrentProcess(), &mut process_mask, &mut system_mask);

            let mut system_info: SystemInfo = core::mem::zeroed();
            GetSystemInfo(&mut system_info);

            let mut length: u32 = 0;
            GetLogicalProcessorInformation(core::ptr::null_mut(), &mut length);

            let entry_size = core::mem::size_of::<LogicalProcessorInformation>();
            let mut cores = 0u32;
            if length as usize >= entry_size {
                let count = length as usize / entry_size;
                let mut buffer: Vec<LogicalProcessorInformation> = Vec::with_capacity(count);
                buffer.resize_with(count, || core::mem::zeroed());
                if GetLogicalProcessorInformation(buffer.as_mut_ptr(), &mut length) != 0 {
                    let entries = (length as usize / entry_size).min(count);
                    for entry in &buffer[..entries] {
                        if entry.relationship == RELATION_PROCESSOR_CORE {
                            cores += 1;
                        }
                    }
                }
            }

            (system_info.number_of_processors, process_mask as u32, cores)
        }
    }
}

#[cfg(windows)]
#[no_mangle]
pub unsafe extern "C" fn xr_cpu_fill_info(out: *mut ProcessorInfoFfi) {
    if out.is_null() {
        return;
    }

    let info = query();
    let (n_threads, affinity_mask, n_cores) = win32::query_topology();
    let out = &mut *out;

    out.features = info.features;
    out.family = info.family;
    out.model = info.model;
    out.stepping = info.stepping;
    out.is_amd = info.is_amd as u8;
    out.is_intel = info.is_intel as u8;
    out.n_cores = n_cores;
    out.n_threads = n_threads;
    out.affinity_mask = affinity_mask;
    out.vendor = [0; 32];
    out.model_name = [0; 64];

    let vendor_len = info.vendor.len().min(out.vendor.len() - 1);
    out.vendor[..vendor_len].copy_from_slice(&info.vendor[..vendor_len]);
    let model_len = info.model_name.len().min(out.model_name.len() - 1);
    out.model_name[..model_len].copy_from_slice(&info.model_name[..model_len]);
}

#[cfg(windows)]
#[no_mangle]
pub unsafe extern "C" fn xr_cpu_detect_timers(qpc_freq: *mut u64, clk_per_second: *mut u64) {
    let (frequency, clocks) = win32::detect_timers();
    if !qpc_freq.is_null() {
        *qpc_freq = frequency;
    }
    if !clk_per_second.is_null() {
        *clk_per_second = clocks;
    }
}

#[cfg(windows)]
#[no_mangle]
pub extern "C" fn xr_cpu_qpc() -> u64 {
    win32::qpc()
}

fn features_text(features: u32) -> Vec<u8> {
    let mut text = b"RDTSC".to_vec();
    let mut add = |enabled: bool, label: &[u8]| {
        if enabled {
            text.extend_from_slice(label);
        }
    };

    add(features & MMX != 0, b", MMX");
    add(features & AMD_3DNOW != 0, b", 3DNow!");
    add(features & AMD_3DNOW_EXT != 0, b", 3DNowExt!");
    add(features & SSE != 0, b", SSE");
    add(features & SSE2 != 0, b", SSE2");
    add(features & SSE3 != 0, b", SSE3");
    add(features & MWAIT != 0, b", MONITOR/MWAIT");
    add(features & SSSE3 != 0, b", SSSE3");
    add(features & SSE41 != 0, b", SSE4.1");
    add(features & SSE42 != 0, b", SSE4.2");
    add(features & HT != 0, b", HTT");
    add(features & AVX != 0, b", AVX");
    add(features & AVX2 != 0, b", AVX2");
    add(features & SSE4A != 0, b", SSE4.a");
    add(features & MMX_EXT != 0, b", MMXExt");
    add(features & TM2 != 0, b", TM2");
    add(features & AES != 0, b", AES");
    add(features & VMX != 0, b", VMX");
    add(features & EST != 0, b", EST");
    add(features & XFSR != 0, b", XFSR");
    text
}

#[cfg(windows)]
#[no_mangle]
pub unsafe extern "C" fn xr_cpu_features_string(
    info: *const ProcessorInfoFfi,
    out: *mut u8,
    capacity: usize,
) {
    if out.is_null() || capacity == 0 {
        return;
    }

    let features = if info.is_null() { 0 } else { (*info).features };
    let text = features_text(features);
    let length = text.len().min(capacity - 1);
    std::ptr::copy_nonoverlapping(text.as_ptr(), out, length);
    *out.add(length) = 0;
}

fn c_name_bytes(buffer: &[u8]) -> &[u8] {
    match buffer.iter().position(|&byte| byte == 0) {
        Some(length) => &buffer[..length],
        None => buffer,
    }
}

unsafe fn push_cpu_log(prefix: &[u8], value: &[u8]) {
    let mut line = Vec::with_capacity(prefix.len() + value.len());
    line.extend_from_slice(prefix);
    line.extend_from_slice(value);
    crate::xr_log::push(crate::xr_log::LEVEL_INFO, b"engine", &line);
}

#[cfg(windows)]
#[no_mangle]
pub unsafe extern "C" fn xr_cpu_log_info(info: *const ProcessorInfoFfi) {
    let Some(info) = info.as_ref() else {
        return;
    };

    let vendor = if info.is_amd != 0 {
        &b"AMD"[..]
    } else if info.is_intel != 0 {
        &b"Intel"[..]
    } else {
        &b"Unknown"[..]
    };

    push_cpu_log(b"* Vendor CPU: ", vendor);
    push_cpu_log(b"* Detected CPU: ", c_name_bytes(&info.model_name));
    push_cpu_log(b"* CPU features: ", &features_text(info.features));

    let cores = format!(
        "* CPU cores/threads: {}/{} \n",
        info.n_cores, info.n_threads
    );
    crate::xr_log::push(crate::xr_log::LEVEL_INFO, b"engine", cores.as_bytes());
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::ffi::CStr;

    #[test]
    fn clean_dups_collapses_only_duplicates() {
        assert_eq!(clean_dups(b"a  b   c", b' '), b"a b c");
        assert_eq!(clean_dups(b"no-spaces", b' '), b"no-spaces");
        assert_eq!(clean_dups(b"", b' '), b"");
    }

    #[cfg(target_arch = "x86_64")]
    #[test]
    fn query_reports_vendor_and_features() {
        let info = query();
        assert_eq!(info.vendor.len(), 12);
        assert!(info.is_amd || info.is_intel);
        assert!(!info.model_name.is_empty());
        assert!(info.features & SSE2 != 0);
    }

    #[cfg(windows)]
    #[test]
    fn topology_reports_processors() {
        let (threads, _affinity, cores) = win32::query_topology();
        assert!(threads >= 1);
        assert!(cores >= 1);
    }

    #[cfg(windows)]
    #[test]
    fn ffi_fill_populates_processor_info() {
        let mut ffi: ProcessorInfoFfi = unsafe { core::mem::zeroed() };
        unsafe { xr_cpu_fill_info(&mut ffi) };
        assert!(ffi.n_threads >= 1);
        assert!(ffi.n_cores >= 1);
        assert!(ffi.is_amd != 0 || ffi.is_intel != 0);
        assert!(ffi.vendor.iter().any(|&byte| byte != 0));
        assert!(ffi.model_name.iter().any(|&byte| byte != 0));
    }

    #[cfg(windows)]
    #[test]
    fn timers_and_qpc_are_live() {
        let mut frequency = 0u64;
        let mut clocks = 0u64;
        unsafe { xr_cpu_detect_timers(&mut frequency, &mut clocks) };
        assert!(frequency > 0);
        assert!(clocks > 0);
        assert!(xr_cpu_qpc() > 0);
    }

    #[cfg(windows)]
    #[test]
    fn feature_string_reports_enabled_flags() {
        let mut ffi: ProcessorInfoFfi = unsafe { core::mem::zeroed() };
        ffi.features = MMX | SSE | SSE2 | AVX | AES;
        let mut out = [0u8; 128];
        unsafe { xr_cpu_features_string(&ffi, out.as_mut_ptr(), out.len()) };
        let text = unsafe { CStr::from_ptr(out.as_ptr() as *const std::os::raw::c_char) };
        let text = text.to_str().unwrap();
        assert!(text.starts_with("RDTSC"));
        assert!(text.contains(", MMX"));
        assert!(text.contains(", SSE"));
        assert!(text.contains(", SSE2"));
        assert!(text.contains(", AVX"));
        assert!(text.contains(", AES"));
        assert!(!text.contains(", AVX2"));
    }
}

#[cfg(test)]
mod report_tests {
    use super::*;

    #[test]
    fn feature_text_keeps_cpp_order() {
        assert_eq!(features_text(0), b"RDTSC");
        assert_eq!(
            features_text(MMX | SSE | AVX | AES),
            b"RDTSC, MMX, SSE, AVX, AES"
        );
    }

    #[test]
    fn c_name_stops_at_nul() {
        assert_eq!(c_name_bytes(b"CPU\0junk"), b"CPU");
        assert_eq!(c_name_bytes(b"CPU"), b"CPU");
    }
}
