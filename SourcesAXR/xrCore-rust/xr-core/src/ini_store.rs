use crate::ini::{
    c_bytes, normalize_section_bytes, parse_f32_bytes, parse_floats_bytes, parse_i32_bytes,
    parse_i64_bytes, parse_ints_bytes, parse_u64_bytes, write_c_bytes, IniFile, Item, Section,
    XrIniItemView,
};

#[repr(C)]
pub struct XrIniStoreSectionView {
    pub name: *const u8,
    pub sorted_items: *const XrIniItemView,
    pub sorted_count: usize,
    pub ordered_items: *const XrIniItemView,
    pub ordered_count: usize,
}

pub struct IniStore {
    ini: IniFile,
}

pub fn from_ini(ini: IniFile) -> IniStore {
    IniStore { ini }
}

impl IniStore {
    pub fn format_document(&self, ordered: bool) -> Vec<u8> {
        if ordered {
            self.ini.to_string_get_as_string()
        } else {
            self.ini.to_string_save()
        }
    }

    pub fn format_section(&self, name: &[u8]) -> Vec<u8> {
        self.ini.to_string_save_section(name)
    }

    pub fn format_checked(&self, checks: &[(String, u32, u32, u32)]) -> Vec<u8> {
        self.ini.to_string_save_with(|name| {
            checks
                .iter()
                .find_map(|(check_name, crc, reference, length)| {
                    (check_name.as_bytes() == name).then_some((*crc, *reference, *length))
                })
        })
    }
}

unsafe fn read_items(items: *const XrIniItemView, count: usize) -> Vec<Item> {
    if items.is_null() || count == 0 {
        return Vec::new();
    }
    std::slice::from_raw_parts(items, count)
        .iter()
        .map(|item| Item::new(c_bytes(item.key).to_vec(), c_bytes(item.value).to_vec()))
        .collect()
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_create(
    sections: *const XrIniStoreSectionView,
    count: usize,
) -> *mut IniStore {
    let mut parsed = Vec::with_capacity(count);
    if !sections.is_null() && count != 0 {
        for view in std::slice::from_raw_parts(sections, count) {
            parsed.push(Section::from_parts(
                c_bytes(view.name).to_vec(),
                read_items(view.sorted_items, view.sorted_count),
                read_items(view.ordered_items, view.ordered_count),
            ));
        }
    }
    Box::into_raw(Box::new(IniStore {
        ini: IniFile::from_sections(parsed),
    }))
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_destroy(store: *mut IniStore) {
    if !store.is_null() {
        drop(Box::from_raw(store));
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_set(
    store: *mut IniStore,
    section: *const u8,
    line: *const u8,
    value: *const u8,
) {
    let Some(store) = store.as_mut() else {
        return;
    };
    store
        .ini
        .set_string(c_bytes(section), c_bytes(line), c_bytes(value));
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_ensure_section(
    store: *mut IniStore,
    section: *const u8,
    name: *mut u8,
    cap: usize,
    index: *mut usize,
) -> i32 {
    if !index.is_null() {
        *index = usize::MAX;
    }
    let Some(store) = store.as_mut() else {
        return 0;
    };
    let normalized = normalize_section_bytes(c_bytes(section));
    let (section_index, created) = store.ini.ensure_section(&normalized);
    write_c_bytes(name, cap, &normalized);
    if !index.is_null() {
        *index = section_index;
    }
    i32::from(created)
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_section_index(
    store: *const IniStore,
    section: *const u8,
) -> usize {
    store
        .as_ref()
        .and_then(|store| store.ini.section_index(c_bytes(section)))
        .unwrap_or(usize::MAX)
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_section_exists_exact(
    store: *const IniStore,
    section: *const u8,
) -> i32 {
    let Some(store) = store.as_ref() else {
        return 0;
    };
    i32::from(store.ini.section_exists_exact(c_bytes(section)))
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_line_exists_exact(
    store: *const IniStore,
    section: *const u8,
    line: *const u8,
) -> i32 {
    let Some(store) = store.as_ref() else {
        return 0;
    };
    i32::from(store.ini.line_exists_exact(c_bytes(section), c_bytes(line)))
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_section_count(store: *const IniStore) -> usize {
    store
        .as_ref()
        .map(|store| store.ini.section_count())
        .unwrap_or(0)
}

pub type SectionVisit = Option<unsafe extern "C" fn(*mut std::ffi::c_void, *const u8, usize)>;

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_visit_sections(
    store: *const IniStore,
    visit: SectionVisit,
    context: *mut std::ffi::c_void,
) -> usize {
    let Some(store) = store.as_ref() else {
        return 0;
    };
    if let Some(visit) = visit {
        for section in store.ini.sections() {
            visit(context, section.name.as_ptr(), section.name.len());
        }
    }
    store.ini.section_count()
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_line_count(
    store: *const IniStore,
    section: *const u8,
    found: *mut i32,
) -> usize {
    if !found.is_null() {
        *found = 0;
    }
    let Some(store) = store.as_ref() else {
        return 0;
    };
    match store.ini.line_count_visible(c_bytes(section)) {
        Some(count) => {
            if !found.is_null() {
                *found = 1;
            }
            count
        }
        None => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_section_name_at(
    store: *const IniStore,
    index: usize,
    name: *mut *const u8,
    len: *mut usize,
) -> i32 {
    if !name.is_null() {
        *name = std::ptr::null();
    }
    if !len.is_null() {
        *len = 0;
    }
    let Some(store) = store.as_ref() else {
        return 0;
    };
    let Some(section) = store.ini.sections().get(index) else {
        return 0;
    };
    if !name.is_null() {
        *name = section.name.as_ptr();
    }
    if !len.is_null() {
        *len = section.name.len();
    }
    1
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_get(
    store: *const IniStore,
    section: *const u8,
    line: *const u8,
) -> *const u8 {
    let Some(store) = store.as_ref() else {
        return std::ptr::null();
    };
    store.ini.value_ptr(c_bytes(section), c_bytes(line))
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_get_resolved(
    store: *const IniStore,
    section: *const u8,
    line: *const u8,
    value: *mut *const u8,
) -> i32 {
    if !value.is_null() {
        *value = std::ptr::null();
    }
    let Some(store) = store.as_ref() else {
        return 0;
    };
    match store.ini.resolve_value_ptr(c_bytes(section), c_bytes(line)) {
        Some(pointer) => {
            if !value.is_null() {
                *value = pointer;
            }
            1
        }
        None => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_get_exact(
    store: *const IniStore,
    section: *const u8,
    line: *const u8,
    value: *mut *const u8,
) -> i32 {
    if !value.is_null() {
        *value = std::ptr::null();
    }
    let Some(store) = store.as_ref() else {
        return 0;
    };
    match store.ini.value_ptr_exact(c_bytes(section), c_bytes(line)) {
        Some(pointer) => {
            if !value.is_null() {
                *value = pointer;
            }
            1
        }
        None => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_read_i32(
    store: *const IniStore,
    section: *const u8,
    line: *const u8,
    value: *mut i32,
) -> i32 {
    let Some(store) = store.as_ref() else {
        return 0;
    };
    match store.ini.resolve_value_ptr(c_bytes(section), c_bytes(line)) {
        Some(pointer) => {
            if !value.is_null() {
                *value = parse_i32_bytes(c_bytes(pointer));
            }
            1
        }
        None => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_read_i64(
    store: *const IniStore,
    section: *const u8,
    line: *const u8,
    value: *mut i64,
) -> i32 {
    let Some(store) = store.as_ref() else {
        return 0;
    };
    match store.ini.resolve_value_ptr(c_bytes(section), c_bytes(line)) {
        Some(pointer) => {
            if !value.is_null() {
                *value = parse_i64_bytes(c_bytes(pointer));
            }
            1
        }
        None => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_read_u64(
    store: *const IniStore,
    section: *const u8,
    line: *const u8,
    value: *mut u64,
) -> i32 {
    let Some(store) = store.as_ref() else {
        return 0;
    };
    match store.ini.resolve_value_ptr(c_bytes(section), c_bytes(line)) {
        Some(pointer) => {
            if !value.is_null() {
                *value = parse_u64_bytes(c_bytes(pointer));
            }
            1
        }
        None => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_read_f32(
    store: *const IniStore,
    section: *const u8,
    line: *const u8,
    value: *mut f32,
) -> i32 {
    let Some(store) = store.as_ref() else {
        return 0;
    };
    match store.ini.resolve_value_ptr(c_bytes(section), c_bytes(line)) {
        Some(pointer) => {
            if !value.is_null() {
                *value = parse_f32_bytes(c_bytes(pointer));
            }
            1
        }
        None => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_read_ints(
    store: *const IniStore,
    section: *const u8,
    line: *const u8,
    out: *mut i32,
    count: usize,
    defaults: *const i32,
) -> i32 {
    let Some(store) = store.as_ref() else {
        return 0;
    };
    match store.ini.resolve_value_ptr(c_bytes(section), c_bytes(line)) {
        Some(value) => {
            parse_ints_bytes(c_bytes(value), out, count, defaults);
            1
        }
        None => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_read_floats(
    store: *const IniStore,
    section: *const u8,
    line: *const u8,
    out: *mut f32,
    count: usize,
    defaults: *const f32,
) -> i32 {
    let Some(store) = store.as_ref() else {
        return 0;
    };
    match store.ini.resolve_value_ptr(c_bytes(section), c_bytes(line)) {
        Some(value) => {
            parse_floats_bytes(c_bytes(value), out, count, defaults);
            1
        }
        None => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_item_count(
    store: *const IniStore,
    section: *const u8,
) -> usize {
    store
        .as_ref()
        .map(|store| store.ini.item_count(c_bytes(section)))
        .unwrap_or(0)
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_item_at(
    store: *const IniStore,
    section: *const u8,
    index: usize,
    name: *mut *const u8,
    value: *mut *const u8,
) -> i32 {
    if !name.is_null() {
        *name = std::ptr::null();
    }
    if !value.is_null() {
        *value = std::ptr::null();
    }
    let Some(store) = store.as_ref() else {
        return 0;
    };
    match store.ini.item_ptrs(c_bytes(section), index) {
        Some((item_name, item_value)) => {
            if !name.is_null() {
                *name = item_name;
            }
            if !value.is_null() {
                *value = item_value;
            }
            1
        }
        None => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_remove(
    store: *mut IniStore,
    section: *const u8,
    line: *const u8,
) {
    let Some(store) = store.as_mut() else {
        return;
    };
    store.ini.remove_line(c_bytes(section), c_bytes(line));
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_clear(store: *mut IniStore) {
    if let Some(store) = store.as_mut() {
        store.ini.clear();
    }
}

unsafe fn set_formatted(store: *mut IniStore, section: *const u8, line: *const u8, value: &[u8]) {
    if let Some(store) = store.as_mut() {
        store.ini.set_string(c_bytes(section), c_bytes(line), value);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_set_i64(
    store: *mut IniStore,
    section: *const u8,
    line: *const u8,
    value: i64,
) {
    set_formatted(store, section, line, value.to_string().as_bytes());
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_set_u64(
    store: *mut IniStore,
    section: *const u8,
    line: *const u8,
    value: u64,
) {
    set_formatted(store, section, line, value.to_string().as_bytes());
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_set_f32(
    store: *mut IniStore,
    section: *const u8,
    line: *const u8,
    value: f32,
) {
    set_formatted(store, section, line, format!("{:.6}", value).as_bytes());
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_set_ints(
    store: *mut IniStore,
    section: *const u8,
    line: *const u8,
    values: *const i32,
    count: usize,
) {
    if values.is_null() || count == 0 {
        return;
    }
    let values = std::slice::from_raw_parts(values, count);
    let mut out = String::new();
    for (index, value) in values.iter().enumerate() {
        if index != 0 {
            out.push(',');
        }
        out.push_str(&value.to_string());
    }
    set_formatted(store, section, line, out.as_bytes());
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_store_set_floats(
    store: *mut IniStore,
    section: *const u8,
    line: *const u8,
    values: *const f32,
    count: usize,
) {
    if values.is_null() || count == 0 {
        return;
    }
    let values = std::slice::from_raw_parts(values, count);
    let mut out = String::new();
    for (index, value) in values.iter().enumerate() {
        if index != 0 {
            out.push(',');
        }
        out.push_str(&format!("{:.6}", value));
    }
    set_formatted(store, section, line, out.as_bytes());
}

#[no_mangle]
pub extern "C" fn xr_ini_store_new() -> *mut IniStore {
    Box::into_raw(Box::new(IniStore {
        ini: IniFile::new(),
    }))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn item_view(key: *const u8, value: *const u8) -> XrIniItemView {
        XrIniItemView { key, value }
    }

    fn format(store: *mut IniStore, ordered: i32) -> Vec<u8> {
        unsafe { store.as_ref() }
            .unwrap()
            .format_document(ordered != 0)
    }

    #[test]
    fn store_create_set_remove_clear() {
        let sorted = [item_view(b"sorted\0".as_ptr(), b"1,2\0".as_ptr())];
        let ordered = [item_view(b"sorted\0".as_ptr(), b"1,2\0".as_ptr())];
        let sections = [XrIniStoreSectionView {
            name: b"mysect\0".as_ptr(),
            sorted_items: sorted.as_ptr(),
            sorted_count: sorted.len(),
            ordered_items: ordered.as_ptr(),
            ordered_count: ordered.len(),
        }];

        unsafe {
            let store = xr_ini_store_create(sections.as_ptr(), sections.len());
            assert!(!store.is_null());

            let saved = String::from_utf8(format(store, 0)).unwrap();
            assert_eq!(
                saved,
                format!(
                    "[mysect]\r\n        sorted{} = 1, 2\r\n \r\n",
                    " ".repeat(26)
                )
            );

            let value = xr_ini_store_get(store, b"mysect\0".as_ptr(), b"sorted\0".as_ptr());
            assert_eq!(
                std::ffi::CStr::from_ptr(value as *const i8).to_bytes(),
                b"1,2"
            );
            let value = xr_ini_store_get(store, b"mysect\0".as_ptr(), b"SORTED\0".as_ptr());
            assert_eq!(
                std::ffi::CStr::from_ptr(value as *const i8).to_bytes(),
                b"1,2"
            );
            assert!(xr_ini_store_get(store, b"mysect\0".as_ptr(), b"missing\0".as_ptr()).is_null());
            assert_eq!(xr_ini_store_section_index(store, b"MySect\0".as_ptr()), 0);
            assert_eq!(
                xr_ini_store_section_index(store, b"missing\0".as_ptr()),
                usize::MAX
            );
            assert_eq!(
                xr_ini_store_section_exists_exact(store, b"mysect\0".as_ptr()),
                1
            );
            assert_eq!(
                xr_ini_store_section_exists_exact(store, b"MySect\0".as_ptr()),
                0
            );
            assert_eq!(
                xr_ini_store_line_exists_exact(store, b"mysect\0".as_ptr(), b"sorted\0".as_ptr()),
                1
            );
            assert_eq!(
                xr_ini_store_line_exists_exact(store, b"mysect\0".as_ptr(), b"Sorted\0".as_ptr()),
                0
            );
            assert_eq!(xr_ini_store_section_count(store), 1);
            let mut section_name: *const u8 = std::ptr::null();
            let mut section_len = 0usize;
            assert_eq!(
                xr_ini_store_section_name_at(store, 0, &mut section_name, &mut section_len),
                1
            );
            assert_eq!(
                std::slice::from_raw_parts(section_name, section_len),
                b"mysect"
            );
            section_name = b"unchanged\0".as_ptr();
            section_len = 9;
            assert_eq!(
                xr_ini_store_section_name_at(store, 1, &mut section_name, &mut section_len),
                0
            );
            assert!(section_name.is_null());
            assert_eq!(section_len, 0);
            let mut found = 0;
            assert_eq!(
                xr_ini_store_line_count(store, b"mysect\0".as_ptr(), &mut found),
                1
            );
            assert_eq!(found, 1);
            assert_eq!(
                xr_ini_store_line_count(store, b"missing\0".as_ptr(), &mut found),
                0
            );
            assert_eq!(found, 0);
            assert_eq!(xr_ini_store_item_count(store, b"mysect\0".as_ptr()), 1);
            let mut item_name: *const u8 = std::ptr::null();
            let mut item_value: *const u8 = std::ptr::null();
            assert_eq!(
                xr_ini_store_item_at(
                    store,
                    b"mysect\0".as_ptr(),
                    0,
                    &mut item_name,
                    &mut item_value
                ),
                1
            );
            assert_eq!(
                std::ffi::CStr::from_ptr(item_name as *const i8).to_bytes(),
                b"sorted"
            );
            assert_eq!(
                std::ffi::CStr::from_ptr(item_value as *const i8).to_bytes(),
                b"1,2"
            );
            assert_eq!(
                xr_ini_store_item_at(
                    store,
                    b"mysect\0".as_ptr(),
                    1,
                    &mut item_name,
                    &mut item_value
                ),
                0
            );
            assert!(item_name.is_null());
            assert!(item_value.is_null());

            let mut section_name = [0u8; 32];
            let mut section_index = usize::MAX;
            assert_eq!(
                xr_ini_store_ensure_section(
                    store,
                    b" MySect \0".as_ptr(),
                    section_name.as_mut_ptr(),
                    section_name.len(),
                    &mut section_index
                ),
                0
            );
            assert_eq!(section_index, 0);
            assert_eq!(
                std::ffi::CStr::from_ptr(section_name.as_ptr() as *const i8).to_bytes(),
                b"mysect"
            );
            assert_eq!(
                xr_ini_store_ensure_section(
                    store,
                    b" NewSect \0".as_ptr(),
                    section_name.as_mut_ptr(),
                    section_name.len(),
                    &mut section_index
                ),
                1
            );
            assert_eq!(section_index, 1);
            assert_eq!(
                std::ffi::CStr::from_ptr(section_name.as_ptr() as *const i8).to_bytes(),
                b"newsect"
            );
            assert_eq!(xr_ini_store_section_index(store, b"newsect\0".as_ptr()), 1);

            xr_ini_store_set(
                store,
                b"NewSect\0".as_ptr(),
                b"key\0".as_ptr(),
                b"value\0".as_ptr(),
            );
            let ordered_text = String::from_utf8(format(store, 1)).unwrap();
            assert_eq!(
                ordered_text,
                "[mysect]\r\nsorted = 1, 2\r\n\r\n[newsect]\r\nkey = value\r\n"
            );

            xr_ini_store_remove(store, b"newsect\0".as_ptr(), b"key\0".as_ptr());
            let ordered_text = String::from_utf8(format(store, 1)).unwrap();
            assert_eq!(
                ordered_text,
                "[mysect]\r\nsorted = 1, 2\r\n\r\n[newsect]\r\n"
            );

            xr_ini_store_clear(store);
            assert_eq!(format(store, 1), Vec::<u8>::new());

            xr_ini_store_destroy(store);
        }
    }

    #[test]
    fn store_read_vectors_follow_lookup_rules() {
        let sorted = [
            item_view(b"empty\0".as_ptr(), b"\0".as_ptr()),
            item_view(b"floats\0".as_ptr(), b"1.5,2.5\0".as_ptr()),
            item_view(b"ints\0".as_ptr(), b"1,2\0".as_ptr()),
            item_view(b"mixed\0".as_ptr(), b"1,x,9\0".as_ptr()),
        ];
        let sections = [XrIniStoreSectionView {
            name: b"values\0".as_ptr(),
            sorted_items: sorted.as_ptr(),
            sorted_count: sorted.len(),
            ordered_items: sorted.as_ptr(),
            ordered_count: sorted.len(),
        }];
        unsafe {
            let store = xr_ini_store_create(sections.as_ptr(), sections.len());
            let int_defaults = [7, 7, 7, 7];
            let mut ints = [0; 4];
            assert_eq!(
                xr_ini_store_read_ints(
                    store,
                    b"Values\0".as_ptr(),
                    b"INTS\0".as_ptr(),
                    ints.as_mut_ptr(),
                    4,
                    int_defaults.as_ptr()
                ),
                1
            );
            assert_eq!(ints, [1, 2, 7, 7]);
            assert_eq!(
                xr_ini_store_read_ints(
                    store,
                    b"values\0".as_ptr(),
                    b"mixed\0".as_ptr(),
                    ints.as_mut_ptr(),
                    4,
                    int_defaults.as_ptr()
                ),
                1
            );
            assert_eq!(ints, [1, 7, 7, 7]);
            assert_eq!(
                xr_ini_store_read_ints(
                    store,
                    b"values\0".as_ptr(),
                    b"empty\0".as_ptr(),
                    ints.as_mut_ptr(),
                    4,
                    int_defaults.as_ptr()
                ),
                1
            );
            assert_eq!(ints, [7, 7, 7, 7]);
            assert_eq!(
                xr_ini_store_read_ints(
                    store,
                    b"values\0".as_ptr(),
                    b"missing\0".as_ptr(),
                    ints.as_mut_ptr(),
                    4,
                    int_defaults.as_ptr()
                ),
                0
            );
            let mut scalar_i32 = 0;
            assert_eq!(
                xr_ini_store_read_i32(
                    store,
                    b"values\0".as_ptr(),
                    b"ints\0".as_ptr(),
                    &mut scalar_i32
                ),
                1
            );
            assert_eq!(scalar_i32, 1);
            let mut scalar_i64 = 0;
            assert_eq!(
                xr_ini_store_read_i64(
                    store,
                    b"values\0".as_ptr(),
                    b"ints\0".as_ptr(),
                    &mut scalar_i64
                ),
                1
            );
            assert_eq!(scalar_i64, 1);
            let mut scalar_u64 = 0;
            assert_eq!(
                xr_ini_store_read_u64(
                    store,
                    b"values\0".as_ptr(),
                    b"ints\0".as_ptr(),
                    &mut scalar_u64
                ),
                1
            );
            assert_eq!(scalar_u64, 1);
            let mut scalar_f32 = 0.0;
            assert_eq!(
                xr_ini_store_read_f32(
                    store,
                    b"values\0".as_ptr(),
                    b"floats\0".as_ptr(),
                    &mut scalar_f32
                ),
                1
            );
            assert_eq!(scalar_f32, 1.5);
            assert_eq!(
                xr_ini_store_read_i32(
                    store,
                    b"values\0".as_ptr(),
                    b"empty\0".as_ptr(),
                    &mut scalar_i32
                ),
                1
            );
            assert_eq!(scalar_i32, 0);
            assert_eq!(
                xr_ini_store_read_i32(
                    store,
                    b"values\0".as_ptr(),
                    b"missing\0".as_ptr(),
                    &mut scalar_i32
                ),
                0
            );
            let float_defaults = [9.0f32, 9.0];
            let mut floats = [0.0f32; 2];
            assert_eq!(
                xr_ini_store_read_floats(
                    store,
                    b"values\0".as_ptr(),
                    b"floats\0".as_ptr(),
                    floats.as_mut_ptr(),
                    2,
                    float_defaults.as_ptr()
                ),
                1
            );
            assert_eq!(floats, [1.5, 2.5]);
            xr_ini_store_destroy(store);
        }
    }

    #[test]
    fn store_empty_value_has_no_c_string() {
        let sorted = [item_view(b"empty\0".as_ptr(), b"\0".as_ptr())];
        let sections = [XrIniStoreSectionView {
            name: b"s\0".as_ptr(),
            sorted_items: sorted.as_ptr(),
            sorted_count: sorted.len(),
            ordered_items: sorted.as_ptr(),
            ordered_count: sorted.len(),
        }];
        unsafe {
            let store = xr_ini_store_create(sections.as_ptr(), sections.len());
            assert!(xr_ini_store_get(store, b"s\0".as_ptr(), b"empty\0".as_ptr()).is_null());
            let mut value = 1 as *const u8;
            assert_eq!(
                xr_ini_store_get_resolved(store, b"s\0".as_ptr(), b"empty\0".as_ptr(), &mut value),
                1
            );
            assert!(value.is_null());
            value = 1 as *const u8;
            assert_eq!(
                xr_ini_store_get_resolved(store, b"S\0".as_ptr(), b"empty\0".as_ptr(), &mut value),
                1
            );
            assert!(value.is_null());
            assert_eq!(
                xr_ini_store_line_exists_exact(store, b"s\0".as_ptr(), b"empty\0".as_ptr()),
                1
            );
            let mut found = 0;
            assert_eq!(
                xr_ini_store_line_count(store, b"s\0".as_ptr(), &mut found),
                1
            );
            assert_eq!(found, 1);
            xr_ini_store_destroy(store);
        }
    }

    #[test]
    fn store_create_empty_is_valid() {
        unsafe {
            let store = xr_ini_store_create(std::ptr::null(), 0);
            assert!(!store.is_null());
            assert_eq!(format(store, 0), Vec::<u8>::new());
            xr_ini_store_destroy(store);
        }
    }

    #[test]
    fn typed_setters_format_and_store_values() {
        unsafe {
            let store = xr_ini_store_new();
            xr_ini_store_set_i64(store, b"s\0".as_ptr(), b"i\0".as_ptr(), -42);
            xr_ini_store_set_u64(store, b"s\0".as_ptr(), b"u\0".as_ptr(), u64::MAX);
            xr_ini_store_set_f32(store, b"s\0".as_ptr(), b"f\0".as_ptr(), 1.5);
            xr_ini_store_set_ints(
                store,
                b"s\0".as_ptr(),
                b"ints\0".as_ptr(),
                [1, 2].as_ptr(),
                2,
            );
            xr_ini_store_set_floats(
                store,
                b"s\0".as_ptr(),
                b"floats\0".as_ptr(),
                [1.5, -2.25].as_ptr(),
                2,
            );

            let value = |line: &[u8]| {
                let ptr = xr_ini_store_get(store, b"s\0".as_ptr(), line.as_ptr());
                std::ffi::CStr::from_ptr(ptr as *const i8)
                    .to_bytes()
                    .to_vec()
            };
            assert_eq!(value(b"i\0"), b"-42");
            assert_eq!(value(b"u\0"), u64::MAX.to_string().as_bytes());
            assert_eq!(value(b"f\0"), b"1.500000");
            assert_eq!(value(b"ints\0"), b"1,2");
            assert_eq!(value(b"floats\0"), b"1.500000,-2.250000");
            xr_ini_store_destroy(store);
        }
    }

    #[test]
    fn format_section_and_checked_use_store_data() {
        unsafe {
            let store = xr_ini_store_new();
            assert!(!store.is_null());
            xr_ini_store_set(
                store,
                b"first\0".as_ptr(),
                b"key\0".as_ptr(),
                b"1,2\0".as_ptr(),
            );
            xr_ini_store_set(
                store,
                b"second\0".as_ptr(),
                b"other\0".as_ptr(),
                b"3\0".as_ptr(),
            );

            let store_ref = store.as_ref().unwrap();
            assert_eq!(
                String::from_utf8(store_ref.format_section(b"FIRST")).unwrap(),
                format!("[first]\r\n        key{} = 1, 2\r\n \r\n", " ".repeat(29))
            );
            assert_eq!(
                String::from_utf8(store_ref.format_checked(&[(
                    "first".to_string(),
                    7,
                    8,
                    9
                )]))
                .unwrap(),
                format!(
                    "[first]\r\n; 7 8 9\r\n        key{} = 1, 2\r\n \r\n[second]\r\n        other{} = 3\r\n \r\n",
                    " ".repeat(29),
                    " ".repeat(27)
                )
            );
            xr_ini_store_destroy(store);
        }
    }

    #[test]
    fn section_visitor_reports_sections_in_store_order() {
        unsafe extern "C" fn collect(context: *mut std::ffi::c_void, name: *const u8, len: usize) {
            let names = &mut *(context as *mut Vec<Vec<u8>>);
            names.push(std::slice::from_raw_parts(name, len).to_vec());
        }

        unsafe {
            let store = xr_ini_store_new();
            xr_ini_store_set(
                store,
                b"first\0".as_ptr(),
                b"key\0".as_ptr(),
                b"1\0".as_ptr(),
            );
            xr_ini_store_set(
                store,
                b"second\0".as_ptr(),
                b"key\0".as_ptr(),
                b"2\0".as_ptr(),
            );
            let mut names = Vec::new();
            let count = xr_ini_store_visit_sections(
                store,
                Some(collect),
                &mut names as *mut Vec<Vec<u8>> as *mut std::ffi::c_void,
            );
            assert_eq!(count, 2);
            assert_eq!(names, vec![b"first".to_vec(), b"second".to_vec()]);
            xr_ini_store_destroy(store);
        }
    }

    #[test]
    fn owned_formatters_match_checked_output() {
        unsafe {
            let store = xr_ini_store_new();
            xr_ini_store_set(
                store,
                b"first\0".as_ptr(),
                b"key\0".as_ptr(),
                b"1,2\0".as_ptr(),
            );
            let store_ref = store.as_ref().unwrap();
            let expected = format!("[first]\r\n        key{} = 1, 2\r\n \r\n", " ".repeat(29));
            assert_eq!(
                String::from_utf8(store_ref.format_document(false)).unwrap(),
                expected
            );
            assert_eq!(
                String::from_utf8(store_ref.format_section(b"FIRST")).unwrap(),
                expected
            );
            assert_eq!(
                String::from_utf8(store_ref.format_checked(&[("first".to_string(), 7, 8, 9)]))
                    .unwrap(),
                format!(
                    "[first]\r\n; 7 8 9\r\n        key{} = 1, 2\r\n \r\n",
                    " ".repeat(29)
                )
            );
            xr_ini_store_destroy(store);
        }
    }
}
