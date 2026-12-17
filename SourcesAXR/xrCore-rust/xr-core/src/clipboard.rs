use std::ffi::c_void;
use std::ptr;

const CF_TEXT: u32 = 1;
const GHND: u32 = 0x0042;
const CLIPBOARD_PRINTABLE_LIMIT: u8 = 0x7f;
const CLIPBOARD_SPECIAL: u8 = 0xff;

#[cfg(windows)]
#[link(name = "user32")]
unsafe extern "system" {
    fn OpenClipboard(owner: *mut c_void) -> i32;
    fn CloseClipboard() -> i32;
    fn EmptyClipboard() -> i32;
    fn SetClipboardData(format: u32, memory: *mut c_void) -> *mut c_void;
    fn GetClipboardData(format: u32) -> *mut c_void;
    fn GlobalAlloc(flags: u32, bytes: usize) -> *mut c_void;
    fn GlobalLock(memory: *mut c_void) -> *mut c_void;
    fn GlobalUnlock(memory: *mut c_void) -> i32;
    fn GlobalFree(memory: *mut c_void) -> *mut c_void;
}

fn sanitize(bytes: &mut [u8]) {
    for byte in bytes {
        let printable =
            (*byte >= 0x20 && *byte < CLIPBOARD_PRINTABLE_LIMIT) || *byte == CLIPBOARD_SPECIAL;
        if !printable {
            *byte = b' ';
        }
    }
}

pub fn copy(text: &[u8]) {
    #[cfg(windows)]
    unsafe {
        if OpenClipboard(ptr::null_mut()) == 0 {
            return;
        }
        let handle = GlobalAlloc(GHND, text.len() + 1);
        if handle.is_null() {
            CloseClipboard();
            return;
        }
        let memory = GlobalLock(handle);
        if memory.is_null() {
            GlobalFree(handle);
            CloseClipboard();
            return;
        }
        let destination = memory.cast::<u8>();
        ptr::copy_nonoverlapping(text.as_ptr(), destination, text.len());
        *destination.add(text.len()) = 0;
        GlobalUnlock(handle);
        EmptyClipboard();
        let stored = SetClipboardData(CF_TEXT, handle);
        CloseClipboard();
        if stored.is_null() {
            GlobalFree(handle);
        }
    }
}

pub fn paste(buffer: &mut [u8]) {
    #[cfg(windows)]
    unsafe {
        if buffer.is_empty() || OpenClipboard(ptr::null_mut()) == 0 {
            return;
        }
        let handle = GetClipboardData(CF_TEXT);
        if handle.is_null() {
            CloseClipboard();
            return;
        }
        let memory = GlobalLock(handle);
        if memory.is_null() {
            CloseClipboard();
            return;
        }
        let source = memory.cast::<u8>();
        let mut length = 0;
        while length + 1 < buffer.len() {
            let byte = *source.add(length);
            if byte == 0 {
                break;
            }
            buffer[length] = byte;
            length += 1;
        }
        buffer[length] = 0;
        sanitize(&mut buffer[..length]);
        GlobalUnlock(handle);
        CloseClipboard();
    }
}

pub fn update(text: &[u8]) {
    #[cfg(windows)]
    unsafe {
        if OpenClipboard(ptr::null_mut()) == 0 {
            return;
        }
        let handle = GetClipboardData(CF_TEXT);
        if handle.is_null() {
            CloseClipboard();
            copy(text);
            return;
        }
        let memory = GlobalLock(handle);
        if memory.is_null() {
            CloseClipboard();
            return;
        }
        let source = memory.cast::<u8>();
        let mut current = Vec::new();
        let mut index = 0;
        loop {
            let byte = *source.add(index);
            if byte == 0 {
                break;
            }
            current.push(byte);
            index += 1;
        }
        GlobalUnlock(handle);
        CloseClipboard();
        current.extend_from_slice(text);
        copy(&current);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_clipboard_copy(text: *const u8, len: usize) {
    if text.is_null() {
        return;
    }
    copy(std::slice::from_raw_parts(text, len));
}

#[no_mangle]
pub unsafe extern "C" fn xr_clipboard_paste(buffer: *mut u8, len: usize) {
    if buffer.is_null() || len == 0 {
        return;
    }
    paste(std::slice::from_raw_parts_mut(buffer, len));
}

#[no_mangle]
pub unsafe extern "C" fn xr_clipboard_update(text: *const u8, len: usize) {
    if text.is_null() {
        return;
    }
    update(std::slice::from_raw_parts(text, len));
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn sanitize_replaces_controls_but_keeps_special() {
        let mut bytes = b"a\tb\nc\x01d\xffe".to_vec();
        sanitize(&mut bytes);
        assert_eq!(bytes, b"a b c d\xffe");
    }
}
