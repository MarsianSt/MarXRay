use crate::xr_log::{self, LEVEL_INFO};
use std::ffi::{c_char, CStr};

unsafe fn bytes<'a>(value: *const c_char) -> &'a [u8] {
    if value.is_null() {
        &[]
    } else {
        CStr::from_ptr(value).to_bytes()
    }
}

fn text(value: *const c_char) -> String {
    String::from_utf8_lossy(unsafe { bytes(value) }).into_owned()
}

fn copy_out(value: &[u8], out: *mut u8, capacity: usize) {
    if out.is_null() || capacity == 0 {
        return;
    }
    let count = value.len().min(capacity - 1);
    unsafe {
        std::ptr::copy_nonoverlapping(value.as_ptr(), out, count);
        *out.add(count) = 0;
    }
}

fn vector_spaced(x: f32, y: f32, z: f32) -> String {
    format!("( {:.6}, {:.6}, {:.6} )", x, y, z)
}

fn vector_compact(x: f32, y: f32, z: f32) -> String {
    format!("({:.6},{:.6},{:.6})", x, y, z)
}

fn matrix(values: &[f32; 16]) -> String {
    format!(
        "\n{:.6},{:.6},{:.6},{:.6}\n{:.6},{:.6},{:.6},{:.6}\n{:.6},{:.6},{:.6},{:.6}\n{:.6},{:.6},{:.6},{:.6}\n",
        values[0],
        values[1],
        values[2],
        values[3],
        values[4],
        values[5],
        values[6],
        values[7],
        values[8],
        values[9],
        values[10],
        values[11],
        values[12],
        values[13],
        values[14],
        values[15]
    )
}

fn named_vector(name: &str, x: f32, y: f32, z: f32) -> String {
    format!("{} : {} ", name, vector_compact(x, y, z))
}

fn named_matrix(name: &str, values: &[f32; 16]) -> String {
    let rows = [
        ("i", values[0], values[1], values[2], values[3], "_14_"),
        ("j", values[4], values[5], values[6], values[7], "_24_"),
        ("k", values[8], values[9], values[10], values[11], "_34_"),
        ("c", values[12], values[13], values[14], values[15], "_44_"),
    ];
    let mut out = String::new();
    for (row, x, y, z, w, wname) in rows {
        out.push_str(&format!(
            "{}.{},  : ({:.6},{:.6},{:.6}) , {}={:.6} \n",
            name, row, x, y, z, wname, w
        ));
    }
    out
}

fn log_dump(module: *const c_char, value: &str) {
    let module = if module.is_null() {
        b"engine".as_slice()
    } else {
        unsafe { bytes(module) }
    };
    xr_log::push(LEVEL_INFO, module, value.as_bytes());
}

#[no_mangle]
pub unsafe extern "C" fn xr_debug_format_bool(value: i32, out: *mut u8, capacity: usize) -> usize {
    let result = if value != 0 {
        b"true".as_slice()
    } else {
        b"false".as_slice()
    };
    copy_out(result, out, capacity);
    result.len()
}

#[no_mangle]
pub unsafe extern "C" fn xr_debug_format_vector(
    x: f32,
    y: f32,
    z: f32,
    out: *mut u8,
    capacity: usize,
) -> usize {
    let result = vector_spaced(x, y, z);
    copy_out(result.as_bytes(), out, capacity);
    result.len()
}

#[no_mangle]
pub unsafe extern "C" fn xr_debug_format_matrix(
    i_x: f32,
    i_y: f32,
    i_z: f32,
    i_w: f32,
    j_x: f32,
    j_y: f32,
    j_z: f32,
    j_w: f32,
    k_x: f32,
    k_y: f32,
    k_z: f32,
    k_w: f32,
    c_x: f32,
    c_y: f32,
    c_z: f32,
    c_w: f32,
    out: *mut u8,
    capacity: usize,
) -> usize {
    let values = [
        i_x, i_y, i_z, i_w, j_x, j_y, j_z, j_w, k_x, k_y, k_z, k_w, c_x, c_y, c_z, c_w,
    ];
    let result = matrix(&values);
    copy_out(result.as_bytes(), out, capacity);
    result.len()
}

#[no_mangle]
pub unsafe extern "C" fn xr_debug_format_box(
    min_x: f32,
    min_y: f32,
    min_z: f32,
    max_x: f32,
    max_y: f32,
    max_z: f32,
    out: *mut u8,
    capacity: usize,
) -> usize {
    let result = format!(
        "[ min: {} - max: {} ]",
        vector_spaced(min_x, min_y, min_z),
        vector_spaced(max_x, max_y, max_z)
    );
    copy_out(result.as_bytes(), out, capacity);
    result.len()
}

#[no_mangle]
pub unsafe extern "C" fn xr_debug_format_named_vector(
    name: *const c_char,
    x: f32,
    y: f32,
    z: f32,
    out: *mut u8,
    capacity: usize,
) -> usize {
    let result = named_vector(&text(name), x, y, z);
    copy_out(result.as_bytes(), out, capacity);
    result.len()
}

#[no_mangle]
pub unsafe extern "C" fn xr_debug_format_named_matrix(
    name: *const c_char,
    i_x: f32,
    i_y: f32,
    i_z: f32,
    i_w: f32,
    j_x: f32,
    j_y: f32,
    j_z: f32,
    j_w: f32,
    k_x: f32,
    k_y: f32,
    k_z: f32,
    k_w: f32,
    c_x: f32,
    c_y: f32,
    c_z: f32,
    c_w: f32,
    out: *mut u8,
    capacity: usize,
) -> usize {
    let values = [
        i_x, i_y, i_z, i_w, j_x, j_y, j_z, j_w, k_x, k_y, k_z, k_w, c_x, c_y, c_z, c_w,
    ];
    let result = named_matrix(&text(name), &values);
    copy_out(result.as_bytes(), out, capacity);
    result.len()
}

#[no_mangle]
pub unsafe extern "C" fn xr_debug_dump_vector(
    module: *const c_char,
    name: *const c_char,
    x: f32,
    y: f32,
    z: f32,
) {
    let value = named_vector(&text(name), x, y, z);
    log_dump(module, &value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_debug_dump_matrix(
    module: *const c_char,
    name: *const c_char,
    i_x: f32,
    i_y: f32,
    i_z: f32,
    i_w: f32,
    j_x: f32,
    j_y: f32,
    j_z: f32,
    j_w: f32,
    k_x: f32,
    k_y: f32,
    k_z: f32,
    k_w: f32,
    c_x: f32,
    c_y: f32,
    c_z: f32,
    c_w: f32,
) {
    let values = [
        i_x, i_y, i_z, i_w, j_x, j_y, j_z, j_w, k_x, k_y, k_z, k_w, c_x, c_y, c_z, c_w,
    ];
    let value = named_matrix(&text(name), &values);
    log_dump(module, &value);
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn formats_vector() {
        assert_eq!(
            vector_spaced(1.0, 2.0, 3.0),
            "( 1.000000, 2.000000, 3.000000 )"
        );
        assert_eq!(
            vector_compact(1.0, 2.0, 3.0),
            "(1.000000,2.000000,3.000000)"
        );
    }

    #[test]
    fn formats_named_vector() {
        assert_eq!(
            named_vector("pos", 1.0, 2.0, 3.0),
            "pos : (1.000000,2.000000,3.000000) "
        );
    }

    #[test]
    fn formats_matrix_shape() {
        let values = [
            1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0, 10.0, 11.0, 12.0, 13.0, 14.0, 15.0, 16.0,
        ];
        let value = matrix(&values);
        assert!(value.starts_with('\n'));
        assert!(value.ends_with('\n'));
        assert_eq!(value.matches('\n').count(), 5);
    }
}
