use crate::archive::{crc32, extract_entry};
use crate::fs;
use crate::threads::pool;
use crate::{ansi_to_os, os_to_ansi};
use std::collections::hash_map::DefaultHasher;
use std::collections::HashMap;
use std::hash::{Hash, Hasher};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
use std::sync::{Arc, Mutex, OnceLock, RwLock};

const EOCD_SIG: u32 = 0x0605_4b50;
const CD_SIG: u32 = 0x0201_4b50;
const METHOD_STORED: u16 = 0;
const CACHE_SHARDS: usize = 16;
const CACHE_CAP: usize = 1024 * 1024 * 1024;

#[derive(Clone, Copy)]
pub struct ZEntry {
    local_off: u32,
    comp_size: u32,
    uncomp_size: u32,
    crc: u32,
    method: u16,
}

impl ZEntry {
    fn out_size(&self) -> usize {
        if self.method == METHOD_STORED {
            self.comp_size as usize
        } else {
            self.uncomp_size as usize
        }
    }
}

struct Backing {
    #[cfg(windows)]
    _file: std::fs::File,
    #[cfg(windows)]
    map: std::os::windows::io::RawHandle,
    #[cfg(windows)]
    ptr: *const u8,
    #[cfg(windows)]
    len: usize,
    #[cfg(not(windows))]
    data: Vec<u8>,
}

unsafe impl Send for Backing {}
unsafe impl Sync for Backing {}

#[cfg(windows)]
use std::ffi::c_void;
#[cfg(windows)]
use std::os::windows::io::AsRawHandle;

#[cfg(windows)]
unsafe extern "system" {
    fn CreateFileMappingW(
        file: std::os::windows::io::RawHandle,
        attributes: *mut c_void,
        protect: u32,
        size_hi: u32,
        size_lo: u32,
        name: *const u16,
    ) -> std::os::windows::io::RawHandle;
    fn MapViewOfFile(
        mapping: std::os::windows::io::RawHandle,
        access: u32,
        offset_hi: u32,
        offset_lo: u32,
        bytes: usize,
    ) -> *mut c_void;
    fn UnmapViewOfFile(address: *const c_void) -> i32;
    fn CloseHandle(handle: std::os::windows::io::RawHandle) -> i32;
}

impl Backing {
    fn open(path: &Path) -> Option<Self> {
        #[cfg(windows)]
        {
            let file = std::fs::File::open(path).ok()?;
            let len = usize::try_from(file.metadata().ok()?.len()).ok()?;
            if len == 0 {
                return None;
            }
            let map = unsafe {
                CreateFileMappingW(
                    file.as_raw_handle(),
                    std::ptr::null_mut(),
                    0x02,
                    0,
                    0,
                    std::ptr::null(),
                )
            };
            if map.is_null() {
                return None;
            }
            let ptr = unsafe { MapViewOfFile(map, 0x0004, 0, 0, 0) } as *const u8;
            if ptr.is_null() {
                unsafe {
                    CloseHandle(map);
                }
                return None;
            }
            Some(Self {
                _file: file,
                map,
                ptr,
                len,
            })
        }
        #[cfg(not(windows))]
        {
            let data = std::fs::read(path).ok()?;
            if data.is_empty() {
                return None;
            }
            Some(Self { data })
        }
    }

    fn as_slice(&self) -> &[u8] {
        #[cfg(windows)]
        {
            unsafe { std::slice::from_raw_parts(self.ptr, self.len) }
        }
        #[cfg(not(windows))]
        {
            &self.data
        }
    }
}

#[cfg(windows)]
impl Drop for Backing {
    fn drop(&mut self) {
        unsafe {
            UnmapViewOfFile(self.ptr as *const c_void);
            CloseHandle(self.map);
        }
    }
}

fn rd_u16(data: &[u8], pos: usize) -> u16 {
    u16::from_le_bytes([data[pos], data[pos + 1]])
}

fn rd_u32(data: &[u8], pos: usize) -> u32 {
    u32::from_le_bytes([data[pos], data[pos + 1], data[pos + 2], data[pos + 3]])
}

fn parse_index(data: &[u8]) -> Option<HashMap<Vec<u8>, ZEntry>> {
    let size = data.len();
    if size < 22 {
        return None;
    }
    let start = size - 22;
    let limit = size.saturating_sub(22 + 0xFFFF);
    let mut eocd = 0usize;
    let mut found = false;
    let mut pos = start;
    loop {
        if rd_u32(data, pos) == EOCD_SIG {
            eocd = pos;
            found = true;
            break;
        }
        if pos == 0 || pos == limit {
            break;
        }
        pos -= 1;
    }
    if !found || eocd == 0 {
        return None;
    }
    let cd_size = rd_u32(data, eocd + 12) as u64;
    let cd_offset = rd_u32(data, eocd + 16) as u64;
    if cd_offset + cd_size > size as u64 {
        return None;
    }
    let mut index = HashMap::new();
    let mut p = cd_offset as usize;
    let end = (cd_offset + cd_size) as usize;
    while p + 46 <= end {
        if rd_u32(data, p) != CD_SIG {
            return None;
        }
        let method = rd_u16(data, p + 10);
        let crc = rd_u32(data, p + 16);
        let comp_size = rd_u32(data, p + 20);
        let uncomp_size = rd_u32(data, p + 24);
        let nlen = rd_u16(data, p + 28) as usize;
        let elen = rd_u16(data, p + 30) as usize;
        let clen = rd_u16(data, p + 32) as usize;
        let local_off = rd_u32(data, p + 42);
        if p + 46 + nlen > end {
            return None;
        }
        let name = &data[p + 46..p + 46 + nlen];
        p += 46 + nlen + elen + clen;
        if name.last() == Some(&b'/') {
            continue;
        }
        index.entry(vfs_key(name)).or_insert(ZEntry {
            local_off,
            comp_size,
            uncomp_size,
            crc,
            method,
        });
    }
    if index.is_empty() {
        None
    } else {
        Some(index)
    }
}

struct Archive {
    path: Vec<u8>,
    backing: Backing,
    index: HashMap<Vec<u8>, ZEntry>,
}

impl Archive {
    fn open(path: &[u8]) -> Option<Self> {
        let backing = Backing::open(Path::new(&ansi_to_os(path)))?;
        let index = parse_index(backing.as_slice())?;
        Some(Self {
            path: path.to_vec(),
            backing,
            index,
        })
    }

    fn extract(&self, entry: &ZEntry, out: &mut [u8]) -> bool {
        extract_entry(
            self.backing.as_slice(),
            entry.local_off,
            entry.comp_size,
            entry.uncomp_size,
            entry.method,
            entry.crc,
            out,
        )
    }
}

struct Rec {
    owner: u32,
    mtime: u32,
    entry: ZEntry,
}

struct Flat {
    owners: Vec<Arc<Archive>>,
    map: HashMap<Vec<u8>, Rec>,
}

impl Flat {
    fn find(&self, key: &[u8]) -> Option<&Rec> {
        self.map.get(key)
    }

    fn archive_of(&self, rec: &Rec) -> &Archive {
        &self.owners[rec.owner as usize]
    }
}

fn file_mtime(path: &[u8]) -> u32 {
    #[cfg(windows)]
    {
        use std::os::windows::fs::MetadataExt;
        match std::fs::metadata(Path::new(&ansi_to_os(path))) {
            Ok(meta) => (meta.last_write_time() / 10_000_000) as u32,
            Err(_) => 0,
        }
    }
    #[cfg(not(windows))]
    {
        match std::fs::metadata(Path::new(&ansi_to_os(path))) {
            Ok(meta) => match meta.modified() {
                Ok(time) => time
                    .duration_since(std::time::UNIX_EPOCH)
                    .map(|d| d.as_secs() as u32)
                    .unwrap_or(0),
                Err(_) => 0,
            },
            Err(_) => 0,
        }
    }
}

fn rebuild_flat(archives: &[Arc<Archive>]) -> Flat {
    let mut flat = Flat {
        owners: archives.to_vec(),
        map: HashMap::new(),
    };
    for (owner, archive) in archives.iter().enumerate() {
        let mtime = file_mtime(&archive.path);
        for (key, entry) in &archive.index {
            flat.map.entry(key.clone()).or_insert(Rec {
                owner: owner as u32,
                mtime,
                entry: *entry,
            });
        }
    }
    flat
}

struct Shard {
    map: Mutex<HashMap<Vec<u8>, Arc<Vec<u8>>>>,
}

struct State {
    data_root: Vec<u8>,
    virtual_root: Vec<u8>,
    archives: Vec<Arc<Archive>>,
    flat: Option<Arc<Flat>>,
    cache: Vec<Shard>,
}

impl State {
    fn new() -> Self {
        Self {
            data_root: Vec::new(),
            virtual_root: Vec::new(),
            archives: Vec::new(),
            flat: None,
            cache: (0..CACHE_SHARDS)
                .map(|_| Shard {
                    map: Mutex::new(HashMap::new()),
                })
                .collect(),
        }
    }
}

static CACHE_BYTES: AtomicUsize = AtomicUsize::new(0);

fn state() -> &'static RwLock<State> {
    static STATE: OnceLock<RwLock<State>> = OnceLock::new();
    STATE.get_or_init(|| RwLock::new(State::new()))
}

fn read_state() -> std::sync::RwLockReadGuard<'static, State> {
    state().read().unwrap_or_else(|e| e.into_inner())
}

fn write_state() -> std::sync::RwLockWriteGuard<'static, State> {
    state().write().unwrap_or_else(|e| e.into_inner())
}

fn normalize_path(path: &[u8]) -> Vec<u8> {
    let mut out = path.to_vec();
    for byte in &mut out {
        if *byte == b'\\' {
            *byte = b'/';
        } else {
            byte.make_ascii_lowercase();
        }
    }
    out
}

fn vfs_key(path: &[u8]) -> Vec<u8> {
    let mut key = normalize_path(path);
    if key.len() >= 2 && key[0] == b'.' && key[1] == b'/' {
        key.drain(0..2);
    }
    while key.last() == Some(&b'/') {
        key.pop();
    }
    if key.len() > 1 && key[0] == b'/' {
        key.remove(0);
    }
    key
}

fn vfs_resolve(vpath: &[u8], vroot: &[u8]) -> Vec<u8> {
    let mut path = normalize_path(vpath);
    if !vroot.is_empty() {
        let mut root = normalize_path(vroot);
        while root.last() == Some(&b'/') {
            root.pop();
        }
        if path.len() > root.len() && path.starts_with(&root) && path[root.len()] == b'/' {
            path.drain(0..root.len());
        }
    }
    if path.len() >= 2 && path[0] == b'.' && path[1] == b'/' {
        path.drain(0..2);
    }
    while path.first() == Some(&b'/') {
        path.remove(0);
    }
    while path.last() == Some(&b'/') {
        path.pop();
    }
    path
}

fn disk_path(root: &[u8], key: &[u8]) -> Vec<u8> {
    let mut path = PathBuf::from(ansi_to_os(root));
    for part in key.split(|&byte| byte == b'/') {
        if !part.is_empty() {
            path.push(ansi_to_os(part));
        }
    }
    os_to_ansi(path.as_os_str())
}

fn disk_regular(root: &[u8], key: &[u8]) -> Option<Vec<u8>> {
    if root.is_empty() {
        return None;
    }
    let path = disk_path(root, key);
    let meta = std::fs::metadata(Path::new(&ansi_to_os(&path))).ok()?;
    if meta.is_file() {
        Some(path)
    } else {
        None
    }
}

fn shard_index(key: &[u8]) -> usize {
    let mut hasher = DefaultHasher::new();
    key.hash(&mut hasher);
    (hasher.finish() as usize) % CACHE_SHARDS
}

fn cache_get(key: &[u8]) -> Option<Arc<Vec<u8>>> {
    let state = read_state();
    let shard = &state.cache[shard_index(key)];
    let map = shard.map.lock().unwrap_or_else(|e| e.into_inner());
    map.get(key).cloned()
}

fn cache_insert(key: &[u8], data: Vec<u8>) {
    let state = read_state();
    let shard = &state.cache[shard_index(key)];
    let mut map = shard.map.lock().unwrap_or_else(|e| e.into_inner());
    if !map.contains_key(key) {
        let size = data.len();
        map.insert(key.to_vec(), Arc::new(data));
        CACHE_BYTES.fetch_add(size, Ordering::Relaxed);
    }
}

fn snapshot() -> (Vec<u8>, Vec<u8>, Option<Arc<Flat>>) {
    let state = read_state();
    (
        state.data_root.clone(),
        state.virtual_root.clone(),
        state.flat.clone(),
    )
}

fn parallel_for<F>(count: usize, job: F)
where
    F: Fn(usize) + Send + Sync + 'static,
{
    if count <= 1 || pool::is_inside() || !pool::is_running() {
        for index in 0..count {
            job(index);
        }
        return;
    }
    let jobs = (pool::num_workers() as usize).clamp(1, count);
    let next = Arc::new(AtomicUsize::new(0));
    let done = Arc::new(AtomicUsize::new(0));
    let job = Arc::new(job);
    for _ in 0..jobs {
        let next = Arc::clone(&next);
        let done = Arc::clone(&done);
        let job = Arc::clone(&job);
        pool::submit(Box::new(move || {
            loop {
                let index = next.fetch_add(1, Ordering::AcqRel);
                if index >= count {
                    break;
                }
                job(index);
            }
            done.fetch_add(1, Ordering::AcqRel);
        }));
    }
    pool::wait_run(|| done.load(Ordering::Acquire) == jobs);
}

pub fn set_data_root(root: &[u8]) {
    write_state().data_root = root.to_vec();
}

pub fn clear_data_root() {
    write_state().data_root.clear();
}

pub fn mount(paths: &[Vec<u8>], virtual_root: &[u8]) -> usize {
    let count = paths.len();
    if count == 0 {
        return 0;
    }
    let paths = Arc::new(paths.to_vec());
    let ready = Arc::new(Mutex::new(vec![None::<Arc<Archive>>; count]));
    {
        let paths = Arc::clone(&paths);
        let ready = Arc::clone(&ready);
        parallel_for(count, move |index| {
            if let Some(archive) = Archive::open(&paths[index]) {
                ready.lock().unwrap_or_else(|e| e.into_inner())[index] = Some(Arc::new(archive));
            }
        });
    }

    let mut slots = ready.lock().unwrap_or_else(|e| e.into_inner());
    let mut state = write_state();
    state.virtual_root = virtual_root.to_vec();
    let mut mounted = 0usize;
    for archive in slots.drain(..).flatten() {
        state.archives.push(archive);
        mounted += 1;
    }
    if mounted > 0 {
        let flat = rebuild_flat(&state.archives);
        state.flat = Some(Arc::new(flat));
    }
    mounted
}

pub fn unmount() {
    let mut state = write_state();
    state.archives.clear();
    state.virtual_root.clear();
    state.flat = None;
    for shard in &state.cache {
        shard.map.lock().unwrap_or_else(|e| e.into_inner()).clear();
    }
    CACHE_BYTES.store(0, Ordering::Relaxed);
}

pub fn is_mounted() -> bool {
    !read_state().archives.is_empty()
}

pub fn mounted_count() -> usize {
    read_state().archives.len()
}

pub fn virtual_exists(vpath: &[u8]) -> bool {
    let (root, vroot, flat) = snapshot();
    let key = vfs_resolve(vpath, &vroot);
    if disk_regular(&root, &key).is_some() {
        return true;
    }
    flat.as_ref().and_then(|f| f.find(&key)).is_some()
}

pub fn virtual_file_size(vpath: &[u8]) -> u64 {
    let (root, vroot, flat) = snapshot();
    let key = vfs_resolve(vpath, &vroot);
    if let Some(path) = disk_regular(&root, &key) {
        if let Ok(meta) = std::fs::metadata(Path::new(&ansi_to_os(&path))) {
            return meta.len();
        }
    }
    flat.as_ref()
        .and_then(|f| f.find(&key))
        .map(|rec| rec.entry.uncomp_size as u64)
        .unwrap_or(0)
}

pub fn virtual_crc(vpath: &[u8]) -> u32 {
    let (root, vroot, flat) = snapshot();
    let key = vfs_resolve(vpath, &vroot);
    if let Some(path) = disk_regular(&root, &key) {
        return fs::read_file(&path).map(|data| crc32(&data)).unwrap_or(0);
    }
    flat.as_ref()
        .and_then(|f| f.find(&key))
        .map(|rec| rec.entry.crc)
        .unwrap_or(0)
}

pub fn read_virtual(vpath: &[u8]) -> Option<Vec<u8>> {
    let (root, vroot, flat) = snapshot();
    let key = vfs_resolve(vpath, &vroot);
    if let Some(path) = disk_regular(&root, &key) {
        return fs::read_file(&path);
    }
    let flat = flat?;
    let rec = flat.find(&key)?;
    if let Some(data) = cache_get(&key) {
        return Some((*data).clone());
    }
    let mut out = vec![0u8; rec.entry.out_size()];
    if flat.archive_of(rec).extract(&rec.entry, &mut out) {
        Some(out)
    } else {
        None
    }
}
pub fn prefetch(paths: &[Vec<u8>]) {
    let (root, vroot, flat) = snapshot();
    let Some(flat) = flat else {
        return;
    };
    if paths.is_empty() {
        return;
    }
    let cached = CACHE_BYTES.load(Ordering::Relaxed);
    let mut keys = Vec::new();
    let mut total = 0usize;
    for vpath in paths {
        let key = vfs_resolve(vpath, &vroot);
        if disk_regular(&root, &key).is_some() {
            continue;
        }
        let Some(rec) = flat.find(&key) else {
            continue;
        };
        let size = rec.entry.uncomp_size as usize;
        if cached + total + size > CACHE_CAP {
            continue;
        }
        total += size;
        keys.push(key);
    }
    if keys.is_empty() {
        return;
    }

    let entries: Vec<(Arc<Archive>, ZEntry)> = keys
        .iter()
        .map(|key| {
            let rec = flat.find(key).expect("vfs entry vanished");
            (Arc::clone(&flat.owners[rec.owner as usize]), rec.entry)
        })
        .collect();
    let entries = Arc::new(entries);
    let slots = Arc::new(Mutex::new(vec![None::<Vec<u8>>; keys.len()]));
    let all_ok = Arc::new(AtomicBool::new(true));
    {
        let slots = Arc::clone(&slots);
        let all_ok = Arc::clone(&all_ok);
        parallel_for(keys.len(), move |index| {
            let (archive, entry) = &entries[index];
            let mut out = vec![0u8; entry.out_size()];
            if archive.extract(entry, &mut out) {
                slots.lock().unwrap_or_else(|e| e.into_inner())[index] = Some(out);
            } else {
                all_ok.store(false, Ordering::Relaxed);
            }
        });
    }
    if !all_ok.load(Ordering::Relaxed) {
        return;
    }
    let mut slots = slots.lock().unwrap_or_else(|e| e.into_inner());
    for (index, key) in keys.iter().enumerate() {
        if let Some(data) = slots[index].take() {
            cache_insert(key, data);
        }
    }
}

pub fn read_many(paths: &[Vec<u8>]) -> (bool, Vec<Vec<u8>>) {
    let count = paths.len();
    if count == 0 {
        return (true, Vec::new());
    }
    let (root, vroot, flat) = snapshot();
    let keys: Vec<Vec<u8>> = paths.iter().map(|path| vfs_resolve(path, &vroot)).collect();
    let keys = Arc::new(keys);
    let flat = Arc::new(flat);
    let results = Arc::new(Mutex::new(vec![None::<Vec<u8>>; count]));
    let all_ok = Arc::new(AtomicBool::new(true));
    {
        let results = Arc::clone(&results);
        let all_ok = Arc::clone(&all_ok);
        let keys = Arc::clone(&keys);
        let flat = Arc::clone(&flat);
        parallel_for(count, move |index| {
            let key = &keys[index];
            let mut data = None;
            if let Some(path) = disk_regular(&root, key) {
                match fs::read_file(&path) {
                    Some(bytes) => data = Some(bytes),
                    None => all_ok.store(false, Ordering::Relaxed),
                }
            } else if let Some(hit) = cache_get(key) {
                data = Some((*hit).clone());
            } else if let Some(flat) = flat.as_ref() {
                if let Some(rec) = flat.find(key) {
                    let mut out = vec![0u8; rec.entry.out_size()];
                    if flat.archive_of(rec).extract(&rec.entry, &mut out) {
                        data = Some(out);
                    } else {
                        all_ok.store(false, Ordering::Relaxed);
                    }
                } else {
                    all_ok.store(false, Ordering::Relaxed);
                }
            } else {
                all_ok.store(false, Ordering::Relaxed);
            }
            if data.is_some() {
                results.lock().unwrap_or_else(|e| e.into_inner())[index] = data;
            }
        });
    }
    let mut results = results.lock().unwrap_or_else(|e| e.into_inner());
    (
        all_ok.load(Ordering::Relaxed),
        results
            .drain(..)
            .map(|item| item.unwrap_or_default())
            .collect(),
    )
}

pub fn archive_meta(key: &[u8]) -> Option<(u32, u32, u32)> {
    let state = read_state();
    let flat = state.flat.as_ref()?;
    let rec = flat.find(key)?;
    Some((rec.entry.uncomp_size, rec.entry.crc, rec.mtime))
}

pub fn list_archive_files() -> Vec<Vec<u8>> {
    let state = read_state();
    let mut keys = std::collections::BTreeSet::new();
    for archive in &state.archives {
        keys.extend(archive.index.keys().cloned());
    }
    keys.into_iter().collect()
}

pub fn list_last_archive_files() -> Vec<Vec<u8>> {
    let state = read_state();
    let Some(archive) = state.archives.last() else {
        return Vec::new();
    };
    let mut keys: Vec<Vec<u8>> = archive.index.keys().cloned().collect();
    keys.sort();
    keys
}

fn walk_disk(root: &[u8]) -> Vec<Vec<u8>> {
    let mut out = Vec::new();
    if root.is_empty() {
        return out;
    }
    let root_path = PathBuf::from(ansi_to_os(root));
    let mut stack = vec![root_path.clone()];
    while let Some(dir) = stack.pop() {
        let Ok(entries) = std::fs::read_dir(&dir) else {
            continue;
        };
        for entry in entries.flatten() {
            let path = entry.path();
            let Ok(file_type) = entry.file_type() else {
                continue;
            };
            if file_type.is_dir() {
                stack.push(path);
                continue;
            }
            let is_file = if file_type.is_symlink() {
                entry.metadata().map(|m| m.is_file()).unwrap_or(false)
            } else {
                file_type.is_file()
            };
            if !is_file {
                continue;
            }
            if let Ok(relative) = path.strip_prefix(&root_path) {
                out.push(vfs_key(&os_to_ansi(relative.as_os_str())));
            }
        }
    }
    out
}

pub fn list_disk_files() -> Vec<Vec<u8>> {
    let root = read_state().data_root.clone();
    walk_disk(&root)
}

pub fn list_virtual_files() -> Vec<Vec<u8>> {
    let mut keys: std::collections::BTreeSet<Vec<u8>> = std::collections::BTreeSet::new();
    let root = read_state().data_root.clone();
    keys.extend(walk_disk(&root));
    {
        let state = read_state();
        for archive in &state.archives {
            keys.extend(archive.index.keys().cloned());
        }
    }
    keys.into_iter().collect()
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::threads::test_lock;
    use std::path::PathBuf;

    struct TempDir(PathBuf);

    impl TempDir {
        fn new(tag: &str) -> Self {
            let mut path = std::env::temp_dir();
            path.push(format!(
                "xr_core_vfs_test_{}_{}_{}",
                tag,
                std::process::id(),
                std::time::SystemTime::now()
                    .duration_since(std::time::UNIX_EPOCH)
                    .unwrap()
                    .as_nanos()
            ));
            std::fs::create_dir_all(&path).unwrap();
            TempDir(path)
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

    fn reset() {
        unmount();
        clear_data_root();
    }

    fn make_zdb(dir: &TempDir) -> (Vec<u8>, Vec<u8>) {
        let base = dir.0.join("base");
        std::fs::create_dir_all(base.join("configs")).unwrap();
        std::fs::write(base.join("configs").join("a.ltx"), b"alpha").unwrap();
        std::fs::write(base.join("b.bin"), b"beta!").unwrap();
        let files = vec![
            os_to_ansi(base.join("configs").join("a.ltx").as_os_str()),
            os_to_ansi(base.join("b.bin").as_os_str()),
        ];
        let base_bytes = os_to_ansi(base.as_os_str());
        assert!(crate::archive::pack_zdb(
            &dir.bytes(),
            b"test.zdb",
            &files,
            &base_bytes,
            3
        ));
        (os_to_ansi(dir.0.join("test.zdb").as_os_str()), base_bytes)
    }

    #[test]
    fn normalization_semantics() {
        assert_eq!(normalize_path(b"A\\B\\C"), b"a/b/c");
        assert_eq!(vfs_key(b"./Dir/Sub/"), b"dir/sub");
        assert_eq!(vfs_key(b"/Root/File.txt"), b"root/file.txt");
        assert_eq!(vfs_key(b"/x"), b"x");
        assert_eq!(
            vfs_resolve(b"E:\\Game\\gamedata\\Configs\\A.ltx", b"E:\\Game\\gamedata"),
            b"configs/a.ltx"
        );
        assert_eq!(vfs_resolve(b"configs\\a.ltx", b""), b"configs/a.ltx");
    }

    #[test]
    fn mount_and_read() {
        let _lock = test_lock();
        reset();
        let dir = TempDir::new("mount");
        let (zdb, _base) = make_zdb(&dir);
        assert_eq!(mount(&[zdb], b""), 1);
        assert!(is_mounted());
        assert_eq!(mounted_count(), 1);
        assert!(virtual_exists(b"CONFIGS\\A.LTX"));
        assert_eq!(virtual_file_size(b"configs/a.ltx"), 5);
        assert_eq!(virtual_crc(b"configs/a.ltx"), crc32(b"alpha"));
        assert_eq!(read_virtual(b"configs/a.ltx").unwrap(), b"alpha");
        assert_eq!(read_virtual(b"b.bin").unwrap(), b"beta!");
        assert_eq!(
            list_archive_files(),
            vec![b"b.bin".to_vec(), b"configs/a.ltx".to_vec()]
        );
        let meta = archive_meta(b"configs/a.ltx").unwrap();
        assert_eq!(meta.0, 5);
        assert_eq!(meta.1, crc32(b"alpha"));
        assert!(meta.2 > 0);
        reset();
    }

    #[test]
    fn disk_override() {
        let _lock = test_lock();
        reset();
        let dir = TempDir::new("override");
        let (zdb, _base) = make_zdb(&dir);
        let data_root = dir.0.join("data");
        std::fs::create_dir_all(data_root.join("configs")).unwrap();
        std::fs::write(data_root.join("configs").join("a.ltx"), b"disk").unwrap();
        set_data_root(&os_to_ansi(data_root.as_os_str()));
        assert_eq!(mount(&[zdb], b""), 1);
        assert_eq!(read_virtual(b"configs/a.ltx").unwrap(), b"disk");
        assert_eq!(virtual_file_size(b"configs/a.ltx"), 4);
        assert_eq!(virtual_crc(b"configs/a.ltx"), crc32(b"disk"));
        assert_eq!(read_virtual(b"b.bin").unwrap(), b"beta!");
        assert_eq!(list_disk_files(), vec![b"configs/a.ltx".to_vec()]);
        reset();
    }

    #[test]
    fn read_many_mixed() {
        let _lock = test_lock();
        reset();
        let dir = TempDir::new("many");
        let (zdb, _base) = make_zdb(&dir);
        assert_eq!(mount(&[zdb], b""), 1);
        let (ok, results) = read_many(&[
            b"configs/a.ltx".to_vec(),
            b"missing.bin".to_vec(),
            b"b.bin".to_vec(),
        ]);
        assert!(!ok);
        assert_eq!(results[0], b"alpha");
        assert!(results[1].is_empty());
        assert_eq!(results[2], b"beta!");
        reset();
    }

    #[test]
    fn prefetch_then_read() {
        let _lock = test_lock();
        reset();
        let dir = TempDir::new("prefetch");
        let (zdb, _base) = make_zdb(&dir);
        assert_eq!(mount(&[zdb], b""), 1);
        prefetch(&[b"configs/a.ltx".to_vec(), b"b.bin".to_vec()]);
        assert_eq!(read_virtual(b"configs/a.ltx").unwrap(), b"alpha");
        assert_eq!(read_virtual(b"b.bin").unwrap(), b"beta!");
        reset();
    }

    #[test]
    fn multi_frame_roundtrip() {
        let _lock = test_lock();
        reset();
        let dir = TempDir::new("frames");
        let base = dir.0.join("base");
        std::fs::create_dir_all(&base).unwrap();
        let raw: Vec<u8> = (0..9 * 1024 * 1024 + 123)
            .map(|index| (index % 251) as u8)
            .collect();
        std::fs::write(base.join("big.bin"), &raw).unwrap();
        let files = vec![os_to_ansi(base.join("big.bin").as_os_str())];
        assert!(crate::archive::pack_zdb(
            &dir.bytes(),
            b"big.zdb",
            &files,
            &os_to_ansi(base.as_os_str()),
            3
        ));
        assert_eq!(
            mount(&[os_to_ansi(dir.0.join("big.zdb").as_os_str())], b""),
            1
        );
        let data = read_virtual(b"big.bin").unwrap();
        assert_eq!(data.len(), raw.len());
        assert_eq!(data, raw);
        reset();
    }

    #[test]
    fn unmount_clears_state() {
        let _lock = test_lock();
        reset();
        let dir = TempDir::new("unmount");
        let (zdb, _base) = make_zdb(&dir);
        assert_eq!(mount(&[zdb], b""), 1);
        unmount();
        assert!(!is_mounted());
        assert_eq!(mounted_count(), 0);
        assert!(!virtual_exists(b"configs/a.ltx"));
        assert!(read_virtual(b"configs/a.ltx").is_none());
        reset();
    }
}

