use crate::trims::{get_item, get_item_count};
use crate::{ansi_to_os, os_to_ansi};
use std::collections::BTreeMap;
use std::ffi::{CStr, CString};
use std::sync::{Mutex, MutexGuard, OnceLock};

pub use crate::fs::change_file_ext;

pub const VFS_DISK: u32 = 0xFFFF_FFFF;
pub const VFS_ZDB: u32 = 0xFFFF_FFFE;

pub const FS_LIST_FILES: u32 = 1 << 0;
pub const FS_LIST_FOLDERS: u32 = 1 << 1;
pub const FS_CLAMP_EXT: u32 = 1 << 2;
pub const FS_ROOT_ONLY: u32 = 1 << 3;

#[derive(Clone, Default)]
pub struct FsLtxEntry {
    pub id: Vec<u8>,
    pub root: Vec<u8>,
    pub add: Vec<u8>,
    pub def: Vec<u8>,
    pub capt: Vec<u8>,
    pub has_add: bool,
    pub has_def: bool,
    pub has_capt: bool,
    pub recurse: bool,
    pub notif: bool,
}

fn is_bool(value: &[u8]) -> bool {
    value == b"on" || value == b"yes" || value == b"true" || value == b"1"
}

pub fn parse_fs_ltx(text: &[u8], build_copy: bool) -> (Vec<FsLtxEntry>, bool) {
    let mut entries = Vec::new();
    for raw_line in text.split(|&byte| byte == b'\n') {
        let mut line = raw_line;
        if line.last() == Some(&b'\r') {
            line = &line[..line.len() - 1];
        }
        if line.is_empty() || line[0] == b';' {
            continue;
        }

        let id = get_item(line, 0, b'=', b"", true);
        if id.is_empty() {
            continue;
        }
        if !build_copy && id == b"$build_copy$" {
            continue;
        }

        let temp = get_item(line, 1, b'=', b"", true);
        let count = get_item_count(&temp, b'|') as i32;
        if count < 3 {
            return (entries, false);
        }

        let first = get_item(&temp, 0, b'|', b"", true);
        let second = get_item(&temp, 1, b'|', b"", true);
        let mut root = get_item(&temp, 2, b'|', b"", true);
        let mut add = get_item(&temp, 3, b'|', b"", true);
        let def = get_item(&temp, 4, b'|', b"", true);
        let capt = get_item(&temp, 5, b'|', b"", true);

        let mut id = id;
        id.make_ascii_lowercase();
        root.make_ascii_lowercase();
        if count >= 4 {
            add.make_ascii_lowercase();
        }

        entries.push(FsLtxEntry {
            id,
            root,
            add,
            def,
            capt,
            has_add: count >= 4,
            has_def: count >= 5,
            has_capt: count >= 6,
            recurse: is_bool(&first),
            notif: is_bool(&second),
        });
    }
    (entries, true)
}

#[derive(Clone, Default)]
pub struct FileRec {
    pub vfs: u32,
    pub crc: u32,
    pub ptr: u32,
    pub size_real: u32,
    pub size_compressed: u32,
    pub modif: u32,
    pub real_file_path: Vec<u8>,
}

#[derive(Clone)]
pub struct FileItem {
    pub name: Vec<u8>,
    pub size: u32,
    pub modif: u32,
    pub vfs: u32,
}

pub struct MountResult {
    pub archives: u32,
    pub mounted: u32,
    pub registered: u32,
}

struct State {
    files: BTreeMap<Vec<u8>, FileRec>,
}

fn state() -> &'static Mutex<State> {
    static STATE: OnceLock<Mutex<State>> = OnceLock::new();
    STATE.get_or_init(|| {
        Mutex::new(State {
            files: BTreeMap::new(),
        })
    })
}

fn lock_state() -> MutexGuard<'static, State> {
    state().lock().unwrap_or_else(|e| e.into_inner())
}

pub fn reset() {
    lock_state().files.clear();
}

pub fn count() -> usize {
    lock_state().files.len()
}

fn norm(name: &[u8]) -> Vec<u8> {
    name.to_ascii_lowercase()
}

pub fn contains(name: &[u8]) -> bool {
    lock_state().files.contains_key(&norm(name))
}

fn disk_override(key: &[u8]) -> Option<FileRec> {
    let meta = std::fs::metadata(std::path::Path::new(&ansi_to_os(key))).ok()?;
    if !meta.is_file() {
        return None;
    }
    Some(FileRec {
        vfs: VFS_DISK,
        crc: 0,
        ptr: 0,
        size_real: u32::try_from(meta.len()).unwrap_or(u32::MAX),
        size_compressed: 0,
        modif: 0,
        real_file_path: key.to_vec(),
    })
}

pub fn find(name: &[u8]) -> Option<FileRec> {
    let key = norm(name);
    let rec = lock_state().files.get(&key).cloned()?;
    if rec.vfs != VFS_DISK {
        if let Some(disk) = disk_override(&key) {
            return Some(disk);
        }
    }
    Some(rec)
}

pub fn remove(name: &[u8]) -> bool {
    lock_state().files.remove(&norm(name)).is_some()
}

fn split_drive_dir(path: &[u8]) -> (Vec<u8>, Vec<u8>) {
    let mut drive = Vec::new();
    let mut start = 0usize;
    if path.len() >= 2 && path[1] == b':' && path[0].is_ascii_alphabetic() {
        drive.extend_from_slice(&path[..2]);
        start = 2;
    }
    let mut last_sep = None;
    for (i, &c) in path.iter().enumerate().skip(start) {
        if c == b'\\' || c == b'/' {
            last_sep = Some(i);
        }
    }
    let dir = match last_sep {
        Some(pos) => path[start..=pos].to_vec(),
        None => Vec::new(),
    };
    (drive, dir)
}

#[allow(clippy::too_many_arguments)]
fn register_locked(
    files: &mut BTreeMap<Vec<u8>, FileRec>,
    name: &[u8],
    vfs: u32,
    crc: u32,
    ptr: u32,
    size_real: u32,
    size_compressed: u32,
    modif: u32,
    real_file_path: &[u8],
) {
    if name.is_empty() {
        return;
    }
    let mut key = name.to_ascii_lowercase();
    key.make_ascii_lowercase();
    let modif = modif & !3;

    if let Some(rec) = files.get_mut(&key) {
        rec.vfs = vfs;
        rec.crc = crc;
        rec.ptr = ptr;
        rec.size_real = size_real;
        rec.size_compressed = size_compressed;
        rec.modif = modif;
        rec.real_file_path = real_file_path.to_vec();
        return;
    }

    let rec = FileRec {
        vfs,
        crc,
        ptr,
        size_real,
        size_compressed,
        modif,
        real_file_path: real_file_path.to_vec(),
    };
    files.insert(key.clone(), rec);

    let mut temp = key;
    while !temp.is_empty() {
        let (drive, dir) = split_drive_dir(&temp);
        let mut ancestor = drive;
        ancestor.extend_from_slice(&dir);
        if !files.contains_key(&ancestor) {
            files.insert(
                ancestor.clone(),
                FileRec {
                    vfs: VFS_DISK,
                    modif: u32::MAX,
                    ..FileRec::default()
                },
            );
        }
        temp = dir;
        if !temp.is_empty() {
            temp.pop();
        }
    }
}

#[allow(clippy::too_many_arguments)]
pub fn register(
    name: &[u8],
    vfs: u32,
    crc: u32,
    ptr: u32,
    size_real: u32,
    size_compressed: u32,
    modif: u32,
    real_file_path: &[u8],
) {
    let mut st = lock_state();
    register_locked(
        &mut st.files,
        name,
        vfs,
        crc,
        ptr,
        size_real,
        size_compressed,
        modif,
        real_file_path,
    );
}

fn ignore_name(name: &[u8]) -> bool {
    name == b"Thumbs.db" || name == b".svn"
}

#[cfg(windows)]
fn is_hidden(meta: &std::fs::Metadata) -> bool {
    use std::os::windows::fs::MetadataExt;
    meta.file_attributes() & 0x2 != 0
}

#[cfg(not(windows))]
fn is_hidden(_meta: &std::fs::Metadata) -> bool {
    false
}

fn mtime_u32(meta: &std::fs::Metadata) -> u32 {
    meta.modified()
        .ok()
        .and_then(|t| t.duration_since(std::time::UNIX_EPOCH).ok())
        .map(|d| d.as_secs() as u32)
        .unwrap_or(0)
}

struct AddonCtx<'a> {
    base: &'a [u8],
    target: &'a [u8],
}

impl AddonCtx<'_> {
    fn enabled(&self) -> bool {
        !self.base.is_empty()
    }

    fn transform(&self, key: &[u8]) -> (Vec<u8>, Vec<u8>) {
        if !self.enabled() {
            return (key.to_vec(), Vec::new());
        }
        let real = key.to_vec();
        let rest = key.get(self.base.len()..).unwrap_or(&[]);
        let mut name = self.target.to_vec();
        name.extend_from_slice(rest);
        (name, real)
    }
}

struct ScanCtx<'a> {
    addon: AddonCtx<'a>,
    need_exists_check: bool,
}

fn register_scanned(
    files: &mut BTreeMap<Vec<u8>, FileRec>,
    key: &[u8],
    size: u32,
    mtime: u32,
    size_compressed: u32,
    ctx: &ScanCtx,
) {
    let (name, real) = ctx.addon.transform(key);
    register_locked(
        files,
        &name,
        VFS_DISK,
        0,
        0,
        size,
        size_compressed,
        mtime,
        &real,
    );
}

fn scan_dir_locked(
    files: &mut BTreeMap<Vec<u8>, FileRec>,
    dir: &[u8],
    no_recurse: bool,
    ctx: &ScanCtx,
) -> bool {
    if dir.is_empty() {
        return false;
    }
    let dir_os = ansi_to_os(dir);
    let entries = match std::fs::read_dir(&dir_os) {
        Ok(entries) => entries,
        Err(_) => return false,
    };

    let mut items: Vec<(Vec<u8>, bool, u32, u32)> = Vec::new();
    for entry in entries.flatten() {
        let name = os_to_ansi(&entry.file_name());
        if name.is_empty() || ignore_name(&name) {
            continue;
        }
        let meta = match entry.metadata() {
            Ok(meta) => meta,
            Err(_) => continue,
        };
        if is_hidden(&meta) {
            continue;
        }
        if ctx.need_exists_check {
            let mut full = dir.to_vec();
            full.extend_from_slice(&name);
            if std::fs::metadata(ansi_to_os(&full)).is_err() {
                continue;
            }
        }
        let is_dir = meta.is_dir();
        let size = if is_dir {
            0
        } else {
            u32::try_from(meta.len()).unwrap_or(u32::MAX)
        };
        items.push((name, is_dir, size, mtime_u32(&meta)));
    }
    items.sort_by(|a, b| a.0.cmp(&b.0));

    for (name, is_dir, size, mtime) in items {
        let mut full = dir.to_vec();
        full.extend_from_slice(&name);
        let key = full.to_ascii_lowercase();
        if is_dir {
            let mut dir_key = key;
            dir_key.push(b'\\');
            if no_recurse {
                register_scanned(files, &dir_key, 0, 0, u32::MAX, ctx);
            } else {
                register_scanned(files, &dir_key, size, mtime, size, ctx);
                scan_dir_locked(files, &dir_key, false, ctx);
            }
        } else {
            register_scanned(files, &key, size, mtime, size, ctx);
        }
    }

    register_locked(files, dir, VFS_DISK, 0, 0, 0, 0, 0, b"");
    true
}

#[allow(clippy::too_many_arguments)]
pub fn scan(
    dir: &[u8],
    no_recurse: bool,
    need_exists_check: bool,
    addon_base: &[u8],
    addon_target: &[u8],
) -> bool {
    let mut st = lock_state();
    let ctx = ScanCtx {
        addon: AddonCtx {
            base: addon_base,
            target: addon_target,
        },
        need_exists_check,
    };
    scan_dir_locked(&mut st.files, dir, no_recurse, &ctx)
}

fn split_masks(mask: &[u8]) -> Vec<Vec<u8>> {
    let mut out = Vec::new();
    for part in mask.split(|&c| c == b',') {
        let start = part
            .iter()
            .position(|c| !c.is_ascii_whitespace())
            .unwrap_or(part.len());
        let end = part
            .iter()
            .rposition(|c| !c.is_ascii_whitespace())
            .map(|i| i + 1)
            .unwrap_or(start);
        if end > start {
            out.push(part[start..end].to_vec());
        }
    }
    out
}

pub fn pattern_match(s: &[u8], mask: &[u8]) -> bool {
    let mut si = 0usize;
    let mut mi = 0usize;
    while si < s.len() && mi < mask.len() && mask[mi] != b'*' {
        if mask[mi] != s[si] && mask[mi] != b'?' {
            return false;
        }
        si += 1;
        mi += 1;
    }
    let mut star_mask = usize::MAX;
    let mut star_s = 0usize;
    loop {
        if si >= s.len() {
            while mi < mask.len() && mask[mi] == b'*' {
                mi += 1;
            }
            return mi >= mask.len();
        }
        if mi < mask.len() && mask[mi] == b'*' {
            mi += 1;
            if mi >= mask.len() {
                return true;
            }
            star_mask = mi;
            star_s = si + 1;
            continue;
        }
        if mi < mask.len() && (mask[mi] == s[si] || mask[mi] == b'?') {
            mi += 1;
            si += 1;
            continue;
        }
        if star_mask == usize::MAX {
            return false;
        }
        mi = star_mask;
        si = star_s;
        star_s += 1;
    }
}

pub const PATH_UPDATE_FOUND: u32 = 1;
pub const PATH_UPDATE_COPIED: u32 = 2;
pub const DEV_REFERENCE_SOUNDS: u32 = 1;
pub const DEV_REFERENCE_TEXTURES: u32 = 2;
pub const DEV_REFERENCE_MESHES: u32 = 4;

pub fn dev_flags(_params: &[u8]) -> u32 {
    0
}

pub const CORE_FLAG_BUILD_COPY: u32 = 1 << 1;
pub const CORE_FLAG_READY: u32 = 1 << 2;
pub const CORE_FLAG_EBUILD_COPY: u32 = 1 << 3;
pub const CORE_FLAG_CACHE_FILES: u32 = 1 << 6;
pub const CORE_FLAG_SCAN_APP_ROOT: u32 = 1 << 7;
pub const CORE_FLAG_DUMP_FILE_ACTIVITY: u32 = 1 << 9;

pub fn core_init_flags(
    params: &[u8],
    debug_build: bool,
    editor_build: bool,
    allow_file_activity: bool,
) -> u32 {
    let mut flags = CORE_FLAG_SCAN_APP_ROOT;
    if find_sub(params, b"-build").is_some() {
        flags |= CORE_FLAG_BUILD_COPY;
    }
    if find_sub(params, b"-ebuild").is_some() {
        flags |= CORE_FLAG_BUILD_COPY | CORE_FLAG_EBUILD_COPY;
    }
    if debug_build && !editor_build && find_sub(params, b"-cache").is_some() {
        flags |= CORE_FLAG_CACHE_FILES;
    }
    if !editor_build && allow_file_activity && find_sub(params, b"-file_activity").is_some() {
        flags |= CORE_FLAG_DUMP_FILE_ACTIVITY;
    }
    flags
}

#[no_mangle]
pub unsafe extern "C" fn xr_core_locator_flags(
    params: *const u8,
    debug_build: i32,
    editor_build: i32,
    allow_file_activity: i32,
) -> u32 {
    let params = if params.is_null() {
        &[][..]
    } else {
        std::ffi::CStr::from_ptr(params.cast()).to_bytes()
    };
    core_init_flags(
        params,
        debug_build != 0,
        editor_build != 0,
        allow_file_activity != 0,
    )
}

static PATH_COPY_LOCK: Mutex<()> = Mutex::new(());

fn copy_c_string(value: &[u8], out: &mut [u8]) {
    if out.is_empty() {
        return;
    }
    let count = value.len().min(out.len() - 1);
    out[..count].copy_from_slice(&value[..count]);
    out[count] = 0;
}

pub(crate) fn path_value(alias: &[u8], src: &[u8]) -> Option<Vec<u8>> {
    let value = crate::locator_paths::get_state(alias)?;
    unsafe { crate::fs_path::update_path_value(value, src) }
}

fn log_info(text: &[u8]) {
    crate::xr_log::push(crate::xr_log::LEVEL_INFO, b"Core", text);
}

struct ReferenceTarget {
    alias: &'static [u8],
    tag: &'static [u8],
    found_text: &'static [u8],
    alias_label: &'static [u8],
    done_folder: &'static [u8],
}

fn reference_target(initial: &[u8], dev_flags: u32) -> Option<ReferenceTarget> {
    if dev_flags & DEV_REFERENCE_SOUNDS != 0 && initial == b"$game_sounds$" {
        return Some(ReferenceTarget {
            alias: b"$game_sounds_reference$",
            tag: b"[NFSC]",
            found_text: b"Sound founded",
            alias_label: b"$game_sounds_reference$",
            done_folder: b"sounds",
        });
    }
    if dev_flags & DEV_REFERENCE_TEXTURES != 0 && initial == b"$game_textures$" {
        return Some(ReferenceTarget {
            alias: b"$game_textures_reference$",
            tag: b"[NFTC]",
            found_text: b"Texture founded",
            alias_label: b"$game_textures_reference$",
            done_folder: b"textures",
        });
    }
    if dev_flags & DEV_REFERENCE_MESHES != 0 && initial == b"$game_meshes$" {
        return Some(ReferenceTarget {
            alias: b"$game_meshes_reference$",
            tag: b"[NFMC]",
            found_text: b"Mesh founded",
            alias_label: b"$game_meshes_reference$",
            done_folder: b"meshes",
        });
    }
    None
}

fn copy_reference_file(initial: &[u8], src: &[u8], dest: &[u8], dev_flags: u32) -> bool {
    let Some(target) = reference_target(initial, dev_flags) else {
        return false;
    };

    let _guard = PATH_COPY_LOCK.lock().unwrap_or_else(|e| e.into_inner());
    if contains(dest) {
        return false;
    }

    let Some(reference) = path_value(target.alias, src) else {
        return false;
    };
    if !contains(&reference) {
        return false;
    }

    let mut message = Vec::with_capacity(
        target.tag.len() + target.found_text.len() + src.len() + target.alias_label.len() + 48,
    );
    message.extend_from_slice(target.tag);
    message.extend_from_slice(b": ");
    message.extend_from_slice(target.found_text);
    message.extend_from_slice(b": [");
    message.extend_from_slice(src);
    message.extend_from_slice(b"] in ");
    message.extend_from_slice(target.alias_label);
    message.extend_from_slice(b" folder. Copying begins...");
    log_info(&message);

    if !copy_file(&reference, dest) {
        return false;
    }

    let mut done = Vec::with_capacity(target.tag.len() + target.done_folder.len() + src.len() + 32);
    done.extend_from_slice(target.tag);
    done.extend_from_slice(b": Copy from reference ");
    done.extend_from_slice(target.done_folder);
    done.extend_from_slice(b" folder done: [");
    done.extend_from_slice(src);
    done.extend_from_slice(b"]");
    log_info(&done);
    true
}

pub fn resolve_write_path(initial: &[u8], name: &[u8]) -> Option<Vec<u8>> {
    if initial.is_empty() {
        Some(name.to_ascii_lowercase())
    } else {
        path_value(initial, name)
    }
}

fn resolve_update_path(initial: &[u8], src: &[u8], dev_flags: u32) -> Option<(Vec<u8>, bool)> {
    let dest = path_value(initial, src)?;
    let copied = dev_flags != 0 && copy_reference_file(initial, src, &dest, dev_flags);
    Some((dest, copied))
}

pub fn resolve_read_path(initial: &[u8], name: &[u8], dev_flags: u32) -> Option<(Vec<u8>, bool)> {
    if initial.is_empty() {
        Some((name.to_ascii_lowercase(), false))
    } else {
        resolve_update_path(initial, name, dev_flags)
    }
}

pub fn update_path(initial: &[u8], src: &[u8], dev_flags: u32, out: &mut [u8]) -> u32 {
    let Some((dest, copied)) = resolve_update_path(initial, src, dev_flags) else {
        copy_c_string(b"", out);
        return 0;
    };

    let mut status = PATH_UPDATE_FOUND;
    if copied {
        status |= PATH_UPDATE_COPIED;
    }
    copy_c_string(&dest, out);
    status
}

unsafe fn c_bytes<'a>(ptr: *const u8) -> &'a [u8] {
    if ptr.is_null() {
        &[]
    } else {
        CStr::from_ptr(ptr as *const std::os::raw::c_char).to_bytes()
    }
}

unsafe fn optional_c_bytes<'a>(ptr: *const u8) -> Option<&'a [u8]> {
    if ptr.is_null() {
        None
    } else {
        Some(c_bytes(ptr))
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_create_fs_path(
    root: *const u8,
    add: *const u8,
    def_ext: *const u8,
    filter_caption: *const u8,
    recurse: i32,
    need_exists_check: i32,
) -> *mut std::ffi::c_void {
    create_fs_path_state(
        c_bytes(root),
        optional_c_bytes(add),
        optional_c_bytes(def_ext),
        optional_c_bytes(filter_caption),
        recurse != 0,
        need_exists_check != 0,
    )
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_resolve_write_path(
    initial: *const u8,
    name: *const u8,
    out: *mut u8,
    capacity: usize,
) -> i32 {
    let mut empty = [];
    let out = if out.is_null() || capacity == 0 {
        &mut empty[..]
    } else {
        std::slice::from_raw_parts_mut(out, capacity)
    };
    match resolve_write_path(c_bytes(initial), c_bytes(name)) {
        Some(path) => {
            copy_c_string(&path, out);
            1
        }
        None => {
            copy_c_string(b"", out);
            0
        }
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_resolve_read_path(
    initial: *const u8,
    name: *const u8,
    dev_flags: u32,
    out: *mut u8,
    capacity: usize,
    out_copied: *mut u32,
) -> i32 {
    if !out_copied.is_null() {
        *out_copied = 0;
    }
    let mut empty = [];
    let out = if out.is_null() || capacity == 0 {
        &mut empty[..]
    } else {
        std::slice::from_raw_parts_mut(out, capacity)
    };
    match resolve_read_path(c_bytes(initial), c_bytes(name), dev_flags) {
        Some((path, copied)) => {
            copy_c_string(&path, out);
            if !out_copied.is_null() {
                *out_copied = u32::from(copied);
            }
            1
        }
        None => {
            copy_c_string(b"", out);
            0
        }
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_read_archive_alloc(
    name: *const u8,
    out_size: *mut u32,
) -> *mut u8 {
    if !out_size.is_null() {
        *out_size = 0;
    }
    let Some(data) = crate::vfs::read_virtual(c_bytes(name)) else {
        return std::ptr::null_mut();
    };
    let Ok(len) = u32::try_from(data.len()) else {
        return std::ptr::null_mut();
    };
    let memory = crate::alloc::xr_alloc_malloc(data.len().max(1)) as *mut u8;
    if memory.is_null() {
        return std::ptr::null_mut();
    }
    if !data.is_empty() {
        std::ptr::copy_nonoverlapping(data.as_ptr(), memory, data.len());
    }
    if !out_size.is_null() {
        *out_size = len;
    }
    memory
}

fn with_alias(path: &[u8], name: &[u8], dev_flags: u32) -> Option<Vec<u8>> {
    if path.is_empty() {
        Some(name.to_vec())
    } else {
        resolve_update_path(path, name, dev_flags).map(|(value, _)| value)
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_dir_delete_path(
    path: *const u8,
    name: *const u8,
    remove_files: i32,
    dev_flags: u32,
) -> i32 {
    let Some(full) = with_alias(c_bytes(path), c_bytes(name), dev_flags) else {
        return 0;
    };
    i32::from(dir_delete(&full, remove_files != 0))
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_file_delete_path(
    path: *const u8,
    name: *const u8,
    dev_flags: u32,
) -> i32 {
    let Some(full) = with_alias(c_bytes(path), c_bytes(name), dev_flags) else {
        return 0;
    };
    i32::from(file_delete(&full))
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_can_write_alias(path: *const u8, dev_flags: u32) -> i32 {
    let Some((full, _)) = resolve_read_path(c_bytes(path), b"", dev_flags) else {
        return 0;
    };
    i32::from(crate::fs::can_write_to_folder(&full))
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_commit_cached_file(
    fname: *const u8,
    size_real: u32,
    modif: u32,
) -> i32 {
    i32::from(commit_cached_file(c_bytes(fname), size_real, modif))
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_register_disk_file(name: *const u8) -> i32 {
    i32::from(register_disk_file(c_bytes(name)))
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_can_modify_path(
    path: *const u8,
    name: *const u8,
    dev_flags: u32,
) -> i32 {
    let Some((full, _)) = resolve_read_path(c_bytes(path), c_bytes(name), dev_flags) else {
        return 0;
    };
    i32::from(crate::fs::can_modify_file(&full))
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_update_path(
    initial: *const u8,
    src: *const u8,
    dev_flags: u32,
    out: *mut u8,
    capacity: usize,
) -> u32 {
    let initial = c_bytes(initial);
    let src = c_bytes(src);
    let mut empty = [];
    let out = if out.is_null() || capacity == 0 {
        &mut empty[..]
    } else {
        std::slice::from_raw_parts_mut(out, capacity)
    };
    update_path(initial, src, dev_flags, out)
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_pattern_match(s: *const u8, mask: *const u8) -> i32 {
    i32::from(pattern_match(c_bytes(s), c_bytes(mask)))
}

pub fn list(path: &[u8], flags: u32, mask: &[u8]) -> Vec<FileItem> {
    let path = norm(path);
    let st = lock_state();
    if !st.files.contains_key(&path) {
        return Vec::new();
    }

    let masks = split_masks(mask);
    let base_len = path.len();
    let mut out = Vec::new();
    for (key, rec) in st.files.range(path.clone()..) {
        if key.as_slice() == path.as_slice() {
            continue;
        }
        if !key.starts_with(&path) {
            break;
        }
        let rel = &key[base_len..];
        let is_dir = key.last() == Some(&b'\\');
        if is_dir {
            if flags & FS_LIST_FOLDERS == 0 {
                continue;
            }
            if flags & FS_ROOT_ONLY != 0 {
                let nested = rel
                    .iter()
                    .position(|&c| c == b'\\')
                    .map(|pos| pos != rel.len() - 1)
                    .unwrap_or(true);
                if nested {
                    continue;
                }
            }
            out.push(FileItem {
                name: rel.to_vec(),
                size: rec.size_real,
                modif: rec.modif,
                vfs: rec.vfs,
            });
        } else {
            if flags & FS_LIST_FILES == 0 {
                continue;
            }
            if flags & FS_ROOT_ONLY != 0 && rel.contains(&b'\\') {
                continue;
            }
            if !masks.is_empty() && !masks.iter().any(|m| pattern_match(rel, m)) {
                continue;
            }
            let name = if flags & FS_CLAMP_EXT != 0 {
                change_file_ext(rel, b"")
            } else {
                rel.to_vec()
            };
            out.push(FileItem {
                name,
                size: rec.size_real,
                modif: rec.modif,
                vfs: rec.vfs,
            });
        }
    }
    out
}

pub type LocatorListCallback = unsafe extern "C" fn(
    ctx: *mut std::ffi::c_void,
    name: *const u8,
    name_len: usize,
    size: u32,
    modif: u32,
    vfs: u32,
);

pub fn list_base(path: &[u8], dev_flags: u32) -> Vec<u8> {
    if crate::locator_paths::get_state(path).is_some() {
        resolve_update_path(path, b"", dev_flags)
            .map(|(value, _)| value)
            .unwrap_or_else(|| path.to_vec())
    } else {
        path.to_vec()
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_list_path(
    path: *const u8,
    flags: u32,
    mask: *const u8,
    dev_flags: u32,
    ctx: *mut std::ffi::c_void,
    callback: Option<LocatorListCallback>,
) -> i32 {
    let base = list_base(c_bytes(path), dev_flags);
    if !contains(&base) {
        return 0;
    }
    let Some(callback) = callback else {
        return 1;
    };
    for item in list(&base, flags, c_bytes(mask)) {
        callback(
            ctx,
            item.name.as_ptr(),
            item.name.len(),
            item.size,
            item.modif,
            item.vfs,
        );
    }
    1
}

pub fn file_length(name: &[u8]) -> i32 {
    match find(name) {
        Some(rec) => rec.size_real as i32,
        None => -1,
    }
}

pub fn file_age(name: &[u8]) -> u32 {
    match find(name) {
        Some(rec) => rec.modif,
        None => u32::MAX,
    }
}

#[allow(clippy::too_many_arguments)]
pub fn file_rename(src: &[u8], dest: &[u8], overwrite: bool) -> bool {
    let src_key = norm(src);
    let dest_key = norm(dest);
    let mut st = lock_state();
    if !st.files.contains_key(&src_key) {
        return false;
    }
    if st.files.contains_key(&dest_key) {
        if !overwrite {
            return false;
        }
        let _ = crate::fs::remove(&dest_key);
        st.files.remove(&dest_key);
    }
    let rec = match st.files.remove(&src_key) {
        Some(rec) => rec,
        None => return false,
    };
    st.files.insert(dest_key, rec);
    crate::fs::create_directory(
        std::path::Path::new(&ansi_to_os(dest))
            .parent()
            .map(|p| os_to_ansi(p.as_os_str()))
            .unwrap_or_default()
            .as_slice(),
    );
    crate::fs::rename(src, dest)
}

pub fn file_delete(name: &[u8]) -> bool {
    let key = norm(name);
    let mut st = lock_state();
    if st.files.remove(&key).is_none() {
        return false;
    }
    let _ = crate::fs::remove(&key);
    true
}

#[derive(Clone, Copy, Default)]
pub struct CacheSync {
    pub copied: bool,
    pub existed: bool,
    pub previous_modif: u32,
}

pub fn sync_cache_file(source: &[u8], cache: &[u8], size_real: u32, modif: u32) -> CacheSync {
    let modif = modif & !3;
    let key = norm(cache);
    let existing = lock_state()
        .files
        .get(&key)
        .map(|rec| (rec.size_real, rec.modif));
    let existed = existing.is_some();
    let previous_modif = existing.map_or(0, |(_, modif)| modif);
    let needs_copy = existing.map_or(true, |(size, cache_modif)| {
        size != size_real || cache_modif != modif
    });
    if !needs_copy {
        return CacheSync {
            copied: false,
            existed,
            previous_modif,
        };
    }
    let source_path = std::path::PathBuf::from(ansi_to_os(source));
    let cache_path = std::path::PathBuf::from(ansi_to_os(cache));
    if let Some(parent) = cache_path.parent() {
        let _ = std::fs::create_dir_all(parent);
    }
    if std::fs::copy(&source_path, &cache_path).is_err() {
        return CacheSync::default();
    }
    let _ = set_file_age(cache, modif);
    CacheSync {
        copied: true,
        existed,
        previous_modif,
    }
}

pub struct CachedFile {
    pub path: Vec<u8>,
    pub existed: bool,
    pub previous_modif: u32,
}

pub struct BuildCopyPlan {
    pub copy_name: Vec<u8>,
    pub extra1: Vec<u8>,
    pub extra2: Vec<u8>,
}

pub fn create_fs_path_state(
    root: &[u8],
    add: Option<&[u8]>,
    def_ext: Option<&[u8]>,
    filter_caption: Option<&[u8]>,
    recurse: bool,
    need_exists_check: bool,
) -> *mut std::ffi::c_void {
    let resolved_root = path_value(root, b"").unwrap_or_else(|| root.to_vec());
    let state = crate::fs_path::create_state(Some(&resolved_root), add, def_ext, filter_caption);
    if let Some(path) = unsafe { crate::fs_path::update_path_value(state, b"") } {
        scan(&path, !recurse, need_exists_check, b"", b"");
    }
    state
}

pub fn build_copy_plan(source_name: &[u8], extended: bool) -> Option<BuildCopyPlan> {
    let fs_root = path_value(b"$fs_root$", b"")?;
    let relative = source_name
        .strip_prefix(fs_root.as_slice())
        .unwrap_or(source_name);
    let copy_name = path_value(b"$build_copy$", relative)?;
    let mut plan = BuildCopyPlan {
        copy_name,
        extra1: Vec::new(),
        extra2: Vec::new(),
    };
    if !extended {
        return Some(plan);
    }
    let ext = plan
        .copy_name
        .iter()
        .rposition(|&c| c == b'.')
        .map_or(&[][..], |pos| &plan.copy_name[pos..]);
    if ext == b".dds" {
        let root = path_value(b"$game_textures$", b"")?;
        let src = source_name.strip_prefix(root.as_slice())?;
        let base = path_value(b"$textures$", src)?;
        plan.extra1 = change_file_ext(&base, b".tga");
        plan.extra2 = change_file_ext(&base, b".thm");
    } else if ext == b".ogg" {
        let root = path_value(b"$game_sounds$", b"")?;
        let src = source_name.strip_prefix(root.as_slice())?;
        let base = path_value(b"$sounds$", src)?;
        plan.extra1 = change_file_ext(&base, b".wav");
        plan.extra2 = change_file_ext(&base, b".thm");
    } else if ext == b".object" {
        plan.extra1 = change_file_ext(source_name, b".thm");
    }
    Some(plan)
}

pub fn check_cached_file(fname: &[u8], size_real: u32, modif: u32) -> Option<CachedFile> {
    if crate::locator_paths::path_count() <= 1 {
        return None;
    }
    let base = path_value(b"$server_root$", b"")?;
    if fname.len() <= base.len() {
        return None;
    }
    let base_len = if base.len() == 1 && base[0] == b'\\' {
        0
    } else {
        base.len()
    };
    if !fname.starts_with(&base[..base_len]) {
        return None;
    }
    let cache = path_value(b"$cache$", &fname[base_len..])?;
    let sync = sync_cache_file(fname, &cache, size_real, modif);
    if !sync.copied {
        return None;
    }
    Some(CachedFile {
        path: cache,
        existed: sync.existed,
        previous_modif: sync.previous_modif,
    })
}

fn read_file_record(rec: &FileRec, name: &[u8]) -> Option<Vec<u8>> {
    if rec.vfs == VFS_ZDB {
        return crate::vfs::read_virtual(name);
    }
    if rec.vfs != VFS_DISK {
        return None;
    }
    let path = if rec.real_file_path.is_empty() {
        name
    } else {
        &rec.real_file_path
    };
    crate::fs::read_file(path)
}

pub fn read_file(name: &[u8]) -> Option<Vec<u8>> {
    let rec = find(name)?;
    read_file_record(&rec, name)
}

pub fn commit_cached_file(fname: &[u8], size_real: u32, modif: u32) -> bool {
    let Some(cached) = check_cached_file(fname, size_real, modif) else {
        return false;
    };
    if cached.existed {
        let message = format!(
            "copy: db[{:X}],cache[{:X}] - '{}', ",
            modif,
            cached.previous_modif,
            String::from_utf8_lossy(fname)
        );
        log_info(message.as_bytes());
    }
    register(
        &cached.path,
        VFS_DISK,
        0,
        0,
        size_real,
        size_real,
        modif,
        b"",
    );
    true
}

pub fn register_disk_file(name: &[u8]) -> bool {
    let Ok(meta) = std::fs::metadata(ansi_to_os(name)) else {
        return false;
    };
    let Ok(size) = u32::try_from(meta.len()) else {
        return false;
    };
    register(name, VFS_DISK, 0, 0, size, size, mtime_u32(&meta), b"");
    true
}

pub fn copy_file(src: &[u8], dest: &[u8]) -> bool {
    let Some(rec) = find(src) else {
        return false;
    };
    let Some(data) = read_file_record(&rec, src) else {
        return false;
    };
    let dest_key = norm(dest);
    let dest_path = std::path::PathBuf::from(ansi_to_os(&dest_key));
    if let Some(parent) = dest_path.parent() {
        let _ = std::fs::create_dir_all(parent);
    }
    if !crate::fs::write_file(&dest_key, &data) {
        return false;
    }
    let modif = std::fs::metadata(&dest_path)
        .ok()
        .map(|meta| mtime_u32(&meta))
        .unwrap_or(rec.modif);
    let size = u32::try_from(data.len()).unwrap_or(u32::MAX);
    register(&dest_key, VFS_DISK, 0, 0, size, size, modif, b"");
    true
}

pub fn dir_delete(dir: &[u8], remove_files: bool) -> bool {
    let dir = norm(dir);
    let mut st = lock_state();
    if !st.files.contains_key(&dir) {
        return true;
    }
    let mut keys = Vec::new();
    for key in st.files.range(dir.clone()..).map(|(k, _)| k.clone()) {
        if !key.starts_with(&dir) {
            break;
        }
        keys.push(key);
    }
    if !remove_files {
        for key in &keys {
            if key.last() != Some(&b'\\') {
                return false;
            }
        }
    }
    let mut dirs = Vec::new();
    for key in keys {
        let is_dir = key.last() == Some(&b'\\');
        if is_dir {
            dirs.push(key.clone());
        } else {
            let _ = crate::fs::remove(&key);
            st.files.remove(&key);
        }
    }
    for key in dirs.iter().rev() {
        let _ = crate::fs::remove(key);
        st.files.remove(key);
    }
    true
}

pub fn rescan(dir: &[u8], recurse: bool, need_exists_check: bool) -> bool {
    {
        let dir_key = norm(dir);
        let mut st = lock_state();
        let keys: Vec<Vec<u8>> = st
            .files
            .range(dir_key.clone()..)
            .take_while(|(k, _)| k.starts_with(&dir_key))
            .filter(|(_, rec)| rec.vfs == VFS_DISK)
            .map(|(k, _)| k.clone())
            .collect();
        for key in keys {
            st.files.remove(&key);
        }
    }
    scan(dir, !recurse, need_exists_check, b"", b"")
}

pub fn set_file_age(name: &[u8], age: u32) -> bool {
    let path = ansi_to_os(name);
    #[cfg(windows)]
    let opened = {
        use std::os::windows::fs::OpenOptionsExt;
        std::fs::OpenOptions::new().access_mode(0x0100).open(&path)
    };
    #[cfg(not(windows))]
    let opened = std::fs::OpenOptions::new().write(true).open(&path);
    let file = match opened {
        Ok(file) => file,
        Err(_) => return false,
    };
    let time = std::time::UNIX_EPOCH + std::time::Duration::from_secs(u64::from(age));
    let times = std::fs::FileTimes::new()
        .set_accessed(time)
        .set_modified(time);
    let _ = file.set_times(times);
    drop(file);
    let key = norm(name);
    let mut st = lock_state();
    if let Some(rec) = st.files.get_mut(&key) {
        rec.modif = age;
    }
    true
}

pub fn auth_candidates(ignore: &[Vec<u8>], important: &[Vec<u8>]) -> Vec<Vec<u8>> {
    let st = lock_state();
    let mut out = Vec::new();
    for (name, rec) in &st.files {
        if ignore.iter().any(|pat| find_sub(name, pat).is_some()) {
            continue;
        }
        if rec.size_real != 0 && important.iter().any(|pat| find_sub(name, pat).is_some()) {
            out.push(name.clone());
        }
    }
    out
}

pub fn auth_file_crc(name: &[u8]) -> Option<u32> {
    let rec = find(name)?;
    let data = if rec.vfs == VFS_DISK {
        let path = if rec.real_file_path.is_empty() {
            name
        } else {
            rec.real_file_path.as_slice()
        };
        crate::fs::read_file(path)?
    } else {
        crate::vfs::read_virtual(name)?
    };
    Some(crate::archive::crc32(&data))
}

pub fn log_auth_file(name: &[u8], crc: u32) {
    let message = format!("auth {} = 0x{:08x}", String::from_utf8_lossy(name), crc);
    log_info(message.as_bytes());
}

pub fn log_auth_code(code: u64) {
    log_info(format!("auth_code = {code}").as_bytes());
}

pub fn auth_runtime<F>(
    settings: &[u8],
    ignore: &[Vec<u8>],
    important: &[Vec<u8>],
    mut read: F,
) -> u64
where
    F: FnMut(&[u8]) -> Option<u32>,
{
    let mut code = u64::from(crate::archive::crc32(settings));
    for name in auth_candidates(ignore, important) {
        match read(&name) {
            Some(crc) => code ^= u64::from(crc),
            None => break,
        }
    }
    code
}

fn split_nul(blob: &[u8]) -> Vec<Vec<u8>> {
    if blob.is_empty() {
        return Vec::new();
    }
    blob.split(|&byte| byte == 0)
        .map(|item| item.to_vec())
        .collect()
}

pub type AuthReadCallback = unsafe extern "C" fn(*const u8, *mut u32) -> i32;

#[no_mangle]
pub unsafe extern "C" fn xr_locator_auth_runtime(
    settings: *const u8,
    settings_size: usize,
    ignore: *const u8,
    ignore_size: usize,
    important: *const u8,
    important_size: usize,
    read: Option<AuthReadCallback>,
) -> u64 {
    let settings = if settings.is_null() {
        &[]
    } else {
        std::slice::from_raw_parts(settings, settings_size)
    };
    let ignore = if ignore.is_null() {
        &[]
    } else {
        std::slice::from_raw_parts(ignore, ignore_size)
    };
    let important = if important.is_null() {
        &[]
    } else {
        std::slice::from_raw_parts(important, important_size)
    };
    let Some(read) = read else {
        return 0;
    };
    auth_runtime(
        settings,
        &split_nul(ignore),
        &split_nul(important),
        |name| {
            let mut terminated = Vec::with_capacity(name.len() + 1);
            terminated.extend_from_slice(name);
            terminated.push(0);
            let mut crc = 0u32;
            if read(terminated.as_ptr(), &mut crc) != 0 {
                Some(crc)
            } else {
                None
            }
        },
    )
}

fn find_sub(haystack: &[u8], needle: &[u8]) -> Option<usize> {
    if needle.is_empty() {
        return Some(0);
    }
    if needle.len() > haystack.len() {
        return None;
    }
    haystack
        .windows(needle.len())
        .position(|window| window == needle)
}

fn collect_zdb(dir: &std::path::Path, out: &mut Vec<Vec<u8>>) {
    let entries = match std::fs::read_dir(dir) {
        Ok(entries) => entries,
        Err(_) => return,
    };
    for entry in entries.flatten() {
        let path = entry.path();
        let meta = match entry.metadata() {
            Ok(meta) => meta,
            Err(_) => continue,
        };
        if meta.is_dir() {
            collect_zdb(&path, out);
        } else {
            let name = entry.file_name();
            let name = os_to_ansi(&name);
            let ext = match name.iter().rposition(|&c| c == b'.') {
                Some(pos) => &name[pos..],
                None => continue,
            };
            if ext.eq_ignore_ascii_case(b".zdb") {
                out.push(os_to_ansi(path.as_os_str()));
            }
        }
    }
}

pub fn mount_zdb(zdb_dir: &[u8], game_data_root: &[u8], virtual_root: &[u8]) -> MountResult {
    let mut archives = Vec::new();
    collect_zdb(std::path::Path::new(&ansi_to_os(zdb_dir)), &mut archives);
    archives.sort();
    let total = archives.len() as u32;
    if archives.is_empty() {
        return MountResult {
            archives: 0,
            mounted: 0,
            registered: 0,
        };
    }

    crate::vfs::set_data_root(game_data_root);

    let mut vroot = virtual_root.to_vec();
    while vroot.last() == Some(&b'\\') || vroot.last() == Some(&b'/') {
        vroot.pop();
    }
    let mounted = crate::vfs::mount(&archives, &vroot) as u32;
    if mounted == 0 {
        return MountResult {
            archives: total,
            mounted: 0,
            registered: 0,
        };
    }

    let mut root = game_data_root.to_ascii_lowercase();
    if root.last() != Some(&b'\\') {
        root.push(b'\\');
    }

    let mut registered = 0u32;
    let names = crate::vfs::list_archive_files();
    let mut st = lock_state();
    for rel in names {
        let mut key = root.clone();
        key.extend_from_slice(&rel);
        for c in &mut key {
            if *c == b'/' {
                *c = b'\\';
            }
        }
        key.make_ascii_lowercase();
        if st.files.contains_key(&key) {
            continue;
        }
        let Some((size, crc, mtime)) = crate::vfs::archive_meta(&rel) else {
            continue;
        };
        register_locked(&mut st.files, &key, VFS_ZDB, crc, 0, size, size, mtime, b"");
        registered += 1;

        let mut cursor = key.len();
        while cursor > root.len() {
            let Some(pos) = key[..cursor].iter().rposition(|&c| c == b'\\') else {
                break;
            };
            let dir = &key[..=pos];
            if dir.len() <= root.len() {
                break;
            }
            if !st.files.contains_key(dir) {
                register_locked(&mut st.files, dir, VFS_ZDB, 0, 0, 0, 0, mtime & !3, b"");
            }
            cursor = pos;
        }
    }
    MountResult {
        archives: total,
        mounted,
        registered,
    }
}

fn ensure_trailing_separator(mut value: Vec<u8>) -> Vec<u8> {
    if !value.is_empty() && value.last() != Some(&b'\\') && value.last() != Some(&b'/') {
        value.push(b'\\');
    }
    value
}

pub fn process_addons<F>(
    mod_dir: &[u8],
    target_base: &[u8],
    need_exists_check: bool,
    mut log: F,
) -> u32
where
    F: FnMut(&[u8]),
{
    if mod_dir.is_empty() {
        return 0;
    }
    let mod_dir = ensure_trailing_separator(mod_dir.to_vec());
    let target = ensure_trailing_separator(target_base.to_vec());
    let folders = list(&mod_dir, FS_LIST_FOLDERS | FS_ROOT_ONLY, b"*.*");
    let mut processed = 0u32;
    for folder in folders {
        log(format!(
            "[AddonsMagager]: Found external addon: [{}], size: [{}]",
            String::from_utf8_lossy(&folder.name),
            folder.size
        )
        .as_bytes());
        let mut full_addon_path = mod_dir.clone();
        full_addon_path.extend_from_slice(&folder.name);
        let full_addon_path = ensure_trailing_separator(full_addon_path);
        log(format!(
            "full_addon_path: [{}]",
            String::from_utf8_lossy(&full_addon_path)
        )
        .as_bytes());
        scan(
            &full_addon_path,
            false,
            need_exists_check,
            &full_addon_path,
            &target,
        );
        processed += 1;
    }
    processed
}

pub fn process_external_addons<F>(
    mod_alias: &[u8],
    target_base: &[u8],
    need_exists_check: bool,
    log: F,
) -> u32
where
    F: FnMut(&[u8]),
{
    let Some(mod_dir) = path_value(mod_alias, b"") else {
        return 0;
    };
    process_addons(&mod_dir, target_base, need_exists_check, log)
}

pub type AddonLogCallback = unsafe extern "C" fn(*const u8);

unsafe fn call_addon_log(log: Option<AddonLogCallback>, line: &[u8]) {
    let Some(log) = log else {
        return;
    };
    let Ok(text) = CString::new(line) else {
        return;
    };
    log(text.as_ptr() as *const u8);
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_process_addons(
    mod_dir: *const u8,
    target_base: *const u8,
    need_exists_check: i32,
    log: Option<AddonLogCallback>,
) -> u32 {
    let mod_dir = c_bytes(mod_dir);
    let target_base = c_bytes(target_base);
    process_addons(mod_dir, target_base, need_exists_check != 0, |line| {
        call_addon_log(log, line)
    })
}

#[no_mangle]
pub unsafe extern "C" fn xr_locator_process_external_addons(
    mod_alias: *const u8,
    target_base: *const u8,
    need_exists_check: i32,
    log: Option<AddonLogCallback>,
) -> u32 {
    let mod_alias = c_bytes(mod_alias);
    let target_base = c_bytes(target_base);
    process_external_addons(mod_alias, target_base, need_exists_check != 0, |line| {
        call_addon_log(log, line)
    })
}

fn zdb_root_paths(arch_root: &[u8], data_root: &[u8]) -> (Vec<u8>, Vec<u8>, Vec<u8>) {
    let mut zdb_dir = arch_root.to_vec();
    zdb_dir.extend_from_slice(b"zdb\\");
    let mut vroot = data_root.to_ascii_lowercase();
    if vroot.last() == Some(&b'\\') || vroot.last() == Some(&b'/') {
        vroot.pop();
    }
    let mut game_data_root = data_root.to_ascii_lowercase();
    if game_data_root.last() != Some(&b'\\') && game_data_root.last() != Some(&b'/') {
        game_data_root.push(b'\\');
    }
    (zdb_dir, game_data_root, vroot)
}

pub fn mount_zdb_roots(arch_root: &[u8], data_root: &[u8]) -> (Vec<u8>, MountResult) {
    let (zdb_dir, game_data_root, vroot) = zdb_root_paths(arch_root, data_root);
    let result = mount_zdb(&zdb_dir, &game_data_root, &vroot);
    (zdb_dir, result)
}

pub fn mount_zdb_aliases(arch_alias: &[u8], data_alias: &[u8]) -> Option<(Vec<u8>, MountResult)> {
    let arch_root = path_value(arch_alias, b"")?;
    let data_root = path_value(data_alias, b"")?;
    Some(mount_zdb_roots(&arch_root, &data_root))
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::path::PathBuf;
    use std::sync::Mutex as TestMutex;
    use std::sync::OnceLock as TestOnce;

    fn test_lock() -> std::sync::MutexGuard<'static, ()> {
        static LOCK: TestOnce<TestMutex<()>> = TestOnce::new();
        LOCK.get_or_init(|| TestMutex::new(()))
            .lock()
            .unwrap_or_else(|e| e.into_inner())
    }

    fn temp_dir(tag: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!(
            "xr_locator_{}_{}_{}",
            tag,
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        std::fs::create_dir_all(&dir).unwrap();
        dir
    }

    fn ansi(path: &std::path::Path) -> Vec<u8> {
        os_to_ansi(path.as_os_str())
    }

    fn output_text(out: &[u8]) -> Vec<u8> {
        unsafe { CStr::from_ptr(out.as_ptr() as *const _).to_bytes().to_vec() }
    }

    fn test_path(alias: &[u8], root: &std::path::Path, add: &[u8]) -> *mut std::ffi::c_void {
        let alias = CString::new(alias).unwrap();
        let mut root_bytes = ansi(root);
        if root_bytes.last() != Some(&b'\\') {
            root_bytes.push(b'\\');
        }
        let root = CString::new(root_bytes).unwrap();
        let add = CString::new(add).unwrap();
        unsafe {
            let state = crate::fs_path::xr_fs_path_create(
                root.as_ptr() as *const u8,
                add.as_ptr() as *const u8,
                std::ptr::null(),
                std::ptr::null(),
            );
            assert_eq!(
                crate::locator_paths::xr_locator_path_insert(
                    alias.as_ptr() as *const u8,
                    1usize as *mut std::ffi::c_void,
                    state
                ),
                1
            );
            state
        }
    }

    fn destroy_test_paths(paths: &[*mut std::ffi::c_void]) {
        crate::locator_paths::xr_locator_path_reset();
        for path in paths {
            unsafe {
                crate::fs_path::xr_fs_path_destroy(*path);
            }
        }
    }

    #[test]
    fn pattern_match_basic() {
        assert!(pattern_match(b"level.ltx", b"*.ltx"));
        assert!(pattern_match(b"level.ltx", b"level.?tx"));
        assert!(!pattern_match(b"level.ltx", b"*.dds"));
        assert!(pattern_match(b"a.b.c", b"a*b*c"));
    }

    #[test]
    fn register_adds_ancestors() {
        let _g = test_lock();
        reset();
        register(b"E:\\root\\sub\\file.dat", VFS_DISK, 0, 0, 10, 10, 5, b"");
        assert!(contains(b"e:\\root\\sub\\file.dat"));
        assert!(contains(b"e:\\root\\sub\\"));
        assert!(contains(b"\\root\\"));
        assert_eq!(find(b"e:\\root\\sub\\").unwrap().modif, u32::MAX);
    }

    #[test]
    fn scan_and_list_filters() {
        let _g = test_lock();
        reset();
        let dir = temp_dir("scan");
        std::fs::create_dir_all(dir.join("sub")).unwrap();
        std::fs::write(dir.join("a.ltx"), b"aa").unwrap();
        std::fs::write(dir.join("b.dds"), b"bbb").unwrap();
        std::fs::write(dir.join("sub").join("c.ltx"), b"cccc").unwrap();

        let root = ansi(&dir);
        let mut root_slash = root.clone();
        root_slash.push(b'\\');
        assert!(scan(&root_slash, false, false, b"", b""));

        let names: Vec<Vec<u8>> = list(&root_slash, FS_LIST_FILES | FS_CLAMP_EXT, b"")
            .into_iter()
            .map(|i| i.name)
            .collect();
        assert!(names.contains(&b"a".to_vec()));
        assert!(names.contains(&b"b".to_vec()));

        let root_only: Vec<Vec<u8>> = list(&root_slash, FS_LIST_FILES | FS_ROOT_ONLY, b"*.ltx")
            .into_iter()
            .map(|i| i.name)
            .collect();
        assert_eq!(root_only, vec![b"a.ltx".to_vec()]);

        let folders: Vec<Vec<u8>> = list(&root_slash, FS_LIST_FOLDERS, b"")
            .into_iter()
            .map(|i| i.name)
            .collect();
        assert!(folders.contains(&b"sub\\".to_vec()));

        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn addon_scan_rewrites_names() {
        let _g = test_lock();
        reset();
        let dir = temp_dir("addon");
        let addon = dir.join("mods").join("demo");
        std::fs::create_dir_all(addon.join("configs")).unwrap();
        std::fs::write(addon.join("configs").join("x.ltx"), b"x").unwrap();

        let mut base = ansi(&addon);
        base.push(b'\\');
        let mut target = ansi(&dir.join("gamedata"));
        target.push(b'\\');

        assert!(scan(&base, false, false, &base, &target));
        let mut expected = target.clone();
        expected.extend_from_slice(b"configs\\x.ltx");
        assert!(contains(&expected));
        let rec = find(&expected).unwrap();
        assert_eq!(rec.real_file_path, {
            let mut p = base.to_ascii_lowercase();
            p.extend_from_slice(b"configs\\x.ltx");
            p
        });

        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn list_requires_exact_dir_entry() {
        let _g = test_lock();
        reset();
        register(b"e:\\a\\b.dat", VFS_DISK, 0, 0, 1, 1, 0, b"");
        let missing = list(b"e:\\a", FS_LIST_FILES, b"");
        assert!(missing.is_empty());
        let found = list(b"e:\\a\\", FS_LIST_FILES, b"");
        assert_eq!(found.len(), 1);
    }

    #[test]
    fn process_addons_scans_folders_into_target_root() {
        let _g = test_lock();
        reset();
        let dir = temp_dir("process_addons");
        let mods = dir.join("mods");
        let addon = mods.join("demo");
        std::fs::create_dir_all(addon.join("configs")).unwrap();
        std::fs::write(addon.join("configs").join("x.ltx"), b"x").unwrap();

        let mut mods_path = ansi(&mods);
        mods_path.push(b'\\');
        assert!(scan(&mods_path, false, false, b"", b""));

        let mut target = ansi(&dir.join("gamedata"));
        target.push(b'\\');
        let mut lines = Vec::new();
        let processed = process_addons(&mods_path, &target, false, |line| {
            lines.push(String::from_utf8_lossy(line).into_owned());
        });
        assert_eq!(processed, 1);
        assert!(lines.iter().any(|line| line.contains("demo\\")));
        assert!(lines.iter().any(|line| line.contains("full_addon_path")));

        let mut expected = target.clone();
        expected.extend_from_slice(b"configs\\x.ltx");
        assert!(contains(&expected));
        let rec = find(&expected).unwrap();
        let mut real = ansi(&addon);
        real.push(b'\\');
        real.extend_from_slice(b"configs\\x.ltx");
        assert_eq!(rec.real_file_path, real.to_ascii_lowercase());

        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn auth_file_crc_reads_registered_disk_file() {
        let _g = test_lock();
        reset();
        let dir = temp_dir("auth_file_crc");
        let file = dir.join("settings.bin");
        std::fs::write(&file, b"settings").unwrap();
        let name = ansi(&file);
        register(&name, VFS_DISK, 0, 0, 8, 8, 0, b"");
        assert_eq!(
            auth_file_crc(&name),
            Some(crate::archive::crc32(b"settings"))
        );
        assert!(auth_file_crc(b"missing.bin").is_none());
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn register_disk_file_updates_locator() {
        let _g = test_lock();
        reset();
        let dir = temp_dir("register_disk_file");
        let file = dir.join("new.bin");
        std::fs::write(&file, b"payload").unwrap();
        let name = ansi(&file);
        assert!(register_disk_file(&name));
        let rec = find(&name).unwrap();
        assert_eq!(rec.vfs, VFS_DISK);
        assert_eq!(rec.size_real, 7);
        assert!(!register_disk_file(b"missing.bin"));
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn reads_registered_file_payload() {
        let _g = test_lock();
        reset();
        let dir = temp_dir("read_file");
        let file = dir.join("include.ltx");
        std::fs::write(&file, b"[inc]\r\nvalue = 1\r\n").unwrap();
        let name = ansi(&file);
        assert!(register_disk_file(&name));
        assert_eq!(read_file(&name), std::fs::read(&file).ok());
        assert!(read_file(b"missing.ltx").is_none());
        reset();
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn list_path_resolves_alias_and_invokes_callback() {
        struct Context {
            names: Vec<Vec<u8>>,
        }

        unsafe extern "C" fn collect(
            ctx: *mut std::ffi::c_void,
            name: *const u8,
            len: usize,
            _size: u32,
            _modif: u32,
            _vfs: u32,
        ) {
            let context = &mut *(ctx as *mut Context);
            context
                .names
                .push(std::slice::from_raw_parts(name, len).to_vec());
        }

        let _g = test_lock();
        let _paths = crate::locator_paths::test_guard();
        reset();
        let dir = temp_dir("list_path_callback");
        std::fs::write(dir.join("a.ltx"), b"a").unwrap();
        std::fs::write(dir.join("b.dds"), b"b").unwrap();
        let state = test_path(b"$list_root$", &dir, b"");
        let mut root = ansi(&dir);
        root.push(b'\\');
        assert!(scan(&root, false, false, b"", b""));

        let alias = CString::new("$list_root$").unwrap();
        let mask = CString::new("*.ltx").unwrap();
        let mut context = Context { names: Vec::new() };
        let found = unsafe {
            xr_locator_list_path(
                alias.as_ptr() as *const u8,
                FS_LIST_FILES,
                mask.as_ptr() as *const u8,
                0,
                &mut context as *mut Context as *mut std::ffi::c_void,
                Some(collect),
            )
        };
        assert_eq!(found, 1);
        assert_eq!(context.names, vec![b"a.ltx".to_vec()]);

        destroy_test_paths(&[state]);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn auth_runtime_xors_important_file_crcs() {
        let _g = test_lock();
        reset();
        register(b"e:\\game\\a.dll", VFS_DISK, 0, 0, 10, 10, 0, b"");
        register(b"e:\\game\\b.tmp", VFS_DISK, 0, 0, 10, 10, 0, b"");
        register(b"e:\\game\\c.txt", VFS_DISK, 0, 0, 10, 10, 0, b"");

        let settings = b"settings";
        let mut seen = Vec::new();
        let code = auth_runtime(settings, &[b".tmp".to_vec()], &[b".dll".to_vec()], |name| {
            seen.push(name.to_vec());
            Some(0x1234_5678)
        });
        assert_eq!(seen, vec![b"e:\\game\\a.dll".to_vec()]);
        assert_eq!(
            code,
            u64::from(crate::archive::crc32(settings)) ^ 0x1234_5678
        );
    }

    #[test]
    fn zdb_roots_match_cpp_path_rules() {
        let (zdb, root, vroot) = zdb_root_paths(b"C:\\Game\\arch\\", b"C:\\Game\\GameData");
        assert_eq!(zdb, b"C:\\Game\\arch\\zdb\\");
        assert_eq!(root, b"c:\\game\\gamedata\\");
        assert_eq!(vroot, b"c:\\game\\gamedata");

        let (_, root, vroot) = zdb_root_paths(b"C:\\Game\\arch\\", b"C:\\Game\\GameData\\");
        assert_eq!(root, b"c:\\game\\gamedata\\");
        assert_eq!(vroot, b"c:\\game\\gamedata");
    }

    #[test]
    fn sync_cache_file_copies_only_when_stale() {
        let _g = test_lock();
        reset();
        let dir = temp_dir("cache_sync");
        let source = dir.join("source.bin");
        let cache = dir.join("cache.bin");
        std::fs::write(&source, b"old").unwrap();
        let source_name = ansi(&source);
        let cache_name = ansi(&cache);
        register(&cache_name, VFS_DISK, 0, 0, 3, 3, 10, b"");

        let unchanged = sync_cache_file(&source_name, &cache_name, 3, 10);
        assert!(!unchanged.copied);
        assert!(unchanged.existed);
        assert!(!cache.exists());

        std::fs::write(&source, b"new-data").unwrap();
        let copied = sync_cache_file(&source_name, &cache_name, 8, 20);
        assert!(copied.copied);
        assert!(copied.existed);
        assert_eq!(copied.previous_modif, 8);
        assert_eq!(std::fs::read(&cache).unwrap(), b"new-data");

        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn check_cached_file_copies_relative_to_server_root() {
        let _g = test_lock();
        let _paths = crate::locator_paths::test_guard();
        reset();
        let dir = temp_dir("check_cached_file");
        let server = dir.join("server");
        let cache = dir.join("cache");
        let source = server.join("sub").join("file.bin");
        std::fs::create_dir_all(source.parent().unwrap()).unwrap();
        std::fs::create_dir_all(&cache).unwrap();
        std::fs::write(&source, b"payload").unwrap();

        let server_path = test_path(b"$server_root$", &server, b"");
        let cache_path = test_path(b"$cache$", &cache, b"");
        let source_name = {
            let mut value = ansi(&source);
            value.make_ascii_lowercase();
            value
        };
        register(&source_name, VFS_DISK, 0, 0, 7, 7, 10, b"");

        let copied = check_cached_file(&source_name, 7, 10).unwrap();
        let expected = {
            let mut value = ansi(&cache.join("sub").join("file.bin"));
            value.make_ascii_lowercase();
            value
        };
        assert_eq!(copied.path, expected);
        assert!(!copied.existed);
        assert_eq!(
            std::fs::read(std::path::PathBuf::from(ansi_to_os(&expected))).unwrap(),
            b"payload"
        );

        register(&copied.path, VFS_DISK, 0, 0, 7, 7, 10, b"");
        assert!(check_cached_file(&source_name, 7, 10).is_none());

        std::fs::write(&source, b"new-payload").unwrap();
        let updated = check_cached_file(&source_name, 11, 20).unwrap();
        assert!(updated.existed);
        assert_eq!(updated.previous_modif, 8);
        assert_eq!(
            std::fs::read(std::path::PathBuf::from(ansi_to_os(&updated.path))).unwrap(),
            b"new-payload"
        );

        destroy_test_paths(&[server_path, cache_path]);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn copy_file_roundtrip_registers_destination() {
        let _g = test_lock();
        reset();
        let dir = temp_dir("copy_file");
        let source = dir.join("source.bin");
        let dest = dir.join("sub").join("dest.bin");
        std::fs::write(&source, b"payload").unwrap();
        let source_name = ansi(&source);
        let dest_name = ansi(&dest);
        register(&source_name, VFS_DISK, 0, 0, 7, 7, 30, b"");

        assert!(copy_file(&source_name, &dest_name));
        assert_eq!(std::fs::read(&dest).unwrap(), b"payload");
        let rec = find(&dest_name).unwrap();
        assert_eq!(rec.size_real, 7);
        assert_eq!(rec.real_file_path, Vec::<u8>::new());

        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn fs_ltx_parser_matches_record_layout() {
        let text = b"; comment\r\n\
$app_data_root$=true|false|$fs_root$|appdata\\| |\r\n\
$logs$=off|yes|$app_data_root$|logs\\|log|\r\n\
$build_copy$=true|false|$fs_root$|build\\\r\n";
        let (entries, ok) = parse_fs_ltx(text, false);
        assert!(ok);
        assert_eq!(entries.len(), 2);

        let root = &entries[0];
        assert_eq!(root.id, b"$app_data_root$");
        assert_eq!(root.root, b"$fs_root$");
        assert_eq!(root.add, b"appdata\\");
        assert!(root.recurse);
        assert!(!root.notif);
        assert!(root.has_add);
        assert!(root.has_def);
        assert!(!root.has_capt);
        assert!(root.def.is_empty());
        assert!(root.capt.is_empty());

        let logs = &entries[1];
        assert_eq!(logs.id, b"$logs$");
        assert_eq!(logs.add, b"logs\\");
        assert!(!logs.recurse);
        assert!(logs.notif);
        assert_eq!(logs.def, b"log");
        assert!(!logs.has_capt);
        assert!(logs.capt.is_empty());

        let (entries, ok) = parse_fs_ltx(text, true);
        assert!(ok);
        assert_eq!(entries.len(), 3);
        assert_eq!(entries[2].id, b"$build_copy$");
    }

    #[test]
    fn fs_ltx_parser_rejects_short_records() {
        let (_, ok) = parse_fs_ltx(b"$bad$=true|false\r\n", false);
        assert!(!ok);
    }

    #[test]
    fn resolve_write_path_uses_alias_or_lowercase_literal() {
        let _g = test_lock();
        let _paths = crate::locator_paths::test_guard();
        let dir = temp_dir("resolve_write_path");
        let root = dir.join("root");
        let root_path = test_path(b"$write_root$", &root, b"sub");

        let mut expected = ansi(&root);
        expected.push(b'\\');
        expected.extend_from_slice(b"sub\\file.txt");
        expected.make_ascii_lowercase();
        assert_eq!(
            resolve_write_path(b"$write_root$", b"File.TXT").unwrap(),
            expected
        );
        assert_eq!(resolve_write_path(b"", b"File.TXT").unwrap(), b"file.txt");
        assert!(resolve_write_path(b"$missing_write$", b"File.TXT").is_none());

        destroy_test_paths(&[root_path]);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn update_path_resolves_alias_and_reports_missing() {
        let _g = test_lock();
        let _paths = crate::locator_paths::test_guard();
        reset();
        let dir = temp_dir("update_path_alias");
        let path = test_path(b"$test_root$", &dir, b"data\\");

        let mut out = [0u8; 256];
        let status = update_path(b"$test_root$", b"Sub\\A.DDS", 0, &mut out);
        assert_eq!(status & PATH_UPDATE_FOUND, PATH_UPDATE_FOUND);
        assert_eq!(status & PATH_UPDATE_COPIED, 0);
        let text = output_text(&out);
        assert!(text.ends_with(b"\\data\\sub\\a.dds"));

        let (read_path, copied) = resolve_read_path(b"$test_root$", b"Sub\\A.DDS", 0).unwrap();
        assert!(read_path.ends_with(b"\\data\\sub\\a.dds"));
        assert!(!copied);
        let (literal, copied) = resolve_read_path(b"", b"Sub\\A.DDS", 0).unwrap();
        assert_eq!(literal, b"sub\\a.dds");
        assert!(!copied);
        assert!(resolve_read_path(b"$missing_root$", b"file.bin", 0).is_none());

        let missing = update_path(b"$missing_root$", b"file.bin", 0, &mut out);
        assert_eq!(missing, 0);
        assert!(output_text(&out).is_empty());

        destroy_test_paths(&[path]);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn create_fs_path_state_resolves_root_and_scans() {
        let _g = test_lock();
        let _paths = crate::locator_paths::test_guard();
        reset();
        let dir = temp_dir("create_fs_path");
        let root_dir = dir.join("root");
        let add_dir = root_dir.join("sub");
        std::fs::create_dir_all(&add_dir).unwrap();
        std::fs::write(add_dir.join("file.bin"), b"x").unwrap();

        let root_path = test_path(b"$root$", &root_dir, b"");
        let state = create_fs_path_state(b"$root$", Some(b"sub\\"), None, None, false, false);
        assert!(!state.is_null());
        let path = unsafe {
            CStr::from_ptr(crate::fs_path::xr_fs_path_get_path(state) as *const _)
                .to_bytes()
                .to_vec()
        };
        assert!(path.ends_with(b"\\sub\\"));
        let mut expected = path.clone();
        expected.extend_from_slice(b"file.bin");
        assert!(contains(&expected));

        unsafe { crate::fs_path::xr_fs_path_destroy(state) };
        destroy_test_paths(&[root_path]);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn build_copy_plan_resolves_roots_and_extras() {
        let _g = test_lock();
        let _paths = crate::locator_paths::test_guard();
        let dir = temp_dir("build_copy_plan");
        let fs_root = dir.join("game");
        let textures = dir.join("textures_cache");
        let game_textures = fs_root.join("gamedata").join("textures");
        let build = dir.join("build");

        let fs_path = test_path(b"$fs_root$", &fs_root, b"");
        let build_path = test_path(b"$build_copy$", &build, b"");
        let game_tex_path = test_path(b"$game_textures$", &game_textures, b"");
        let tex_path = test_path(b"$textures$", &textures, b"");

        let source = {
            let mut value = ansi(&game_textures.join("t.dds"));
            value.make_ascii_lowercase();
            value
        };
        let plan = build_copy_plan(&source, true).unwrap();
        let mut expected_copy = ansi(&build);
        expected_copy.push(b'\\');
        expected_copy.extend_from_slice(b"gamedata\\textures\\t.dds");
        expected_copy.make_ascii_lowercase();
        assert_eq!(plan.copy_name, expected_copy);

        let mut expected_tga = ansi(&textures);
        expected_tga.push(b'\\');
        expected_tga.extend_from_slice(b"t.tga");
        expected_tga.make_ascii_lowercase();
        assert_eq!(plan.extra1, expected_tga);
        let mut expected_thm = ansi(&textures);
        expected_thm.push(b'\\');
        expected_thm.extend_from_slice(b"t.thm");
        expected_thm.make_ascii_lowercase();
        assert_eq!(plan.extra2, expected_thm);

        let plain = build_copy_plan(&source, false).unwrap();
        assert!(plain.extra1.is_empty());
        assert!(plain.extra2.is_empty());

        destroy_test_paths(&[fs_path, build_path, game_tex_path, tex_path]);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn mount_zdb_aliases_resolves_registered_roots() {
        let _g = test_lock();
        let _paths = crate::locator_paths::test_guard();
        reset();
        let dir = temp_dir("mount_zdb_aliases");
        let arch = dir.join("arch");
        let data = dir.join("gamedata");
        std::fs::create_dir_all(&arch).unwrap();
        std::fs::create_dir_all(&data).unwrap();

        let arch_path = test_path(b"$arch_dir$", &arch, b"");
        let data_path = test_path(b"$game_data$", &data, b"");
        let (zdb_dir, result) = mount_zdb_aliases(b"$arch_dir$", b"$game_data$").unwrap();
        assert!(zdb_dir.ends_with(b"zdb\\"));
        assert_eq!(result.archives, 0);
        assert_eq!(result.mounted, 0);
        assert!(mount_zdb_aliases(b"$missing_arch$", b"$game_data$").is_none());

        destroy_test_paths(&[arch_path, data_path]);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn process_external_addons_resolves_mod_alias() {
        let _g = test_lock();
        let _paths = crate::locator_paths::test_guard();
        reset();
        let dir = temp_dir("external_addons");
        let mods = dir.join("mods");
        let addon = mods.join("demo");
        std::fs::create_dir_all(addon.join("configs")).unwrap();
        std::fs::write(addon.join("configs").join("x.ltx"), b"x").unwrap();

        let mut mods_path = ansi(&mods);
        mods_path.push(b'\\');
        assert!(scan(&mods_path, false, false, b"", b""));
        let mod_path = test_path(b"$mod_dir$", &mods, b"");
        let mut target = ansi(&dir.join("gamedata"));
        target.push(b'\\');

        let processed = process_external_addons(b"$mod_dir$", &target, false, |_| {});
        assert_eq!(processed, 1);
        let mut expected = target.clone();
        expected.extend_from_slice(b"configs\\x.ltx");
        assert!(contains(&expected));
        assert_eq!(
            process_external_addons(b"$missing_mod$", &target, false, |_| {}),
            0
        );

        destroy_test_paths(&[mod_path]);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn update_path_copies_reference_texture_once() {
        let _g = test_lock();
        let _paths = crate::locator_paths::test_guard();
        reset();
        let dir = temp_dir("update_path_reference");
        let reference_dir = dir.join("reference");
        let dest_dir = dir.join("gamedata");
        std::fs::create_dir_all(&reference_dir).unwrap();
        std::fs::create_dir_all(&dest_dir).unwrap();
        std::fs::write(reference_dir.join("tex.dds"), b"texture").unwrap();

        let reference_path = test_path(b"$game_textures_reference$", &reference_dir, b"");
        let dest_path = test_path(b"$game_textures$", &dest_dir, b"");

        let mut scan_root = ansi(&reference_dir);
        scan_root.push(b'\\');
        assert!(scan(&scan_root, false, false, b"", b""));

        let mut out = [0u8; 512];
        let status = update_path(
            b"$game_textures$",
            b"Tex.DDS",
            DEV_REFERENCE_TEXTURES,
            &mut out,
        );
        assert_eq!(status & PATH_UPDATE_FOUND, PATH_UPDATE_FOUND);
        assert_eq!(status & PATH_UPDATE_COPIED, PATH_UPDATE_COPIED);
        assert!(output_text(&out).ends_with(b"\\tex.dds"));
        assert_eq!(std::fs::read(dest_dir.join("tex.dds")).unwrap(), b"texture");

        let second = update_path(
            b"$game_textures$",
            b"Tex.DDS",
            DEV_REFERENCE_TEXTURES,
            &mut out,
        );
        assert_eq!(second & PATH_UPDATE_FOUND, PATH_UPDATE_FOUND);
        assert_eq!(second & PATH_UPDATE_COPIED, 0);

        destroy_test_paths(&[reference_path, dest_path]);
        let _ = std::fs::remove_dir_all(&dir);
    }
}

#[cfg(test)]
mod core_flags_tests {
    use super::*;

    #[test]
    fn core_init_flags_match_release_logic() {
        let flags = core_init_flags(b"game.exe -build", false, false, true);
        assert_eq!(flags, CORE_FLAG_SCAN_APP_ROOT | CORE_FLAG_BUILD_COPY);

        let flags = core_init_flags(b"game.exe -ebuild", false, false, true);
        assert_eq!(
            flags,
            CORE_FLAG_SCAN_APP_ROOT | CORE_FLAG_BUILD_COPY | CORE_FLAG_EBUILD_COPY
        );
    }

    #[test]
    fn core_init_flags_respect_build_capabilities() {
        let params = b" -cache -file_activity ";
        assert_eq!(
            core_init_flags(params, false, false, true),
            CORE_FLAG_SCAN_APP_ROOT | CORE_FLAG_DUMP_FILE_ACTIVITY
        );
        assert_eq!(
            core_init_flags(params, true, false, true),
            CORE_FLAG_SCAN_APP_ROOT | CORE_FLAG_CACHE_FILES | CORE_FLAG_DUMP_FILE_ACTIVITY
        );
        assert_eq!(
            core_init_flags(params, true, true, true),
            CORE_FLAG_SCAN_APP_ROOT
        );
        assert_eq!(
            core_init_flags(b" -file_activity ", false, false, false),
            CORE_FLAG_SCAN_APP_ROOT
        );
    }
}
