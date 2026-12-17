use core::ffi::{c_int, c_void};
use std::sync::{Mutex, MutexGuard, OnceLock};

const CONTENTSIZE_UNKNOWN: u64 = u64::MAX;
const CONTENTSIZE_ERROR: u64 = u64::MAX - 1;

#[used]
static ZSTD_LINK: fn() = xr_zstd::ensure_linked;

extern "C" {
    fn ZSTD_compressBound(src_size: usize) -> usize;
    fn ZSTD_compress(
        dst: *mut u8,
        dst_capacity: usize,
        src: *const u8,
        src_size: usize,
        level: c_int,
    ) -> usize;
    fn ZSTD_decompress(dst: *mut u8, dst_capacity: usize, src: *const u8, src_size: usize)
        -> usize;
    fn ZSTD_isError(code: usize) -> u32;
    fn ZSTD_findFrameCompressedSize(src: *const u8, src_size: usize) -> usize;
    fn ZSTD_getFrameContentSize(src: *const u8, src_size: usize) -> u64;
    fn ZSTD_createCCtx() -> *mut c_void;
    fn ZSTD_freeCCtx(cctx: *mut c_void) -> usize;
    fn ZSTD_createDCtx() -> *mut c_void;
    fn ZSTD_freeDCtx(dctx: *mut c_void) -> usize;
    fn ZSTD_compress_usingDict(
        cctx: *mut c_void,
        dst: *mut u8,
        dst_capacity: usize,
        src: *const u8,
        src_size: usize,
        dict: *const u8,
        dict_size: usize,
        level: c_int,
    ) -> usize;
    fn ZSTD_decompress_usingDict(
        dctx: *mut c_void,
        dst: *mut u8,
        dst_capacity: usize,
        src: *const u8,
        src_size: usize,
        dict: *const u8,
        dict_size: usize,
    ) -> usize;
}

pub fn bound(src_size: usize) -> usize {
    unsafe { ZSTD_compressBound(src_size) }
}

pub fn compress_into(src: &[u8], dst: &mut [u8], level: i32) -> u32 {
    if dst.len() < bound(src.len()) {
        return 0;
    }
    let written = unsafe {
        ZSTD_compress(
            dst.as_mut_ptr(),
            dst.len(),
            src.as_ptr(),
            src.len(),
            level as c_int,
        )
    };
    if unsafe { ZSTD_isError(written) } != 0 {
        return 0;
    }
    u32::try_from(written).unwrap_or(0)
}

pub fn decompress_into(src: &[u8], dst: &mut [u8]) -> u32 {
    let written = unsafe { ZSTD_decompress(dst.as_mut_ptr(), dst.len(), src.as_ptr(), src.len()) };
    if unsafe { ZSTD_isError(written) } != 0 {
        return 0;
    }
    u32::try_from(written).unwrap_or(0)
}

pub fn compress_into_dict(src: &[u8], dst: &mut [u8], dict: &[u8], level: i32) -> u32 {
    if dst.len() < bound(src.len()) {
        return 0;
    }
    let cctx = unsafe { ZSTD_createCCtx() };
    if cctx.is_null() {
        return 0;
    }
    let written = unsafe {
        ZSTD_compress_usingDict(
            cctx,
            dst.as_mut_ptr(),
            dst.len(),
            src.as_ptr(),
            src.len(),
            dict.as_ptr(),
            dict.len(),
            level as c_int,
        )
    };
    unsafe { ZSTD_freeCCtx(cctx) };
    if unsafe { ZSTD_isError(written) } != 0 {
        return 0;
    }
    u32::try_from(written).unwrap_or(0)
}

pub fn decompress_into_dict(src: &[u8], dst: &mut [u8], dict: &[u8]) -> u32 {
    let dctx = unsafe { ZSTD_createDCtx() };
    if dctx.is_null() {
        return 0;
    }
    let written = unsafe {
        ZSTD_decompress_usingDict(
            dctx,
            dst.as_mut_ptr(),
            dst.len(),
            src.as_ptr(),
            src.len(),
            dict.as_ptr(),
            dict.len(),
        )
    };
    unsafe { ZSTD_freeDCtx(dctx) };
    if unsafe { ZSTD_isError(written) } != 0 {
        return 0;
    }
    u32::try_from(written).unwrap_or(0)
}

unsafe fn src_slice<'a>(ptr: *const u8, len: usize) -> &'a [u8] {
    if ptr.is_null() || len == 0 {
        &[]
    } else {
        std::slice::from_raw_parts(ptr, len)
    }
}

unsafe fn dst_slice<'a>(ptr: *mut u8, len: usize) -> &'a mut [u8] {
    if ptr.is_null() || len == 0 {
        &mut []
    } else {
        std::slice::from_raw_parts_mut(ptr, len)
    }
}

#[no_mangle]
pub extern "C" fn xr_zstd_bound(src_size: usize) -> usize {
    bound(src_size)
}

#[no_mangle]
pub unsafe extern "C" fn xr_zstd_compress(
    src: *const u8,
    src_len: usize,
    dst: *mut u8,
    dst_len: usize,
    level: i32,
) -> u32 {
    compress_into(src_slice(src, src_len), dst_slice(dst, dst_len), level)
}

#[no_mangle]
pub unsafe extern "C" fn xr_zstd_decompress(
    src: *const u8,
    src_len: usize,
    dst: *mut u8,
    dst_len: usize,
) -> u32 {
    decompress_into(src_slice(src, src_len), dst_slice(dst, dst_len))
}

#[no_mangle]
pub unsafe extern "C" fn xr_zstd_compress_dict(
    src: *const u8,
    src_len: usize,
    dst: *mut u8,
    dst_len: usize,
    dict: *const u8,
    dict_len: usize,
    level: i32,
) -> u32 {
    compress_into_dict(
        src_slice(src, src_len),
        dst_slice(dst, dst_len),
        src_slice(dict, dict_len),
        level,
    )
}

#[no_mangle]
pub unsafe extern "C" fn xr_zstd_decompress_dict(
    src: *const u8,
    src_len: usize,
    dst: *mut u8,
    dst_len: usize,
    dict: *const u8,
    dict_len: usize,
) -> u32 {
    decompress_into_dict(
        src_slice(src, src_len),
        dst_slice(dst, dst_len),
        src_slice(dict, dict_len),
    )
}

fn dict_state() -> &'static Mutex<Vec<u8>> {
    static DICT: OnceLock<Mutex<Vec<u8>>> = OnceLock::new();
    DICT.get_or_init(|| Mutex::new(Vec::new()))
}

fn dict_lock() -> MutexGuard<'static, Vec<u8>> {
    dict_state()
        .lock()
        .unwrap_or_else(|error| error.into_inner())
}

#[no_mangle]
pub unsafe extern "C" fn xr_zstd9_set_dictionary(dict: *const u8, len: usize) {
    *dict_lock() = src_slice(dict, len).to_vec();
}

#[no_mangle]
pub extern "C" fn xr_zstd9_clear_dictionary() {
    dict_lock().clear();
}

#[no_mangle]
pub unsafe extern "C" fn xr_zstd9_compress(
    src: *const u8,
    src_len: usize,
    dst: *mut u8,
    dst_len: usize,
) -> u32 {
    let input = src_slice(src, src_len);
    let output = dst_slice(dst, dst_len);
    let dict = dict_lock();
    let written = if dict.is_empty() {
        compress_into(input, output, 3)
    } else {
        compress_into_dict(input, output, &dict, 3)
    };
    if written != 0 {
        written
    } else {
        dst_len as u32
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_zstd9_decompress(
    src: *const u8,
    src_len: usize,
    dst: *mut u8,
    dst_len: usize,
) -> u32 {
    let input = src_slice(src, src_len);
    let output = dst_slice(dst, dst_len);
    let dict = dict_lock();
    if dict.is_empty() {
        decompress_into(input, output)
    } else {
        decompress_into_dict(input, output, &dict)
    }
}

pub fn compress(src: &[u8], level: i32) -> Option<Vec<u8>> {
    let bound = unsafe { ZSTD_compressBound(src.len()) };
    if bound == 0 {
        return None;
    }
    let mut out = vec![0u8; bound];
    let written = unsafe {
        ZSTD_compress(
            out.as_mut_ptr(),
            out.len(),
            src.as_ptr(),
            src.len(),
            level as c_int,
        )
    };
    if unsafe { ZSTD_isError(written) } != 0 {
        return None;
    }
    out.truncate(written);
    Some(out)
}

pub fn decompress(src: &[u8], dst: &mut [u8]) -> Option<usize> {
    let written = unsafe { ZSTD_decompress(dst.as_mut_ptr(), dst.len(), src.as_ptr(), src.len()) };
    if unsafe { ZSTD_isError(written) } != 0 {
        return None;
    }
    Some(written)
}

pub fn find_frame_compressed_size(src: &[u8]) -> Option<usize> {
    let size = unsafe { ZSTD_findFrameCompressedSize(src.as_ptr(), src.len()) };
    if unsafe { ZSTD_isError(size) } != 0 {
        return None;
    }
    Some(size)
}

pub fn frame_content_size(src: &[u8]) -> Option<usize> {
    let size = unsafe { ZSTD_getFrameContentSize(src.as_ptr(), src.len()) };
    if size == CONTENTSIZE_UNKNOWN || size == CONTENTSIZE_ERROR {
        return None;
    }
    usize::try_from(size).ok()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn roundtrip() {
        let data = b"xray zstd roundtrip payload 0123456789".repeat(500);
        let compressed = compress(&data, 3).expect("compress");
        assert!(compressed.len() < data.len());
        let mut out = vec![0u8; data.len()];
        let written = decompress(&compressed, &mut out).expect("decompress");
        assert_eq!(written, data.len());
        assert_eq!(out, data);
    }

    #[test]
    fn empty_roundtrip() {
        let compressed = compress(&[], 3).expect("compress");
        assert!(!compressed.is_empty());
        let mut out = [0u8; 0];
        let written = decompress(&compressed, &mut out).expect("decompress");
        assert_eq!(written, 0);
    }

    #[test]
    fn into_and_dict_roundtrip() {
        let data = b"network packet payload with repeated repeated patterns".repeat(40);
        let mut compressed = vec![0u8; bound(data.len())];
        let written = compress_into(&data, &mut compressed, 3);
        assert!(written > 0);
        let mut restored = vec![0u8; data.len()];
        let decoded = decompress_into(&compressed[..written as usize], &mut restored);
        assert_eq!(decoded as usize, data.len());
        assert_eq!(restored, data);

        let dict = b"repeated patterns network packet payload".repeat(8);
        let mut compressed = vec![0u8; bound(data.len())];
        let written = compress_into_dict(&data, &mut compressed, &dict, 3);
        assert!(written > 0);
        let mut restored = vec![0u8; data.len()];
        let decoded = decompress_into_dict(&compressed[..written as usize], &mut restored, &dict);
        assert_eq!(decoded as usize, data.len());
        assert_eq!(restored, data);
    }

    #[test]
    fn into_rejects_small_destination() {
        let data = b"payload".repeat(100);
        let mut tiny = [0u8; 8];
        assert_eq!(compress_into(&data, &mut tiny, 3), 0);
    }
}
