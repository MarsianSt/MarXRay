pub fn trim_left(buf: &mut [u8]) -> usize {
    let len = buf.len();
    let start = buf.iter().position(|&byte| byte > b' ').unwrap_or(len);
    if start > 0 {
        buf.copy_within(start..len, 0);
    }
    len - start
}

fn trim_right_len(buf: &[u8], len: usize) -> usize {
    if len == 0 {
        return 0;
    }
    let mut pos = len;
    while pos != 0 {
        let byte = if pos == len { 0 } else { buf[pos] };
        if byte <= b' ' {
            pos -= 1;
        } else {
            break;
        }
    }
    pos + 1
}

pub fn trim_right(buf: &mut [u8]) -> usize {
    trim_right_len(buf, buf.len())
}

pub fn trim(buf: &mut [u8]) -> usize {
    let len = trim_left(buf);
    trim_right_len(buf, len)
}

pub fn set_pos(src: &[u8], pos: u32, separator: u8) -> i32 {
    let mut offset = 0usize;
    let mut index = 0u32;
    while index < pos {
        match src[offset..].iter().position(|&byte| byte == separator) {
            Some(found) => {
                offset += found + 1;
                index += 1;
            }
            None => return -1,
        }
    }
    offset as i32
}

pub fn copy_val(src: &[u8], separator: u8) -> Vec<u8> {
    let end = src
        .iter()
        .position(|&byte| byte == separator)
        .unwrap_or(src.len());
    src[..end].to_vec()
}

fn apply_trim(mut value: Vec<u8>, do_trim: bool) -> Vec<u8> {
    if do_trim {
        let len = trim(&mut value);
        value.truncate(len);
    }
    value
}

pub fn get_item_count(src: &[u8], separator: u8) -> u32 {
    if src.is_empty() {
        return 0;
    }
    let mut count = 0u32;
    let mut offset = 0usize;
    let mut last = 0usize;
    loop {
        let Some(found) = src[offset..].iter().position(|&byte| byte == separator) else {
            break;
        };
        offset += found + 1;
        last = offset;
        count += 1;
        if offset < src.len() && src[offset] == separator {
            break;
        }
    }
    if src.len() > last {
        count += 1;
    }
    count
}

pub fn get_item(src: &[u8], index: i32, separator: u8, default: &[u8], do_trim: bool) -> Vec<u8> {
    if index < 0 {
        return apply_trim(default.to_vec(), do_trim);
    }
    let offset = set_pos(src, index as u32, separator);
    if offset < 0 {
        return apply_trim(default.to_vec(), do_trim);
    }
    let start = offset as usize;
    let end = src[start..]
        .iter()
        .position(|&byte| byte == separator)
        .map(|found| start + found)
        .unwrap_or(src.len());
    apply_trim(src[start..end].to_vec(), do_trim)
}

pub fn get_items(src: &[u8], start: i32, end: i32, separator: u8) -> Vec<u8> {
    let mut out = Vec::new();
    let mut level = 0i32;
    for &byte in src {
        if level >= start && level < end {
            out.push(byte);
        }
        if byte == separator {
            level += 1;
        }
        if level >= end {
            break;
        }
    }
    out
}

pub fn replace_item(src: &[u8], index: i32, new_item: &[u8], separator: u8) -> Vec<u8> {
    let mut out = Vec::new();
    let mut level = 0i32;
    let mut copied = false;
    for &byte in src {
        if level == index {
            if !copied {
                out.extend_from_slice(new_item);
                copied = true;
            }
            if byte == separator {
                out.push(separator);
            }
        } else {
            out.push(byte);
        }
        if byte == separator {
            level += 1;
        }
    }
    out
}

pub fn replace_items(src: &[u8], start: i32, end: i32, new_items: &[u8], separator: u8) -> Vec<u8> {
    let mut out = Vec::new();
    let mut level = 0i32;
    let mut copied = false;
    for &byte in src {
        if level >= start && level < end {
            if !copied {
                out.extend_from_slice(new_items);
                copied = true;
            }
            if byte == separator {
                out.push(separator);
            }
        } else {
            out.push(byte);
        }
        if byte == separator {
            level += 1;
        }
    }
    out
}

pub fn change_symbol(src: &[u8], from: u8, to: u8) -> Vec<u8> {
    src.iter()
        .map(|&byte| if byte == from { to } else { byte })
        .collect()
}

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
pub unsafe extern "C" fn xr_trims_set_pos_nul(src: *const u8, pos: u32) -> *const u8 {
    if src.is_null() {
        return src;
    }
    let mut result = src;
    let mut index = 0u32;
    while index < pos {
        while *result != 0 {
            result = result.add(1);
        }
        result = result.add(1);
        index += 1;
    }
    result
}

#[no_mangle]
pub unsafe extern "C" fn xr_trims_get_item_count_nul(src: *const u8) -> i32 {
    if src.is_null() || *src == 0 {
        return 0;
    }
    let mut count = 0i32;
    let mut position = src;
    loop {
        while *position != 0 {
            position = position.add(1);
        }
        count += 1;
        position = position.add(1);
        if *position == 0 {
            break;
        }
    }
    count
}

#[no_mangle]
pub unsafe extern "C" fn xr_trims_trim_left(buf: *mut u8, len: usize) -> usize {
    if buf.is_null() {
        return 0;
    }
    trim_left(std::slice::from_raw_parts_mut(buf, len))
}

#[no_mangle]
pub unsafe extern "C" fn xr_trims_trim_right(buf: *mut u8, len: usize) -> usize {
    if buf.is_null() {
        return 0;
    }
    trim_right(std::slice::from_raw_parts_mut(buf, len))
}

#[no_mangle]
pub unsafe extern "C" fn xr_trims_trim(buf: *mut u8, len: usize) -> usize {
    if buf.is_null() {
        return 0;
    }
    trim(std::slice::from_raw_parts_mut(buf, len))
}

#[no_mangle]
pub unsafe extern "C" fn xr_trims_set_pos(
    src: *const u8,
    len: usize,
    pos: u32,
    separator: u8,
) -> i32 {
    set_pos(input(src, len), pos, separator)
}

#[no_mangle]
pub unsafe extern "C" fn xr_trims_copy_val(
    src: *const u8,
    len: usize,
    separator: u8,
    out: *mut u8,
    cap: usize,
) -> usize {
    write_out(&copy_val(input(src, len), separator), out, cap)
}

#[no_mangle]
pub unsafe extern "C" fn xr_trims_get_item_count(src: *const u8, len: usize, separator: u8) -> u32 {
    get_item_count(input(src, len), separator)
}

#[no_mangle]
pub unsafe extern "C" fn xr_trims_get_item(
    src: *const u8,
    len: usize,
    index: i32,
    separator: u8,
    default: *const u8,
    default_len: usize,
    do_trim: i32,
    out: *mut u8,
    cap: usize,
) -> usize {
    write_out(
        &get_item(
            input(src, len),
            index,
            separator,
            input(default, default_len),
            do_trim != 0,
        ),
        out,
        cap,
    )
}

#[no_mangle]
pub unsafe extern "C" fn xr_trims_get_items(
    src: *const u8,
    len: usize,
    start: i32,
    end: i32,
    separator: u8,
    out: *mut u8,
    cap: usize,
) -> usize {
    write_out(&get_items(input(src, len), start, end, separator), out, cap)
}

#[no_mangle]
pub unsafe extern "C" fn xr_trims_replace_item(
    src: *const u8,
    len: usize,
    index: i32,
    new_item: *const u8,
    new_item_len: usize,
    separator: u8,
    out: *mut u8,
    cap: usize,
) -> usize {
    write_out(
        &replace_item(
            input(src, len),
            index,
            input(new_item, new_item_len),
            separator,
        ),
        out,
        cap,
    )
}

#[no_mangle]
pub unsafe extern "C" fn xr_trims_replace_items(
    src: *const u8,
    len: usize,
    start: i32,
    end: i32,
    new_items: *const u8,
    new_items_len: usize,
    separator: u8,
    out: *mut u8,
    cap: usize,
) -> usize {
    write_out(
        &replace_items(
            input(src, len),
            start,
            end,
            input(new_items, new_items_len),
            separator,
        ),
        out,
        cap,
    )
}

#[no_mangle]
pub unsafe extern "C" fn xr_trims_change_symbol(
    src: *const u8,
    len: usize,
    from: u8,
    to: u8,
    out: *mut u8,
    cap: usize,
) -> usize {
    write_out(&change_symbol(input(src, len), from, to), out, cap)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn trimmed(value: &[u8]) -> Vec<u8> {
        let mut buffer = value.to_vec();
        let len = trim(&mut buffer);
        buffer.truncate(len);
        buffer
    }

    #[test]
    fn trims_ascii_whitespace() {
        assert_eq!(trimmed(b"  value \t\r\n"), b"value");
        assert_eq!(trimmed(b"value"), b"value");
        assert_eq!(trimmed(b"   "), b"");
    }

    #[test]
    fn trim_right_matches_cpp_edge_case() {
        let mut all_spaces = *b"   ";
        let len = trim_right(&mut all_spaces);
        assert_eq!(&all_spaces[..len], b" ");
    }

    #[test]
    fn set_pos_and_copy_val() {
        assert_eq!(set_pos(b"a,b,c", 0, b','), 0);
        assert_eq!(set_pos(b"a,b,c", 1, b','), 2);
        assert_eq!(set_pos(b"a,b,c", 3, b','), -1);
        assert_eq!(copy_val(b"a,b,c", b','), b"a");
        assert_eq!(copy_val(b"abc", b','), b"abc");
        assert_eq!(copy_val(b",a", b','), b"");
    }

    #[test]
    fn item_count_matches_cpp_semantics() {
        assert_eq!(get_item_count(b"", b','), 0);
        assert_eq!(get_item_count(b"a", b','), 1);
        assert_eq!(get_item_count(b"a,b,c", b','), 3);
        assert_eq!(get_item_count(b"a,b,", b','), 2);
        assert_eq!(get_item_count(b",a", b','), 2);
        assert_eq!(get_item_count(b"a,,b", b','), 2);
        assert_eq!(get_item_count(b",", b','), 1);
        assert_eq!(get_item_count(b",,", b','), 2);
    }

    #[test]
    fn get_item_and_defaults() {
        assert_eq!(get_item(b"a, b ,c", 1, b',', b"", true), b"b");
        assert_eq!(get_item(b"a, b ,c", 1, b',', b"", false), b" b ");
        assert_eq!(get_item(b"a,b", 5, b',', b"default", true), b"default");
        assert_eq!(get_item(b"a,,b", 1, b',', b"default", true), b"");
    }

    #[test]
    fn get_items_matches_cpp() {
        assert_eq!(get_items(b"a,b,c", 0, 1, b','), b"a,");
        assert_eq!(get_items(b"a,b,c", 1, 2, b','), b"b,");
        assert_eq!(get_items(b"a,b,c", 0, 3, b','), b"a,b,c");
        assert_eq!(get_items(b"a,b,c", 2, 9, b','), b"c");
    }

    #[test]
    fn replaces_items() {
        assert_eq!(replace_item(b"a,b,c", 1, b"X", b','), b"a,X,c");
        assert_eq!(replace_item(b"a,,c", 1, b"X", b','), b"a,X,c");
        assert_eq!(replace_item(b"a,b,c", 8, b"X", b','), b"a,b,c");
        assert_eq!(replace_items(b"a,b,c", 0, 2, b"X", b','), b"X,,c");
        assert_eq!(replace_items(b"a,b,c", 1, 3, b"X", b','), b"a,X,");
    }

    #[test]
    fn changes_symbols() {
        assert_eq!(change_symbol(b"a/b\\c", b'/', b'\\'), b"a\\b\\c");
    }

    #[test]
    fn nul_separated_helpers_match_cpp() {
        let data = b"a\0b\0c\0\0";
        unsafe {
            let base = data.as_ptr();
            assert_eq!(xr_trims_set_pos_nul(base, 0), base);
            assert_eq!(xr_trims_set_pos_nul(base, 1), base.add(2));
            assert_eq!(xr_trims_set_pos_nul(base, 2), base.add(4));
            assert_eq!(xr_trims_set_pos_nul(base, 3), base.add(6));
            assert_eq!(xr_trims_get_item_count_nul(base), 3);
            assert_eq!(xr_trims_get_item_count_nul(b"\0\0".as_ptr()), 0);
            assert_eq!(xr_trims_get_item_count_nul(std::ptr::null()), 0);
        }
    }
}
