use std::borrow::Cow;
use std::fmt;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct XmlAttribute {
    pub name: String,
    pub value: String,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct XmlNode {
    pub name: String,
    pub text: String,
    pub has_text: bool,
    pub attributes: Vec<XmlAttribute>,
    pub children: Vec<u32>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct XmlError {
    message: String,
}

impl XmlError {
    fn new(message: impl Into<String>) -> Self {
        Self {
            message: message.into(),
        }
    }
}

impl fmt::Display for XmlError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(&self.message)
    }
}

impl std::error::Error for XmlError {}

fn decode_source(text: &[u8]) -> (Cow<'_, str>, bool) {
    let text = text.strip_prefix(&[0xEF, 0xBB, 0xBF]).unwrap_or(text);
    match std::str::from_utf8(text) {
        Ok(source) => (Cow::Borrowed(source), false),
        Err(_) => {
            let (decoded, _, _) = encoding_rs::WINDOWS_1251.decode(text);
            (Cow::Owned(decoded.into_owned()), true)
        }
    }
}

fn strip_comments(source: &str) -> Cow<'_, str> {
    if !source.contains("<!--") {
        return Cow::Borrowed(source);
    }

    let mut output = String::with_capacity(source.len());
    let mut start = 0;
    while let Some(open) = source[start..].find("<!--") {
        let open = start + open;
        output.push_str(&source[start..open]);
        let Some(close) = source[open + 4..].find("-->") else {
            return Cow::Owned(output);
        };
        start = open + 4 + close + 3;
    }
    output.push_str(&source[start..]);
    Cow::Owned(output)
}

fn fix_duplicate_quotes(source: &str) -> Cow<'_, str> {
    let bytes = source.as_bytes();
    let mut output = None;
    let mut start = 0;
    let mut index = 0;

    while index + 2 < bytes.len() {
        if bytes[index] == b'"'
            && bytes[index + 1] == b'"'
            && bytes[index + 2] == b'>'
            && !(index > 0 && bytes[index - 1] == b'=')
        {
            let output = output.get_or_insert_with(|| String::with_capacity(source.len()));
            output.push_str(&source[start..=index]);
            start = index + 2;
            index += 2;
        } else {
            index += 1;
        }
    }

    match output {
        Some(mut output) => {
            output.push_str(&source[start..]);
            Cow::Owned(output)
        }
        None => Cow::Borrowed(source),
    }
}

fn valid_entity(bytes: &[u8], start: usize) -> bool {
    let mut index = start;
    if index >= bytes.len() || bytes[index] != b'#' {
        const ENTITIES: [&[u8]; 5] = [b"amp;", b"lt;", b"gt;", b"quot;", b"apos;"];
        return ENTITIES
            .iter()
            .any(|entity| bytes[index..].starts_with(entity));
    }

    index += 1;
    if index < bytes.len() && (bytes[index] == b'x' || bytes[index] == b'X') {
        index += 1;
        let digits = index;
        while index < bytes.len() && bytes[index].is_ascii_hexdigit() {
            index += 1;
        }
        return index > digits && index < bytes.len() && bytes[index] == b';';
    }

    let digits = index;
    while index < bytes.len() && bytes[index].is_ascii_digit() {
        index += 1;
    }
    index > digits && index < bytes.len() && bytes[index] == b';'
}

fn valid_markup_start(byte: Option<&u8>) -> bool {
    byte.is_some_and(|byte| {
        byte.is_ascii_alphabetic() || matches!(*byte, b'_' | b':' | b'/' | b'!' | b'?')
    })
}

fn sanitize_entities(source: &str) -> Cow<'_, str> {
    let bytes = source.as_bytes();
    let mut output = None;
    let mut start = 0;

    for (index, byte) in bytes.iter().enumerate() {
        let replacement = match *byte {
            b'&' if !valid_entity(bytes, index + 1) => "&amp;",
            b'<' if !valid_markup_start(bytes.get(index + 1)) => "&lt;",
            _ => continue,
        };

        let output = output.get_or_insert_with(|| String::with_capacity(source.len() + 16));
        output.push_str(&source[start..index]);
        output.push_str(replacement);
        start = index + 1;
    }

    match output {
        Some(mut output) => {
            output.push_str(&source[start..]);
            Cow::Owned(output)
        }
        None => Cow::Borrowed(source),
    }
}

pub fn parse(text: &[u8]) -> Result<Vec<XmlNode>, XmlError> {
    parse_with_encoding(text).map(|(nodes, _)| nodes)
}

pub fn parse_with_encoding(text: &[u8]) -> Result<(Vec<XmlNode>, bool), XmlError> {
    let (decoded, windows_1251) = decode_source(text);
    let without_comments = strip_comments(&decoded);
    let without_duplicate_quotes = fix_duplicate_quotes(&without_comments);
    let source = sanitize_entities(&without_duplicate_quotes);
    let document = roxmltree::Document::parse(&source)
        .map_err(|err| XmlError::new(format!("XML parse error: {err}")))?;
    let root = document
        .root()
        .first_element_child()
        .ok_or_else(|| XmlError::new("XML has no root element"))?;
    let mut nodes = Vec::new();
    build_node(root, &mut nodes);
    Ok((nodes, windows_1251))
}

fn build_node(node: roxmltree::Node<'_, '_>, nodes: &mut Vec<XmlNode>) -> u32 {
    let index = nodes.len() as u32;
    let mut xml_node = XmlNode {
        name: node.tag_name().name().to_owned(),
        text: String::new(),
        has_text: false,
        attributes: node
            .attributes()
            .map(|attribute| XmlAttribute {
                name: attribute.name().to_owned(),
                value: attribute.value().to_owned(),
            })
            .collect(),
        children: Vec::new(),
    };
    nodes.push(xml_node.clone());

    let mut first = true;
    for child in node.children() {
        if child.is_element() {
            let child_index = build_node(child, nodes);
            xml_node.children.push(child_index);
            first = false;
        } else if child.is_text() {
            if first {
                xml_node.text = child.text().unwrap_or("").to_owned();
                xml_node.has_text = true;
            }
            first = false;
        }
    }

    nodes[index as usize] = xml_node;
    index
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_elements_attributes_and_text() {
        let nodes = parse(
            br#"<w>
                <game_saved x="540" y="27"><text font="arial_14">saved</text></game_saved>
                <empty/>
            </w>"#,
        )
        .unwrap();

        assert_eq!(nodes[0].name, "w");
        assert_eq!(nodes[0].children.len(), 2);
        let saved = &nodes[nodes[0].children[0] as usize];
        assert_eq!(saved.name, "game_saved");
        assert_eq!(saved.attributes[0].name, "x");
        assert_eq!(saved.attributes[0].value, "540");
        let text = &nodes[saved.children[0] as usize];
        assert_eq!(text.name, "text");
        assert_eq!(text.attributes[0].value, "arial_14");
        assert_eq!(text.text, "saved");
        assert!(text.has_text);
        assert!(nodes[nodes[0].children[1] as usize].children.is_empty());
    }

    #[test]
    fn keeps_first_text_node_semantics() {
        let nodes = parse(br#"<w><text>first<b/>second</text></w>"#).unwrap();
        let text = &nodes[1];
        assert_eq!(text.text, "first");
        assert!(text.has_text);
        assert_eq!(text.children.len(), 1);
    }

    #[test]
    fn parses_windows_1251_text() {
        let nodes = parse(b"<w><text>\xCA\xE0\xEA</text></w>").unwrap();
        assert_eq!(nodes[1].text, "\u{41A}\u{430}\u{43A}");
        assert!(nodes[1].has_text);
    }

    #[test]
    fn accepts_bare_ampersands() {
        let nodes = parse(b"<w><text>#$&'()</text></w>").unwrap();
        assert_eq!(nodes[1].text, "#$&'()");
    }

    #[test]
    fn fixes_duplicate_attribute_quote() {
        let nodes = parse(br#"<w a="x""><text>y</text></w>"#).unwrap();
        assert_eq!(nodes[0].attributes[0].value, "x");
        assert_eq!(nodes[1].name, "text");
    }

    #[test]
    fn keeps_empty_attribute() {
        let nodes = parse(br#"<w a=""><text>y</text></w>"#).unwrap();
        assert_eq!(nodes[0].attributes[0].value, "");
    }

    #[test]
    fn strips_malformed_comments() {
        let nodes = parse(b"<w><!--- a -- b --><text>x</text></w>").unwrap();
        assert_eq!(nodes[1].name, "text");
    }

    #[test]
    fn accepts_bare_less_than() {
        let nodes = parse(b"<w><text>1 <=> 2</text></w>").unwrap();
        assert_eq!(nodes[1].text, "1 <=> 2");
    }

    #[test]
    fn preserves_valid_entities() {
        let nodes = parse(b"<w><text>a &amp; b &#65;</text></w>").unwrap();
        assert_eq!(nodes[1].text, "a & b A");
    }

    #[test]
    fn rejects_invalid_xml() {
        assert!(parse(b"<w><a></b></w>").is_err());
    }

    #[test]
    fn reports_windows_1251_source() {
        let (_, windows_1251) = parse_with_encoding(b"<w><text>\xCA\xE0\xEA</text></w>").unwrap();
        assert!(windows_1251);
    }

    #[test]
    fn reports_utf8_source() {
        let (_, windows_1251) = parse_with_encoding(b"<w><text>ASCII</text></w>").unwrap();
        assert!(!windows_1251);
    }


    #[test]
    fn windows_1251_text_roundtrips_to_source_bytes() {
        let source = b"<w><text>\xCA\xE0\xEA</text></w>";
        let (nodes, windows_1251) = parse_with_encoding(source).unwrap();
        assert!(windows_1251);
        let encoded = encoding_rs::WINDOWS_1251.encode(&nodes[1].text).0;
        assert_eq!(&encoded[..], b"\xCA\xE0\xEA");
    }
}

