use crate::trims;

fn utf8_len(byte: u8) -> usize {
    if byte & 0xF8 == 0xF0 {
        4
    } else if byte & 0xF0 == 0xE0 {
        3
    } else if byte & 0xE0 == 0xC0 {
        2
    } else {
        1
    }
}

pub fn lower_utf8(src: &[u8]) -> Vec<u8> {
    let mut out = Vec::with_capacity(src.len());
    let mut index = 0usize;
    while index < src.len() {
        let byte = src[index];
        if byte < 0x80 {
            out.push(byte.to_ascii_lowercase());
            index += 1;
            continue;
        }
        let length = utf8_len(byte).min(src.len() - index);
        if length == 2 && byte == 0xD0 && (0x90..=0xAF).contains(&src[index + 1]) {
            out.push(byte);
            out.push(src[index + 1] + 0x20);
        } else {
            out.extend_from_slice(&src[index..index + length]);
        }
        index += length;
    }
    out
}

pub fn find_nocase(haystack: &[u8], needle: &[u8]) -> usize {
    if needle.is_empty() {
        return 0;
    }
    let haystack = lower_utf8(haystack);
    let needle = lower_utf8(needle);
    if needle.len() > haystack.len() {
        return usize::MAX;
    }
    haystack
        .windows(needle.len())
        .position(|window| window == needle)
        .unwrap_or(usize::MAX)
}

#[cfg(windows)]
unsafe extern "system" {
    fn MultiByteToWideChar(
        code_page: u32,
        flags: u32,
        multi_byte_str: *const u8,
        multi_byte_len: i32,
        wide_char_str: *mut u16,
        wide_char_len: i32,
    ) -> i32;
    fn WideCharToMultiByte(
        code_page: u32,
        flags: u32,
        wide_char_str: *const u16,
        wide_char_len: i32,
        multi_byte_str: *mut u8,
        multi_byte_len: i32,
        default_char: *const u8,
        used_default_char: *mut i32,
    ) -> i32;
}

const CP_ACP: u32 = 0;
const CP_UTF8: u32 = 65001;

pub fn ansi_to_utf8(src: &[u8]) -> Vec<u8> {
    if src.is_empty() {
        return Vec::new();
    }
    #[cfg(windows)]
    unsafe {
        let wide_len = MultiByteToWideChar(
            CP_ACP,
            0,
            src.as_ptr(),
            src.len() as i32,
            std::ptr::null_mut(),
            0,
        );
        if wide_len > 0 {
            let mut wide = vec![0u16; wide_len as usize];
            let written = MultiByteToWideChar(
                CP_ACP,
                0,
                src.as_ptr(),
                src.len() as i32,
                wide.as_mut_ptr(),
                wide_len,
            );
            if written > 0 {
                wide.truncate(written as usize);
                let out_len = WideCharToMultiByte(
                    CP_UTF8,
                    0,
                    wide.as_ptr(),
                    wide.len() as i32,
                    std::ptr::null_mut(),
                    0,
                    std::ptr::null(),
                    std::ptr::null_mut(),
                );
                if out_len > 0 {
                    let mut out = vec![0u8; out_len as usize];
                    let converted = WideCharToMultiByte(
                        CP_UTF8,
                        0,
                        wide.as_ptr(),
                        wide.len() as i32,
                        out.as_mut_ptr(),
                        out_len,
                        std::ptr::null(),
                        std::ptr::null_mut(),
                    );
                    if converted > 0 {
                        out.truncate(converted as usize);
                        return out;
                    }
                }
            }
        }
    }
    String::from_utf8_lossy(src).into_owned().into_bytes()
}

pub fn lower_ascii_in_place(src: &mut [u8]) {
    for byte in src {
        *byte = byte.to_ascii_lowercase();
    }
}

pub fn split_filename(src: &[u8]) -> usize {
    src.iter()
        .rposition(|byte| *byte == b'/' || *byte == b'\\')
        .unwrap_or(src.len())
}

pub type SequenceVisit = unsafe extern "C" fn(*mut std::ffi::c_void, *const u8, usize);

unsafe fn write_out(value: &[u8], out: *mut u8, cap: usize) -> usize {
    if out.is_null() || cap == 0 {
        return value.len();
    }
    let count = value.len().min(cap - 1);
    if count != 0 {
        std::ptr::copy_nonoverlapping(value.as_ptr(), out, count);
    }
    *out.add(count) = 0;
    count
}

unsafe fn input<'a>(ptr: *const u8, len: usize) -> &'a [u8] {
    if ptr.is_null() {
        &[]
    } else {
        std::slice::from_raw_parts(ptr, len)
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_utf8_lower(
    src: *const u8,
    len: usize,
    out: *mut u8,
    cap: usize,
) -> usize {
    write_out(&lower_utf8(input(src, len)), out, cap)
}

#[no_mangle]
pub unsafe extern "C" fn xr_utf8_find_nocase(
    haystack: *const u8,
    haystack_len: usize,
    needle: *const u8,
    needle_len: usize,
) -> usize {
    find_nocase(input(haystack, haystack_len), input(needle, needle_len))
}

#[no_mangle]
pub unsafe extern "C" fn xr_text_to_utf8(
    src: *const u8,
    len: usize,
    out: *mut u8,
    cap: usize,
) -> usize {
    write_out(&ansi_to_utf8(input(src, len)), out, cap)
}

#[no_mangle]
pub unsafe extern "C" fn xr_text_lower_ascii(src: *mut u8, len: usize) -> usize {
    if src.is_null() {
        return 0;
    }
    lower_ascii_in_place(std::slice::from_raw_parts_mut(src, len));
    len
}

#[no_mangle]
pub unsafe extern "C" fn xr_text_split_filename(src: *const u8, len: usize) -> usize {
    split_filename(input(src, len))
}

#[no_mangle]
pub unsafe extern "C" fn xr_trims_sequence_visit(
    src: *const u8,
    len: usize,
    separator: u8,
    visit: Option<SequenceVisit>,
    context: *mut std::ffi::c_void,
) {
    let Some(visit) = visit else {
        return;
    };
    let source = input(src, len);
    let count = trims::get_item_count(source, separator);
    for index in 0..count {
        let mut token = trims::get_item(source, index as i32, separator, b"", false);
        let trimmed = trims::trim(&mut token);
        token.truncate(trimmed);
        if !token.is_empty() {
            visit(context, token.as_ptr(), token.len());
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn lowers_ascii_and_russian_utf8() {
        let input = b"\xD0\x90\xD0\x91 ABC abc";
        assert_eq!(lower_utf8(input), b"\xD0\xB0\xD0\xB1 abc abc");
        assert_eq!(lower_utf8(b"\xD0\x81"), b"\xD0\x81");
        assert_eq!(lower_utf8(b"\xE2\x82\xAC"), b"\xE2\x82\xAC");
    }

    #[test]
    fn finds_case_insensitively() {
        assert_eq!(find_nocase(b"Hello World", b"world"), 6);
        assert_eq!(
            find_nocase(
                b"\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82",
                b"\xD0\xBF\xD1\x80\xD0\xB8"
            ),
            0
        );
        assert_eq!(find_nocase(b"abc", b""), 0);
        assert_eq!(find_nocase(b"abc", b"zzz"), usize::MAX);
    }

    unsafe extern "C" fn collect(context: *mut std::ffi::c_void, data: *const u8, len: usize) {
        let output = &mut *(context as *mut Vec<Vec<u8>>);
        output.push(std::slice::from_raw_parts(data, len).to_vec());
    }

    #[test]
    fn converts_ansi_to_utf8() {
        assert_eq!(
            ansi_to_utf8(b"\xCF\xF0\xE8\xE2\xE5\xF2"),
            "Привет".as_bytes()
        );
        assert!(ansi_to_utf8(b"").is_empty());
    }

    #[test]
    fn lowers_ascii_without_touching_high_bytes() {
        let mut text = b"ABC\xC0\xFF".to_vec();
        lower_ascii_in_place(&mut text);
        assert_eq!(text, b"abc\xC0\xFF");
    }

    #[test]
    fn splits_filenames_on_both_separators() {
        assert_eq!(split_filename(b"folder\\name.ext"), 6);
        assert_eq!(split_filename(b"folder/name.ext"), 6);
        assert_eq!(split_filename(b"name.ext"), 8);
    }

    #[test]
    fn sequence_visits_trimmed_non_empty_items() {
        let source = b" one, , two ,three ";
        let mut output: Vec<Vec<u8>> = Vec::new();
        unsafe {
            xr_trims_sequence_visit(
                source.as_ptr(),
                source.len(),
                b',',
                Some(collect),
                (&mut output as *mut Vec<Vec<u8>>).cast(),
            );
        }
        assert_eq!(
            output,
            vec![b"one".to_vec(), b"two".to_vec(), b"three".to_vec()]
        );
    }
}
