use std::ffi::{c_char, CStr};

unsafe fn bytes<'a>(value: *const c_char) -> &'a [u8] {
    if value.is_null() {
        b"(null)"
    } else {
        CStr::from_ptr(value).to_bytes()
    }
}

fn append(out: &mut Vec<u8>, value: &[u8]) {
    out.extend_from_slice(value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_debug_gather_info(
    expression: *const c_char,
    description: *const c_char,
    argument0: *const c_char,
    argument1: *const c_char,
    file: *const c_char,
    line: i32,
    function: *const c_char,
    pass: i32,
    dest: *mut c_char,
    capacity: usize,
) -> usize {
    let expression = bytes(expression);
    let description_bytes = bytes(description);
    let argument0 = if argument0.is_null() {
        None
    } else {
        Some(bytes(argument0))
    };
    let argument1 = if argument1.is_null() {
        None
    } else {
        Some(bytes(argument1))
    };
    let file = bytes(file);
    let function = bytes(function);
    let endline: &[u8] = if pass == 0 { b"\n" } else { b"\r\n" };
    let prefix: &[u8] = if pass == 0 { b"[error]" } else { b"" };
    let extended =
        !description.is_null() && argument0.is_none() && description_bytes.contains(&b'\n');

    let mut out = Vec::with_capacity(512);
    append(&mut out, endline);
    append(&mut out, b"FATAL ERROR");
    append(&mut out, endline);
    append(&mut out, endline);
    append(&mut out, prefix);
    append(&mut out, b"Expression    : ");
    append(&mut out, expression);
    append(&mut out, endline);
    append(&mut out, prefix);
    append(&mut out, b"Function      : ");
    append(&mut out, function);
    append(&mut out, endline);
    append(&mut out, prefix);
    append(&mut out, b"File          : ");
    append(&mut out, file);
    append(&mut out, endline);
    append(&mut out, prefix);
    append(&mut out, b"Line          : ");
    append(&mut out, line.to_string().as_bytes());
    append(&mut out, endline);

    if extended {
        append(&mut out, endline);
        append(&mut out, description_bytes);
        append(&mut out, endline);
        if let Some(argument0) = argument0 {
            append(&mut out, argument0);
            append(&mut out, endline);
            if let Some(argument1) = argument1 {
                append(&mut out, argument1);
                append(&mut out, endline);
            }
        }
    } else {
        append(&mut out, prefix);
        append(&mut out, b"Description   : ");
        append(&mut out, description_bytes);
        append(&mut out, endline);
        if let Some(argument0) = argument0 {
            if let Some(argument1) = argument1 {
                append(&mut out, prefix);
                append(&mut out, b"Argument 0    : ");
                append(&mut out, argument0);
                append(&mut out, endline);
                append(&mut out, prefix);
                append(&mut out, b"Argument 1    : ");
                append(&mut out, argument1);
                append(&mut out, endline);
            } else {
                append(&mut out, prefix);
                append(&mut out, b"Arguments     : ");
                append(&mut out, argument0);
                append(&mut out, endline);
            }
        }
    }
    append(&mut out, endline);

    if dest.is_null() || capacity == 0 {
        return out.len();
    }
    let count = out.len().min(capacity - 1);
    std::ptr::copy_nonoverlapping(out.as_ptr(), dest as *mut u8, count);
    *dest.add(count) = 0;
    count
}

#[no_mangle]
pub unsafe extern "C" fn xr_debug_format_error_message(
    code: u32,
    message: *const c_char,
    dest: *mut c_char,
    capacity: usize,
) -> usize {
    if dest.is_null() || capacity == 0 {
        return 0;
    }
    let message = bytes(message);
    let mut out = format!("[error][{:>8}]    : ", code).into_bytes();
    append(&mut out, message);
    let count = out.len().min(capacity - 1);
    std::ptr::copy_nonoverlapping(out.as_ptr(), dest as *mut u8, count);
    *dest.add(count) = 0;
    count
}

#[no_mangle]
pub extern "C" fn xr_debug_exception_name(code: u32) -> *const c_char {
    match code {
        0xC0000005 => b"ACCESS_VIOLATION\0".as_ptr() as *const c_char,
        0xC000008C => b"ARRAY_BOUNDS_EXCEEDED\0".as_ptr() as *const c_char,
        0x80000003 => b"BREAKPOINT\0".as_ptr() as *const c_char,
        0xC000008D => b"DATATYPE_MISALIGNMENT\0".as_ptr() as *const c_char,
        0xC000008E => b"FLT_DIVIDE_BY_ZERO\0".as_ptr() as *const c_char,
        0xC0000091 => b"FLT_OVERFLOW\0".as_ptr() as *const c_char,
        0xC0000092 => b"FLT_STACK_CHECK\0".as_ptr() as *const c_char,
        0xC0000093 => b"FLT_UNDERFLOW\0".as_ptr() as *const c_char,
        0xC000001D => b"ILLEGAL_INSTRUCTION\0".as_ptr() as *const c_char,
        0xC0000006 => b"IN_PAGE_ERROR\0".as_ptr() as *const c_char,
        0xC0000094 => b"INT_DIVIDE_BY_ZERO\0".as_ptr() as *const c_char,
        0xC0000095 => b"INT_OVERFLOW\0".as_ptr() as *const c_char,
        0xC0000026 => b"INVALID_DISPOSITION\0".as_ptr() as *const c_char,
        0xC0000025 => b"NONCONTINUABLE_EXCEPTION\0".as_ptr() as *const c_char,
        0xC0000096 => b"PRIV_INSTRUCTION\0".as_ptr() as *const c_char,
        0x80000004 => b"SINGLE_STEP\0".as_ptr() as *const c_char,
        0xC00000FD => b"STACK_OVERFLOW\0".as_ptr() as *const c_char,
        0xE06D7363 => b"CPP_EXCEPTION\0".as_ptr() as *const c_char,
        0xC0000135 => b"DLL_NOT_FOUND\0".as_ptr() as *const c_char,
        0xC0000138 => b"ORDINAL_NOT_FOUND\0".as_ptr() as *const c_char,
        0xC0000139 => b"ENTRY_POINT_NOT_FOUND\0".as_ptr() as *const c_char,
        0xC0000142 => b"DLL_INIT_FAILED\0".as_ptr() as *const c_char,
        _ => b"UNKNOWN\0".as_ptr() as *const c_char,
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    use std::ffi::CString;

    fn gather(
        expression: &CString,
        description: &CString,
        argument0: Option<&CString>,
        argument1: Option<&CString>,
        pass: i32,
    ) -> String {
        let mut buffer = vec![0i8; 4096];
        unsafe {
            xr_debug_gather_info(
                expression.as_ptr(),
                description.as_ptr(),
                argument0.map_or(std::ptr::null(), |value| value.as_ptr()),
                argument1.map_or(std::ptr::null(), |value| value.as_ptr()),
                b"file.cpp\0".as_ptr() as *const c_char,
                42,
                b"function\0".as_ptr() as *const c_char,
                pass,
                buffer.as_mut_ptr(),
                buffer.len(),
            );
        }
        let text = unsafe { CStr::from_ptr(buffer.as_ptr()) };
        String::from_utf8_lossy(text.to_bytes()).into_owned()
    }

    #[test]
    fn gather_formats_both_passes() {
        let expression = CString::new("a == b").unwrap();
        let description = CString::new("broken").unwrap();
        let first = gather(&expression, &description, None, None, 0);
        assert!(first.starts_with("\nFATAL ERROR\n\n[error]Expression    : a == b\n"));
        assert!(first.contains("[error]Description   : broken\n"));
        assert!(!first.contains('\r'));
        let second = gather(&expression, &description, None, None, 1);
        assert!(second.starts_with("\r\nFATAL ERROR\r\n\r\nExpression    : a == b\r\n"));
        assert!(second.contains("Description   : broken\r\n"));
        assert!(!second.contains("[error]"));
    }

    #[test]
    fn gather_formats_extended_description() {
        let expression = CString::new("x").unwrap();
        let description = CString::new("line one\nline two").unwrap();
        let text = gather(&expression, &description, None, None, 1);
        assert!(text.contains("\r\nline one\nline two\r\n"));
        assert!(!text.contains("Description"));
    }

    #[test]
    fn gather_formats_two_arguments() {
        let expression = CString::new("x").unwrap();
        let description = CString::new("broken").unwrap();
        let first = CString::new("left").unwrap();
        let second = CString::new("right").unwrap();
        let text = gather(&expression, &description, Some(&first), Some(&second), 1);
        assert!(text.contains("Argument 0    : left\r\n"));
        assert!(text.contains("Argument 1    : right\r\n"));
    }

    #[test]
    fn format_error_message_pads_code() {
        let message = CString::new("denied").unwrap();
        let mut buffer = vec![0i8; 128];
        unsafe {
            xr_debug_format_error_message(5, message.as_ptr(), buffer.as_mut_ptr(), buffer.len());
        }
        let text = unsafe { CStr::from_ptr(buffer.as_ptr()) };
        assert_eq!(text.to_str().unwrap(), "[error][       5]    : denied");
    }
}
