use crate::random32::Random32;
use std::sync::{Mutex, OnceLock};

const ALPHABET_SIZE: u32 = 256;

#[derive(Clone, Copy, PartialEq, Eq)]
enum KeyFlag {
    Russian,
    Worldwide,
}

#[derive(Clone, Copy)]
struct Key {
    table_iterations: u32,
    table_seed: u32,
    encrypt_seed: u32,
}

const KEY_RUSSIAN: Key = Key {
    table_iterations: 2048,
    table_seed: 20_091_958,
    encrypt_seed: 20_031_955,
};

const KEY_WORLDWIDE: Key = Key {
    table_iterations: 1024,
    table_seed: 6_011_979,
    encrypt_seed: 24_031_979,
};

struct TrivialEncryptor {
    key: Key,
    current: KeyFlag,
    alphabet: [u8; ALPHABET_SIZE as usize],
    alphabet_back: [u8; ALPHABET_SIZE as usize],
}

impl TrivialEncryptor {
    fn new() -> Self {
        let mut value = Self {
            key: KEY_WORLDWIDE,
            current: KeyFlag::Worldwide,
            alphabet: [0; ALPHABET_SIZE as usize],
            alphabet_back: [0; ALPHABET_SIZE as usize],
        };
        value.initialize(KeyFlag::Worldwide);
        value
    }

    fn initialize(&mut self, flag: KeyFlag) {
        self.key = match flag {
            KeyFlag::Russian => KEY_RUSSIAN,
            KeyFlag::Worldwide => KEY_WORLDWIDE,
        };
        self.current = flag;

        for (index, value) in self.alphabet.iter_mut().enumerate() {
            *value = index as u8;
        }

        let mut random = Random32::new(self.key.table_seed);
        for _ in 0..self.key.table_iterations {
            let j = random.random(ALPHABET_SIZE) as usize;
            let mut k = random.random(ALPHABET_SIZE) as usize;
            while j == k {
                k = random.random(ALPHABET_SIZE) as usize;
            }
            self.alphabet.swap(j, k);
        }

        for index in 0..ALPHABET_SIZE as usize {
            self.alphabet_back[self.alphabet[index] as usize] = index as u8;
        }
    }

    fn ensure_key(&mut self, flag: KeyFlag) {
        if flag != self.current {
            self.initialize(flag);
        }
    }

    fn encode_byte(&self, random: &mut Random32, value: u8) -> u8 {
        let mask = random.random(ALPHABET_SIZE) as u8;
        self.alphabet[value as usize] ^ mask
    }

    fn decode_byte(&self, random: &mut Random32, value: u8) -> u8 {
        let mask = random.random(ALPHABET_SIZE) as u8;
        self.alphabet_back[(value ^ mask) as usize]
    }
}

fn global() -> &'static Mutex<TrivialEncryptor> {
    static STATE: OnceLock<Mutex<TrivialEncryptor>> = OnceLock::new();
    STATE.get_or_init(|| Mutex::new(TrivialEncryptor::new()))
}

unsafe fn transform(
    source: *const u8,
    source_size: u32,
    destination: *mut u8,
    russian: i32,
    decode: bool,
) -> i32 {
    if source_size == 0 {
        return 1;
    }
    if source.is_null() || destination.is_null() {
        return 0;
    }

    let flag = if russian != 0 {
        KeyFlag::Russian
    } else {
        KeyFlag::Worldwide
    };
    let mut state = match global().lock() {
        Ok(value) => value,
        Err(value) => value.into_inner(),
    };
    state.ensure_key(flag);
    let mut random = Random32::new(state.key.encrypt_seed);
    for index in 0..source_size as usize {
        let value = *source.add(index);
        let output = if decode {
            state.decode_byte(&mut random, value)
        } else {
            state.encode_byte(&mut random, value)
        };
        *destination.add(index) = output;
    }
    1
}

#[no_mangle]
pub unsafe extern "C" fn xr_trivial_encode(
    source: *const u8,
    source_size: u32,
    destination: *mut u8,
    russian: i32,
) -> i32 {
    transform(source, source_size, destination, russian, false)
}

#[no_mangle]
pub unsafe extern "C" fn xr_trivial_decode(
    source: *const u8,
    source_size: u32,
    destination: *mut u8,
    russian: i32,
) -> i32 {
    transform(source, source_size, destination, russian, true)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn worldwide_known_vector() {
        let input: Vec<u8> = (0..16).collect();
        let mut output = vec![0u8; input.len()];
        unsafe {
            assert_eq!(
                xr_trivial_encode(input.as_ptr(), input.len() as u32, output.as_mut_ptr(), 0),
                1
            );
        }
        assert_eq!(
            output,
            vec![162, 71, 250, 239, 91, 61, 218, 156, 26, 184, 80, 123, 230, 156, 106, 209]
        );
    }

    #[test]
    fn russian_known_vector() {
        let input: Vec<u8> = (0..16).collect();
        let mut output = vec![0u8; input.len()];
        unsafe {
            assert_eq!(
                xr_trivial_encode(input.as_ptr(), input.len() as u32, output.as_mut_ptr(), 1),
                1
            );
        }
        assert_eq!(
            output,
            vec![54, 114, 0, 172, 20, 191, 110, 221, 81, 188, 37, 65, 125, 250, 85, 235]
        );
    }

    #[test]
    fn roundtrip_both_keys() {
        let input: Vec<u8> = (0..=255).collect();
        for russian in [0, 1] {
            let mut encrypted = vec![0u8; input.len()];
            let mut decrypted = vec![0u8; input.len()];
            unsafe {
                assert_eq!(
                    xr_trivial_encode(
                        input.as_ptr(),
                        input.len() as u32,
                        encrypted.as_mut_ptr(),
                        russian
                    ),
                    1
                );
                assert_eq!(
                    xr_trivial_decode(
                        encrypted.as_ptr(),
                        encrypted.len() as u32,
                        decrypted.as_mut_ptr(),
                        russian
                    ),
                    1
                );
            }
            assert_eq!(decrypted, input);
        }
    }

    #[test]
    fn supports_in_place_transform() {
        let input: Vec<u8> = (0..32).collect();
        let mut buffer = input.clone();
        unsafe {
            assert_eq!(
                xr_trivial_encode(buffer.as_ptr(), buffer.len() as u32, buffer.as_mut_ptr(), 0),
                1
            );
            assert_eq!(
                xr_trivial_decode(buffer.as_ptr(), buffer.len() as u32, buffer.as_mut_ptr(), 0),
                1
            );
        }
        assert_eq!(buffer, input);
    }

    #[test]
    fn rejects_null_non_empty_input() {
        let mut output = [0u8; 1];
        unsafe {
            assert_eq!(
                xr_trivial_encode(std::ptr::null(), 1, output.as_mut_ptr(), 0),
                0
            );
        }
    }
}
