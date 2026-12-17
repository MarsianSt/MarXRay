use crate::locator;
use crate::{ansi_to_os, os_to_ansi};
use std::time::{Duration, Instant};

const FL_BUILD_COPY: u32 = 1 << 1;
const FL_TARGET_FOLDER_ONLY: u32 = 1 << 5;
const FL_SCAN_APP_ROOT: u32 = 1 << 7;
const FL_NEED_EXISTS_CHECK: u32 = 1 << 8;

const STATUS_OK: u32 = 0;
const STATUS_CORRUPTED: u32 = 1;
const STATUS_READ_FAILED: u32 = 2;
const STATUS_PATH_FAILED: u32 = 3;

pub trait Host {
    fn insert_path(&self, alias: &[u8], state: usize, flags: u32) -> bool;
    fn set_ready(&self);
    fn log(&self, message: &[u8]);
    fn finish_logs(&self, logs_dir: &[u8], latest: &[u8], debug: &[u8], no_log: bool);
    fn set_path_root(&self, alias: &[u8], root: &[u8]) -> bool;
    fn rescan_path(&self, alias: &[u8]);
}

pub fn initialize<H: Host>(
    host: &H,
    flags: u32,
    target_folder: &[u8],
    fs_name: &[u8],
    default_fs_ltx: &[u8],
    app_path: &[u8],
    params: &[u8],
) -> u32 {
    let start = Instant::now();
    host.log(b"Initializing File System...");

    let m1 = unsafe { crate::alloc::xr_alloc_usage(std::ptr::null_mut(), std::ptr::null_mut()) };
    locator::reset();

    let need_exists_check = flags & FL_NEED_EXISTS_CHECK != 0;
    let build_copy = flags & FL_BUILD_COPY != 0;

    if flags & FL_SCAN_APP_ROOT != 0
        && !append_path(host, b"$app_root$", app_path, false, need_exists_check)
    {
        return STATUS_PATH_FAILED;
    }

    if flags & FL_TARGET_FOLDER_ONLY != 0 {
        if !append_path(
            host,
            b"$target_folder$",
            target_folder,
            true,
            need_exists_check,
        ) {
            return STATUS_PATH_FAILED;
        }
    } else {
        if !setup_fs_root(host, fs_name) {
            return STATUS_PATH_FAILED;
        }
        let status = setup_fs_ltx(host, fs_name, default_fs_ltx, build_copy, need_exists_check);
        if status != STATUS_OK {
            return status;
        }
    }

    let mut base_path = locator::path_value(b"$fs_root$", b"").unwrap_or_default();
    if base_path.is_empty() {
        base_path.extend_from_slice(target_folder);
    }
    base_path = ensure_trailing_separator(base_path);
    base_path.extend_from_slice(b"gamedata");
    host.log(format!("base_path: [{}]", String::from_utf8_lossy(&base_path)).as_bytes());

    locator::process_external_addons(b"$mod_dir$", &base_path, need_exists_check, |line| {
        host.log(line)
    });

    mount_zdb(host);

    let m2 = unsafe { crate::alloc::xr_alloc_usage(std::ptr::null_mut(), std::ptr::null_mut()) };
    host.log(
        format!(
            "FS: {} files cached, {}Kb memory used.",
            locator::count(),
            m2.saturating_sub(m1) / 1024
        )
        .as_bytes(),
    );

    host.set_ready();
    host.log(format!("Init FileSystem {:.6} sec", start.elapsed().as_secs_f64()).as_bytes());

    if let Some(overlay) = overlay_path(params) {
        apply_overlay(host, overlay);
    }

    let no_log = find_bytes(params, b"-nolog");
    let logs_dir = locator::path_value(b"$logs$", b"").unwrap_or_default();
    let (latest, debug) = log_paths(&logs_dir);
    host.finish_logs(&logs_dir, &latest, &debug, no_log);

    STATUS_OK
}

fn append_path<H: Host>(
    host: &H,
    alias: &[u8],
    root: &[u8],
    recursive: bool,
    need_exists_check: bool,
) -> bool {
    if root.is_empty() {
        return true;
    }
    let state = locator::create_fs_path_state(root, None, None, None, recursive, need_exists_check);
    if state.is_null() {
        return false;
    }
    host.insert_path(alias, state as usize, 0)
}

fn setup_fs_root<H: Host>(host: &H, fs_name: &[u8]) -> bool {
    let prefix = fs_name_prefix(fs_name);
    let root = full_path(&prefix);
    let state = crate::fs_path::create_state(Some(&root), Some(b""), Some(b""), Some(b""));
    if state.is_null() {
        return false;
    }
    host.insert_path(b"$fs_root$", state as usize, 0)
}

fn setup_fs_ltx<H: Host>(
    host: &H,
    fs_name: &[u8],
    default_fs_ltx: &[u8],
    build_copy: bool,
    need_exists_check: bool,
) -> u32 {
    let file_name = if fs_name.is_empty() {
        default_fs_ltx
    } else {
        fs_name
    };
    host.log(b"using fs-ltx");

    let Some(text) = read_with_retry(file_name) else {
        return STATUS_READ_FAILED;
    };
    let (entries, ok) = locator::parse_fs_ltx(&text, build_copy);
    if !ok {
        return STATUS_CORRUPTED;
    }

    for entry in entries {
        let state = locator::create_fs_path_state(
            &entry.root,
            if entry.has_add {
                Some(&entry.add)
            } else {
                None
            },
            if entry.has_def {
                Some(&entry.def)
            } else {
                None
            },
            if entry.has_capt {
                Some(&entry.capt)
            } else {
                None
            },
            entry.recurse,
            need_exists_check,
        );
        if state.is_null() {
            return STATUS_PATH_FAILED;
        }

        let mut flags = 0;
        if entry.recurse {
            flags |= 1;
        }
        if entry.notif {
            flags |= 2;
        }
        if !host.insert_path(&entry.id, state as usize, flags) {
            return STATUS_CORRUPTED;
        }
    }

    if crate::locator_paths::get_state(b"$app_data_root$").is_none() {
        return STATUS_CORRUPTED;
    }
    STATUS_OK
}

fn mount_zdb<H: Host>(host: &H) {
    let Some((zdb_dir, result)) = locator::mount_zdb_aliases(b"$arch_dir$", b"$game_data$") else {
        return;
    };
    if result.mounted == 0 {
        if result.archives == 0 {
            host.log(
                format!(
                    "VFS: no zdb archives in [{}]",
                    String::from_utf8_lossy(&zdb_dir)
                )
                .as_bytes(),
            );
        } else {
            host.log(
                format!(
                    "VFS: no zdb archives could be mounted from [{}]",
                    String::from_utf8_lossy(&zdb_dir)
                )
                .as_bytes(),
            );
        }
        return;
    }
    host.log(
        format!(
            "VFS: mounted {} zdb archive(s), {} virtual file(s) registered",
            result.mounted, result.registered
        )
        .as_bytes(),
    );
}

fn read_with_retry(file_name: &[u8]) -> Option<Vec<u8>> {
    if let Some(data) = crate::fs::read_file(file_name) {
        return Some(data);
    }
    std::thread::sleep(Duration::from_millis(1));
    crate::fs::read_file(file_name)
}

fn fs_name_prefix(fs_name: &[u8]) -> Vec<u8> {
    let end = fs_name
        .iter()
        .rposition(|&c| c == b'\\' || c == b'/')
        .map_or(0, |pos| pos + 1);
    fs_name[..end].to_vec()
}

fn full_path(prefix: &[u8]) -> Vec<u8> {
    let path = if prefix.is_empty() {
        std::env::current_dir().unwrap_or_default()
    } else {
        std::path::PathBuf::from(ansi_to_os(prefix))
    };
    let absolute = std::path::absolute(&path).unwrap_or(path);
    let mut bytes = os_to_ansi(absolute.as_os_str());
    if !bytes.is_empty() && bytes.last() != Some(&b'\\') && bytes.last() != Some(&b'/') {
        bytes.push(b'\\');
    }
    bytes
}

fn ensure_trailing_separator(mut value: Vec<u8>) -> Vec<u8> {
    if !value.is_empty() && value.last() != Some(&b'\\') && value.last() != Some(&b'/') {
        value.push(b'\\');
    }
    value
}

fn log_paths(logs_dir: &[u8]) -> (Vec<u8>, Vec<u8>) {
    let dir = ensure_trailing_separator(logs_dir.to_vec());
    if dir.is_empty() {
        return (b"latest.log".to_vec(), b"debug.log".to_vec());
    }
    let mut latest = dir.clone();
    latest.extend_from_slice(b"latest.log");
    let mut debug = dir;
    debug.extend_from_slice(b"debug.log");
    (latest, debug)
}

fn apply_overlay<H: Host>(host: &H, overlay: &[u8]) {
    host.set_path_root(b"$logs$", overlay);
    if host.set_path_root(b"$app_data_root$", overlay) {
        host.rescan_path(b"$app_data_root$");
    }
}

fn overlay_path(params: &[u8]) -> Option<&[u8]> {
    let position = params
        .windows(b"-overlaypath".len())
        .position(|window| window == b"-overlaypath")?;
    let mut rest = &params[position + b"-overlaypath".len()..];
    if let Some(stripped) = rest.strip_prefix(b" ") {
        rest = stripped;
    }
    let end = rest.iter().position(|&c| c == b' ').unwrap_or(rest.len());
    if end == 0 {
        None
    } else {
        Some(&rest[..end])
    }
}

fn find_bytes(haystack: &[u8], needle: &[u8]) -> bool {
    !needle.is_empty()
        && haystack
            .windows(needle.len())
            .any(|window| window == needle)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn fs_name_prefix_uses_directory_with_separator() {
        assert_eq!(
            fs_name_prefix(b"C:\\Games\\XRay\\fsgame.ltx"),
            b"C:\\Games\\XRay\\"
        );
        assert!(fs_name_prefix(b"fsgame.ltx").is_empty());
    }

    #[test]
    fn overlay_path_stops_at_space() {
        assert_eq!(
            overlay_path(b"-overlaypath C:\\Temp\\data next"),
            Some(&b"C:\\Temp\\data"[..])
        );
        assert!(overlay_path(b"-nolog").is_none());
    }

    #[derive(Default)]
    struct OverlayHost {
        roots: std::cell::RefCell<Vec<(Vec<u8>, Vec<u8>, bool)>>,
        rescans: std::cell::RefCell<Vec<Vec<u8>>>,
        appdata_exists: bool,
    }

    impl Host for OverlayHost {
        fn insert_path(&self, _alias: &[u8], _state: usize, _flags: u32) -> bool {
            false
        }

        fn set_ready(&self) {}

        fn log(&self, _message: &[u8]) {}

        fn finish_logs(&self, _logs_dir: &[u8], _latest: &[u8], _debug: &[u8], _no_log: bool) {}

        fn set_path_root(&self, alias: &[u8], root: &[u8]) -> bool {
            let exists = alias != b"$app_data_root$" || self.appdata_exists;
            self.roots
                .borrow_mut()
                .push((alias.to_vec(), root.to_vec(), exists));
            exists
        }

        fn rescan_path(&self, alias: &[u8]) {
            self.rescans.borrow_mut().push(alias.to_vec());
        }
    }

    #[test]
    fn overlay_updates_logs_and_rescans_appdata() {
        let host = OverlayHost {
            appdata_exists: true,
            ..Default::default()
        };
        apply_overlay(&host, b"C:\\Overlay");
        let roots = host.roots.borrow();
        assert_eq!(roots.len(), 2);
        assert_eq!(roots[0].0, b"$logs$");
        assert_eq!(roots[1].0, b"$app_data_root$");
        assert!(roots.iter().all(|(_, root, _)| root == b"C:\\Overlay"));
        assert_eq!(*host.rescans.borrow(), vec![b"$app_data_root$".to_vec()]);
    }

    #[test]
    fn overlay_skips_rescan_for_missing_appdata() {
        let host = OverlayHost::default();
        apply_overlay(&host, b"C:\\Overlay");
        assert_eq!(host.roots.borrow().len(), 2);
        assert!(host.rescans.borrow().is_empty());
    }

    #[test]
    fn log_paths_fall_back_to_working_directory_names() {
        assert_eq!(
            log_paths(b""),
            (b"latest.log".to_vec(), b"debug.log".to_vec())
        );
        assert_eq!(
            log_paths(b"C:\\logs"),
            (
                b"C:\\logs\\latest.log".to_vec(),
                b"C:\\logs\\debug.log".to_vec()
            )
        );
    }
}
