use std::cmp::Ordering;
use std::ffi::CStr;

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum IniError {
    DuplicateSection(Vec<u8>),
    MissingSection(Vec<u8>),
    MissingInclude(Vec<u8>),
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Item {
    pub key: Vec<u8>,
    pub value: Vec<u8>,
    key_c: Vec<u8>,
    value_c: Vec<u8>,
}

impl Item {
    pub(crate) fn new(key: Vec<u8>, value: Vec<u8>) -> Self {
        let mut key_c = key.clone();
        key_c.push(0);
        let mut value_c = value.clone();
        value_c.push(0);
        Self {
            key,
            value,
            key_c,
            value_c,
        }
    }

    pub fn key_ptr(&self) -> *const u8 {
        if self.key.is_empty() {
            std::ptr::null()
        } else {
            self.key_c.as_ptr()
        }
    }

    pub fn value_ptr(&self) -> *const u8 {
        if self.value.is_empty() {
            std::ptr::null()
        } else {
            self.value_c.as_ptr()
        }
    }

    fn set_value(&mut self, value: Vec<u8>) {
        self.value_c.clear();
        self.value_c.extend_from_slice(&value);
        self.value_c.push(0);
        self.value = value;
    }
}

#[derive(Clone, Debug, Default)]
pub struct Section {
    pub name: Vec<u8>,
    data: Vec<Item>,
    ordered: Vec<Item>,
}

impl Section {
    pub(crate) fn from_parts(name: Vec<u8>, mut data: Vec<Item>, ordered: Vec<Item>) -> Self {
        data.sort_by(|a, b| a.key.cmp(&b.key));
        Self {
            name,
            data,
            ordered,
        }
    }

    pub fn data(&self) -> &[Item] {
        &self.data
    }

    pub fn ordered(&self) -> &[Item] {
        &self.ordered
    }

    fn find_index(&self, key: &[u8]) -> Option<usize> {
        self.data
            .binary_search_by(|item| item.key.as_slice().cmp(key))
            .ok()
            .or_else(|| {
                self.data
                    .iter()
                    .position(|item| item.key.eq_ignore_ascii_case(key))
            })
    }

    pub fn get(&self, key: &[u8]) -> Option<&[u8]> {
        self.find_index(key).map(|i| self.data[i].value.as_slice())
    }

    pub fn value_ptr(&self, key: &[u8]) -> *const u8 {
        self.find_index(key)
            .map(|i| self.data[i].value_ptr())
            .unwrap_or(std::ptr::null())
    }

    pub(crate) fn value_ptr_exact(&self, key: &[u8]) -> Option<*const u8> {
        self.data
            .binary_search_by(|item| item.key.as_slice().cmp(key))
            .ok()
            .map(|i| self.data[i].value_ptr())
    }

    pub fn line_exists(&self, key: &[u8]) -> bool {
        self.data
            .binary_search_by(|item| item.key.as_slice().cmp(key))
            .is_ok()
    }

    pub fn line_count(&self) -> usize {
        self.data.len()
    }

    pub fn item_count(&self) -> usize {
        self.data.len()
    }

    pub fn item_ptrs(&self, index: usize) -> Option<(*const u8, *const u8)> {
        self.data
            .get(index)
            .map(|item| (item.key_ptr(), item.value_ptr()))
    }

    fn insert_item(&mut self, key: Vec<u8>, value: Vec<u8>) {
        match self
            .data
            .binary_search_by(|item| item.key.as_slice().cmp(key.as_slice()))
        {
            Ok(i) => {
                self.data[i].set_value(value.clone());
                if let Some(found) = self.ordered.iter_mut().find(|it| it.key == key) {
                    found.set_value(value);
                }
            }
            Err(i) => {
                self.data.insert(i, Item::new(key.clone(), value.clone()));
                self.ordered.push(Item::new(key, value));
            }
        }
    }

    fn remove_line(&mut self, key: &[u8]) -> bool {
        match self
            .data
            .binary_search_by(|item| item.key.as_slice().cmp(key))
        {
            Ok(i) => {
                self.data.remove(i);
                if let Some(pos) = self.ordered.iter().position(|it| it.key == key) {
                    self.ordered.remove(pos);
                }
                true
            }
            Err(_) => false,
        }
    }
}

#[derive(Clone, Debug, Default)]
pub struct IniFile {
    sections: Vec<Section>,
}

impl IniFile {
    pub fn new() -> Self {
        Self::default()
    }

    pub(crate) fn from_sections(mut sections: Vec<Section>) -> Self {
        sections.sort_by(|a, b| a.name.cmp(&b.name));
        Self { sections }
    }

    pub(crate) fn clear(&mut self) {
        self.sections.clear();
    }

    pub fn sections(&self) -> &[Section] {
        &self.sections
    }

    pub fn section_count(&self) -> usize {
        self.sections.len()
    }

    fn find_section(&self, name: &[u8]) -> Option<&Section> {
        let key = name.to_ascii_lowercase();
        self.sections
            .binary_search_by(|s| s.name.as_slice().cmp(key.as_slice()))
            .ok()
            .map(|i| &self.sections[i])
    }

    pub fn section(&self, name: &[u8]) -> Option<&Section> {
        self.find_section(name)
    }

    pub fn section_index(&self, name: &[u8]) -> Option<usize> {
        let key = name.to_ascii_lowercase();
        self.sections
            .binary_search_by(|s| s.name.as_slice().cmp(key.as_slice()))
            .ok()
    }

    pub fn section_exists(&self, name: &[u8]) -> bool {
        self.find_section(name).is_some()
    }

    pub fn section_exists_exact(&self, name: &[u8]) -> bool {
        self.sections
            .binary_search_by(|section| section.name.as_slice().cmp(name))
            .is_ok()
    }

    pub fn line_exists(&self, section: &[u8], line: &[u8]) -> bool {
        self.find_section(section)
            .map(|s| s.line_exists(line))
            .unwrap_or(false)
    }

    pub fn line_exists_exact(&self, section: &[u8], line: &[u8]) -> bool {
        self.sections
            .binary_search_by(|candidate| candidate.name.as_slice().cmp(section))
            .ok()
            .map(|index| self.sections[index].line_exists(line))
            .unwrap_or(false)
    }

    pub fn line_count(&self, section: &[u8]) -> usize {
        self.find_section(section)
            .map(|s| s.line_count())
            .unwrap_or(0)
    }

    pub fn line_count_visible(&self, section: &[u8]) -> Option<usize> {
        self.find_section(section)
            .map(|s| s.data.iter().filter(|item| !item.key.is_empty()).count())
    }

    pub fn item_count(&self, section: &[u8]) -> usize {
        self.find_section(section)
            .map(|s| s.item_count())
            .unwrap_or(0)
    }

    pub fn item_ptrs(&self, section: &[u8], index: usize) -> Option<(*const u8, *const u8)> {
        self.find_section(section).and_then(|s| s.item_ptrs(index))
    }

    pub fn get(&self, section: &[u8], line: &[u8]) -> Option<&[u8]> {
        self.find_section(section).and_then(|s| s.get(line))
    }

    pub fn value_ptr(&self, section: &[u8], line: &[u8]) -> *const u8 {
        self.find_section(section)
            .map(|s| s.value_ptr(line))
            .unwrap_or(std::ptr::null())
    }

    pub(crate) fn value_ptr_exact(&self, section: &[u8], line: &[u8]) -> Option<*const u8> {
        self.find_section(section)
            .and_then(|s| s.value_ptr_exact(line))
    }

    pub(crate) fn resolve_value_ptr(&self, section: &[u8], line: &[u8]) -> Option<*const u8> {
        let value = self.value_ptr(section, line);
        if !value.is_null() {
            return Some(value);
        }
        self.value_ptr_exact(section, line)
    }

    pub fn get_string(&self, section: &[u8], line: &[u8]) -> Vec<u8> {
        self.get(section, line)
            .map(|v| v.to_vec())
            .unwrap_or_default()
    }

    pub fn get_string_wb(&self, section: &[u8], line: &[u8]) -> Vec<u8> {
        let value = self.get_string(section, line);
        strip_quotes(&value).to_vec()
    }

    pub fn get_bool(&self, section: &[u8], line: &[u8]) -> bool {
        is_bool(&self.get_string(section, line))
    }

    pub fn ensure_section(&mut self, name: &[u8]) -> (usize, bool) {
        let key = line_to_section_key(name);
        match self
            .sections
            .binary_search_by(|s| s.name.as_slice().cmp(key.as_slice()))
        {
            Ok(index) => (index, false),
            Err(index) => {
                self.sections.insert(
                    index,
                    Section {
                        name: key,
                        data: Vec::new(),
                        ordered: Vec::new(),
                    },
                );
                (index, true)
            }
        }
    }

    fn commit_section(&mut self, section: Section) -> Result<(), IniError> {
        let pos = self
            .sections
            .binary_search_by(|s| s.name.as_slice().cmp(section.name.as_slice()));
        match pos {
            Ok(_) => Err(IniError::DuplicateSection(section.name)),
            Err(i) => {
                self.sections.insert(i, section);
                Ok(())
            }
        }
    }

    pub fn set_string(&mut self, section: &[u8], line: &[u8], value: &[u8]) {
        let (parsed_section, _) = parse_value(section);
        let name = parsed_section.to_ascii_lowercase();
        let (key, _) = parse_value(line);
        let (val, _) = parse_value(value);

        let pos = self
            .sections
            .binary_search_by(|s| s.name.as_slice().cmp(name.as_slice()));
        let idx = match pos {
            Ok(i) => i,
            Err(i) => {
                self.sections.insert(
                    i,
                    Section {
                        name,
                        data: Vec::new(),
                        ordered: Vec::new(),
                    },
                );
                i
            }
        };
        self.sections[idx].insert_item(key, val);
    }

    pub fn remove_line(&mut self, section: &[u8], line: &[u8]) {
        if let Some(s) = self
            .sections
            .iter_mut()
            .find(|s| s.name == line_to_section_key(section))
        {
            s.remove_line(line);
        }
    }

    pub fn to_string_get_as_string(&self) -> Vec<u8> {
        let mut out = Vec::new();
        let mut first = true;
        for section in &self.sections {
            if !first {
                out.extend_from_slice(b"\r\n");
            }
            first = false;
            out.push(b'[');
            out.extend_from_slice(&section.name);
            out.extend_from_slice(b"]\r\n");
            for item in &section.ordered {
                if item.key.is_empty() {
                    continue;
                }
                out.extend_from_slice(&item.key);
                out.extend_from_slice(b" =");
                if !item.value.is_empty() {
                    let val = decorate(&item.value);
                    out.push(b' ');
                    let end = trim_right(&val);
                    out.extend_from_slice(end);
                }
                out.extend_from_slice(b"\r\n");
            }
        }
        out
    }

    fn push_save_section(out: &mut Vec<u8>, section: &Section, check: Option<(u32, u32, u32)>) {
        out.push(b'[');
        out.extend_from_slice(&section.name);
        out.extend_from_slice(b"]\r\n");
        if let Some((crc, reference, length)) = check {
            out.extend_from_slice(
                format!(
                    "; {} {} {}\r\n",
                    crc as i32, reference as i32, length as i32
                )
                .as_bytes(),
            );
        }
        for item in &section.data {
            if item.key.is_empty() {
                continue;
            }
            let mut line = Vec::new();
            line.extend_from_slice(b"        ");
            line.extend_from_slice(&item.key);
            if item.key.len() < 32 {
                line.extend(std::iter::repeat_n(b' ', 32 - item.key.len()));
            }
            line.extend_from_slice(b" = ");
            if !item.value.is_empty() {
                let val = decorate(&item.value);
                line.extend_from_slice(&val);
                if val.len() < 32 {
                    line.extend(std::iter::repeat_n(b' ', 32 - val.len()));
                }
            }
            let end = trim_right(&line);
            line.truncate(end.len());
            out.extend_from_slice(&line);
            out.extend_from_slice(b"\r\n");
        }
        out.extend_from_slice(b" \r\n");
    }

    pub fn to_string_save(&self) -> Vec<u8> {
        self.to_string_save_with(|_| None)
    }

    pub fn to_string_save_with<F>(&self, mut check: F) -> Vec<u8>
    where
        F: FnMut(&[u8]) -> Option<(u32, u32, u32)>,
    {
        let mut out = Vec::new();
        for section in &self.sections {
            Self::push_save_section(&mut out, section, check(&section.name));
        }
        out
    }

    pub fn to_string_save_section(&self, name: &[u8]) -> Vec<u8> {
        let mut out = Vec::new();
        if let Some(section) = self.find_section(name) {
            Self::push_save_section(&mut out, section, None);
        }
        out
    }
}

fn line_to_section_key(name: &[u8]) -> Vec<u8> {
    name.to_ascii_lowercase()
}

pub fn parse(text: &[u8], dir: &[u8]) -> Result<IniFile, IniError> {
    let mut loader = |_: &[u8]| None;
    parse_with_loader(text, dir, &mut loader)
}

pub fn parse_with_loader(
    text: &[u8],
    dir: &[u8],
    loader: &mut dyn FnMut(&[u8]) -> Option<Vec<u8>>,
) -> Result<IniFile, IniError> {
    let mut ini = IniFile::new();
    let base_dir = if !dir.is_empty() && !dir.ends_with(b"/") && !dir.ends_with(b"\\") {
        let mut d = dir.to_vec();
        d.push(b'\\');
        d
    } else {
        dir.to_vec()
    };
    parse_into(&mut ini, text, &base_dir, loader)?;
    Ok(ini)
}

fn parse_into(
    ini: &mut IniFile,
    text: &[u8],
    dir: &[u8],
    loader: &mut dyn FnMut(&[u8]) -> Option<Vec<u8>>,
) -> Result<(), IniError> {
    let lines = split_lines(text);
    let mut current: Option<Section> = None;
    let mut index = 0;

    while index < lines.len() {
        let raw_line = lines[index];
        index += 1;

        let mut line_vec = trim(raw_line).to_vec();
        strip_comment(&mut line_vec);

        if line_vec.first() == Some(&b'#') && contains(&line_vec, b"#include") {
            let inc_name = include_name(&line_vec);
            if !inc_name.is_empty() {
                let mut full = dir.to_vec();
                full.extend_from_slice(&inc_name);
                if let Some(data) = loader(&full) {
                    let inc_dir = dir_of(&full);
                    parse_into(ini, &data, &inc_dir, loader)?;
                } else {
                    return Err(IniError::MissingInclude(full));
                }
            }
            continue;
        }

        if line_vec.first() == Some(&b'[') {
            if let Some(section) = current.take() {
                ini.commit_section(section)?;
            }
            let close = match line_vec.iter().position(|&b| b == b']') {
                Some(pos) => pos,
                None => continue,
            };
            let name_src = &line_vec[1..close];
            let inherit_src = if line_vec.get(close + 1) == Some(&b':') {
                &line_vec[close + 2..]
            } else {
                &[][..]
            };
            let mut inherited_items = Vec::new();
            if !inherit_src.is_empty() {
                for part in inherit_src.split(|&b| b == b',') {
                    let inherited = ini
                        .find_section(trim(part))
                        .ok_or_else(|| IniError::MissingSection(trim(part).to_vec()))?;
                    inherited_items.extend(inherited.data.iter().cloned());
                }
            }
            let mut section = Section {
                name: name_src.to_ascii_lowercase(),
                data: Vec::new(),
                ordered: Vec::new(),
            };
            for item in inherited_items {
                section.insert_item(item.key, item.value);
            }
            current = Some(section);
            continue;
        }

        if let Some(ref mut section) = current {
            let mut value_raw = Vec::new();
            let key = if let Some(eq) = line_vec.iter().position(|&b| b == b'=') {
                let key = trim(&line_vec[..eq]).to_vec();
                value_raw.extend_from_slice(&line_vec[eq + 1..]);
                key
            } else {
                trim(&line_vec).to_vec()
            };
            let mut value;
            loop {
                let (parsed, still_open) = parse_value(&value_raw);
                value = parsed;
                if !still_open {
                    break;
                }
                if index >= lines.len() {
                    break;
                }
                value_raw.extend_from_slice(b"\r\n");
                value_raw.extend_from_slice(lines[index]);
                index += 1;
            }
            if !key.is_empty() {
                section.insert_item(key, value);
            }
        }
    }

    if let Some(section) = current.take() {
        ini.commit_section(section)?;
    }
    Ok(())
}

pub fn is_bool(value: &[u8]) -> bool {
    value.eq_ignore_ascii_case(b"on")
        || value.eq_ignore_ascii_case(b"yes")
        || value.eq_ignore_ascii_case(b"true")
        || value == b"1"
}

pub fn strip_quotes(value: &[u8]) -> &[u8] {
    let mut v = value;
    if v.last() == Some(&b'"') {
        v = &v[..v.len() - 1];
    }
    if v.first() == Some(&b'"') {
        v = &v[1..];
    }
    v
}

fn is_space(b: u8) -> bool {
    b <= b' '
}

fn trim(src: &[u8]) -> &[u8] {
    let start = src.iter().position(|&b| b > b' ').unwrap_or(src.len());
    let end = src
        .iter()
        .rposition(|&b| b > b' ')
        .map(|i| i + 1)
        .unwrap_or(start);
    &src[start..end.max(start)]
}

fn trim_right(src: &[u8]) -> &[u8] {
    match src.iter().rposition(|&b| b > b' ') {
        Some(pos) => &src[..pos + 1],
        None => &[],
    }
}

fn contains(haystack: &[u8], needle: &[u8]) -> bool {
    haystack.windows(needle.len()).any(|w| w == needle)
}

fn split_lines(text: &[u8]) -> Vec<&[u8]> {
    let mut out = Vec::new();
    let mut start = 0;
    for (i, &b) in text.iter().enumerate() {
        if b == b'\n' {
            let mut end = i;
            if end > start && text[end - 1] == b'\r' {
                end -= 1;
            }
            out.push(&text[start..end]);
            start = i + 1;
        }
    }
    if start < text.len() {
        let mut end = text.len();
        if end > start && text[end - 1] == b'\r' {
            end -= 1;
        }
        out.push(&text[start..end]);
    }
    out
}

fn dir_of(path: &[u8]) -> Vec<u8> {
    match path.iter().rposition(|&b| b == b'/' || b == b'\\') {
        Some(pos) => path[..=pos].to_vec(),
        None => Vec::new(),
    }
}

fn strip_comment(line: &mut Vec<u8>) {
    let semi = line.iter().position(|&b| b == b';');
    let slash = line.windows(2).position(|w| w == b"//").filter(|_| true);
    let mut comm = semi;
    if let Some(sp) = slash {
        if comm.map(|c| sp < c).unwrap_or(true) {
            comm = Some(sp);
        }
    }
    let Some(comm) = comm else { return };
    let mut inside_quotes = false;
    if let Some(q1) = line.iter().position(|&b| b == b'"') {
        if q1 < comm {
            if let Some(q2) = line[q1 + 1..].iter().position(|&b| b == b'"') {
                if q1 + 1 + q2 > comm {
                    inside_quotes = true;
                }
            }
        }
    }
    if !inside_quotes {
        line.truncate(comm);
    }
}

fn include_name(line: &[u8]) -> Vec<u8> {
    let parts: Vec<&[u8]> = line.split(|&b| b == b'"').collect();
    if parts.len() >= 3 {
        trim(parts[1]).to_vec()
    } else {
        Vec::new()
    }
}

fn parse_value(src: &[u8]) -> (Vec<u8>, bool) {
    let mut out = Vec::with_capacity(src.len());
    let mut inside = false;
    let mut i = 0;
    while i < src.len() {
        let b = src[i];
        if is_space(b) {
            if inside {
                out.push(b);
                i += 1;
                continue;
            }
            while i < src.len() && is_space(src[i]) {
                i += 1;
            }
            continue;
        }
        if b == b'"' {
            inside = !inside;
        }
        out.push(b);
        i += 1;
    }
    (out, inside)
}

fn decorate(src: &[u8]) -> Vec<u8> {
    let mut out = Vec::with_capacity(src.len() + 8);
    let mut inside = false;
    for &b in src {
        if b == b',' {
            out.push(b);
            if !inside {
                out.push(b' ');
            }
        } else {
            if b == b'"' {
                inside = !inside;
            }
            out.push(b);
        }
    }
    out
}

pub(crate) unsafe fn c_bytes<'a>(ptr: *const u8) -> &'a [u8] {
    if ptr.is_null() {
        &[]
    } else {
        CStr::from_ptr(ptr as *const std::os::raw::c_char).to_bytes()
    }
}

pub(crate) unsafe fn write_c_bytes(dest: *mut u8, cap: usize, data: &[u8]) -> usize {
    if dest.is_null() || cap == 0 {
        return 0;
    }
    let len = data.len().min(cap - 1);
    std::ptr::copy_nonoverlapping(data.as_ptr(), dest, len);
    *dest.add(len) = 0;
    len
}

fn skip_space(bytes: &[u8]) -> usize {
    bytes
        .iter()
        .position(|b| !b.is_ascii_whitespace())
        .unwrap_or(bytes.len())
}

fn parse_i64_prefix_opt(bytes: &[u8]) -> Option<i64> {
    let mut index = skip_space(bytes);
    let negative = match bytes.get(index).copied() {
        Some(b'-') => {
            index += 1;
            true
        }
        Some(b'+') => {
            index += 1;
            false
        }
        _ => false,
    };
    let start = index;
    let mut value = 0i64;
    while let Some(byte) = bytes.get(index).copied() {
        if !byte.is_ascii_digit() {
            break;
        }
        value = value
            .saturating_mul(10)
            .saturating_add((byte - b'0') as i64);
        index += 1;
    }
    if index == start {
        return None;
    }
    Some(if negative {
        value.saturating_neg()
    } else {
        value
    })
}

fn parse_u64_prefix_opt(bytes: &[u8]) -> Option<u64> {
    let mut index = skip_space(bytes);
    let negative = match bytes.get(index).copied() {
        Some(b'-') => {
            index += 1;
            true
        }
        Some(b'+') => {
            index += 1;
            false
        }
        _ => false,
    };
    let start = index;
    let mut value = 0u64;
    while let Some(byte) = bytes.get(index).copied() {
        if !byte.is_ascii_digit() {
            break;
        }
        value = value
            .saturating_mul(10)
            .saturating_add((byte - b'0') as u64);
        index += 1;
    }
    if index == start {
        return None;
    }
    Some(if negative {
        value.wrapping_neg()
    } else {
        value
    })
}

fn parse_f64_prefix_opt(bytes: &[u8]) -> Option<f64> {
    let start = skip_space(bytes);
    let mut index = start;
    if matches!(bytes.get(index).copied(), Some(b'+') | Some(b'-')) {
        index += 1;
    }
    let mut digits = false;
    while bytes.get(index).is_some_and(|byte| byte.is_ascii_digit()) {
        digits = true;
        index += 1;
    }
    if bytes.get(index).copied() == Some(b'.') {
        index += 1;
        while bytes.get(index).is_some_and(|byte| byte.is_ascii_digit()) {
            digits = true;
            index += 1;
        }
    }
    if !digits {
        return None;
    }
    let mut end = index;
    if matches!(bytes.get(index).copied(), Some(b'e') | Some(b'E')) {
        let mut exponent = index + 1;
        if matches!(bytes.get(exponent).copied(), Some(b'+') | Some(b'-')) {
            exponent += 1;
        }
        let mut exponent_digits = false;
        while bytes
            .get(exponent)
            .is_some_and(|byte| byte.is_ascii_digit())
        {
            exponent_digits = true;
            exponent += 1;
        }
        if exponent_digits {
            end = exponent;
        }
    }
    std::str::from_utf8(&bytes[start..end])
        .ok()
        .and_then(|text| text.parse::<f64>().ok())
}

fn parse_i64_prefix(bytes: &[u8]) -> i64 {
    parse_i64_prefix_opt(bytes).unwrap_or(0)
}

pub(crate) fn parse_i32_bytes(src: &[u8]) -> i32 {
    parse_i64_prefix(src) as i32
}

pub(crate) fn parse_i64_bytes(src: &[u8]) -> i64 {
    parse_i64_prefix(src)
}

pub(crate) fn parse_u64_bytes(src: &[u8]) -> u64 {
    parse_u64_prefix_opt(src).unwrap_or(0)
}

pub(crate) fn parse_f32_bytes(src: &[u8]) -> f32 {
    parse_f64_prefix_opt(src).unwrap_or(0.0) as f32
}

fn parse_line_bytes(bytes: &[u8]) -> (Vec<u8>, bool) {
    let mut out = Vec::new();
    let mut inside = false;
    let mut index = 0;
    while index < bytes.len() {
        let byte = bytes[index];
        if byte.is_ascii_whitespace() {
            if inside {
                out.push(byte);
                index += 1;
                continue;
            }
            while index < bytes.len() && bytes[index].is_ascii_whitespace() {
                index += 1;
            }
            continue;
        }
        if byte == b'"' {
            inside = !inside;
        }
        out.push(byte);
        index += 1;
    }
    (out, inside)
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_parse_line(
    dest: *mut u8,
    cap: usize,
    src: *const u8,
    soc: i32,
) -> i32 {
    let (out, inside) = parse_line_bytes(c_bytes(src));
    write_c_bytes(dest, cap, &out);
    if soc != 0 {
        0
    } else {
        i32::from(inside)
    }
}

pub(crate) fn normalize_section_bytes(src: &[u8]) -> Vec<u8> {
    let (mut out, _) = parse_line_bytes(src);
    out.make_ascii_lowercase();
    out
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_normalize_section(
    dest: *mut u8,
    cap: usize,
    src: *const u8,
) -> usize {
    let out = normalize_section_bytes(c_bytes(src));
    write_c_bytes(dest, cap, &out)
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_decorate_line(dest: *mut u8, cap: usize, src: *const u8) -> usize {
    let out = decorate(c_bytes(src));
    write_c_bytes(dest, cap, &out)
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_strip_quotes(dest: *mut u8, cap: usize, src: *const u8) -> usize {
    let out = strip_quotes(c_bytes(src));
    write_c_bytes(dest, cap, out)
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_is_bool(src: *const u8) -> i32 {
    i32::from(is_bool(c_bytes(src)))
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_parse_i32(src: *const u8) -> i32 {
    parse_i32_bytes(c_bytes(src))
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_parse_i64(src: *const u8) -> i64 {
    parse_i64_bytes(c_bytes(src))
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_parse_u64(src: *const u8) -> u64 {
    parse_u64_bytes(c_bytes(src))
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_parse_f32(src: *const u8) -> f32 {
    parse_f32_bytes(c_bytes(src))
}

pub(crate) unsafe fn parse_ints_bytes(
    src: &[u8],
    out: *mut i32,
    count: usize,
    defaults: *const i32,
) -> usize {
    if out.is_null() || count == 0 {
        return 0;
    }
    for index in 0..count {
        *out.add(index) = if defaults.is_null() {
            0
        } else {
            *defaults.add(index)
        };
    }
    let mut parsed = 0;
    for (index, part) in src.split(|&b| b == b',').take(count).enumerate() {
        match parse_i64_prefix_opt(part) {
            Some(value) => {
                *out.add(index) = value as i32;
                parsed += 1;
            }
            None => break,
        }
    }
    parsed
}

pub(crate) unsafe fn parse_floats_bytes(
    src: &[u8],
    out: *mut f32,
    count: usize,
    defaults: *const f32,
) -> usize {
    if out.is_null() || count == 0 {
        return 0;
    }
    for index in 0..count {
        *out.add(index) = if defaults.is_null() {
            0.0
        } else {
            *defaults.add(index)
        };
    }
    let mut parsed = 0;
    for (index, part) in src.split(|&b| b == b',').take(count).enumerate() {
        match parse_f64_prefix_opt(part) {
            Some(value) => {
                *out.add(index) = value as f32;
                parsed += 1;
            }
            None => break,
        }
    }
    parsed
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_parse_ints(
    src: *const u8,
    out: *mut i32,
    count: usize,
    defaults: *const i32,
) -> usize {
    parse_ints_bytes(c_bytes(src), out, count, defaults)
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_parse_floats(
    src: *const u8,
    out: *mut f32,
    count: usize,
    defaults: *const f32,
) -> usize {
    parse_floats_bytes(c_bytes(src), out, count, defaults)
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_format_u64(value: u64, dest: *mut u8, cap: usize) -> usize {
    write_c_bytes(dest, cap, value.to_string().as_bytes())
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_format_i64(value: i64, dest: *mut u8, cap: usize) -> usize {
    write_c_bytes(dest, cap, value.to_string().as_bytes())
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_format_f32(value: f32, dest: *mut u8, cap: usize) -> usize {
    write_c_bytes(dest, cap, format!("{:.6}", value).as_bytes())
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_format_ints(
    values: *const i32,
    count: usize,
    dest: *mut u8,
    cap: usize,
) -> usize {
    if values.is_null() || count == 0 {
        return write_c_bytes(dest, cap, b"");
    }
    let mut out = String::new();
    for index in 0..count {
        if index != 0 {
            out.push(',');
        }
        out.push_str(&(*values.add(index)).to_string());
    }
    write_c_bytes(dest, cap, out.as_bytes())
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_format_floats(
    values: *const f32,
    count: usize,
    dest: *mut u8,
    cap: usize,
) -> usize {
    if values.is_null() || count == 0 {
        return write_c_bytes(dest, cap, b"");
    }
    let mut out = String::new();
    for index in 0..count {
        if index != 0 {
            out.push(',');
        }
        out.push_str(&format!("{:.6}", *values.add(index)));
    }
    write_c_bytes(dest, cap, out.as_bytes())
}
#[repr(C)]
pub struct XrIniItemView {
    pub key: *const u8,
    pub value: *const u8,
}

#[repr(C)]
pub struct XrIniSectionView {
    pub name: *const u8,
    pub items: *const XrIniItemView,
    pub item_count: usize,
    pub crc: u32,
    pub reference: u32,
    pub length: u32,
}

#[repr(C)]
pub struct XrIniTokenView {
    pub name: *const u8,
    pub id: i32,
}

fn push_padded(out: &mut Vec<u8>, data: &[u8], width: usize) {
    out.extend_from_slice(data);
    if data.len() < width {
        out.extend(std::iter::repeat_n(b' ', width - data.len()));
    }
}

unsafe fn format_document_views(views: &[XrIniSectionView], mode: i32, bcheck: i32) -> Vec<u8> {
    let mut out = Vec::new();
    if mode == 0 {
        for view in views {
            out.push(b'[');
            out.extend_from_slice(c_bytes(view.name));
            out.extend_from_slice(b"]\r\n");
            if bcheck != 0 {
                out.extend_from_slice(
                    format!(
                        "; {} {} {}\r\n",
                        view.crc as i32, view.reference as i32, view.length as i32
                    )
                    .as_bytes(),
                );
            }
            if !view.items.is_null() {
                for item in std::slice::from_raw_parts(view.items, view.item_count) {
                    if item.key.is_null() {
                        continue;
                    }
                    let mut line = Vec::new();
                    line.extend_from_slice(b"        ");
                    push_padded(&mut line, c_bytes(item.key), 32);
                    line.extend_from_slice(b" = ");
                    if !item.value.is_null() {
                        let value = decorate(c_bytes(item.value));
                        push_padded(&mut line, &value, 32);
                    }
                    out.extend_from_slice(trim_right(&line));
                    out.extend_from_slice(b"\r\n");
                }
            }
            out.extend_from_slice(b" \r\n");
        }
    } else {
        let mut first = true;
        for view in views {
            if !first {
                out.extend_from_slice(b"\r\n");
            }
            first = false;
            out.push(b'[');
            out.extend_from_slice(c_bytes(view.name));
            out.extend_from_slice(b"]\r\n");
            if !view.items.is_null() {
                for item in std::slice::from_raw_parts(view.items, view.item_count) {
                    if item.key.is_null() {
                        continue;
                    }
                    out.extend_from_slice(c_bytes(item.key));
                    out.extend_from_slice(b" =");
                    if !item.value.is_null() {
                        let value = decorate(c_bytes(item.value));
                        out.push(b' ');
                        out.extend_from_slice(trim_right(&value));
                    }
                    out.extend_from_slice(b"\r\n");
                }
            }
        }
    }
    out
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_format_document(
    sections: *const XrIniSectionView,
    count: usize,
    mode: i32,
    bcheck: i32,
    out: *mut u8,
    cap: usize,
) -> usize {
    let views = if sections.is_null() || count == 0 {
        &[][..]
    } else {
        std::slice::from_raw_parts(sections, count)
    };
    let data = format_document_views(views, mode, bcheck);
    if !out.is_null() && cap > 0 {
        let len = data.len().min(cap);
        std::ptr::copy_nonoverlapping(data.as_ptr(), out, len);
    }
    data.len()
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_lookup_token(
    value: *const u8,
    tokens: *const XrIniTokenView,
) -> i32 {
    if value.is_null() || tokens.is_null() {
        return 0;
    }
    let value = c_bytes(value);
    let mut index = 0;
    loop {
        let token = &*tokens.add(index);
        if token.name.is_null() {
            return 0;
        }
        if c_bytes(token.name).eq_ignore_ascii_case(value) {
            return token.id;
        }
        index += 1;
    }
}

static EMPTY_TOKEN_NAME: [u8; 1] = [0];

#[no_mangle]
pub unsafe extern "C" fn xr_ini_token_name(tokens: *const XrIniTokenView, key: i32) -> *const u8 {
    if tokens.is_null() {
        return EMPTY_TOKEN_NAME.as_ptr();
    }
    let mut index = 0usize;
    loop {
        let token = &*tokens.add(index);
        if token.name.is_null() {
            return EMPTY_TOKEN_NAME.as_ptr();
        }
        if token.id == key {
            return token.name;
        }
        index += 1;
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_ini_token_id(tokens: *const XrIniTokenView, key: *const u8) -> i32 {
    if tokens.is_null() || key.is_null() {
        return -1;
    }
    let key = CStr::from_ptr(key.cast()).to_bytes();
    let mut index = 0usize;
    loop {
        let token = &*tokens.add(index);
        if token.name.is_null() {
            return -1;
        }
        if c_bytes(token.name).eq_ignore_ascii_case(key) {
            return token.id;
        }
        index += 1;
    }
}

#[allow(dead_code)]
fn cmp_bytes(a: &[u8], b: &[u8]) -> Ordering {
    a.cmp(b)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn text(s: &str) -> Vec<u8> {
        s.as_bytes().to_vec()
    }

    #[test]
    fn basic_parse_and_lookup() {
        let src = b"\
[MySect]\r\n\
Key1 = Value1\r\n\
Key2 = \"multi word\"\r\n\
\r\n\
[other]\r\n\
x = 1\r\n";
        let ini = parse(src, b"").unwrap();
        assert_eq!(ini.section_count(), 2);
        assert!(ini.section_exists(b"MySect"));
        assert!(ini.section_exists(b"mysect"));
        assert_eq!(ini.get(b"mysect", b"Key1").unwrap(), b"Value1");
        assert_eq!(ini.get(b"MYSECT", b"Key2").unwrap(), b"\"multi word\"");
        assert_eq!(ini.get_string_wb(b"MySect", b"Key2"), b"multi word");
        assert!(!ini.line_exists(b"MySect", b"key1"));
        assert_eq!(ini.line_count(b"MySect"), 2);
        assert_eq!(ini.get(b"missing", b"x"), None);
    }

    #[test]
    fn exact_value_pointer_preserves_empty_lines() {
        let ini = parse(b"[a]\r\nempty =\r\nName = value\r\n", b"").unwrap();
        let empty = ini.value_ptr_exact(b"A", b"empty").expect("line exists");
        assert!(empty.is_null());
        let value = ini.value_ptr_exact(b"a", b"Name").expect("line exists");
        assert_eq!(
            unsafe { std::ffi::CStr::from_ptr(value as *const _) }.to_bytes(),
            b"value"
        );
        assert!(ini.value_ptr_exact(b"a", b"name").is_none());
    }

    #[test]
    fn comments_and_quotes() {
        let src = b"\
[a]\r\n\
k1 = v1 ; trailing\r\n\
k2 = v2 // trailing\r\n\
k3 = \"a;b\"\r\n\
k4 = \"http://x\" ; c\r\n";
        let ini = parse(src, b"").unwrap();
        assert_eq!(ini.get(b"a", b"k1").unwrap(), b"v1");
        assert_eq!(ini.get(b"a", b"k2").unwrap(), b"v2");
        assert_eq!(ini.get(b"a", b"k3").unwrap(), b"\"a;b\"");
        assert_eq!(ini.get(b"a", b"k4").unwrap(), b"\"http://x\";c");
    }

    #[test]
    fn multiline_quoted_value() {
        let src = b"\
[a]\r\n\
text = \"line one\r\n\
line two\"\r\n\
next = 5\r\n";
        let ini = parse(src, b"").unwrap();
        assert_eq!(ini.get(b"a", b"text").unwrap(), b"\"line one\r\nline two\"");
        assert_eq!(ini.get(b"a", b"next").unwrap(), b"5");
    }

    #[test]
    fn include_and_inheritance() {
        let base = text("[base]\r\na = 1\r\nshared = base\r\n");
        let src = b"[child]:base\r\na = 2\r\nb = 3\r\n";
        let mut loader = |path: &[u8]| {
            if path == b"data\\base.ltx" {
                Some(base.clone())
            } else {
                None
            }
        };
        let text_with_include = b"#include \"base.ltx\"\r\n[child]:base\r\na = 2\r\nb = 3\r\n";
        let ini = parse_with_loader(text_with_include, b"data\\", &mut loader).unwrap();
        let _ = src;
        assert_eq!(ini.get(b"base", b"a").unwrap(), b"1");
        assert_eq!(ini.get(b"child", b"a").unwrap(), b"2");
        assert_eq!(ini.get(b"child", b"shared").unwrap(), b"base");
        assert_eq!(ini.get(b"child", b"b").unwrap(), b"3");
        assert!(ini.section_exists(b"base"));
    }

    #[test]
    fn duplicate_section_is_error() {
        let src = b"[a]\r\nx=1\r\n[a]\r\ny=2\r\n";
        assert!(matches!(
            parse(src, b""),
            Err(IniError::DuplicateSection(_))
        ));
    }

    #[test]
    fn ensure_section_creates_only_missing_sections() {
        let mut ini = parse(b"[a]\r\nx = 1\r\n[b]\r\ny = 2\r\n", b"").unwrap();
        assert_eq!(ini.ensure_section(b"a"), (0, false));
        assert_eq!(ini.ensure_section(b"B"), (1, false));
        assert_eq!(ini.ensure_section(b"C"), (2, true));
        assert_eq!(ini.section_count(), 3);
        assert_eq!(ini.section_index(b"c"), Some(2));
    }

    #[test]
    fn set_and_remove() {
        let mut ini = parse(b"[a]\r\nx = 1\r\n", b"").unwrap();
        ini.set_string(b"A", b"y", b"2");
        assert_eq!(ini.get(b"a", b"y").unwrap(), b"2");
        ini.set_string(b"a", b"x", b"9");
        assert_eq!(ini.get(b"a", b"x").unwrap(), b"9");
        ini.remove_line(b"a", b"x");
        assert!(!ini.line_exists(b"a", b"x"));
        assert!(ini.line_exists(b"a", b"y"));
        ini.set_string(b"new", b"k", b"v");
        assert!(ini.section_exists(b"new"));
    }

    #[test]
    fn bool_values() {
        assert!(is_bool(b"on"));
        assert!(is_bool(b"TRUE"));
        assert!(is_bool(b"yes"));
        assert!(is_bool(b"1"));
        assert!(!is_bool(b"0"));
        assert!(!is_bool(b"off"));
        let ini = parse(b"[a]\r\nflag = YES\r\n", b"").unwrap();
        assert!(ini.get_bool(b"a", b"flag"));
    }

    #[test]
    fn serialize_formats() {
        let src = b"[b]\r\nk=1,2\r\n[z]\r\nempty=\r\n";
        let ini = parse(src, b"").unwrap();
        let get_as_string = String::from_utf8(ini.to_string_get_as_string()).unwrap();
        assert_eq!(get_as_string, "[b]\r\nk = 1, 2\r\n\r\n[z]\r\nempty =\r\n");
        let saved = String::from_utf8(ini.to_string_save()).unwrap();
        assert!(saved.contains("[b]\r\n"));
        assert!(saved.contains("1, 2"));
        assert!(saved.contains("\r\n \r\n"));
        assert!(!saved.contains(" = \r\n"));
    }

    fn c_value(buffer: &[u8]) -> &[u8] {
        let len = buffer.iter().position(|&b| b == 0).unwrap();
        &buffer[..len]
    }

    #[test]
    fn ffi_parse_line_matches_cpp() {
        let mut buffer = [0u8; 64];
        let src = b"  a  \"b c\"  \0";
        let open = unsafe { xr_ini_parse_line(buffer.as_mut_ptr(), buffer.len(), src.as_ptr(), 0) };
        assert_eq!(open, 0);
        assert_eq!(c_value(&buffer), b"a\"b c\"");

        let soc = unsafe { xr_ini_parse_line(buffer.as_mut_ptr(), buffer.len(), src.as_ptr(), 1) };
        assert_eq!(soc, 0);
        assert_eq!(c_value(&buffer), b"a\"b c\"");

        let src = b" a \"b \0";
        let open = unsafe { xr_ini_parse_line(buffer.as_mut_ptr(), buffer.len(), src.as_ptr(), 0) };
        assert_eq!(open, 1);
        assert_eq!(c_value(&buffer), b"a\"b ");
    }

    #[test]
    fn ffi_normalize_section_matches_parse_and_lowercase() {
        let mut buffer = [0u8; 64];
        let src = b"  MySection  \"Quoted Name\" \0";
        let written =
            unsafe { xr_ini_normalize_section(buffer.as_mut_ptr(), buffer.len(), src.as_ptr()) };
        assert_eq!(written, b"mysection\"quoted name\"".len());
        assert_eq!(c_value(&buffer), b"mysection\"quoted name\"");

        let src = b"  ABC  \0";
        unsafe {
            xr_ini_normalize_section(buffer.as_mut_ptr(), buffer.len(), src.as_ptr());
        }
        assert_eq!(c_value(&buffer), b"abc");
    }

    #[test]
    fn ffi_decorate_and_strip_quotes() {
        let mut buffer = [0u8; 64];
        let src = b"1,2,\"3,4\"\0";
        unsafe {
            xr_ini_decorate_line(buffer.as_mut_ptr(), buffer.len(), src.as_ptr());
        }
        assert_eq!(c_value(&buffer), b"1, 2, \"3,4\"");

        let src = b"\"abc\"\0";
        unsafe {
            xr_ini_strip_quotes(buffer.as_mut_ptr(), buffer.len(), src.as_ptr());
        }
        assert_eq!(c_value(&buffer), b"abc");
    }

    #[test]
    fn ffi_numbers_and_bools() {
        unsafe {
            assert_eq!(xr_ini_parse_i32(b" -42abc\0".as_ptr()), -42);
            assert_eq!(xr_ini_parse_i64(b"-9000000000\0".as_ptr()), -9_000_000_000);
            assert_eq!(
                xr_ini_parse_u64(b"18446744073709551615\0".as_ptr()),
                u64::MAX
            );
            assert_eq!(xr_ini_parse_f32(b"3.5xyz\0".as_ptr()), 3.5);
            assert_eq!(xr_ini_is_bool(b"TRUE\0".as_ptr()), 1);
            assert_eq!(xr_ini_is_bool(b"off\0".as_ptr()), 0);
        }
    }

    #[test]
    fn ffi_parse_vectors_and_colors() {
        let defaults = [0i32, 0, 0, 255];
        let mut ints = [0i32; 4];
        let parsed = unsafe {
            xr_ini_parse_ints(b"1,2\0".as_ptr(), ints.as_mut_ptr(), 4, defaults.as_ptr())
        };
        assert_eq!(parsed, 2);
        assert_eq!(ints, [1, 2, 0, 255]);

        let defaults = [0.5f32, 0.5, 0.5, 0.5];
        let mut floats = [0.0f32; 4];
        let parsed = unsafe {
            xr_ini_parse_floats(
                b"1.5,-2e2\0".as_ptr(),
                floats.as_mut_ptr(),
                4,
                defaults.as_ptr(),
            )
        };
        assert_eq!(parsed, 2);
        assert_eq!(floats, [1.5, -200.0, 0.5, 0.5]);
    }

    #[test]
    fn formats_scalar_values() {
        let mut buffer = [0u8; 128];
        unsafe {
            xr_ini_format_u64(u64::MAX, buffer.as_mut_ptr(), buffer.len());
            assert_eq!(
                CStr::from_ptr(buffer.as_ptr() as *const i8)
                    .to_str()
                    .unwrap(),
                u64::MAX.to_string()
            );
            xr_ini_format_i64(-42, buffer.as_mut_ptr(), buffer.len());
            assert_eq!(
                CStr::from_ptr(buffer.as_ptr() as *const i8)
                    .to_str()
                    .unwrap(),
                "-42"
            );
            xr_ini_format_f32(1.5, buffer.as_mut_ptr(), buffer.len());
            assert_eq!(
                CStr::from_ptr(buffer.as_ptr() as *const i8)
                    .to_str()
                    .unwrap(),
                "1.500000"
            );
        }
    }

    #[test]
    fn formats_vector_values() {
        let mut buffer = [0u8; 128];
        let ints = [1, 2, 3, 4];
        let floats = [1.0f32, -2.5, 3.25];
        unsafe {
            xr_ini_format_ints(ints.as_ptr(), ints.len(), buffer.as_mut_ptr(), buffer.len());
            assert_eq!(
                CStr::from_ptr(buffer.as_ptr() as *const i8)
                    .to_str()
                    .unwrap(),
                "1,2,3,4"
            );
            xr_ini_format_floats(
                floats.as_ptr(),
                floats.len(),
                buffer.as_mut_ptr(),
                buffer.len(),
            );
            assert_eq!(
                CStr::from_ptr(buffer.as_ptr() as *const i8)
                    .to_str()
                    .unwrap(),
                "1.000000,-2.500000,3.250000"
            );
        }
    }
    #[test]
    fn ffi_formats_document_views() {
        let items = [
            XrIniItemView {
                key: b"k\0".as_ptr(),
                value: b"1,2\0".as_ptr(),
            },
            XrIniItemView {
                key: b"empty\0".as_ptr(),
                value: std::ptr::null(),
            },
        ];
        let section = XrIniSectionView {
            name: b"s\0".as_ptr(),
            items: items.as_ptr(),
            item_count: items.len(),
            crc: 1,
            reference: 2,
            length: 3,
        };

        let size = unsafe { xr_ini_format_document(&section, 1, 0, 0, std::ptr::null_mut(), 0) };
        let mut buffer = vec![0u8; size];
        let written =
            unsafe { xr_ini_format_document(&section, 1, 0, 0, buffer.as_mut_ptr(), buffer.len()) };
        assert_eq!(written, size);
        let saved = String::from_utf8(buffer).unwrap();
        assert_eq!(
            saved,
            format!(
                "[s]\r\n        k{} = 1, 2\r\n        empty{} =\r\n \r\n",
                " ".repeat(31),
                " ".repeat(27)
            )
        );

        let with_check = {
            let size =
                unsafe { xr_ini_format_document(&section, 1, 0, 1, std::ptr::null_mut(), 0) };
            let mut buffer = vec![0u8; size];
            unsafe { xr_ini_format_document(&section, 1, 0, 1, buffer.as_mut_ptr(), buffer.len()) };
            String::from_utf8(buffer).unwrap()
        };
        assert!(with_check.starts_with("[s]\r\n; 1 2 3\r\n"));

        let size = unsafe { xr_ini_format_document(&section, 1, 1, 0, std::ptr::null_mut(), 0) };
        let mut buffer = vec![0u8; size];
        unsafe { xr_ini_format_document(&section, 1, 1, 0, buffer.as_mut_ptr(), buffer.len()) };
        assert_eq!(buffer, b"[s]\r\nk = 1, 2\r\nempty =\r\n");
    }

    #[test]
    fn ffi_lookup_token_is_case_insensitive() {
        let tokens = [
            XrIniTokenView {
                name: b"off\0".as_ptr(),
                id: 7,
            },
            XrIniTokenView {
                name: b"on\0".as_ptr(),
                id: 9,
            },
            XrIniTokenView {
                name: std::ptr::null(),
                id: 0,
            },
        ];
        unsafe {
            assert_eq!(xr_ini_lookup_token(b"ON\0".as_ptr(), tokens.as_ptr()), 9);
            assert_eq!(
                xr_ini_lookup_token(b"missing\0".as_ptr(), tokens.as_ptr()),
                0
            );
        }
    }

    #[test]
    fn ffi_token_name_and_id_match_cpp() {
        let tokens = [
            XrIniTokenView {
                name: b"off\0".as_ptr(),
                id: 7,
            },
            XrIniTokenView {
                name: b"on\0".as_ptr(),
                id: 9,
            },
            XrIniTokenView {
                name: std::ptr::null(),
                id: 0,
            },
        ];
        unsafe {
            assert_eq!(
                std::ffi::CStr::from_ptr(xr_ini_token_name(tokens.as_ptr(), 9).cast()).to_bytes(),
                b"on"
            );
            assert_eq!(
                std::ffi::CStr::from_ptr(xr_ini_token_name(tokens.as_ptr(), 99).cast()).to_bytes(),
                b""
            );
            assert_eq!(xr_ini_token_id(tokens.as_ptr(), b"ON\0".as_ptr()), 9);
            assert_eq!(xr_ini_token_id(tokens.as_ptr(), b"missing\0".as_ptr()), -1);
            assert_eq!(xr_ini_token_id(tokens.as_ptr(), std::ptr::null()), -1);
        }
    }
}
