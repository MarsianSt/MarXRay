pub mod zip;
pub mod zstd;

pub use zip::{
    compress_files_sequential, crc32, crc32_continue, extract_entry, pack_zdb, pack_zdb_smart,
    pack_zdb_tree, path_crc32, ZdbResult,
};

use std::sync::atomic::{AtomicBool, Ordering};

static RTC9_INITIALIZED: AtomicBool = AtomicBool::new(false);

#[no_mangle]
pub extern "C" fn xr_core_rtc9_initialize() {
    if RTC9_INITIALIZED.swap(true, Ordering::SeqCst) {
        return;
    }
    let Some((path, _)) =
        crate::locator::resolve_read_path(b"$game_config$", b"mp\\lzo-dict.bin", 0)
    else {
        return;
    };
    if let Some(data) = crate::locator::read_file(&path) {
        unsafe { zstd::xr_zstd9_set_dictionary(data.as_ptr(), data.len()) };
        let mut text = b"using compression dictionary \"".to_vec();
        text.extend_from_slice(&path);
        text.push(b'"');
        crate::xr_log::push(crate::xr_log::LEVEL_INFO, b"engine", &text);
    } else {
        let mut text = b"\"".to_vec();
        text.extend_from_slice(&path);
        text.extend_from_slice(b"\" not found");
        crate::xr_log::push(crate::xr_log::LEVEL_INFO, b"engine", &text);
    }
}

#[no_mangle]
pub extern "C" fn xr_core_rtc9_uninitialize() {
    zstd::xr_zstd9_clear_dictionary();
}
