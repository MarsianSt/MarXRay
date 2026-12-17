pub mod alloc;
pub mod archive;
pub mod clipboard;
pub mod clsid;
pub mod compressed_normal;
pub mod concat;
pub mod core_env;
pub mod cpu;
pub mod crash;
pub mod crypto;
pub mod debug;
pub mod debug_strings;
pub mod file_map;
pub mod file_reader;
pub mod file_writer;
pub mod filesystem;
pub mod fs;
pub mod fs_path;
pub mod ini;
pub mod ini_store;
pub mod locator;
pub mod locator_init;
pub mod locator_open_files;
pub mod locator_paths;
pub mod math;
pub mod memory_usage;
pub mod memory_writer;
pub mod net;
pub mod net_packet;
pub mod random32;
pub mod reader;
pub mod shared_mem;
pub mod sphere;
pub mod stack;
pub mod stream;
pub mod stream_reader;
pub mod strings;
pub mod text;
pub mod threads;
pub mod timer;
pub mod trims;
pub mod vfs;
pub mod writer;
pub mod xr_debug;
pub mod xr_log;
pub mod xml;

#[cfg(windows)]
pub(crate) mod win {
    #[repr(C)]
    #[derive(Clone, Copy, Default)]
    pub struct SystemTime {
        pub year: u16,
        pub month: u16,
        pub day_of_week: u16,
        pub day: u16,
        pub hour: u16,
        pub minute: u16,
        pub second: u16,
        pub milliseconds: u16,
    }

    unsafe extern "system" {
        pub fn MultiByteToWideChar(
            code_page: u32,
            flags: u32,
            multi_byte_str: *const u8,
            multi_byte_len: i32,
            wide_char_str: *mut u16,
            wide_char_len: i32,
        ) -> i32;
        pub fn WideCharToMultiByte(
            code_page: u32,
            flags: u32,
            wide_char_str: *const u16,
            wide_char_len: i32,
            multi_byte_str: *mut u8,
            multi_byte_len: i32,
            default_char: *const u8,
            used_default_char: *mut i32,
        ) -> i32;
        pub fn GetLocalTime(system_time: *mut SystemTime);
        pub fn GetCurrentThreadId() -> u32;
    }

    pub const CP_ACP: u32 = 0;
}

pub fn ansi_to_os(bytes: &[u8]) -> std::ffi::OsString {
    #[cfg(windows)]
    {
        use std::os::windows::ffi::OsStringExt;
        if bytes.is_empty() {
            return std::ffi::OsString::new();
        }
        let len = unsafe {
            win::MultiByteToWideChar(
                win::CP_ACP,
                0,
                bytes.as_ptr(),
                bytes.len() as i32,
                std::ptr::null_mut(),
                0,
            )
        };
        if len <= 0 {
            return std::ffi::OsString::new();
        }
        let mut buf = vec![0u16; len as usize];
        let written = unsafe {
            win::MultiByteToWideChar(
                win::CP_ACP,
                0,
                bytes.as_ptr(),
                bytes.len() as i32,
                buf.as_mut_ptr(),
                len,
            )
        };
        buf.truncate(written.max(0) as usize);
        std::ffi::OsString::from_wide(&buf)
    }
    #[cfg(not(windows))]
    {
        std::ffi::OsString::from(String::from_utf8_lossy(bytes).into_owned())
    }
}

pub fn os_to_ansi(os: &std::ffi::OsStr) -> Vec<u8> {
    #[cfg(windows)]
    {
        use std::os::windows::ffi::OsStrExt;
        let wide: Vec<u16> = os.encode_wide().collect();
        if wide.is_empty() {
            return Vec::new();
        }
        let len = unsafe {
            win::WideCharToMultiByte(
                win::CP_ACP,
                0,
                wide.as_ptr(),
                wide.len() as i32,
                std::ptr::null_mut(),
                0,
                std::ptr::null(),
                std::ptr::null_mut(),
            )
        };
        if len <= 0 {
            return Vec::new();
        }
        let mut buf = vec![0u8; len as usize];
        let written = unsafe {
            win::WideCharToMultiByte(
                win::CP_ACP,
                0,
                wide.as_ptr(),
                wide.len() as i32,
                buf.as_mut_ptr(),
                len,
                std::ptr::null(),
                std::ptr::null_mut(),
            )
        };
        buf.truncate(written.max(0) as usize);
        buf
    }
    #[cfg(not(windows))]
    {
        os.to_string_lossy().as_bytes().to_vec()
    }
}

pub fn local_time_timestamp() -> String {
    #[cfg(windows)]
    {
        let mut st = win::SystemTime::default();
        unsafe { win::GetLocalTime(&mut st) };
        format!(
            "{:02}:{:02}:{:02}.{:03}",
            st.hour, st.minute, st.second, st.milliseconds
        )
    }
    #[cfg(not(windows))]
    {
        use std::time::{SystemTime, UNIX_EPOCH};
        let now = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .unwrap_or_default();
        let secs = now.as_secs() % 86_400;
        format!(
            "{:02}:{:02}:{:02}.{:03}",
            secs / 3600,
            (secs / 60) % 60,
            secs % 60,
            now.subsec_millis()
        )
    }
}

pub fn timestamp() -> Vec<u8> {
    #[cfg(windows)]
    {
        let mut st = win::SystemTime::default();
        unsafe { win::GetLocalTime(&mut st) };
        format!(
            "{:02}-{:02}-{:02}_{:02}-{:02}-{:02}",
            st.month,
            st.day,
            st.year % 100,
            st.hour,
            st.minute,
            st.second
        )
        .into_bytes()
    }
    #[cfg(not(windows))]
    {
        Vec::new()
    }
}

pub fn current_thread_id() -> u32 {
    #[cfg(windows)]
    {
        unsafe { win::GetCurrentThreadId() }
    }
    #[cfg(not(windows))]
    {
        use std::hash::{Hash, Hasher};
        let mut hasher = std::collections::hash_map::DefaultHasher::new();
        std::thread::current().id().hash(&mut hasher);
        (hasher.finish() & 0xFFFF_FFFF) as u32
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_timestamp(dest: *mut u8, len: usize) {
    if dest.is_null() || len == 0 {
        return;
    }
    let value = timestamp();
    let count = value.len().min(len - 1);
    std::ptr::copy_nonoverlapping(value.as_ptr(), dest, count);
    *dest.add(count) = 0;
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn ansi_roundtrip_ascii() {
        let bytes = b"C:\\temp\\file.txt";
        let os = ansi_to_os(bytes);
        assert_eq!(os_to_ansi(&os), bytes);
    }

    #[test]
    fn ansi_roundtrip_cyrillic() {
        let bytes: &[u8] = &[0xCF, 0xF0, 0xE8, 0xE2, 0xE5, 0xF2];
        let os = ansi_to_os(bytes);
        assert_eq!(os_to_ansi(&os), bytes);
    }

    #[test]
    fn timestamp_shape() {
        let ts = local_time_timestamp();
        assert_eq!(ts.len(), 12);
        assert_eq!(ts.as_bytes()[2], b':');
        assert_eq!(ts.as_bytes()[5], b':');
        assert_eq!(ts.as_bytes()[8], b'.');
    }

    #[cfg(windows)]
    #[test]
    fn timestamp_date_shape() {
        let ts = timestamp();
        assert_eq!(ts.len(), 17);
        assert_eq!(ts[2], b'-');
        assert_eq!(ts[5], b'-');
        assert_eq!(ts[8], b'_');
        assert_eq!(ts[11], b'-');
        assert_eq!(ts[14], b'-');
    }
}
