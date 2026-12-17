use crate::fs::{make_filter, split_path, update_path};
use crate::locator;
use std::ffi::c_void;

unsafe fn bytes<'a>(value: *const u8) -> &'a [u8] {
    if value.is_null() {
        return &[];
    }
    let mut len = 0usize;
    while *value.add(len) != 0 {
        len += 1;
    }
    std::slice::from_raw_parts(value, len)
}

fn copy_out(value: &[u8], dest: *mut u8, capacity: usize) {
    if dest.is_null() || capacity == 0 {
        return;
    }
    unsafe {
        let count = value.len().min(capacity - 1);
        std::ptr::copy_nonoverlapping(value.as_ptr(), dest, count);
        *dest.add(count) = 0;
    }
}

fn generate_name_with<F>(
    base_path: &[u8],
    base_name: Option<&[u8]>,
    def_ext: &[u8],
    mut exists: F,
) -> Vec<u8>
where
    F: FnMut(&[u8]) -> bool,
{
    let mut counter = 0u32;
    let mut name = Vec::new();
    if let Some(base_name) = base_name {
        name.extend_from_slice(base_path);
        name.extend_from_slice(base_name);
        name.extend_from_slice(def_ext);
    } else {
        name.extend_from_slice(base_path);
        name.extend_from_slice(format!("{:02}", counter).as_bytes());
        counter += 1;
        name.extend_from_slice(def_ext);
    }

    while exists(&name) {
        name.clear();
        name.extend_from_slice(base_path);
        if let Some(base_name) = base_name {
            name.extend_from_slice(base_name);
        }
        name.extend_from_slice(format!("{:02}", counter).as_bytes());
        counter += 1;
        name.extend_from_slice(def_ext);
    }
    name
}

#[no_mangle]
pub unsafe extern "C" fn xr_efs_generate_name(
    base_path: *const u8,
    base_name: *const u8,
    def_ext: *const u8,
    out: *mut u8,
    capacity: usize,
) -> usize {
    let base_path = bytes(base_path);
    let base_name = if base_name.is_null() {
        None
    } else {
        Some(bytes(base_name))
    };
    let def_ext = bytes(def_ext);
    let name = generate_name_with(base_path, base_name, def_ext, |candidate| {
        locator::contains(candidate)
    });
    copy_out(&name, out, capacity);
    name.len()
}

fn flatten_multiselect(data: &[u8]) -> Vec<u8> {
    let parts: Vec<&[u8]> = data
        .split(|byte| *byte == 0)
        .filter(|part| !part.is_empty())
        .collect();
    if parts.len() <= 1 {
        return parts.first().copied().unwrap_or_default().to_vec();
    }

    let directory = parts[0];
    let mut out = Vec::new();
    for (index, file) in parts[1..].iter().enumerate() {
        if index != 0 {
            out.push(b',');
        }
        out.extend_from_slice(directory);
        out.push(b'\\');
        out.extend_from_slice(file);
    }
    out
}

fn prepare_open_buffer(buffer: &[u8], base_path: &[u8]) -> Vec<u8> {
    if buffer.is_empty() || buffer.starts_with(b"\\\\") {
        return buffer.to_vec();
    }
    let (drive, _, _, _) = split_path(buffer);
    if drive.is_empty() {
        update_path(base_path, buffer)
    } else {
        buffer.to_vec()
    }
}

fn prepare_save_buffer(buffer: &[u8], base_path: &[u8]) -> Vec<u8> {
    if buffer.is_empty() || buffer.starts_with(b"\\\\") {
        return buffer.to_vec();
    }
    let (drive, _, _, _) = split_path(buffer);
    if drive.is_empty() {
        update_path(base_path, buffer)
    } else {
        buffer.to_vec()
    }
}

#[cfg(windows)]
#[repr(C)]
struct OpenFileNameA {
    struct_size: u32,
    owner: *mut c_void,
    instance: *mut c_void,
    filter: *const u8,
    custom_filter: *mut u8,
    max_custom_filter: u32,
    filter_index: u32,
    file: *mut u8,
    max_file: u32,
    file_title: *mut u8,
    max_file_title: u32,
    initial_dir: *const u8,
    title: *const u8,
    flags: u32,
    file_offset: u16,
    file_extension: u16,
    def_ext: *const u8,
    custom_data: isize,
    hook: *mut c_void,
    template_name: *const u8,
    reserved: *mut c_void,
    reserved_value: u32,
    flags_ex: u32,
}

#[cfg(windows)]
#[link(name = "comdlg32")]
unsafe extern "system" {
    fn GetOpenFileNameA(ofn: *mut OpenFileNameA) -> i32;
    fn GetSaveFileNameA(ofn: *mut OpenFileNameA) -> i32;
    fn CommDlgExtendedError() -> u32;
    fn GetForegroundWindow() -> *mut c_void;
}

const OFN_OVERWRITEPROMPT: u32 = 0x0000_0002;
const OFN_HIDEREADONLY: u32 = 0x0000_0004;
const OFN_NOCHANGEDIR: u32 = 0x0000_0008;
const OFN_ALLOWMULTISELECT: u32 = 0x0000_0200;
const OFN_PATHMUSTEXIST: u32 = 0x0000_0800;
const OFN_FILEMUSTEXIST: u32 = 0x0000_1000;
const OFN_EXPLORER: u32 = 0x0008_0000;
const OFN_EX_NOPLACESBAR: u32 = 0x0000_0001;

#[cfg(windows)]
unsafe fn dialog(
    buffer: *mut u8,
    capacity: usize,
    multi: bool,
    save: bool,
    offset: *const u8,
    filter_caption: *const u8,
    def_ext: *const u8,
    base_path: *const u8,
    start_filter: i32,
) -> i32 {
    if buffer.is_null() || capacity == 0 {
        return 0;
    }
    let current = {
        let mut size = 0usize;
        while size < capacity && *buffer.add(size) != 0 {
            size += 1;
        }
        std::slice::from_raw_parts(buffer, size).to_vec()
    };
    let base_path = bytes(base_path);
    let prepared = if save {
        prepare_save_buffer(&current, base_path)
    } else {
        prepare_open_buffer(&current, base_path)
    };

    let mut file = vec![0u8; capacity];
    let copied = prepared.len().min(capacity - 1);
    std::ptr::copy_nonoverlapping(prepared.as_ptr(), file.as_mut_ptr(), copied);
    file[copied] = 0;

    let offset = bytes(offset);
    let initial_dir = if offset.is_empty() { base_path } else { offset };
    let initial_dir = if initial_dir.is_empty() {
        None
    } else {
        Some(initial_dir.to_vec())
    };
    let def_ext_value = bytes(def_ext);
    let def_ext_value = if def_ext_value.is_empty() {
        None
    } else {
        Some(def_ext_value.to_vec())
    };
    let caption = bytes(filter_caption);
    let filter = make_filter(caption, def_ext_value.as_deref());
    let mut ofn = OpenFileNameA {
        struct_size: std::mem::size_of::<OpenFileNameA>() as u32,
        owner: GetForegroundWindow(),
        instance: std::ptr::null_mut(),
        filter: filter.as_ptr(),
        custom_filter: std::ptr::null_mut(),
        max_custom_filter: 0,
        filter_index: (start_filter + 2).max(1) as u32,
        file: file.as_mut_ptr(),
        max_file: capacity as u32,
        file_title: std::ptr::null_mut(),
        max_file_title: 0,
        initial_dir: initial_dir
            .as_ref()
            .map_or(std::ptr::null(), |value| value.as_ptr()),
        title: if save {
            b"Save a File\0".as_ptr()
        } else {
            b"Open a File\0".as_ptr()
        },
        flags: if save {
            OFN_HIDEREADONLY | OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR
        } else {
            OFN_PATHMUSTEXIST
                | OFN_FILEMUSTEXIST
                | OFN_HIDEREADONLY
                | OFN_NOCHANGEDIR
                | if multi {
                    OFN_ALLOWMULTISELECT | OFN_EXPLORER
                } else {
                    0
                }
        },
        file_offset: 0,
        file_extension: 0,
        def_ext: def_ext_value
            .as_ref()
            .map_or(std::ptr::null(), |value| value.as_ptr()),
        custom_data: 0,
        hook: std::ptr::null_mut(),
        template_name: std::ptr::null(),
        reserved: std::ptr::null_mut(),
        reserved_value: 0,
        flags_ex: OFN_EX_NOPLACESBAR,
    };

    let accepted = if save {
        GetSaveFileNameA(&mut ofn) != 0
    } else {
        GetOpenFileNameA(&mut ofn) != 0
    };
    if !accepted {
        let _ = CommDlgExtendedError();
        return 0;
    }

    let mut result = if multi {
        flatten_multiselect(&file)
    } else {
        let mut size = 0usize;
        while size < capacity && file[size] != 0 {
            size += 1;
        }
        file[..size].to_vec()
    };
    result.make_ascii_lowercase();
    copy_out(&result, buffer, capacity);
    1
}

fn backup_name(name: &[u8]) -> Vec<u8> {
    match name.iter().rposition(|byte| *byte == b'.') {
        Some(pos) => {
            let mut out = name[..pos].to_vec();
            out.extend_from_slice(b".~");
            out.extend_from_slice(&name[pos + 1..]);
            out
        }
        None => {
            let mut out = name.to_vec();
            out.extend_from_slice(b".~");
            out
        }
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_efs_backup_name(
    name: *const u8,
    out: *mut u8,
    capacity: usize,
) -> usize {
    let result = backup_name(bytes(name));
    copy_out(&result, out, capacity);
    result.len()
}
#[no_mangle]
pub unsafe extern "C" fn xr_efs_open_name(
    buffer: *mut u8,
    capacity: usize,
    multi: i32,
    offset: *const u8,
    filter_caption: *const u8,
    def_ext: *const u8,
    base_path: *const u8,
    start_filter: i32,
) -> i32 {
    #[cfg(windows)]
    {
        dialog(
            buffer,
            capacity,
            multi != 0,
            false,
            offset,
            filter_caption,
            def_ext,
            base_path,
            start_filter,
        )
    }
    #[cfg(not(windows))]
    {
        let _ = (
            buffer,
            capacity,
            multi,
            offset,
            filter_caption,
            def_ext,
            base_path,
            start_filter,
        );
        0
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_efs_save_name(
    buffer: *mut u8,
    capacity: usize,
    offset: *const u8,
    filter_caption: *const u8,
    def_ext: *const u8,
    base_path: *const u8,
    start_filter: i32,
) -> i32 {
    #[cfg(windows)]
    {
        dialog(
            buffer,
            capacity,
            false,
            true,
            offset,
            filter_caption,
            def_ext,
            base_path,
            start_filter,
        )
    }
    #[cfg(not(windows))]
    {
        let _ = (
            buffer,
            capacity,
            offset,
            filter_caption,
            def_ext,
            base_path,
            start_filter,
        );
        0
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn generates_numbered_name() {
        let name = generate_name_with(b"C:\\tmp\\", None, b".dds", |candidate| {
            candidate == b"C:\\tmp\\00.dds"
        });
        assert_eq!(name, b"C:\\tmp\\01.dds");
    }

    #[test]
    fn generates_base_name_suffix() {
        let name = generate_name_with(b"C:\\tmp\\", Some(b"shot"), b".tga", |candidate| {
            candidate == b"C:\\tmp\\shot.tga"
        });
        assert_eq!(name, b"C:\\tmp\\shot00.tga");
    }

    #[test]
    fn builds_backup_name() {
        assert_eq!(backup_name(b"C:\\tmp\\shot.tga"), b"C:\\tmp\\shot.~tga");
        assert_eq!(backup_name(b"C:\\tmp\\shot"), b"C:\\tmp\\shot.~");
    }
    #[test]
    fn flattens_multiselect() {
        let data = b"C:\\tmp\0one.tga\0two.tga\0\0";
        assert_eq!(
            flatten_multiselect(data),
            b"C:\\tmp\\one.tga,C:\\tmp\\two.tga"
        );
    }

    #[test]
    fn prepares_relative_open_path() {
        assert_eq!(
            prepare_open_buffer(b"textures\\a.dds", b"C:\\game\\"),
            b"c:\\game\\textures\\a.dds"
        );
        assert_eq!(
            prepare_open_buffer(b"d:\\textures\\a.dds", b"C:\\game\\"),
            b"d:\\textures\\a.dds"
        );
    }
}
