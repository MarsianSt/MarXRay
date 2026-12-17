use crate::alloc::xr_alloc_free;
use crate::file_map::{
    map_read_view, unmap_view, xr_fs_close_mapping, xr_fs_create_page_mapping, xr_fs_open_mapping,
};
use std::ffi::c_void;

pub fn compute_window(
    start_offset: u32,
    new_offset: u32,
    archive_size: u32,
    window_size: u32,
    granularity: u32,
) -> (u32, u32, u32) {
    let start = start_offset.wrapping_add(new_offset);
    let pure_start = start;
    let base_start = if granularity == 0 {
        start
    } else {
        (start / granularity) * granularity
    };
    let pure_end = window_size.wrapping_add(pure_start) as u64;
    let mut end = if granularity == 0 {
        pure_end
    } else {
        let granularity = granularity as u64;
        ((pure_end + granularity - 1) / granularity) * granularity
    };
    if end > archive_size as u64 {
        end = archive_size as u64;
    }
    let view_size = (end as u32).saturating_sub(base_start);
    let difference = pure_start.saturating_sub(base_start);
    let current_window = view_size.saturating_sub(difference);
    (base_start, view_size, current_window)
}

struct MappingOwner {
    file: *mut c_void,
    mapping: *mut c_void,
    refs: u32,
}

fn mapping_owner(file: *mut c_void, mapping: *mut c_void) -> *mut MappingOwner {
    Box::into_raw(Box::new(MappingOwner {
        file,
        mapping,
        refs: 1,
    }))
}

pub struct StreamReader {
    mapping: *mut c_void,
    start_offset: u32,
    file_size: u32,
    archive_size: u32,
    window_size: u32,
    granularity: u32,
    current_offset_from_start: u32,
    current_window_size: u32,
    current_map_view: *mut u8,
    start_pointer: *mut u8,
    current_pointer: *mut u8,
    last_pos: u32,
    mapping_owner: *mut MappingOwner,
}

impl StreamReader {
    fn new(
        mapping: *mut c_void,
        start_offset: u32,
        file_size: u32,
        archive_size: u32,
        window_size: u32,
        granularity: u32,
    ) -> Option<Self> {
        let mut reader = Self {
            mapping,
            start_offset,
            file_size,
            archive_size,
            window_size: window_size.max(granularity),
            granularity,
            current_offset_from_start: 0,
            current_window_size: 0,
            current_map_view: std::ptr::null_mut(),
            start_pointer: std::ptr::null_mut(),
            current_pointer: std::ptr::null_mut(),
            last_pos: 0,
            mapping_owner: std::ptr::null_mut(),
        };
        if reader.map(0) {
            Some(reader)
        } else {
            None
        }
    }

    fn map(&mut self, new_offset: u32) -> bool {
        if new_offset > self.file_size {
            return false;
        }
        self.current_offset_from_start = new_offset;
        let (base_start, view_size, current_window) = compute_window(
            self.start_offset,
            new_offset,
            self.archive_size,
            self.window_size,
            self.granularity,
        );
        let view = unsafe { map_read_view(self.mapping, base_start, view_size as usize) };
        if view.is_null() {
            return false;
        }
        let difference = self
            .start_offset
            .wrapping_add(new_offset)
            .saturating_sub(base_start)
            .min(view_size);
        self.current_map_view = view;
        self.current_window_size = current_window;
        self.start_pointer = unsafe { view.add(difference as usize) };
        self.current_pointer = self.start_pointer;
        true
    }

    fn unmap(&mut self) {
        unsafe { unmap_view(self.current_map_view as *const c_void) };
        self.current_map_view = std::ptr::null_mut();
    }

    fn remap(&mut self, new_offset: u32) -> bool {
        self.unmap();
        self.map(new_offset)
    }

    fn inside_window(&self) -> u32 {
        unsafe { self.current_pointer.offset_from(self.start_pointer) as u32 }
    }

    fn advance(&mut self, offset: i32) -> bool {
        let inside = self.inside_window() as i32;
        let target = inside + offset;
        if target >= self.current_window_size as i32 || target < 0 {
            let new_offset = self.current_offset_from_start.wrapping_add(target as u32);
            return self.remap(new_offset);
        }
        self.current_pointer = unsafe { self.current_pointer.offset(offset as isize) };
        true
    }

    fn read(&mut self, buffer: *mut u8, buffer_size: u32) -> bool {
        if buffer_size == 0 {
            return true;
        }
        if buffer.is_null() {
            return false;
        }
        let inside = self.inside_window();
        if inside + buffer_size < self.current_window_size {
            unsafe {
                std::ptr::copy_nonoverlapping(self.current_pointer, buffer, buffer_size as usize);
            }
            self.current_pointer = unsafe { self.current_pointer.add(buffer_size as usize) };
            return true;
        }

        let mut buffer = buffer;
        let mut remaining = buffer_size;
        let mut elapsed = self.current_window_size - inside;
        loop {
            if elapsed == 0 {
                return false;
            }
            unsafe {
                std::ptr::copy_nonoverlapping(self.current_pointer, buffer, elapsed as usize);
            }
            buffer = unsafe { buffer.add(elapsed as usize) };
            remaining -= elapsed;
            if !self.advance(elapsed as i32) {
                return false;
            }
            elapsed = self.current_window_size;
            if elapsed >= remaining {
                break;
            }
        }

        if remaining > 0 {
            unsafe {
                std::ptr::copy_nonoverlapping(self.current_pointer, buffer, remaining as usize);
            }
            if !self.advance(remaining as i32) {
                return false;
            }
        }
        true
    }

    fn tell(&self) -> u32 {
        self.current_offset_from_start
            .wrapping_add(self.inside_window())
    }

    fn seek(&mut self, position: i32) -> bool {
        let offset = position.wrapping_sub(self.tell() as i32);
        self.advance(offset)
    }

    fn read_u32(&mut self) -> Option<u32> {
        let mut bytes = [0u8; 4];
        if !self.read(bytes.as_mut_ptr(), 4) {
            return None;
        }
        Some(u32::from_le_bytes(bytes))
    }

    fn find_chunk(&mut self, id: u32) -> Option<(u32, u32)> {
        if self.last_pos != 0 && self.seek(self.last_pos as i32) {
            if let (Some(chunk_type), Some(size)) = (self.read_u32(), self.read_u32()) {
                if (chunk_type & !0x8000_0000) == id {
                    return self.finish_chunk(chunk_type, size);
                }
            }
        }

        if !self.seek(0) {
            self.last_pos = 0;
            return None;
        }
        while self.file_size.saturating_sub(self.tell()) >= 8 {
            let chunk_type = self.read_u32()?;
            let size = self.read_u32()?;
            if (chunk_type & !0x8000_0000) == id {
                return self.finish_chunk(chunk_type, size);
            }
            if size > i32::MAX as u32 || !self.advance(size as i32) {
                self.last_pos = 0;
                return None;
            }
        }
        self.last_pos = 0;
        None
    }

    fn finish_chunk(&mut self, chunk_type: u32, size: u32) -> Option<(u32, u32)> {
        let position = self.tell();
        let end = position.checked_add(size)?;
        if end > self.file_size {
            self.last_pos = 0;
            return None;
        }
        self.last_pos = if end < self.file_size { end } else { 0 };
        let compressed = chunk_type & 0x8000_0000;
        Some((size, compressed))
    }

    fn create_child(&mut self, offset: u32, size: u32) -> Option<*mut c_void> {
        let mut reader = StreamReader::new(
            self.mapping,
            self.start_offset.wrapping_add(offset),
            size,
            self.archive_size,
            self.window_size,
            self.granularity,
        )?;
        if !self.mapping_owner.is_null() {
            unsafe { (*self.mapping_owner).refs += 1 };
            reader.mapping_owner = self.mapping_owner;
        }
        Some(Box::into_raw(Box::new(reader)) as *mut c_void)
    }
    fn read_string_z(&mut self, dest: *mut u8, capacity: usize) -> i32 {
        if dest.is_null() || capacity == 0 {
            return -1;
        }
        let mut written = 0usize;
        loop {
            let end = unsafe { self.start_pointer.add(self.current_window_size as usize) };
            let mut cursor = self.current_pointer;
            while cursor < end {
                let byte = unsafe { *cursor };
                if byte == 0 {
                    if written >= capacity {
                        return -1;
                    }
                    unsafe { *dest.add(written) = 0 };
                    self.current_pointer = unsafe { cursor.add(1) };
                    return written as i32;
                }
                if written + 1 >= capacity {
                    return -1;
                }
                unsafe { *dest.add(written) = byte };
                written += 1;
                cursor = unsafe { cursor.add(1) };
            }
            let chunk = self.current_window_size - self.inside_window();
            if chunk == 0 {
                return -1;
            }
            let new_offset = self.current_offset_from_start.wrapping_add(chunk);
            if !self.remap(new_offset) {
                return -1;
            }
        }
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_stream_create_page(
    data: *mut u8,
    size: u32,
    window_size: u32,
    granularity: u32,
) -> *mut c_void {
    if data.is_null() || size == 0 || granularity == 0 {
        if !data.is_null() {
            xr_alloc_free(data.cast());
        }
        return std::ptr::null_mut();
    }
    let mut mapping = std::ptr::null_mut();
    if xr_fs_create_page_mapping(data, size, &mut mapping) == 0 {
        xr_alloc_free(data.cast());
        return std::ptr::null_mut();
    }
    xr_alloc_free(data.cast());

    let Some(mut reader) = StreamReader::new(mapping, 0, size, size, window_size, granularity)
    else {
        xr_fs_close_mapping(std::ptr::null_mut(), mapping);
        return std::ptr::null_mut();
    };
    reader.mapping_owner = mapping_owner(std::ptr::null_mut(), mapping);
    Box::into_raw(Box::new(reader)) as *mut c_void
}

#[no_mangle]
pub unsafe extern "C" fn xr_stream_create_file(
    path: *const u8,
    window_size: u32,
    granularity: u32,
) -> *mut c_void {
    if path.is_null() || granularity == 0 {
        return std::ptr::null_mut();
    }
    let mut size = 0u32;
    let mut file = std::ptr::null_mut();
    let mut mapping = std::ptr::null_mut();
    if xr_fs_open_mapping(path, &mut size, &mut file, &mut mapping) == 0 {
        return std::ptr::null_mut();
    }
    let Some(mut reader) = StreamReader::new(mapping, 0, size, size, window_size, granularity)
    else {
        xr_fs_close_mapping(file, mapping);
        return std::ptr::null_mut();
    };
    reader.mapping_owner = mapping_owner(file, mapping);
    Box::into_raw(Box::new(reader)) as *mut c_void
}

#[no_mangle]
pub unsafe extern "C" fn xr_stream_create(
    mapping: *mut c_void,
    start_offset: u32,
    file_size: u32,
    archive_size: u32,
    window_size: u32,
    granularity: u32,
) -> *mut c_void {
    if mapping.is_null() || granularity == 0 {
        return std::ptr::null_mut();
    }
    match StreamReader::new(
        mapping,
        start_offset,
        file_size,
        archive_size,
        window_size,
        granularity,
    ) {
        Some(reader) => Box::into_raw(Box::new(reader)) as *mut c_void,
        None => std::ptr::null_mut(),
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_stream_destroy(state: *mut c_void) {
    if state.is_null() {
        return;
    }
    let mut reader = Box::from_raw(state as *mut StreamReader);
    reader.unmap();
    let owner = reader.mapping_owner;
    reader.mapping_owner = std::ptr::null_mut();
    if !owner.is_null() {
        (*owner).refs -= 1;
        if (*owner).refs == 0 {
            xr_fs_close_mapping((*owner).file, (*owner).mapping);
            drop(Box::from_raw(owner));
        }
    }
    drop(reader);
}

#[no_mangle]
pub unsafe extern "C" fn xr_stream_read(
    state: *mut c_void,
    buffer: *mut c_void,
    buffer_size: u32,
) -> i32 {
    if state.is_null() {
        return 0;
    }
    let reader = &mut *(state as *mut StreamReader);
    match reader.read(buffer as *mut u8, buffer_size) {
        true => 1,
        false => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_stream_advance(state: *mut c_void, offset: i32) -> i32 {
    if state.is_null() {
        return 0;
    }
    let reader = &mut *(state as *mut StreamReader);
    match reader.advance(offset) {
        true => 1,
        false => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_stream_seek(state: *mut c_void, position: i32) -> i32 {
    if state.is_null() {
        return 0;
    }
    let reader = &mut *(state as *mut StreamReader);
    match reader.seek(position) {
        true => 1,
        false => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_stream_tell(state: *mut c_void) -> u32 {
    if state.is_null() {
        return 0;
    }
    (*(state as *mut StreamReader)).tell()
}

#[no_mangle]
pub unsafe extern "C" fn xr_stream_length(state: *mut c_void) -> u32 {
    if state.is_null() {
        return 0;
    }
    (*(state as *mut StreamReader)).file_size
}

#[no_mangle]
pub unsafe extern "C" fn xr_stream_elapsed(state: *mut c_void) -> u32 {
    if state.is_null() {
        return 0;
    }
    let reader = &*(state as *mut StreamReader);
    reader.file_size.saturating_sub(reader.tell())
}

#[no_mangle]
pub unsafe extern "C" fn xr_stream_file_mapping_handle(state: *mut c_void) -> *mut c_void {
    if state.is_null() {
        return std::ptr::null_mut();
    }
    (*(state as *mut StreamReader)).mapping
}

#[no_mangle]
pub unsafe extern "C" fn xr_stream_start_offset(state: *mut c_void) -> u32 {
    if state.is_null() {
        return 0;
    }
    (*(state as *mut StreamReader)).start_offset
}

#[no_mangle]
pub unsafe extern "C" fn xr_stream_archive_size(state: *mut c_void) -> u32 {
    if state.is_null() {
        return 0;
    }
    (*(state as *mut StreamReader)).archive_size
}

#[no_mangle]
pub unsafe extern "C" fn xr_stream_window_size(state: *mut c_void) -> u32 {
    if state.is_null() {
        return 0;
    }
    (*(state as *mut StreamReader)).window_size
}

#[no_mangle]
pub unsafe extern "C" fn xr_stream_read_string_z(
    state: *mut c_void,
    dest: *mut u8,
    capacity: usize,
) -> i32 {
    if state.is_null() {
        return -1;
    }
    (*(state as *mut StreamReader)).read_string_z(dest, capacity)
}

#[no_mangle]
pub unsafe extern "C" fn xr_stream_find_chunk(
    state: *mut c_void,
    id: u32,
    out_compressed: *mut u32,
) -> u32 {
    if !out_compressed.is_null() {
        *out_compressed = 0;
    }
    if state.is_null() {
        return 0;
    }
    let reader = &mut *(state as *mut StreamReader);
    match reader.find_chunk(id) {
        Some((size, compressed)) => {
            if !out_compressed.is_null() {
                *out_compressed = compressed;
            }
            size
        }
        None => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_stream_create_child(
    state: *mut c_void,
    offset: u32,
    size: u32,
) -> *mut c_void {
    if state.is_null() {
        return std::ptr::null_mut();
    }
    let reader = &mut *(state as *mut StreamReader);
    match reader.create_child(offset, size) {
        Some(child) => child,
        None => std::ptr::null_mut(),
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    use crate::file_map::{xr_fs_close_mapping, xr_fs_open_mapping};
    use std::ffi::CString;
    use std::fs;

    #[test]
    fn window_starts_at_granularity_boundary() {
        assert_eq!(compute_window(0, 0, 10000, 100, 4096), (0, 4096, 4096));
        assert_eq!(compute_window(1000, 0, 10000, 100, 4096), (0, 4096, 3096));
        assert_eq!(
            compute_window(1000, 5000, 10000, 100, 4096),
            (4096, 4096, 2192)
        );
    }

    #[test]
    fn window_clamps_to_archive_size() {
        assert_eq!(compute_window(0, 0, 1000, 100, 4096), (0, 1000, 1000));
        assert_eq!(compute_window(900, 100, 1000, 100, 4096), (0, 1000, 0));
    }

    #[test]
    fn zero_granularity_uses_exact_start() {
        assert_eq!(compute_window(10, 20, 1000, 50, 0), (30, 50, 50));
    }

    fn temp_path(name: &str) -> std::path::PathBuf {
        std::env::temp_dir().join(format!(
            "xr_stream_reader_{}_{}.tmp",
            std::process::id(),
            name
        ))
    }

    fn chunk(type_id: u32, data: &[u8]) -> Vec<u8> {
        let mut out = Vec::new();
        out.extend_from_slice(&type_id.to_le_bytes());
        out.extend_from_slice(&(data.len() as u32).to_le_bytes());
        out.extend_from_slice(data);
        out
    }

    #[test]
    fn finds_and_opens_child_chunks() {
        let path = temp_path("chunks");
        let mut data = chunk(0x10, b"abc");
        data.extend(chunk(0x20, b"hello"));
        data.extend(chunk(0x30, b"z"));
        fs::write(&path, &data).unwrap();
        let cpath = CString::new(path.to_string_lossy().as_bytes()).unwrap();
        let mut size = 0u32;
        let mut file = std::ptr::null_mut();
        let mut mapping = std::ptr::null_mut();
        unsafe {
            assert_eq!(
                xr_fs_open_mapping(
                    cpath.as_ptr() as *const u8,
                    &mut size,
                    &mut file,
                    &mut mapping
                ),
                1
            );
            let state = xr_stream_create(mapping, 0, size, size, 100, 65536);
            assert!(!state.is_null());
            let mut compressed = 0u32;
            assert_eq!(xr_stream_find_chunk(state, 0x20, &mut compressed), 5);
            assert_eq!(compressed, 0);
            assert_eq!(xr_stream_tell(state), 19);
            let child = xr_stream_create_child(state, 19, 5);
            assert!(!child.is_null());
            let mut out = [0u8; 5];
            assert_eq!(xr_stream_read(child, out.as_mut_ptr() as *mut c_void, 5), 1);
            assert_eq!(&out, b"hello");
            xr_stream_destroy(child);
            xr_stream_destroy(state);
            xr_fs_close_mapping(file, mapping);
        }
        let _ = fs::remove_file(path);
    }

    #[test]
    fn find_chunk_reports_compressed_flag() {
        let path = temp_path("compressed");
        let data = chunk(0x8000_0010, b"abc");
        fs::write(&path, &data).unwrap();
        let cpath = CString::new(path.to_string_lossy().as_bytes()).unwrap();
        let mut size = 0u32;
        let mut file = std::ptr::null_mut();
        let mut mapping = std::ptr::null_mut();
        unsafe {
            assert_eq!(
                xr_fs_open_mapping(
                    cpath.as_ptr() as *const u8,
                    &mut size,
                    &mut file,
                    &mut mapping
                ),
                1
            );
            let state = xr_stream_create(mapping, 0, size, size, 100, 65536);
            let mut compressed = 0u32;
            assert_eq!(xr_stream_find_chunk(state, 0x10, &mut compressed), 3);
            assert_eq!(compressed, 0x8000_0000);
            xr_stream_destroy(state);
            xr_fs_close_mapping(file, mapping);
        }
        let _ = fs::remove_file(path);
    }

    #[test]
    fn reads_across_window_boundaries() {
        let path = temp_path("read");
        let data: Vec<u8> = (0..200000).map(|v| (v % 251) as u8).collect();
        fs::write(&path, &data).unwrap();
        let cpath = CString::new(path.to_string_lossy().as_bytes()).unwrap();
        let mut size = 0u32;
        let mut file = std::ptr::null_mut();
        let mut mapping = std::ptr::null_mut();
        unsafe {
            assert_eq!(
                xr_fs_open_mapping(
                    cpath.as_ptr() as *const u8,
                    &mut size,
                    &mut file,
                    &mut mapping
                ),
                1
            );
            let state = xr_stream_create(mapping, 0, size, size, 100, 65536);
            assert!(!state.is_null());
            let mut out = vec![0u8; data.len()];
            assert_eq!(
                xr_stream_read(state, out.as_mut_ptr() as *mut c_void, data.len() as u32),
                1
            );
            assert_eq!(out, data);
            assert_eq!(xr_stream_tell(state), data.len() as u32);
            assert_eq!(xr_stream_elapsed(state), 0);
            xr_stream_destroy(state);
            xr_fs_close_mapping(file, mapping);
        }
        let _ = fs::remove_file(path);
    }

    #[test]
    fn page_stream_takes_ownership_of_payload() {
        let data = b"page-backed archive payload";
        let memory = unsafe { crate::alloc::xr_alloc_malloc(data.len()) as *mut u8 };
        assert!(!memory.is_null());
        unsafe {
            std::ptr::copy_nonoverlapping(data.as_ptr(), memory, data.len());
            let state = xr_stream_create_page(memory, data.len() as u32, 64, 65536);
            assert!(!state.is_null());
            let mut out = vec![0u8; data.len()];
            assert_eq!(
                xr_stream_read(state, out.as_mut_ptr() as *mut c_void, data.len() as u32),
                1
            );
            assert_eq!(out, data);
            xr_stream_destroy(state);
        }
    }

    #[test]
    fn child_stream_keeps_page_mapping_alive() {
        let data = b"hello world";
        let memory = unsafe { crate::alloc::xr_alloc_malloc(data.len()) as *mut u8 };
        assert!(!memory.is_null());
        unsafe {
            std::ptr::copy_nonoverlapping(data.as_ptr(), memory, data.len());
            let parent = xr_stream_create_page(memory, data.len() as u32, 64, 65536);
            assert!(!parent.is_null());
            let child = xr_stream_create_child(parent, 0, 5);
            assert!(!child.is_null());
            xr_stream_destroy(parent);
            let mut out = [0u8; 5];
            assert_eq!(xr_stream_read(child, out.as_mut_ptr() as *mut c_void, 5), 1);
            assert_eq!(&out, b"hello");
            xr_stream_destroy(child);
        }
    }

    #[test]
    fn file_stream_owns_and_releases_mapping() {
        let path = temp_path("owned");
        let data = vec![0x42u8; 4096];
        fs::write(&path, &data).unwrap();
        let cpath = CString::new(path.to_string_lossy().as_bytes()).unwrap();
        unsafe {
            let state = xr_stream_create_file(cpath.as_ptr() as *const u8, 128, 65536);
            assert!(!state.is_null());
            let mut out = vec![0u8; data.len()];
            assert_eq!(
                xr_stream_read(state, out.as_mut_ptr() as *mut c_void, data.len() as u32),
                1
            );
            assert_eq!(out, data);
            xr_stream_destroy(state);
        }
        assert!(fs::remove_file(path).is_ok());
    }

    #[test]
    fn reads_string_across_window_boundaries() {
        let path = temp_path("string");
        let mut data = vec![b'a'; 100000];
        data.push(0);
        fs::write(&path, &data).unwrap();
        let cpath = CString::new(path.to_string_lossy().as_bytes()).unwrap();
        let mut size = 0u32;
        let mut file = std::ptr::null_mut();
        let mut mapping = std::ptr::null_mut();
        unsafe {
            assert_eq!(
                xr_fs_open_mapping(
                    cpath.as_ptr() as *const u8,
                    &mut size,
                    &mut file,
                    &mut mapping
                ),
                1
            );
            let state = xr_stream_create(mapping, 0, size, size, 100, 65536);
            assert!(!state.is_null());
            let mut out = vec![0u8; 150000];
            assert_eq!(
                xr_stream_read_string_z(state, out.as_mut_ptr(), out.len()),
                100000
            );
            assert_eq!(&out[..100000], &vec![b'a'; 100000][..]);
            assert_eq!(xr_stream_tell(state), 100001);
            xr_stream_destroy(state);
            xr_fs_close_mapping(file, mapping);
        }
        let _ = fs::remove_file(path);
    }
}
