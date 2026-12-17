use crate::alloc::xr_alloc_malloc;
use crate::fs::decompress_chunk;

pub const CFS_COMPRESS_MARK: u32 = 0x8000_0000;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ReaderChunkInfo {
    pub id: u32,
    pub size: u32,
    pub position: u32,
    pub end_pos: u32,
    pub next_pos: u32,
    pub compressed: u32,
}

fn read_u32(data: &[u8], position: u32) -> Option<u32> {
    let start = position as usize;
    let end = start.checked_add(4)?;
    let bytes = data.get(start..end)?;
    Some(u32::from_le_bytes([bytes[0], bytes[1], bytes[2], bytes[3]]))
}

pub fn chunk_at(data: &[u8], position: u32) -> Option<ReaderChunkInfo> {
    let len = u32::try_from(data.len()).ok()?;
    let data_pos = position.checked_add(8)?;
    if data_pos > len {
        return None;
    }
    let id = read_u32(data, position)?;
    let size = read_u32(data, position + 4)?;
    let end_pos = data_pos.checked_add(size)?;
    if end_pos > len {
        return None;
    }
    Some(ReaderChunkInfo {
        id,
        size,
        position: data_pos,
        end_pos,
        next_pos: if end_pos < len { end_pos } else { 0 },
        compressed: (id & CFS_COMPRESS_MARK != 0) as u32,
    })
}

pub fn find_chunk(data: &[u8], last_pos: u32, id: u32) -> (Option<ReaderChunkInfo>, u32) {
    if last_pos != 0 {
        if let Some(chunk) = chunk_at(data, last_pos) {
            if (chunk.id & !CFS_COMPRESS_MARK) == id {
                return (Some(chunk), chunk.position);
            }
        }
    }

    let mut cursor = 0;
    loop {
        let Some(chunk) = chunk_at(data, cursor) else {
            return (None, cursor);
        };
        if (chunk.id & !CFS_COMPRESS_MARK) == id {
            return (Some(chunk), chunk.position);
        }
        cursor = chunk.end_pos;
    }
}

unsafe fn allocate_payload(
    data: &[u8],
    chunk: &ReaderChunkInfo,
    out_payload: *mut *mut u8,
    out_size: *mut u32,
) -> i32 {
    *out_payload = std::ptr::null_mut();
    *out_size = 0;
    if chunk.compressed == 0 {
        return 1;
    }
    let payload = match data.get(chunk.position as usize..chunk.end_pos as usize) {
        Some(payload) => payload,
        None => return -1,
    };
    let Some(decompressed) = decompress_chunk(payload) else {
        return -1;
    };
    let memory = xr_alloc_malloc(decompressed.len().max(1)) as *mut u8;
    if memory.is_null() {
        return -1;
    }
    if !decompressed.is_empty() {
        std::ptr::copy_nonoverlapping(decompressed.as_ptr(), memory, decompressed.len());
    }
    *out_payload = memory;
    *out_size = decompressed.len() as u32;
    2
}

#[no_mangle]
pub unsafe extern "C" fn xr_reader_open_chunk_alloc(
    data: *const u8,
    size: usize,
    last_pos: u32,
    id: u32,
    out_chunk: *mut ReaderChunkInfo,
    out_payload: *mut *mut u8,
    out_size: *mut u32,
) -> i32 {
    if out_chunk.is_null() || out_payload.is_null() || out_size.is_null() {
        return 0;
    }
    let bytes = if data.is_null() || size == 0 {
        &[][..]
    } else {
        std::slice::from_raw_parts(data, size)
    };
    let (chunk, scan_pos) = find_chunk(bytes, last_pos, id);
    match chunk {
        Some(chunk) => {
            *out_chunk = chunk;
            allocate_payload(bytes, &chunk, out_payload, out_size)
        }
        None => {
            *out_chunk = ReaderChunkInfo {
                position: scan_pos,
                ..ReaderChunkInfo::default()
            };
            *out_payload = std::ptr::null_mut();
            *out_size = 0;
            0
        }
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_reader_chunk_payload_alloc(
    data: *const u8,
    size: usize,
    position: u32,
    out_chunk: *mut ReaderChunkInfo,
    out_payload: *mut *mut u8,
    out_size: *mut u32,
) -> i32 {
    if out_chunk.is_null() || out_payload.is_null() || out_size.is_null() {
        return 0;
    }
    let bytes = if data.is_null() || size == 0 {
        &[][..]
    } else {
        std::slice::from_raw_parts(data, size)
    };
    match chunk_at(bytes, position) {
        Some(chunk) => {
            *out_chunk = chunk;
            allocate_payload(bytes, &chunk, out_payload, out_size)
        }
        None => {
            *out_chunk = ReaderChunkInfo::default();
            *out_payload = std::ptr::null_mut();
            *out_size = 0;
            0
        }
    }
}

#[cfg(test)]
fn chunk_data(data: &[u8], position: u32, size: u32) -> &[u8] {
    let start = position as usize;
    let end = start.saturating_add(size as usize);
    data.get(start..end).unwrap_or(&[])
}

#[no_mangle]
pub unsafe extern "C" fn xr_reader_find_chunk(
    data: *const u8,
    size: usize,
    last_pos: u32,
    id: u32,
    out: *mut ReaderChunkInfo,
) -> i32 {
    if out.is_null() {
        return 0;
    }
    let bytes = if data.is_null() || size == 0 {
        &[][..]
    } else {
        std::slice::from_raw_parts(data, size)
    };
    let (chunk, scan_pos) = find_chunk(bytes, last_pos, id);
    *out = chunk.unwrap_or(ReaderChunkInfo {
        position: scan_pos,
        ..ReaderChunkInfo::default()
    });
    if chunk.is_some() {
        1
    } else {
        0
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_reader_chunk_at(
    data: *const u8,
    size: usize,
    position: u32,
    out: *mut ReaderChunkInfo,
) -> i32 {
    if out.is_null() {
        return 0;
    }
    let bytes = if data.is_null() || size == 0 {
        &[][..]
    } else {
        std::slice::from_raw_parts(data, size)
    };
    match chunk_at(bytes, position) {
        Some(chunk) => {
            *out = chunk;
            1
        }
        None => 0,
    }
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct ReaderChunkPlan {
    pub action: i32,
    pub last_pos: u32,
    pub seek_pos: i32,
    pub id: u32,
    pub size: u32,
    pub end_pos: u32,
    pub payload: *mut u8,
    pub payload_size: u32,
    pub compressed: u32,
}

const PLAN_NONE: i32 = 0;
const PLAN_VIEW: i32 = 1;
const PLAN_OWNED: i32 = 2;
const PLAN_CORRUPT: i32 = 3;

fn bytes_or_empty<'a>(data: *const u8, size: usize) -> &'a [u8] {
    if data.is_null() || size == 0 {
        &[]
    } else {
        unsafe { std::slice::from_raw_parts(data, size) }
    }
}

fn missing_plan(data: &[u8], scan_pos: u32) -> ReaderChunkPlan {
    ReaderChunkPlan {
        seek_pos: if scan_pos as usize <= data.len() {
            scan_pos as i32
        } else {
            -1
        },
        ..ReaderChunkPlan::default()
    }
}

fn found_plan(chunk: &ReaderChunkInfo, last_pos: u32) -> ReaderChunkPlan {
    ReaderChunkPlan {
        action: PLAN_VIEW,
        last_pos,
        seek_pos: chunk.position as i32,
        id: chunk.id,
        size: chunk.size,
        end_pos: chunk.end_pos,
        compressed: chunk.compressed,
        ..ReaderChunkPlan::default()
    }
}

unsafe fn payload_action(data: &[u8], chunk: &ReaderChunkInfo, plan: &mut ReaderChunkPlan) -> i32 {
    let result = allocate_payload(data, chunk, &mut plan.payload, &mut plan.payload_size);
    match result {
        1 => PLAN_VIEW,
        2 => PLAN_OWNED,
        _ => {
            plan.payload = std::ptr::null_mut();
            plan.payload_size = 0;
            PLAN_CORRUPT
        }
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_reader_open_chunk_plan(
    data: *const u8,
    size: usize,
    last_pos: u32,
    id: u32,
    out: *mut ReaderChunkPlan,
) -> i32 {
    if out.is_null() {
        return PLAN_NONE;
    }
    let bytes = bytes_or_empty(data, size);
    let (chunk, scan_pos) = find_chunk(bytes, last_pos, id);
    let plan = match chunk {
        Some(chunk) if chunk.size == 0 => missing_plan(bytes, chunk.position),
        Some(chunk) => {
            let mut plan = found_plan(&chunk, chunk.next_pos);
            plan.action = payload_action(bytes, &chunk, &mut plan);
            plan
        }
        None => missing_plan(bytes, scan_pos),
    };
    *out = plan;
    plan.action
}

#[no_mangle]
pub unsafe extern "C" fn xr_reader_find_chunk_plan(
    data: *const u8,
    size: usize,
    last_pos: u32,
    id: u32,
    out: *mut ReaderChunkPlan,
) -> i32 {
    if out.is_null() {
        return 0;
    }
    let bytes = bytes_or_empty(data, size);
    let (chunk, scan_pos) = find_chunk(bytes, last_pos, id);
    let plan = match chunk {
        Some(chunk) => found_plan(&chunk, chunk.next_pos),
        None => missing_plan(bytes, scan_pos),
    };
    *out = plan;
    i32::from(plan.action == PLAN_VIEW)
}

#[no_mangle]
pub unsafe extern "C" fn xr_reader_chunk_payload_plan(
    data: *const u8,
    size: usize,
    position: u32,
    out: *mut ReaderChunkPlan,
) -> i32 {
    if out.is_null() {
        return PLAN_NONE;
    }
    let bytes = bytes_or_empty(data, size);
    let plan = match chunk_at(bytes, position) {
        Some(chunk) => {
            let mut plan = found_plan(&chunk, 0);
            plan.action = payload_action(bytes, &chunk, &mut plan);
            plan
        }
        None => ReaderChunkPlan::default(),
    };
    *out = plan;
    plan.action
}

#[cfg(test)]
mod tests {
    use super::*;

    fn chunk(id: u32, payload: &[u8]) -> Vec<u8> {
        let mut data = Vec::new();
        data.extend_from_slice(&id.to_le_bytes());
        data.extend_from_slice(&(payload.len() as u32).to_le_bytes());
        data.extend_from_slice(payload);
        data
    }

    #[test]
    fn finds_chunk_and_skips_preceding_headers() {
        let mut data = chunk(0x10, b"abc");
        data.extend_from_slice(&chunk(0x20, b"hello"));
        let (found, position) = find_chunk(&data, 0, 0x20);
        let found = found.unwrap();
        assert_eq!(found.position, position);
        assert_eq!(found.size, 5);
        assert_eq!(chunk_data(&data, found.position, found.size), b"hello");
        assert_eq!(found.next_pos, 0);
    }

    #[test]
    fn uses_last_position_fast_path() {
        let mut data = chunk(0x10, b"abc");
        let first_end = data.len() as u32;
        data.extend_from_slice(&chunk(0x20, b"hello"));

        let (found, _) = find_chunk(&data, first_end, 0x20);
        let found = found.unwrap();
        assert_eq!(found.position, first_end + 8);
        assert_eq!(found.size, 5);
    }

    #[test]
    fn reports_compressed_flag_and_zero_size() {
        let data = chunk(0x8000_0010, b"abc");
        let (found, _) = find_chunk(&data, 0, 0x10);
        let found = found.unwrap();
        assert_eq!(found.compressed, 1);
        assert_eq!(found.size, 3);

        let empty = chunk(0x30, b"");
        let (found, _) = find_chunk(&empty, 0, 0x30);
        assert_eq!(found.unwrap().size, 0);
        assert_eq!(found.unwrap().next_pos, 0);
    }

    #[test]
    fn missing_chunk_reports_scan_position() {
        let data = chunk(0x10, b"abc");
        let (found, position) = find_chunk(&data, 0, 0x20);
        assert!(found.is_none());
        assert_eq!(position, data.len() as u32);
    }

    #[test]
    fn chunk_at_rejects_truncated_header_and_payload() {
        assert!(chunk_at(b"short", 0).is_none());
        let mut data = chunk(0x10, b"abc");
        data.pop();
        assert!(chunk_at(&data, 0).is_none());
    }

    #[test]
    fn open_chunk_reports_uncompressed_payload() {
        let data = chunk(0x10, b"abc");
        let mut info = ReaderChunkInfo::default();
        let mut payload = std::ptr::null_mut();
        let mut payload_size = 0u32;
        let result = unsafe {
            xr_reader_open_chunk_alloc(
                data.as_ptr(),
                data.len(),
                0,
                0x10,
                &mut info,
                &mut payload,
                &mut payload_size,
            )
        };
        assert_eq!(result, 1);
        assert!(payload.is_null());
        assert_eq!(payload_size, 0);
        assert_eq!(info.size, 3);
        assert_eq!(info.position, 8);
        assert_eq!(info.end_pos, 11);
    }

    #[test]
    fn open_chunk_decompresses_and_allocates_with_xr_allocator() {
        let compressed = crate::fs::compress_chunk(b"hello").unwrap();
        let data = chunk(CFS_COMPRESS_MARK | 0x10, &compressed);
        let mut info = ReaderChunkInfo::default();
        let mut payload = std::ptr::null_mut();
        let mut payload_size = 0u32;
        let result = unsafe {
            xr_reader_open_chunk_alloc(
                data.as_ptr(),
                data.len(),
                0,
                0x10,
                &mut info,
                &mut payload,
                &mut payload_size,
            )
        };
        assert_eq!(result, 2);
        assert!(!payload.is_null());
        assert_eq!(payload_size, 5);
        let bytes = unsafe { std::slice::from_raw_parts(payload, payload_size as usize) };
        assert_eq!(bytes, b"hello");
        unsafe { crate::alloc::xr_alloc_free(payload.cast()) };
    }

    #[test]
    fn open_chunk_reports_missing_and_corrupt_payloads() {
        let data = chunk(0x10, b"abc");
        let mut info = ReaderChunkInfo::default();
        let mut payload = std::ptr::null_mut();
        let mut payload_size = 0u32;
        let result = unsafe {
            xr_reader_open_chunk_alloc(
                data.as_ptr(),
                data.len(),
                0,
                0x20,
                &mut info,
                &mut payload,
                &mut payload_size,
            )
        };
        assert_eq!(result, 0);
        assert_eq!(info.position, data.len() as u32);

        let corrupt = chunk(CFS_COMPRESS_MARK | 0x10, b"bad");
        let result = unsafe {
            xr_reader_open_chunk_alloc(
                corrupt.as_ptr(),
                corrupt.len(),
                0,
                0x10,
                &mut info,
                &mut payload,
                &mut payload_size,
            )
        };
        assert_eq!(result, -1);
        assert!(payload.is_null());
    }

    #[test]
    fn chunk_plan_preserves_open_and_find_positions() {
        let mut data = chunk(0x10, b"abc");
        data.extend_from_slice(&chunk(0x20, b"hello"));
        let mut plan = ReaderChunkPlan::default();

        let action =
            unsafe { xr_reader_open_chunk_plan(data.as_ptr(), data.len(), 0, 0x20, &mut plan) };
        assert_eq!(action, PLAN_VIEW);
        assert_eq!(plan.last_pos, 0);
        assert_eq!(plan.seek_pos, 19);
        assert_eq!(plan.size, 5);
        assert_eq!(plan.end_pos, 24);
        assert_eq!(plan.compressed, 0);

        let found =
            unsafe { xr_reader_find_chunk_plan(data.as_ptr(), data.len(), 0, 0x20, &mut plan) };
        assert_eq!(found, 1);
        assert_eq!(plan.seek_pos, 19);
        assert_eq!(plan.compressed, 0);

        let found =
            unsafe { xr_reader_find_chunk_plan(data.as_ptr(), data.len(), 0, 0x30, &mut plan) };
        assert_eq!(found, 0);
        assert_eq!(plan.action, PLAN_NONE);
        assert_eq!(plan.last_pos, 0);
        assert_eq!(plan.seek_pos, data.len() as i32);
    }

    #[test]
    fn chunk_plan_matches_zero_size_and_corrupt_rules() {
        let empty = chunk(0x10, b"");
        let mut plan = ReaderChunkPlan::default();
        let action =
            unsafe { xr_reader_open_chunk_plan(empty.as_ptr(), empty.len(), 0, 0x10, &mut plan) };
        assert_eq!(action, PLAN_NONE);
        assert_eq!(plan.last_pos, 0);
        assert_eq!(plan.seek_pos, 8);

        let corrupt = chunk(CFS_COMPRESS_MARK | 0x10, b"bad");
        let action = unsafe {
            xr_reader_open_chunk_plan(corrupt.as_ptr(), corrupt.len(), 0, 0x10, &mut plan)
        };
        assert_eq!(action, PLAN_CORRUPT);
        assert_eq!(plan.last_pos, 0);
        assert_eq!(plan.seek_pos, 8);
        assert!(plan.payload.is_null());

        let action =
            unsafe { xr_reader_chunk_payload_plan(corrupt.as_ptr(), corrupt.len(), 0, &mut plan) };
        assert_eq!(action, PLAN_CORRUPT);
        assert_eq!(plan.id, CFS_COMPRESS_MARK | 0x10);
        assert_eq!(plan.seek_pos, 8);
    }

    #[test]
    fn chunk_plan_owns_decompressed_payload() {
        let compressed = crate::fs::compress_chunk(b"hello").unwrap();
        let data = chunk(CFS_COMPRESS_MARK | 0x10, &compressed);
        let mut plan = ReaderChunkPlan::default();
        let action =
            unsafe { xr_reader_open_chunk_plan(data.as_ptr(), data.len(), 0, 0x10, &mut plan) };
        assert_eq!(action, PLAN_OWNED);
        assert_eq!(plan.payload_size, 5);
        let bytes = unsafe { std::slice::from_raw_parts(plan.payload, plan.payload_size as usize) };
        assert_eq!(bytes, b"hello");
        unsafe { crate::alloc::xr_alloc_free(plan.payload.cast()) };
    }
}
