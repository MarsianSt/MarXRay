use crate::fs::{build_path, build_root, lowercase, update_path};
use std::ffi::{c_void, CStr, CString};

struct PathState {
    root: Option<CString>,
    add: Option<CString>,
    def_ext: Option<CString>,
    filter_caption: Option<CString>,
    path: CString,
}

unsafe fn c_bytes<'a>(value: *const u8) -> &'a [u8] {
    if value.is_null() {
        &[]
    } else {
        CStr::from_ptr(value as *const std::os::raw::c_char).to_bytes()
    }
}

unsafe fn optional_bytes<'a>(value: *const u8) -> Option<&'a [u8]> {
    if value.is_null() {
        None
    } else {
        Some(c_bytes(value))
    }
}

fn lower_optional(value: Option<&[u8]>) -> Option<CString> {
    value.and_then(|bytes| CString::new(lowercase(bytes)).ok())
}

fn make_c_string(bytes: &[u8]) -> CString {
    CString::new(bytes).unwrap_or_default()
}

fn state<'a>(value: *mut c_void) -> Option<&'a mut PathState> {
    if value.is_null() {
        None
    } else {
        Some(unsafe { &mut *(value as *mut PathState) })
    }
}

fn rebuild_path(value: &mut PathState) {
    let root = value.root.as_ref().map_or(&[][..], |root| root.as_bytes());
    let add = value.add.as_ref().map_or(&[][..], |add| add.as_bytes());
    value.path = make_c_string(&build_path(root, add));
}

fn copy_c_string(bytes: &[u8], out: *mut u8, capacity: usize) {
    if out.is_null() || capacity == 0 {
        return;
    }
    unsafe {
        let count = bytes.len().min(capacity - 1);
        if count > 0 {
            std::ptr::copy_nonoverlapping(bytes.as_ptr(), out, count);
        }
        *out.add(count) = 0;
    }
}

pub(crate) fn create_state(
    root: Option<&[u8]>,
    add: Option<&[u8]>,
    def_ext: Option<&[u8]>,
    filter_caption: Option<&[u8]>,
) -> *mut c_void {
    let mut value = PathState {
        root: lower_optional(root),
        add: lower_optional(add),
        def_ext: lower_optional(def_ext),
        filter_caption: lower_optional(filter_caption),
        path: make_c_string(b""),
    };
    rebuild_path(&mut value);
    Box::into_raw(Box::new(value)) as *mut c_void
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_path_create(
    root: *const u8,
    add: *const u8,
    def_ext: *const u8,
    filter_caption: *const u8,
) -> *mut c_void {
    create_state(
        optional_bytes(root),
        optional_bytes(add),
        optional_bytes(def_ext),
        optional_bytes(filter_caption),
    )
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_path_destroy(value: *mut c_void) {
    if !value.is_null() {
        drop(Box::from_raw(value as *mut PathState));
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_path_set_add(value: *mut c_void, add: *const u8) {
    let Some(value) = state(value) else {
        return;
    };
    if add.is_null() {
        return;
    }
    value.add = lower_optional(Some(c_bytes(add)));
    rebuild_path(value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_path_set_root(value: *mut c_void, root: *const u8) {
    let Some(value) = state(value) else {
        return;
    };
    value.root = Some(make_c_string(&build_root(c_bytes(root))));
    rebuild_path(value);
}

pub(crate) unsafe fn update_path_value(value: *mut c_void, src: &[u8]) -> Option<Vec<u8>> {
    state(value).map(|value| update_path(value.path.as_bytes(), src))
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_path_update(
    value: *mut c_void,
    src: *const u8,
    out: *mut u8,
    capacity: usize,
) {
    let Some(value) = state(value) else {
        copy_c_string(&[], out, capacity);
        return;
    };
    let updated = update_path(value.path.as_bytes(), c_bytes(src));
    copy_c_string(&updated, out, capacity);
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_path_get_path(value: *mut c_void) -> *const u8 {
    state(value).map_or(std::ptr::null(), |value| value.path.as_ptr() as *const u8)
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_path_get_root(value: *mut c_void) -> *const u8 {
    state(value).map_or(std::ptr::null(), |value| {
        value
            .root
            .as_ref()
            .map_or(std::ptr::null(), |root| root.as_ptr() as *const u8)
    })
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_path_get_add(value: *mut c_void) -> *const u8 {
    state(value).map_or(std::ptr::null(), |value| {
        value
            .add
            .as_ref()
            .map_or(std::ptr::null(), |add| add.as_ptr() as *const u8)
    })
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_path_get_def_ext(value: *mut c_void) -> *const u8 {
    state(value).map_or(std::ptr::null(), |value| {
        value
            .def_ext
            .as_ref()
            .map_or(std::ptr::null(), |def_ext| def_ext.as_ptr() as *const u8)
    })
}

#[no_mangle]
pub unsafe extern "C" fn xr_fs_path_get_filter_caption(value: *mut c_void) -> *const u8 {
    state(value).map_or(std::ptr::null(), |value| {
        value
            .filter_caption
            .as_ref()
            .map_or(std::ptr::null(), |caption| caption.as_ptr() as *const u8)
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn c_string(value: &[u8]) -> CString {
        CString::new(value).unwrap()
    }

    fn text(ptr: *const u8) -> Vec<u8> {
        if ptr.is_null() {
            Vec::new()
        } else {
            unsafe { CStr::from_ptr(ptr as *const _).to_bytes().to_vec() }
        }
    }

    #[test]
    fn constructor_matches_cpp_path_builders() {
        let root = c_string(b"C:\\Root");
        let add = c_string(b"Game");
        let def_ext = c_string(b".DDS");
        let caption = c_string(b"Images");
        unsafe {
            let state = xr_fs_path_create(
                root.as_ptr() as *const u8,
                add.as_ptr() as *const u8,
                def_ext.as_ptr() as *const u8,
                caption.as_ptr() as *const u8,
            );
            assert_eq!(text(xr_fs_path_get_path(state)), b"c:\\rootgame\\");
            assert_eq!(text(xr_fs_path_get_root(state)), b"c:\\root");
            assert_eq!(text(xr_fs_path_get_add(state)), b"game");
            assert_eq!(text(xr_fs_path_get_def_ext(state)), b".dds");
            assert_eq!(text(xr_fs_path_get_filter_caption(state)), b"images");
            xr_fs_path_destroy(state);
        }
    }

    #[test]
    fn null_optional_fields_stay_null() {
        unsafe {
            let state = xr_fs_path_create(
                std::ptr::null(),
                std::ptr::null(),
                std::ptr::null(),
                std::ptr::null(),
            );
            assert_eq!(text(xr_fs_path_get_path(state)), b"");
            assert!(xr_fs_path_get_root(state).is_null());
            assert!(xr_fs_path_get_add(state).is_null());
            assert!(xr_fs_path_get_def_ext(state).is_null());
            assert!(xr_fs_path_get_filter_caption(state).is_null());
            xr_fs_path_destroy(state);
        }
    }

    #[test]
    fn set_root_and_set_add_rebuild_path() {
        let root = c_string(b"C:\\Root");
        let add = c_string(b"Game");
        let new_root = c_string(b"D:\\Data");
        let new_add = c_string(b"Configs\\");
        unsafe {
            let state = xr_fs_path_create(
                root.as_ptr() as *const u8,
                add.as_ptr() as *const u8,
                std::ptr::null(),
                std::ptr::null(),
            );
            xr_fs_path_set_root(state, new_root.as_ptr() as *const u8);
            assert_eq!(text(xr_fs_path_get_root(state)), b"d:\\data\\");
            assert_eq!(text(xr_fs_path_get_path(state)), b"d:\\data\\game\\");
            xr_fs_path_set_add(state, new_add.as_ptr() as *const u8);
            assert_eq!(text(xr_fs_path_get_add(state)), b"configs\\");
            assert_eq!(text(xr_fs_path_get_path(state)), b"d:\\data\\configs\\");
            xr_fs_path_destroy(state);
        }
    }

    #[test]
    fn update_path_appends_and_lowercases() {
        let root = c_string(b"C:\\Root");
        let add = c_string(b"Game");
        let src = c_string(b"Textures\\A.DDS");
        unsafe {
            let state = xr_fs_path_create(
                root.as_ptr() as *const u8,
                add.as_ptr() as *const u8,
                std::ptr::null(),
                std::ptr::null(),
            );
            let mut out = [0u8; 64];
            xr_fs_path_update(
                state,
                src.as_ptr() as *const u8,
                out.as_mut_ptr(),
                out.len(),
            );
            assert_eq!(
                CStr::from_ptr(out.as_ptr() as *const _).to_bytes(),
                b"c:\\rootgame\\textures\\a.dds"
            );
            xr_fs_path_destroy(state);
        }
    }
}
