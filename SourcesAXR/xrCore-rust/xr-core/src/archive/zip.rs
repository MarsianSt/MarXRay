use std::collections::BTreeMap;
use std::io::Write;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
use std::sync::{Mutex, OnceLock};

use crate::threads::pool;
use crate::{ansi_to_os, os_to_ansi};

use super::zstd;

const LOCAL_SIG: u32 = 0x0403_4b50;
const CENTRAL_SIG: u32 = 0x0201_4b50;
const EOCD_SIG: u32 = 0x0605_4b50;
const ZIP64_EOCD_SIG: u32 = 0x0606_4b50;
const ZIP64_LOCATOR_SIG: u32 = 0x0706_4b50;

const METHOD_STORED: u16 = 0;
const METHOD_ZSTD: u16 = 93;
const VERSION: u16 = 63;
const CHUNK_SIZE: usize = 8 * 1024 * 1024;
const ZIP64_LIMIT: u64 = 0xFFFF_FFFE;
const ZIP64_LIMIT32: u32 = 0xFFFF_FFFF;

#[derive(Clone)]
struct Entry {
    name: Vec<u8>,
    comp: u64,
    uncomp: u64,
    offset: u64,
    crc: u32,
}

pub struct ZdbResult {
    pub folder: Vec<u8>,
    pub archive: Vec<u8>,
    pub uncompressed: u64,
    pub compressed: u64,
}

fn lock<T>(mutex: &Mutex<T>) -> std::sync::MutexGuard<'_, T> {
    mutex.lock().unwrap_or_else(|e| e.into_inner())
}

fn put_u16(out: &mut Vec<u8>, v: u16) {
    out.extend_from_slice(&v.to_le_bytes());
}

fn put_u32(out: &mut Vec<u8>, v: u32) {
    out.extend_from_slice(&v.to_le_bytes());
}

fn put_u64(out: &mut Vec<u8>, v: u64) {
    out.extend_from_slice(&v.to_le_bytes());
}

fn rd_u16(src: &[u8], pos: usize) -> u16 {
    u16::from_le_bytes([src[pos], src[pos + 1]])
}

fn rd_u32(src: &[u8], pos: usize) -> u32 {
    u32::from_le_bytes([src[pos], src[pos + 1], src[pos + 2], src[pos + 3]])
}

fn crc32_table() -> &'static [u32; 256] {
    static TABLE: OnceLock<[u32; 256]> = OnceLock::new();
    TABLE.get_or_init(|| {
        let mut table = [0u32; 256];
        for (i, slot) in table.iter_mut().enumerate() {
            let mut c = i as u32;
            for _ in 0..8 {
                c = if c & 1 != 0 {
                    0xEDB8_8320 ^ (c >> 1)
                } else {
                    c >> 1
                };
            }
            *slot = c;
        }
        table
    })
}

fn crc32_update(mut crc: u32, data: &[u8]) -> u32 {
    let table = crc32_table();
    for &byte in data {
        crc = table[((crc ^ byte as u32) & 0xFF) as usize] ^ (crc >> 8);
    }
    crc
}

pub fn crc32(data: &[u8]) -> u32 {
    !crc32_update(!0, data)
}

pub fn crc32_continue(data: &[u8], starting_crc: u32) -> u32 {
    !crc32_update(!starting_crc, data)
}

pub fn path_crc32(data: &[u8]) -> u32 {
    let table = crc32_table();
    let mut crc = !0u32;
    for &byte in data {
        if byte != b'/' && byte != b'\\' {
            crc = table[((crc ^ byte as u32) & 0xFF) as usize] ^ (crc >> 8);
        }
    }
    !crc
}

#[no_mangle]
pub unsafe extern "C" fn xr_crc32(data: *const u8, len: u32) -> u32 {
    if data.is_null() || len == 0 {
        return crc32(&[]);
    }
    crc32(std::slice::from_raw_parts(data, len as usize))
}

#[no_mangle]
pub unsafe extern "C" fn xr_crc32_continue(data: *const u8, len: u32, starting_crc: u32) -> u32 {
    if data.is_null() || len == 0 {
        return crc32_continue(&[], starting_crc);
    }
    crc32_continue(std::slice::from_raw_parts(data, len as usize), starting_crc)
}

#[no_mangle]
pub unsafe extern "C" fn xr_path_crc32(data: *const u8, len: u32) -> u32 {
    if data.is_null() || len == 0 {
        return path_crc32(&[]);
    }
    path_crc32(std::slice::from_raw_parts(data, len as usize))
}

fn append_local_header(out: &mut Vec<u8>, name: &[u8], comp: u64, uncomp: u64, crc: u32) {
    let need_comp = comp > ZIP64_LIMIT;
    let need_uncomp = uncomp > ZIP64_LIMIT;
    let zip64 = need_comp || need_uncomp;

    put_u32(out, LOCAL_SIG);
    put_u16(out, VERSION);
    put_u16(out, 0);
    put_u16(out, METHOD_ZSTD);
    put_u16(out, 0);
    put_u16(out, 0);
    put_u32(out, crc);
    put_u32(
        out,
        if need_comp {
            ZIP64_LIMIT32
        } else {
            comp as u32
        },
    );
    put_u32(
        out,
        if need_uncomp {
            ZIP64_LIMIT32
        } else {
            uncomp as u32
        },
    );
    put_u16(out, name.len() as u16);

    let mut extra = Vec::new();
    if zip64 {
        let mut payload = Vec::new();
        if need_uncomp {
            put_u64(&mut payload, uncomp);
        }
        if need_comp {
            put_u64(&mut payload, comp);
        }
        put_u16(&mut extra, 0x0001);
        put_u16(&mut extra, payload.len() as u16);
        extra.extend_from_slice(&payload);
    }
    put_u16(out, extra.len() as u16);
    out.extend_from_slice(name);
    out.extend_from_slice(&extra);
}

fn append_central(out: &mut Vec<u8>, entry: &Entry) {
    let need_comp = entry.comp > ZIP64_LIMIT;
    let need_uncomp = entry.uncomp > ZIP64_LIMIT;
    let need_offset = entry.offset > ZIP64_LIMIT;
    let zip64 = need_comp || need_uncomp || need_offset;

    put_u32(out, CENTRAL_SIG);
    put_u16(out, VERSION);
    put_u16(out, VERSION);
    put_u16(out, 0);
    put_u16(out, METHOD_ZSTD);
    put_u16(out, 0);
    put_u16(out, 0);
    put_u32(out, entry.crc);
    put_u32(
        out,
        if need_comp {
            ZIP64_LIMIT32
        } else {
            entry.comp as u32
        },
    );
    put_u32(
        out,
        if need_uncomp {
            ZIP64_LIMIT32
        } else {
            entry.uncomp as u32
        },
    );
    put_u16(out, entry.name.len() as u16);
    let extra_len = if zip64 {
        4 + (need_uncomp as u16) * 8 + (need_comp as u16) * 8 + (need_offset as u16) * 8
    } else {
        0
    };
    put_u16(out, extra_len);
    put_u16(out, 0);
    put_u16(out, 0);
    put_u16(out, 0);
    put_u32(out, 0);
    put_u32(
        out,
        if need_offset {
            ZIP64_LIMIT32
        } else {
            entry.offset as u32
        },
    );
    out.extend_from_slice(&entry.name);
    if zip64 {
        let mut payload = Vec::new();
        if need_uncomp {
            put_u64(&mut payload, entry.uncomp);
        }
        if need_comp {
            put_u64(&mut payload, entry.comp);
        }
        if need_offset {
            put_u64(&mut payload, entry.offset);
        }
        put_u16(out, 0x0001);
        put_u16(out, payload.len() as u16);
        out.extend_from_slice(&payload);
    }
}

fn append_end_records(out: &mut Vec<u8>, count: u64, cd_offset: u64, cd_size: u64) {
    if count > 0xFFFE || cd_offset > ZIP64_LIMIT || cd_size > ZIP64_LIMIT {
        put_u32(out, ZIP64_EOCD_SIG);
        put_u64(out, 44);
        put_u16(out, VERSION);
        put_u16(out, VERSION);
        put_u32(out, 0);
        put_u32(out, 0);
        put_u64(out, count);
        put_u64(out, count);
        put_u64(out, cd_size);
        put_u64(out, cd_offset);

        put_u32(out, ZIP64_LOCATOR_SIG);
        put_u32(out, 0);
        put_u64(out, cd_offset + cd_size);
        put_u32(out, 1);
    }

    put_u32(out, EOCD_SIG);
    put_u16(out, 0);
    put_u16(out, 0);
    let count16 = if count > 0xFFFE { 0xFFFF } else { count as u16 };
    put_u16(out, count16);
    put_u16(out, count16);
    put_u32(
        out,
        if cd_size > ZIP64_LIMIT {
            ZIP64_LIMIT32
        } else {
            cd_size as u32
        },
    );
    put_u32(
        out,
        if cd_offset > ZIP64_LIMIT {
            ZIP64_LIMIT32
        } else {
            cd_offset as u32
        },
    );
    put_u16(out, 0);
}

fn compress_chunked(raw: &[u8], level: i32) -> Option<Vec<u8>> {
    if raw.is_empty() {
        return Some(Vec::new());
    }
    let mut out = Vec::new();
    for chunk in raw.chunks(CHUNK_SIZE) {
        out.extend_from_slice(&zstd::compress(chunk, level)?);
    }
    Some(out)
}

pub fn compress_files_sequential(
    output_dir: &[u8],
    archive_name: &[u8],
    file_paths: &[Vec<u8>],
    compression_level: i32,
) -> bool {
    if file_paths.is_empty() {
        return false;
    }

    let mut data = Vec::new();
    let mut entries = Vec::with_capacity(file_paths.len());

    for path in file_paths {
        let Some(raw) = crate::fs::read_file(path) else {
            return false;
        };
        let name = crate::fs::get_filename(path);
        if name.len() > u16::MAX as usize {
            return false;
        }
        let Some(compressed) = zstd::compress(&raw, compression_level) else {
            return false;
        };
        let entry = Entry {
            name: name.clone(),
            comp: compressed.len() as u64,
            uncomp: raw.len() as u64,
            offset: data.len() as u64,
            crc: crc32(&raw),
        };
        append_local_header(&mut data, &name, entry.comp, entry.uncomp, entry.crc);
        data.extend_from_slice(&compressed);
        entries.push(entry);
    }

    let cd_offset = data.len() as u64;
    let mut tail = Vec::new();
    for entry in &entries {
        append_central(&mut tail, entry);
    }
    let cd_size = tail.len() as u64;
    append_end_records(&mut tail, entries.len() as u64, cd_offset, cd_size);
    data.extend_from_slice(&tail);

    let full_path = crate::fs::join_path(output_dir, archive_name);
    crate::fs::write_file(&full_path, &data)
}

fn make_parent_dirs(path: &[u8]) {
    let p = PathBuf::from(ansi_to_os(path));
    if let Some(parent) = p.parent() {
        if !parent.as_os_str().is_empty() {
            let _ = std::fs::create_dir_all(parent);
        }
    }
}

fn relative_slash(base_dir: &[u8], file_path: &[u8]) -> Vec<u8> {
    let rel = if base_dir.is_empty() {
        None
    } else {
        let base = PathBuf::from(ansi_to_os(base_dir));
        let full = PathBuf::from(ansi_to_os(file_path));
        full.strip_prefix(Path::new(&base))
            .ok()
            .map(|p| os_to_ansi(p.as_os_str()))
    };
    let mut rel = rel.unwrap_or_else(|| crate::fs::get_filename(file_path));
    for byte in &mut rel {
        if *byte == b'\\' {
            *byte = b'/';
        }
    }
    rel
}

struct PackState {
    file: std::fs::File,
    offset: u64,
    entries: Vec<Option<Entry>>,
}

struct PackShared {
    state: Mutex<PackState>,
    failed: AtomicBool,
}

fn pack_one(shared: &PackShared, index: usize, path: &[u8], base_dir: &[u8], level: i32) {
    let Some(raw) = crate::fs::read_file(path) else {
        shared.failed.store(true, Ordering::Release);
        return;
    };
    let Some(compressed) = compress_chunked(&raw, level) else {
        shared.failed.store(true, Ordering::Release);
        return;
    };
    let name = relative_slash(base_dir, path);
    if name.len() > u16::MAX as usize {
        shared.failed.store(true, Ordering::Release);
        return;
    }

    let mut state = lock(&shared.state);
    if shared.failed.load(Ordering::Acquire) {
        return;
    }
    let entry = Entry {
        name: name.clone(),
        comp: compressed.len() as u64,
        uncomp: raw.len() as u64,
        offset: state.offset,
        crc: crc32(&raw),
    };
    let mut header = Vec::new();
    append_local_header(&mut header, &name, entry.comp, entry.uncomp, entry.crc);
    if state.file.write_all(&header).is_err() || state.file.write_all(&compressed).is_err() {
        shared.failed.store(true, Ordering::Release);
        return;
    }
    state.offset += (header.len() + compressed.len()) as u64;
    state.entries[index] = Some(entry);
}

pub fn pack_zdb(
    output_dir: &[u8],
    archive_name: &[u8],
    file_paths: &[Vec<u8>],
    base_dir: &[u8],
    compression_level: i32,
) -> bool {
    if file_paths.is_empty() {
        return false;
    }

    let full_path = crate::fs::join_path(output_dir, archive_name);
    make_parent_dirs(&full_path);
    let Ok(file) = std::fs::File::create(ansi_to_os(&full_path)) else {
        return false;
    };

    let count = file_paths.len();
    let shared = std::sync::Arc::new(PackShared {
        state: Mutex::new(PackState {
            file,
            offset: 0,
            entries: vec![None; count],
        }),
        failed: AtomicBool::new(false),
    });

    if pool::is_inside() || !pool::is_running() || count == 1 {
        for (i, path) in file_paths.iter().enumerate() {
            pack_one(&shared, i, path, base_dir, compression_level);
        }
    } else {
        let done = std::sync::Arc::new(AtomicUsize::new(0));
        for (i, path) in file_paths.iter().enumerate() {
            let shared = std::sync::Arc::clone(&shared);
            let done = std::sync::Arc::clone(&done);
            let path = path.clone();
            let base_dir = base_dir.to_vec();
            pool::submit(Box::new(move || {
                pack_one(&shared, i, &path, &base_dir, compression_level);
                done.fetch_add(1, Ordering::AcqRel);
            }));
        }
        pool::wait_run(|| done.load(Ordering::Acquire) == count);
    }

    let mut state = shared.state.lock().unwrap_or_else(|e| e.into_inner());
    if shared.failed.load(Ordering::Acquire) {
        drop(state);
        let _ = std::fs::remove_file(ansi_to_os(&full_path));
        return false;
    }
    let entries: Option<Vec<Entry>> = state.entries.iter().cloned().collect();
    let Some(entries) = entries else {
        drop(state);
        let _ = std::fs::remove_file(ansi_to_os(&full_path));
        return false;
    };

    let cd_offset = state.offset;
    let mut tail = Vec::new();
    for entry in &entries {
        append_central(&mut tail, entry);
    }
    let cd_size = tail.len() as u64;
    append_end_records(&mut tail, entries.len() as u64, cd_offset, cd_size);

    let ok = state.file.write_all(&tail).is_ok() && state.file.flush().is_ok();
    drop(state);
    if !ok {
        let _ = std::fs::remove_file(ansi_to_os(&full_path));
    }
    ok
}

struct SmartGroup {
    folder: Vec<u8>,
    archive: Vec<u8>,
    files: Vec<Vec<u8>>,
}

fn collect_tree(base_dir: &[u8]) -> Vec<Vec<u8>> {
    let mut files = Vec::new();
    let mut stack = vec![PathBuf::from(ansi_to_os(base_dir))];
    while let Some(dir) = stack.pop() {
        let Ok(entries) = std::fs::read_dir(&dir) else {
            continue;
        };
        for entry in entries.flatten() {
            let Ok(meta) = entry.metadata() else {
                continue;
            };
            if meta.is_dir() {
                stack.push(entry.path());
            } else if meta.is_file() {
                files.push(os_to_ansi(entry.path().as_os_str()));
            }
        }
    }
    files.sort();
    files
}

pub fn pack_zdb_tree(
    output_dir: &[u8],
    archive_name: &[u8],
    base_dir: &[u8],
    compression_level: i32,
) -> bool {
    let files = collect_tree(base_dir);
    if files.is_empty() {
        return false;
    }
    pack_zdb(
        output_dir,
        archive_name,
        &files,
        base_dir,
        compression_level,
    )
}

fn key_from_base(base_dir: &[u8], full: &[u8]) -> Vec<u8> {
    let base = PathBuf::from(ansi_to_os(base_dir));
    let full_path = PathBuf::from(ansi_to_os(full));
    let mut key = match full_path.strip_prefix(Path::new(&base)) {
        Ok(rel) => os_to_ansi(rel.as_os_str()),
        Err(_) => full.to_vec(),
    };
    for byte in &mut key {
        if *byte == b'\\' {
            *byte = b'/';
        }
    }
    key
}

pub fn pack_zdb_smart(
    base_dir: &[u8],
    output_root: &[u8],
    resource_bins: u32,
    compression_level: i32,
) -> (bool, Vec<ZdbResult>) {
    let resource_bins = resource_bins.max(1) as usize;

    let all = collect_tree(base_dir);
    if all.is_empty() {
        return (false, Vec::new());
    }

    let mut level_groups: BTreeMap<Vec<u8>, SmartGroup> = BTreeMap::new();
    let mut mp_groups: BTreeMap<Vec<u8>, SmartGroup> = BTreeMap::new();
    let mut configs_scripts: Vec<Vec<u8>> = Vec::new();
    let mut resource_pool: Vec<(Vec<u8>, u64)> = Vec::new();

    for full in &all {
        let key = key_from_base(base_dir, full);
        let size = crate::fs::file_size(full);
        if let Some(rest) = key.strip_prefix(b"levels/") {
            let end = rest
                .iter()
                .position(|&byte| byte == b'/')
                .unwrap_or(rest.len());
            let level = &rest[..end];
            if !level.is_empty() {
                let is_mp = level.starts_with(b"mp_");
                let groups = if is_mp {
                    &mut mp_groups
                } else {
                    &mut level_groups
                };
                let group = groups.entry(level.to_vec()).or_insert_with(|| SmartGroup {
                    folder: if is_mp {
                        b"mp".to_vec()
                    } else {
                        b"levels".to_vec()
                    },
                    archive: {
                        let mut name = level.to_vec();
                        name.extend_from_slice(b".zdb");
                        name
                    },
                    files: Vec::new(),
                });
                group.files.push(full.clone());
                continue;
            }
        }
        if key.starts_with(b"configs/") || key.starts_with(b"scripts/") {
            configs_scripts.push(full.clone());
            continue;
        }
        resource_pool.push((full.clone(), size));
    }

    resource_pool.sort_by_key(|entry| std::cmp::Reverse(entry.1));
    let mut bin_sizes = vec![0u64; resource_bins];

    let mut groups: Vec<SmartGroup> = level_groups.into_values().collect();
    groups.extend(mp_groups.into_values());
    if !configs_scripts.is_empty() {
        groups.push(SmartGroup {
            folder: Vec::new(),
            archive: b"configs_scripts.zdb".to_vec(),
            files: configs_scripts,
        });
    }

    let mut resource_groups: Vec<SmartGroup> = (0..resource_bins)
        .map(|i| SmartGroup {
            folder: Vec::new(),
            archive: format!("resources.{}.zdb", i + 1).into_bytes(),
            files: Vec::new(),
        })
        .collect();
    for (full, size) in &resource_pool {
        let (bin, _) = bin_sizes
            .iter()
            .enumerate()
            .min_by_key(|(_, &size)| size)
            .unwrap();
        resource_groups[bin].files.push(full.clone());
        bin_sizes[bin] += *size;
    }
    groups.extend(resource_groups.into_iter().filter(|g| !g.files.is_empty()));

    let mut results = Vec::with_capacity(groups.len());
    let mut all_ok = true;
    for group in &groups {
        let out_dir = if group.folder.is_empty() {
            output_root.to_vec()
        } else {
            crate::fs::join_path(output_root, &group.folder)
        };
        let out_dir_path = PathBuf::from(ansi_to_os(&out_dir));
        let _ = std::fs::create_dir_all(&out_dir_path);
        let ok = pack_zdb(
            &out_dir,
            &group.archive,
            &group.files,
            base_dir,
            compression_level,
        );
        all_ok &= ok;

        let archive_path = crate::fs::join_path(&out_dir, &group.archive);
        let compressed = crate::fs::file_size(&archive_path);
        let uncompressed: u64 = group.files.iter().map(|f| crate::fs::file_size(f)).sum();
        results.push(ZdbResult {
            folder: group.folder.clone(),
            archive: group.archive.clone(),
            uncompressed,
            compressed,
        });
    }

    if all_ok {
        (true, results)
    } else {
        (false, results)
    }
}

#[derive(Clone, Copy)]
struct SharedView {
    comp: usize,
    out: usize,
}

fn decode_frames(frames: &[(usize, usize, usize, usize)], comp: &[u8], out: &mut [u8]) -> bool {
    if frames.len() <= 1 || pool::is_inside() || !pool::is_running() {
        for &(fpos, fsize, opos, osize) in frames {
            let Some(got) =
                zstd::decompress(&comp[fpos..fpos + fsize], &mut out[opos..opos + osize])
            else {
                return false;
            };
            if got != osize {
                return false;
            }
        }
        return true;
    }

    let view = SharedView {
        comp: comp.as_ptr() as usize,
        out: out.as_mut_ptr() as usize,
    };
    let frames = std::sync::Arc::new(frames.to_vec());
    let jobs = frames.len().div_ceil(4);
    let next = std::sync::Arc::new(AtomicUsize::new(0));
    let ok = std::sync::Arc::new(AtomicBool::new(true));
    let done = std::sync::Arc::new(AtomicUsize::new(0));
    for _ in 0..jobs {
        let frames = std::sync::Arc::clone(&frames);
        let next = std::sync::Arc::clone(&next);
        let ok = std::sync::Arc::clone(&ok);
        let done = std::sync::Arc::clone(&done);
        pool::submit(Box::new(move || {
            let start = next.fetch_add(4, Ordering::AcqRel);
            if start < frames.len() {
                let end = (start + 4).min(frames.len());
                for &(fpos, fsize, opos, osize) in &frames[start..end] {
                    let src = unsafe {
                        std::slice::from_raw_parts((view.comp as *const u8).add(fpos), fsize)
                    };
                    let dst = unsafe {
                        std::slice::from_raw_parts_mut((view.out as *mut u8).add(opos), osize)
                    };
                    match zstd::decompress(src, dst) {
                        Some(got) if got == osize => {}
                        _ => ok.store(false, Ordering::Relaxed),
                    }
                }
            }
            done.fetch_add(1, Ordering::AcqRel);
        }));
    }
    pool::wait_run(|| done.load(Ordering::Acquire) == jobs);
    ok.load(Ordering::Acquire)
}

pub fn extract_entry(
    view: &[u8],
    local_offset: u32,
    comp_size: u32,
    uncomp_size: u32,
    method: u16,
    crc: u32,
    out: &mut [u8],
) -> bool {
    let local = local_offset as usize;
    if local + 30 > view.len() || rd_u32(view, local) != LOCAL_SIG {
        return false;
    }
    let name_len = rd_u16(view, local + 26) as usize;
    let extra_len = rd_u16(view, local + 28) as usize;
    let data_start = local + 30 + name_len + extra_len;
    let data_end = data_start + comp_size as usize;
    if data_end > view.len() {
        return false;
    }
    let comp = &view[data_start..data_end];

    if method == METHOD_STORED {
        if comp.len() != out.len() {
            return false;
        }
        out.copy_from_slice(comp);
    } else if method == METHOD_ZSTD {
        if out.len() != uncomp_size as usize {
            return false;
        }
        if comp.is_empty() {
            if !out.is_empty() {
                return false;
            }
        } else {
            let mut frames = Vec::new();
            let mut pos = 0usize;
            while pos < comp.len() {
                let Some(size) = zstd::find_frame_compressed_size(&comp[pos..]) else {
                    frames.clear();
                    break;
                };
                if size == 0 || pos + size > comp.len() {
                    frames.clear();
                    break;
                }
                frames.push((pos, size));
                pos += size;
            }
            if frames.is_empty() {
                return false;
            }

            if frames.len() == 1 {
                match zstd::decompress(comp, out) {
                    Some(got) if got == out.len() => {}
                    _ => return false,
                }
            } else {
                let mut sized = Vec::with_capacity(frames.len());
                let mut total = 0usize;
                let mut known = true;
                for &(fpos, fsize) in &frames {
                    match zstd::frame_content_size(&comp[fpos..fpos + fsize]) {
                        Some(csize) => {
                            sized.push((fpos, fsize, total, csize));
                            total += csize;
                        }
                        None => {
                            known = false;
                            break;
                        }
                    }
                }
                let mut decoded = false;
                if known && total == out.len() {
                    decoded = decode_frames(&sized, comp, out);
                }
                if !decoded {
                    let mut written = 0usize;
                    for &(fpos, fsize) in &frames {
                        if written > out.len() {
                            break;
                        }
                        let Some(got) =
                            zstd::decompress(&comp[fpos..fpos + fsize], &mut out[written..])
                        else {
                            return false;
                        };
                        written += got;
                        if written > out.len() {
                            return false;
                        }
                    }
                    if written != out.len() {
                        return false;
                    }
                }
            }
        }
    } else {
        return false;
    }

    crc32(out) == crc
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::threads::test_lock;

    struct TempDir(PathBuf);

    impl TempDir {
        fn new(tag: &str) -> Self {
            let mut p = std::env::temp_dir();
            p.push(format!(
                "xr_archive_test_{}_{}_{}",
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

    struct CentralEntry {
        name: Vec<u8>,
        comp: u32,
        uncomp: u32,
        crc: u32,
        local: u32,
        method: u16,
    }

    fn find_central(data: &[u8]) -> Vec<CentralEntry> {
        let mut eocd = None;
        let start = data.len().saturating_sub(22);
        for pos in (0..=start).rev() {
            if rd_u32(data, pos) == EOCD_SIG {
                eocd = Some(pos);
                break;
            }
        }
        let eocd = eocd.expect("eocd");
        let total = rd_u16(data, eocd + 10) as usize;
        let cd_size = rd_u32(data, eocd + 12) as usize;
        let cd_offset = rd_u32(data, eocd + 16) as usize;
        assert_eq!(cd_offset + cd_size, eocd);

        let mut out = Vec::new();
        let mut p = cd_offset;
        for _ in 0..total {
            assert_eq!(rd_u32(data, p), CENTRAL_SIG);
            let nlen = rd_u16(data, p + 28) as usize;
            let elen = rd_u16(data, p + 30) as usize;
            let clen = rd_u16(data, p + 32) as usize;
            out.push(CentralEntry {
                name: data[p + 46..p + 46 + nlen].to_vec(),
                comp: rd_u32(data, p + 20),
                uncomp: rd_u32(data, p + 24),
                crc: rd_u32(data, p + 16),
                local: rd_u32(data, p + 42),
                method: rd_u16(data, p + 10),
            });
            p += 46 + nlen + elen + clen;
        }
        out
    }

    fn extract_by_name(data: &[u8], name: &[u8]) -> Vec<u8> {
        for entry in find_central(data) {
            if entry.name == name {
                let mut out = vec![
                    0u8;
                    if entry.method == METHOD_STORED {
                        entry.comp
                    } else {
                        entry.uncomp
                    } as usize
                ];
                assert!(extract_entry(
                    data,
                    entry.local,
                    entry.comp,
                    entry.uncomp,
                    entry.method,
                    entry.crc,
                    &mut out
                ));
                return out;
            }
        }
        panic!("entry not found");
    }

    #[test]
    fn crc32_known_vector() {
        assert_eq!(crc32(b"123456789"), 0xCBF4_3926);
        assert_eq!(crc32(b""), 0);
    }

    #[test]
    fn crc32_continue_matches_full_prefix() {
        let first = crc32(b"1234");
        assert_eq!(crc32_continue(b"56789", first), crc32(b"123456789"));
        assert_eq!(crc32_continue(b"123456789", 0), crc32(b"123456789"));
    }

    #[test]
    fn path_crc32_skips_separators() {
        assert_eq!(path_crc32(b"C:\\a/b\\c"), crc32(b"C:abc"));
        assert_eq!(
            path_crc32(br"levels\test\level.ltx"),
            crc32(b"levelstestlevel.ltx")
        );
    }

    #[test]
    fn sequential_archive_roundtrip() {
        let _guard = test_lock();
        let dir = TempDir::new("seq");
        let a = crate::fs::join_path(&dir.bytes(), b"a.txt");
        let b = crate::fs::join_path(&dir.bytes(), b"b.bin");
        crate::fs::write_file(&a, b"hello archive");
        crate::fs::write_file(&b, &[0u8, 1, 2, 3, 4, 5]);
        let files = vec![a, b];
        assert!(compress_files_sequential(
            &dir.bytes(),
            b"out.zst",
            &files,
            3
        ));
        let data = crate::fs::read_file(&crate::fs::join_path(&dir.bytes(), b"out.zst")).unwrap();
        assert_eq!(extract_by_name(&data, b"a.txt"), b"hello archive");
        assert_eq!(extract_by_name(&data, b"b.bin"), [0u8, 1, 2, 3, 4, 5]);
    }

    #[test]
    fn pack_zdb_multiframe_roundtrip() {
        let _guard = test_lock();
        let dir = TempDir::new("pack");
        let big = crate::fs::join_path(&dir.bytes(), b"big.bin");
        let mut payload = vec![0u8; CHUNK_SIZE + 12345];
        for (i, slot) in payload.iter_mut().enumerate() {
            *slot = (i % 251) as u8;
        }
        crate::fs::write_file(&big, &payload);
        let sub = crate::fs::join_path(&dir.bytes(), b"sub");
        assert!(crate::fs::create_directory(&sub));
        let small = crate::fs::join_path(&sub, b"small.txt");
        crate::fs::write_file(&small, b"nested member");

        let files = vec![big, small];
        assert!(pack_zdb(&dir.bytes(), b"pack.zdb", &files, &dir.bytes(), 3));
        let data = crate::fs::read_file(&crate::fs::join_path(&dir.bytes(), b"pack.zdb")).unwrap();
        assert_eq!(extract_by_name(&data, b"big.bin"), payload);
        assert_eq!(extract_by_name(&data, b"sub/small.txt"), b"nested member");
    }

    #[test]
    fn pack_zdb_tree_collects_nested_files() {
        let _guard = test_lock();
        let dir = TempDir::new("tree");
        let base = dir.bytes();
        let out = crate::fs::join_path(&base, b"out");
        assert!(crate::fs::create_directory(&out));
        let sub = crate::fs::join_path(&base, b"textures");
        assert!(crate::fs::create_directory(&sub));
        crate::fs::write_file(&crate::fs::join_path(&base, b"root.txt"), b"root");
        crate::fs::write_file(&crate::fs::join_path(&sub, b"nested.dds"), b"nested");

        assert!(pack_zdb_tree(&out, b"tree.zdb", &base, 3));
        let data = crate::fs::read_file(&crate::fs::join_path(&out, b"tree.zdb")).unwrap();
        assert_eq!(extract_by_name(&data, b"root.txt"), b"root");
        assert_eq!(extract_by_name(&data, b"textures/nested.dds"), b"nested");
    }

    #[test]
    fn pack_zdb_smart_partitions() {
        let _guard = test_lock();
        let dir = TempDir::new("smart");
        let base = dir.bytes();
        let out = crate::fs::join_path(&base, b"out");
        assert!(crate::fs::create_directory(&out));

        let l01 = crate::fs::join_path(&base, b"levels\\l01");
        let mp = crate::fs::join_path(&base, b"levels\\mp_l02");
        let cfg = crate::fs::join_path(&base, b"configs");
        let res = crate::fs::join_path(&base, b"resources");
        for d in [&l01, &mp, &cfg, &res] {
            assert!(crate::fs::create_directory(d));
        }
        crate::fs::write_file(&crate::fs::join_path(&l01, b"a.bin"), b"level");
        crate::fs::write_file(&crate::fs::join_path(&mp, b"b.bin"), b"mp");
        crate::fs::write_file(&crate::fs::join_path(&cfg, b"c.ltx"), b"config");
        crate::fs::write_file(&crate::fs::join_path(&res, b"d.bin"), b"resource");

        let (ok, results) = pack_zdb_smart(&base, &out, 2, 3);
        assert!(ok, "smart pack");
        assert_eq!(results.len(), 4);
        for result in &results {
            let folder_path = if result.folder.is_empty() {
                out.clone()
            } else {
                crate::fs::join_path(&out, &result.folder)
            };
            let path = crate::fs::join_path(&folder_path, &result.archive);
            assert!(crate::fs::file_size(&path) > 0);
            let data = crate::fs::read_file(&path).unwrap();
            assert!(!find_central(&data).is_empty());
        }
        let level_archive =
            crate::fs::read_file(&crate::fs::join_path(&out, b"levels\\l01.zdb")).unwrap();
        assert_eq!(
            extract_by_name(&level_archive, b"levels/l01/a.bin"),
            b"level"
        );
        let cfg_archive =
            crate::fs::read_file(&crate::fs::join_path(&out, b"configs_scripts.zdb")).unwrap();
        assert_eq!(extract_by_name(&cfg_archive, b"configs/c.ltx"), b"config");
    }
}
