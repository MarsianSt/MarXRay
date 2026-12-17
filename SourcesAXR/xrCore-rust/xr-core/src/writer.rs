use crate::fs::compress_chunk;
use std::ffi::c_void;

pub type WriterWrite = unsafe extern "C" fn(*mut c_void, *const c_void, u32);
pub type WriterSeek = unsafe extern "C" fn(*mut c_void, u32);
pub type WriterTell = unsafe extern "C" fn(*mut c_void) -> u32;

struct ChunkWriter {
    positions: Vec<u32>,
}

unsafe fn write_u32(ctx: *mut c_void, write: WriterWrite, value: u32) {
    let bytes = value.to_ne_bytes();
    write(ctx, bytes.as_ptr() as *const c_void, 4);
}

unsafe fn write_data(ctx: *mut c_void, write: WriterWrite, data: *const c_void, size: u32) {
    if size != 0 {
        write(ctx, data, size);
    }
}

#[no_mangle]
pub extern "C" fn xr_writer_chunk_create() -> *mut c_void {
    Box::into_raw(Box::new(ChunkWriter {
        positions: Vec::new(),
    })) as *mut c_void
}

#[no_mangle]
pub unsafe extern "C" fn xr_writer_chunk_destroy(state: *mut c_void) {
    if !state.is_null() {
        drop(Box::from_raw(state as *mut ChunkWriter));
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_writer_chunk_empty(state: *mut c_void) -> i32 {
    if state.is_null() {
        return 1;
    }
    if (*(state as *mut ChunkWriter)).positions.is_empty() {
        1
    } else {
        0
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_writer_open_chunk(
    state: *mut c_void,
    ctx: *mut c_void,
    write: Option<WriterWrite>,
    tell: Option<WriterTell>,
    chunk_type: u32,
) -> i32 {
    let (Some(write), Some(tell)) = (write, tell) else {
        return 0;
    };
    if state.is_null() {
        return 0;
    }
    let writer = &mut *(state as *mut ChunkWriter);
    write_u32(ctx, write, chunk_type);
    writer.positions.push(tell(ctx));
    write_u32(ctx, write, 0);
    1
}

#[no_mangle]
pub unsafe extern "C" fn xr_writer_close_chunk(
    state: *mut c_void,
    ctx: *mut c_void,
    write: Option<WriterWrite>,
    seek: Option<WriterSeek>,
    tell: Option<WriterTell>,
) -> i32 {
    let (Some(write), Some(seek), Some(tell)) = (write, seek, tell) else {
        return 0;
    };
    if state.is_null() {
        return 0;
    }
    let writer = &mut *(state as *mut ChunkWriter);
    let Some(start) = writer.positions.pop() else {
        return 0;
    };
    let position = tell(ctx);
    seek(ctx, start);
    write_u32(ctx, write, position.wrapping_sub(start).wrapping_sub(4));
    seek(ctx, position);
    1
}

#[no_mangle]
pub unsafe extern "C" fn xr_writer_chunk_size(
    state: *mut c_void,
    ctx: *mut c_void,
    tell: Option<WriterTell>,
) -> u32 {
    let Some(tell) = tell else {
        return 0;
    };
    if state.is_null() {
        return 0;
    }
    let writer = &*(state as *mut ChunkWriter);
    match writer.positions.last() {
        Some(start) => tell(ctx).wrapping_sub(*start).wrapping_sub(4),
        None => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_writer_w_compressed(
    state: *mut c_void,
    ctx: *mut c_void,
    write: Option<WriterWrite>,
    tell: Option<WriterTell>,
    data: *const c_void,
    size: u32,
) {
    let Some(write) = write else {
        return;
    };
    if tell.is_none() || state.is_null() || data.is_null() || size == 0 {
        return;
    }
    let data = std::slice::from_raw_parts(data as *const u8, size as usize);
    if let Some(compressed) = compress_chunk(data) {
        write(
            ctx,
            compressed.as_ptr() as *const c_void,
            compressed.len() as u32,
        );
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_writer_w_chunk(
    state: *mut c_void,
    ctx: *mut c_void,
    write: Option<WriterWrite>,
    seek: Option<WriterSeek>,
    tell: Option<WriterTell>,
    chunk_type: u32,
    data: *const c_void,
    size: u32,
) {
    if xr_writer_open_chunk(state, ctx, write, tell, chunk_type) == 0 {
        return;
    }
    let Some(write) = write else {
        return;
    };
    if chunk_type & 0x8000_0000 != 0 {
        xr_writer_w_compressed(state, ctx, Some(write), tell, data, size);
    } else {
        write_data(ctx, write, data, size);
    }
    xr_writer_close_chunk(state, ctx, Some(write), seek, tell);
}

#[cfg(test)]
mod tests {
    use super::*;

    struct Buffer {
        data: Vec<u8>,
        position: usize,
    }

    unsafe extern "C" fn test_write(ctx: *mut c_void, data: *const c_void, size: u32) {
        let buffer = &mut *(ctx as *mut Buffer);
        let bytes = std::slice::from_raw_parts(data as *const u8, size as usize);
        if buffer.position + bytes.len() > buffer.data.len() {
            buffer.data.resize(buffer.position + bytes.len(), 0);
        }
        buffer.data[buffer.position..buffer.position + bytes.len()].copy_from_slice(bytes);
        buffer.position += bytes.len();
    }

    unsafe extern "C" fn test_seek(ctx: *mut c_void, position: u32) {
        (*(ctx as *mut Buffer)).position = position as usize;
    }

    unsafe extern "C" fn test_tell(ctx: *mut c_void) -> u32 {
        (*(ctx as *mut Buffer)).position as u32
    }

    #[test]
    fn writes_and_patches_chunk_header() {
        let state = xr_writer_chunk_create();
        let mut buffer = Buffer {
            data: Vec::new(),
            position: 0,
        };
        unsafe {
            xr_writer_w_chunk(
                state,
                &mut buffer as *mut Buffer as *mut c_void,
                Some(test_write),
                Some(test_seek),
                Some(test_tell),
                5,
                b"abc".as_ptr() as *const c_void,
                3,
            );
            assert_eq!(xr_writer_chunk_empty(state), 1);
            xr_writer_chunk_destroy(state);
        }
        assert_eq!(&buffer.data[..4], &5u32.to_ne_bytes());
        assert_eq!(&buffer.data[4..8], &3u32.to_ne_bytes());
        assert_eq!(&buffer.data[8..], b"abc");
    }

    #[test]
    fn nested_chunk_sizes_are_finalized() {
        let state = xr_writer_chunk_create();
        let mut buffer = Buffer {
            data: Vec::new(),
            position: 0,
        };
        let ctx = &mut buffer as *mut Buffer as *mut c_void;
        unsafe {
            assert_eq!(
                xr_writer_open_chunk(state, ctx, Some(test_write), Some(test_tell), 7),
                1
            );
            xr_writer_w_chunk(
                state,
                ctx,
                Some(test_write),
                Some(test_seek),
                Some(test_tell),
                8,
                b"xy".as_ptr() as *const c_void,
                2,
            );
            assert_eq!(xr_writer_chunk_size(state, ctx, Some(test_tell)), 10);
            assert_eq!(
                xr_writer_close_chunk(
                    state,
                    ctx,
                    Some(test_write),
                    Some(test_seek),
                    Some(test_tell)
                ),
                1
            );
            xr_writer_chunk_destroy(state);
        }
        assert_eq!(&buffer.data[..4], &7u32.to_ne_bytes());
        assert_eq!(&buffer.data[4..8], &10u32.to_ne_bytes());
    }
}
