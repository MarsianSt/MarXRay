use crate::trims::{get_item, get_item_count};
use crate::{ansi_to_os, os_to_ansi};
use std::ffi::CStr;
use std::io::{Read, Write};
use std::path::{Path, PathBuf};

pub fn exists(path: &[u8]) -> bool {
    if path.is_empty() {
        return false;
    }
    Path::new(&ansi_to_os(path)).exists()
}

pub fn file_size(path: &[u8]) -> u64 {
    if path.is_empty() {
        return 0;
    }
    match std::fs::metadata(Path::new(&ansi_to_os(path))) {
        Ok(meta) if meta.is_file() => meta.len(),
        _ => 0,
    }
}

pub fn read_file(path: &[u8]) -> Option<Vec<u8>> {
    if path.is_empty() {
        return None;
    }
    let p = ansi_to_os(path);
    let mut file = std::fs::File::open(Path::new(&p)).ok()?;
    let meta = file.metadata().ok()?;
    if !meta.is_file() {
        return None;
    }
    let size = usize::try_from(meta.len()).ok()?;
    let mut out = vec![0u8; size];
    if size > 0 {
        file.read_exact(&mut out).ok()?;
    }
    Some(out)
}

pub fn write_file(path: &[u8], data: &[u8]) -> bool {
    if path.is_empty() {
        return false;
    }
    let p = ansi_to_os(path);
    match std::fs::File::create(Path::new(&p)) {
        Ok(mut file) => file.write_all(data).is_ok() && file.flush().is_ok(),
        Err(_) => false,
    }
}

pub fn remove(path: &[u8]) -> bool {
    if path.is_empty() {
        return false;
    }
    let p = PathBuf::from(ansi_to_os(path));
    if std::fs::remove_file(&p).is_ok() {
        return true;
    }
    std::fs::remove_dir(&p).is_ok()
}

pub fn create_directory(path: &[u8]) -> bool {
    if path.is_empty() {
        return false;
    }
    let p = PathBuf::from(ansi_to_os(path));
    if p.exists() {
        return false;
    }
    std::fs::create_dir_all(&p).is_ok()
}

pub fn rename(from: &[u8], to: &[u8]) -> bool {
    if from.is_empty() || to.is_empty() {
        return false;
    }
    let f = PathBuf::from(ansi_to_os(from));
    let t = PathBuf::from(ansi_to_os(to));
    std::fs::rename(f, t).is_ok()
}

pub fn get_filename(path: &[u8]) -> Vec<u8> {
    match path.iter().rposition(|&c| c == b'/' || c == b'\\') {
        Some(pos) => path[pos + 1..].to_vec(),
        None => path.to_vec(),
    }
}

pub fn join_path(a: &[u8], b: &[u8]) -> Vec<u8> {
    if a.is_empty() {
        return b.to_vec();
    }
    if b.is_empty() {
        return a.to_vec();
    }
    let joined = PathBuf::from(ansi_to_os(a)).join(ansi_to_os(b));
    os_to_ansi(joined.as_os_str())
}

pub fn list_files(dir: &[u8], ext: &[u8]) -> Vec<Vec<u8>> {
    let mut out = Vec::new();
    if dir.is_empty() {
        return out;
    }
    let p = PathBuf::from(ansi_to_os(dir));
    let Ok(entries) = std::fs::read_dir(&p) else {
        return out;
    };
    for entry in entries.flatten() {
        let Ok(meta) = entry.metadata() else {
            continue;
        };
        if !meta.is_file() {
            continue;
        }
        let path = entry.path();
        if !ext.is_empty() {
            let mut have = Vec::new();
            if let Some(extension) = path.extension() {
                have.push(b'.');
                have.extend_from_slice(&os_to_ansi(extension));
            }
            if have != ext {
                continue;
            }
        }
        out.push(os_to_ansi(path.as_os_str()));
    }
    out
}

pub fn change_file_ext(src: &[u8], ext: &[u8]) -> Vec<u8> {
    match src.iter().rposition(|&c| c == b'.') {
        Some(pos) => {
            let mut out = src[..pos].to_vec();
            out.extend_from_slice(ext);
            out
        }
        None => {
            let mut out = src.to_vec();
            out.extend_from_slice(ext);
            out
        }
    }
}

pub fn lowercase(src: &[u8]) -> Vec<u8> {
    src.to_ascii_lowercase()
}

pub fn build_path(root: &[u8], add: &[u8]) -> Vec<u8> {
    let mut out = root.to_vec();
    out.extend_from_slice(add);
    if !out.is_empty() && out.last() != Some(&b'\\') {
        out.push(b'\\');
    }
    out.make_ascii_lowercase();
    out
}

pub fn build_root(root: &[u8]) -> Vec<u8> {
    let mut out = root.to_vec();
    if !out.is_empty() && out.last() != Some(&b'\\') {
        out.push(b'\\');
    }
    out.make_ascii_lowercase();
    out
}

pub fn update_path(base: &[u8], src: &[u8]) -> Vec<u8> {
    let mut out = base.to_vec();
    out.extend_from_slice(src);
    out.make_ascii_lowercase();
    out
}

pub fn split_path(src: &[u8]) -> (&[u8], &[u8], &[u8], &[u8]) {
    let drive_len = if src.len() >= 2 && src[0].is_ascii_alphabetic() && src[1] == b':' {
        2
    } else {
        0
    };
    let rest = &src[drive_len..];
    let last_separator = rest.iter().rposition(|&c| c == b'\\' || c == b'/');
    let directory = match last_separator {
        Some(pos) => &rest[..=pos],
        None => &[],
    };
    let file = match last_separator {
        Some(pos) => &rest[pos + 1..],
        None => rest,
    };
    let dot = file.iter().rposition(|&c| c == b'.');
    let (name, extension) = match dot {
        Some(pos) => (&file[..pos], &file[pos..]),
        None => (file, &[] as &[u8]),
    };
    (&src[..drive_len], directory, name, extension)
}

pub fn extract_file_name(path: &[u8]) -> Vec<u8> {
    split_path(path).2.to_vec()
}

pub fn extract_file_ext(path: &[u8]) -> Vec<u8> {
    split_path(path).3.to_vec()
}

pub fn extract_file_path(path: &[u8]) -> Vec<u8> {
    let (drive, directory, _, _) = split_path(path);
    let mut out = drive.to_vec();
    out.extend_from_slice(directory);
    out
}

pub fn exclude_base_path(full_path: &[u8], excluded: &[u8]) -> Vec<u8> {
    if excluded.is_empty() {
        return full_path.to_vec();
    }
    match full_path
        .windows(excluded.len())
        .position(|window| window == excluded)
    {
        Some(pos) => full_path[pos + excluded.len()..].to_vec(),
        None => full_path.to_vec(),
    }
}

pub fn append_folder_to_name(src: &[u8], depth: i32, full_name: bool) -> Vec<u8> {
    let mut out = Vec::with_capacity(src.len() + 1);
    let mut remaining = depth;
    let mut index = 0usize;
    while index < src.len() && remaining > 0 {
        if src[index] == b'_' {
            remaining -= 1;
            out.push(b'\\');
        } else {
            out.push(src[index]);
        }
        index += 1;
    }
    if full_name {
        if remaining < depth {
            out.extend_from_slice(src);
        }
    } else {
        out.extend_from_slice(&src[index..]);
    }
    out
}

pub fn verify_path(path: &[u8]) {
    for index in 1..path.len() {
        if path[index] != b'\\' {
            continue;
        }
        let prefix = ansi_to_os(&path[..index]);
        let _ = std::fs::create_dir(Path::new(&prefix));
    }
}

pub fn make_filter(info: &[u8], ext: Option<&[u8]>) -> Vec<u8> {
    let mut out = Vec::new();
    match ext {
        Some(ext) => {
            out.extend_from_slice(info);
            out.push(b'(');
            out.extend_from_slice(ext);
            out.extend_from_slice(b")|");
            out.extend_from_slice(ext);
            out.push(b'|');

            let count = get_item_count(ext, b';');
            if count > 1 {
                for index in 0..count {
                    let item = get_item(ext, index as i32, b';', b"", true);
                    out.extend_from_slice(info);
                    out.push(b'(');
                    out.extend_from_slice(&item);
                    out.extend_from_slice(b")|");
                    out.extend_from_slice(&item);
                    out.push(b'|');
                }
            }
            out.push(b'|');
        }
        None => out.extend_from_slice(b"All files(*.*)|*.*||"),
    }

    for byte in &mut out {
        if *byte == b'|' {
            *byte = 0;
        }
    }
    out
}

pub fn can_write_to_folder(path: &[u8]) -> bool {
    if path.is_empty() {
        return false;
    }
    let mut target = path.to_vec();
    if target.last() != Some(&b'\\') {
        target.push(b'\\');
    }
    target.extend_from_slice(b"$!#%TEMP%#!$.$$$");
    let target = ansi_to_os(&target);
    match std::fs::OpenOptions::new()
        .write(true)
        .create(true)
        .truncate(true)
        .open(Path::new(&target))
    {
        Ok(_) => {
            let _ = std::fs::remove_file(Path::new(&target));
            true
        }
        Err(_) => false,
    }
}

pub fn can_modify_file(path: &[u8]) -> bool {
    if path.is_empty() {
        return false;
    }
    let path = ansi_to_os(path);
    std::fs::OpenOptions::new()
        .read(true)
        .write(true)
        .open(Path::new(&path))
        .is_ok()
}

pub fn compress_chunk(data: &[u8]) -> Option<Vec<u8>> {
    if data.is_empty() {
        return None;
    }
    let size = u32::try_from(data.len()).ok()?;
    let compressed = crate::archive::zstd::compress(data, 3)?;
    let mut out = Vec::with_capacity(4 + compressed.len());
    out.extend_from_slice(&size.to_ne_bytes());
    out.extend_from_slice(&compressed);
    Some(out)
}

pub fn decompress_chunk(data: &[u8]) -> Option<Vec<u8>> {
    if data.len() < 4 {
        return None;
    }
    let raw_size = u32::from_ne_bytes(data[..4].try_into().ok()?);
    let mut out = vec![0u8; raw_size as usize];
    let written = crate::archive::zstd::decompress(&data[4..], &mut out)?;
    if written != raw_size as usize {
        return None;
    }
    Some(out)
}

unsafe fn c_bytes<'a>(ptr: *const u8) -> &'a [u8] {
    if ptr.is_null() {
        &[]
    } else {
        CStr::from_ptr(ptr as *const std::os::raw::c_char).to_bytes()
    }
}

unsafe fn alloc_c_string(bytes: &[u8]) -> *mut u8 {
    let memory = crate::alloc::xr_alloc_malloc(bytes.len() + 1) as *mut u8;
    if memory.is_null() {
        return std::ptr::null_mut();
    }
    if !bytes.is_empty() {
        std::ptr::copy_nonoverlapping(bytes.as_ptr(), memory, bytes.len());
    }
    *memory.add(bytes.len()) = 0;
    memory
}

unsafe fn copy_c_string(bytes: &[u8], out: *mut u8, capacity: usize) {
    if out.is_null() || capacity == 0 {
        return;
    }
    let length = bytes.len().min(capacity - 1);
    if length > 0 {
        std::ptr::copy_nonoverlapping(bytes.as_ptr(), out, length);
    }
    *out.add(length) = 0;
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_verify_path(path: *const u8) {
    verify_path(c_bytes(path));
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_lowercase_alloc(src: *const u8) -> *mut u8 {
    alloc_c_string(&lowercase(c_bytes(src)))
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_build_path_alloc(root: *const u8, add: *const u8) -> *mut u8 {
    alloc_c_string(&build_path(c_bytes(root), c_bytes(add)))
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_build_root_alloc(root: *const u8) -> *mut u8 {
    alloc_c_string(&build_root(c_bytes(root)))
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_update_path_into(
    base: *const u8,
    src: *const u8,
    out: *mut u8,
    capacity: usize,
) {
    let value = update_path(c_bytes(base), c_bytes(src));
    copy_c_string(&value, out, capacity);
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_extract_file_name(path: *const u8) -> *mut u8 {
    alloc_c_string(&extract_file_name(c_bytes(path)))
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_extract_file_ext(path: *const u8) -> *mut u8 {
    alloc_c_string(&extract_file_ext(c_bytes(path)))
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_extract_file_path(path: *const u8) -> *mut u8 {
    alloc_c_string(&extract_file_path(c_bytes(path)))
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_change_file_ext(path: *const u8, ext: *const u8) -> *mut u8 {
    alloc_c_string(&change_file_ext(c_bytes(path), c_bytes(ext)))
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_exclude_base_path(
    full_path: *const u8,
    excluded: *const u8,
) -> *mut u8 {
    alloc_c_string(&exclude_base_path(c_bytes(full_path), c_bytes(excluded)))
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_append_folder_to_name(
    src: *const u8,
    out: *mut u8,
    capacity: usize,
    depth: i32,
    full_name: i32,
) -> *mut u8 {
    let value = append_folder_to_name(c_bytes(src), depth, full_name != 0);
    copy_c_string(&value, out, capacity);
    out
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_compress_chunk_alloc(
    data: *const u8,
    size: u32,
    out_size: *mut u32,
) -> *mut u8 {
    if !out_size.is_null() {
        *out_size = 0;
    }
    let data = if data.is_null() {
        &[]
    } else {
        std::slice::from_raw_parts(data, size as usize)
    };
    let Some(value) = compress_chunk(data) else {
        return std::ptr::null_mut();
    };
    let memory = crate::alloc::xr_alloc_malloc(value.len().max(1)) as *mut u8;
    if memory.is_null() {
        return std::ptr::null_mut();
    }
    if !value.is_empty() {
        std::ptr::copy_nonoverlapping(value.as_ptr(), memory, value.len());
    }
    if !out_size.is_null() {
        *out_size = value.len() as u32;
    }
    memory
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_decompress_chunk_alloc(
    data: *const u8,
    size: u32,
    out_size: *mut u32,
) -> *mut u8 {
    if !out_size.is_null() {
        *out_size = 0;
    }
    let data = if data.is_null() {
        &[]
    } else {
        std::slice::from_raw_parts(data, size as usize)
    };
    let Some(value) = decompress_chunk(data) else {
        return std::ptr::null_mut();
    };
    let memory = crate::alloc::xr_alloc_malloc(value.len().max(1)) as *mut u8;
    if memory.is_null() {
        return std::ptr::null_mut();
    }
    if !value.is_empty() {
        std::ptr::copy_nonoverlapping(value.as_ptr(), memory, value.len());
    }
    if !out_size.is_null() {
        *out_size = value.len() as u32;
    }
    memory
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_make_filter_into(
    info: *const u8,
    ext: *const u8,
    out: *mut u8,
    capacity: usize,
) {
    let ext = if ext.is_null() {
        None
    } else {
        Some(c_bytes(ext))
    };
    let value = make_filter(c_bytes(info), ext);
    copy_c_string(&value, out, capacity);
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_can_write_to_folder(path: *const u8) -> i32 {
    i32::from(can_write_to_folder(c_bytes(path)))
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_can_modify_file(path: *const u8) -> i32 {
    i32::from(can_modify_file(c_bytes(path)))
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_read_file_alloc(path: *const u8, size: *mut u32) -> *mut u8 {
    if !size.is_null() {
        *size = 0;
    }
    let mut data = read_file(c_bytes(path));
    if data.is_none() {
        std::thread::sleep(std::time::Duration::from_millis(1));
        data = read_file(c_bytes(path));
    }
    let data = match data {
        Some(data) => data,
        None => return std::ptr::null_mut(),
    };
    let len = match u32::try_from(data.len()) {
        Ok(len) => len,
        Err(_) => return std::ptr::null_mut(),
    };
    let memory = crate::alloc::xr_alloc_malloc(data.len()) as *mut u8;
    if memory.is_null() {
        return std::ptr::null_mut();
    }
    if !data.is_empty() {
        std::ptr::copy_nonoverlapping(data.as_ptr(), memory, data.len());
    }
    if !size.is_null() {
        *size = len;
    }
    memory
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_file_stat(
    path: *const u8,
    out_size: *mut u32,
    out_mtime: *mut u32,
) -> i32 {
    if out_size.is_null() || out_mtime.is_null() {
        return 0;
    }
    *out_size = 0;
    *out_mtime = 0;
    let path = ansi_to_os(c_bytes(path));
    let Ok(meta) = std::fs::metadata(path) else {
        return 0;
    };
    if !meta.is_file() {
        return 0;
    }
    *out_size = u32::try_from(meta.len()).unwrap_or(u32::MAX);
    *out_mtime = meta
        .modified()
        .ok()
        .and_then(|time| time.duration_since(std::time::UNIX_EPOCH).ok())
        .map(|duration| duration.as_secs() as u32)
        .unwrap_or(0);
    1
}

#[cfg(test)]
mod tests {
    use super::*;

    struct TempDir(PathBuf);

    impl TempDir {
        fn new(tag: &str) -> Self {
            let mut p = std::env::temp_dir();
            p.push(format!(
                "xr_core_fs_test_{}_{}_{}",
                tag,
                std::process::id(),
                std::time::SystemTime::now()
                    .duration_since(std::time::UNIX_EPOCH)
                    .unwrap()
                    .as_nanos()
            ));
            std::fs::create_dir_all(&p).unwrap();
            TempDir(p)
        }

        fn bytes(&self) -> Vec<u8> {
            os_to_ansi(self.0.as_os_str())
        }
    }

    impl Drop for TempDir {
        fn drop(&mut self) {
            let _ = std::fs::remove_dir_all(&self.0);
        }
    }

    #[test]
    fn file_stat_reports_size() {
        let dir = TempDir::new("stat");
        let path = dir.0.join("payload.bin");
        std::fs::write(&path, b"stat payload").unwrap();
        let mut bytes = os_to_ansi(path.as_os_str());
        bytes.push(0);
        let mut size = 0u32;
        let mut mtime = 0u32;
        assert_eq!(
            unsafe { xr_fs_file_stat(bytes.as_ptr(), &mut size, &mut mtime) },
            1
        );
        assert_eq!(size, 12);
        assert!(mtime > 0);
    }
    #[test]
    fn write_read_roundtrip() {
        let dir = TempDir::new("rw");
        let file = join_path(&dir.bytes(), b"a.bin");
        assert!(write_file(&file, b"hello xray"));
        assert_eq!(file_size(&file), 10);
        assert_eq!(read_file(&file).unwrap(), b"hello xray");
        assert!(exists(&file));
        assert!(remove(&file));
        assert!(!exists(&file));
        assert_eq!(read_file(&file), None);
        assert_eq!(file_size(&file), 0);
    }

    #[test]
    fn empty_file_roundtrip() {
        let dir = TempDir::new("empty");
        let file = join_path(&dir.bytes(), b"empty.dat");
        assert!(write_file(&file, b""));
        assert_eq!(read_file(&file).unwrap(), b"");
        assert_eq!(file_size(&file), 0);
    }

    #[test]
    fn filename_matches_cpp_semantics() {
        assert_eq!(get_filename(b"C:\\a\\b.txt"), b"b.txt");
        assert_eq!(get_filename(b"C:/a/b.txt"), b"b.txt");
        assert_eq!(get_filename(b"b.txt"), b"b.txt");
        assert_eq!(get_filename(b"C:\\a\\"), b"");
        assert_eq!(get_filename(b""), b"");
    }

    #[test]
    fn join_and_rename() {
        let dir = TempDir::new("join");
        let from = join_path(&dir.bytes(), b"from.txt");
        let to = join_path(&dir.bytes(), b"to.txt");
        assert!(write_file(&from, b"x"));
        assert!(rename(&from, &to));
        assert!(!exists(&from));
        assert!(exists(&to));
    }

    #[test]
    fn directory_creation_semantics() {
        let dir = TempDir::new("mkdir");
        let sub = join_path(&dir.bytes(), b"one\\two");
        assert!(create_directory(&sub));
        assert!(!create_directory(&sub));
        assert!(exists(&sub));
    }

    #[test]
    fn list_files_with_extension_filter() {
        let dir = TempDir::new("list");
        let d = dir.bytes();
        assert!(write_file(&join_path(&d, b"a.ltx"), b"1"));
        assert!(write_file(&join_path(&d, b"b.txt"), b"2"));
        assert!(write_file(&join_path(&d, b"c.ltx"), b"3"));
        let mut ltx = list_files(&d, b".ltx");
        ltx.sort();
        assert_eq!(ltx.len(), 2);
        assert_eq!(get_filename(&ltx[0]), b"a.ltx");
        assert_eq!(get_filename(&ltx[1]), b"c.ltx");
        let all = list_files(&d, b"");
        assert_eq!(all.len(), 3);
    }

    #[test]
    fn verify_path_creates_nested_directories() {
        let dir = TempDir::new("verify");
        let nested = join_path(&dir.bytes(), b"a\\b\\c\\");
        verify_path(&nested);
        assert!(Path::new(&ansi_to_os(&nested)).is_dir());
    }

    #[test]
    fn make_filter_matches_cpp_semantics() {
        assert_eq!(
            make_filter(b"Images", Some(b"*.dds")),
            b"Images(*.dds)\0*.dds\0\0"
        );
        assert_eq!(
            make_filter(b"Images", Some(b"*.dds;*.tga")),
            b"Images(*.dds;*.tga)\0*.dds;*.tga\0Images(*.dds)\0*.dds\0Images(*.tga)\0*.tga\0\0"
        );
        assert_eq!(make_filter(b"", None), b"All files(*.*)\0*.*\0\0");
    }

    #[test]
    fn chunk_roundtrip_matches_writer_format() {
        let data = b"xray chunk payload".repeat(100);
        let packed = compress_chunk(&data).unwrap();
        assert_eq!(&packed[..4], &(data.len() as u32).to_ne_bytes());
        assert_eq!(decompress_chunk(&packed).unwrap(), data);
        assert!(compress_chunk(b"").is_none());
        assert!(decompress_chunk(b"short").is_none());
    }

    #[test]
    fn write_permission_helpers_match_file_state() {
        let dir = TempDir::new("perms");
        let d = dir.bytes();
        assert!(can_write_to_folder(&d));
        let missing = join_path(&d, b"missing.txt");
        assert!(!can_modify_file(&missing));
        let file = join_path(&d, b"modify.txt");
        assert!(write_file(&file, b"x"));
        assert!(can_modify_file(&file));
    }

    #[test]
    fn path_helpers_match_splitpath_semantics() {
        let (drive, dir, name, ext) = split_path(b"C:\\games\\stalker\\texture.dds");
        assert_eq!(drive, b"C:");
        assert_eq!(dir, b"\\games\\stalker\\");
        assert_eq!(name, b"texture");
        assert_eq!(ext, b".dds");
        assert_eq!(
            extract_file_name(b"C:\\games\\stalker\\texture.dds"),
            b"texture"
        );
        assert_eq!(
            extract_file_ext(b"C:\\games\\stalker\\texture.dds"),
            b".dds"
        );
        assert_eq!(
            extract_file_path(b"C:\\games\\stalker\\texture.dds"),
            b"C:\\games\\stalker\\"
        );
        assert_eq!(extract_file_name(b"noext"), b"noext");
        assert_eq!(extract_file_ext(b"noext"), b"");
        assert_eq!(extract_file_path(b"noext"), b"");
    }

    #[test]
    fn path_builders_match_fs_path_semantics() {
        assert_eq!(build_path(b"C:\\Root", b"Game"), b"c:\\rootgame\\");
        assert_eq!(build_path(b"C:\\Root\\", b"Game\\"), b"c:\\root\\game\\");
        assert_eq!(build_path(b"", b""), b"");
        assert_eq!(build_root(b"C:\\Root"), b"c:\\root\\");
        assert_eq!(build_root(b""), b"");
        assert_eq!(
            update_path(b"C:\\Root\\", b"Textures\\A.DDS"),
            b"c:\\root\\textures\\a.dds"
        );
        assert_eq!(lowercase(b"MiXeD\\Path.TXT"), b"mixed\\path.txt");
    }

    #[test]
    fn path_string_helpers_match_cpp_semantics() {
        assert_eq!(
            change_file_ext(b"C:\\a\\texture.dds", b".thm"),
            b"C:\\a\\texture.thm"
        );
        assert_eq!(change_file_ext(b"texture", b".dds"), b"texture.dds");
        assert_eq!(
            exclude_base_path(b"C:\\root\\gamedata\\a.txt", b"C:\\root\\"),
            b"gamedata\\a.txt"
        );
        assert_eq!(
            exclude_base_path(b"C:\\root\\a.txt", b"missing"),
            b"C:\\root\\a.txt"
        );
        assert_eq!(append_folder_to_name(b"a_b_c", 1, false), b"a\\b_c");
        assert_eq!(append_folder_to_name(b"a_b_c", 1, true), b"a\\a_b_c");
        assert_eq!(append_folder_to_name(b"a_b_c", 0, false), b"a_b_c");
    }

    #[test]
    fn alloc_path_helpers_use_xr_allocator() {
        let mut source = b"C:\\a\\texture.dds\0".to_vec();
        let mut extension = b".thm\0".to_vec();
        let result = unsafe { xr_fs_change_file_ext(source.as_mut_ptr(), extension.as_mut_ptr()) };
        assert!(!result.is_null());
        let text = unsafe { CStr::from_ptr(result as *const std::os::raw::c_char) };
        assert_eq!(text.to_bytes(), b"C:\\a\\texture.thm");
        unsafe { crate::alloc::xr_alloc_free(result.cast()) };

        let mut out = [0u8; 32];
        let src = b"a_b_c\0";
        unsafe { xr_fs_append_folder_to_name(src.as_ptr(), out.as_mut_ptr(), out.len(), 1, 0) };
        assert_eq!(&out[..3], b"a\\b");
    }

    #[test]
    fn read_file_alloc_uses_xr_allocator() {
        let dir = TempDir::new("alloc");
        let file = join_path(&dir.bytes(), b"payload.bin");
        assert!(write_file(&file, b"payload"));
        let mut name = file.clone();
        name.push(0);
        let mut size = 0u32;
        let memory = unsafe { xr_fs_read_file_alloc(name.as_ptr(), &mut size) };
        assert!(!memory.is_null());
        assert_eq!(size, 7);
        let bytes = unsafe { std::slice::from_raw_parts(memory, size as usize) };
        assert_eq!(bytes, b"payload");
        unsafe { crate::alloc::xr_alloc_free(memory.cast()) };
    }
}
