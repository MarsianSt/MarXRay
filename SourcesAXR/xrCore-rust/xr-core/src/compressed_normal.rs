use std::sync::OnceLock;

const SIGN_MASK: u16 = 0xe000;
const XSIGN_MASK: u16 = 0x8000;
const YSIGN_MASK: u16 = 0x4000;
const ZSIGN_MASK: u16 = 0x2000;
const TOP_MASK: u16 = 0x1f80;
const BOTTOM_MASK: u16 = 0x007f;
const TABLE_SIZE: usize = 0x2000;

fn table() -> &'static [f32; TABLE_SIZE] {
    static TABLE: OnceLock<[f32; TABLE_SIZE]> = OnceLock::new();
    TABLE.get_or_init(|| {
        let mut values = [0.0f32; TABLE_SIZE];
        for (index, value) in values.iter_mut().enumerate() {
            let mut xbits = (index >> 7) as i32;
            let mut ybits = (index & BOTTOM_MASK as usize) as i32;
            if xbits + ybits >= 127 {
                xbits = 127 - xbits;
                ybits = 127 - ybits;
            }
            let x = xbits as f32;
            let y = ybits as f32;
            let z = (126 - xbits - ybits) as f32;
            *value = 1.0 / (y * y + z * z + x * x).sqrt();
        }
        values
    })
}

pub fn initialize() {
    let _ = table();
}

pub fn compress(x: f32, y: f32, z: f32) -> u16 {
    let mut x = x;
    let mut y = y;
    let mut z = z;
    let mut packed = 0u16;

    if x < 0.0 {
        packed |= XSIGN_MASK;
        x = x.abs();
    }
    if y < 0.0 {
        packed |= YSIGN_MASK;
        y = y.abs();
    }
    if z < 0.0 {
        packed |= ZSIGN_MASK;
        z = z.abs();
    }

    let w = 126.0 / (x + y + z);
    let mut xbits = (x * w).floor() as i32;
    let mut ybits = (y * w).floor() as i32;

    if xbits >= 64 {
        xbits = 127 - xbits;
        ybits = 127 - ybits;
    }

    packed |= (xbits as u16) << 7;
    packed |= ybits as u16;
    packed
}

pub fn decompress(packed: u16) -> (f32, f32, f32) {
    let mut xbits = ((packed & TOP_MASK) >> 7) as i32;
    let mut ybits = (packed & BOTTOM_MASK) as i32;

    if xbits + ybits >= 127 {
        xbits = 127 - xbits;
        ybits = 127 - ybits;
    }

    let adjustment = table()[(packed & !SIGN_MASK) as usize];
    let mut x = adjustment * xbits as f32;
    let mut y = adjustment * ybits as f32;
    let mut z = adjustment * (126 - xbits - ybits) as f32;

    if packed & XSIGN_MASK != 0 {
        x = -x.abs();
    }
    if packed & YSIGN_MASK != 0 {
        y = -y.abs();
    }
    if packed & ZSIGN_MASK != 0 {
        z = -z.abs();
    }

    (x, y, z)
}

#[no_mangle]
pub extern "C" fn xr_pv_initialize_statics() {
    initialize();
}

#[no_mangle]
pub extern "C" fn xr_pv_compress(x: f32, y: f32, z: f32) -> u16 {
    compress(x, y, z)
}

#[no_mangle]
pub unsafe extern "C" fn xr_pv_compress_sdir(
    x: f32,
    y: f32,
    z: f32,
    packed: *mut u16,
    magnitude: *mut f32,
) {
    let length = (x * x + y * y + z * z).sqrt();
    let (nx, ny, nz, out_mag) = if length > 0.0000001 {
        (x / length, y / length, z / length, length)
    } else {
        (0.0, 0.0, 1.0, 0.0)
    };
    if !packed.is_null() {
        *packed = compress(nx, ny, nz);
    }
    if !magnitude.is_null() {
        *magnitude = out_mag;
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_pv_decompress(packed: u16, out: *mut f32) {
    if out.is_null() {
        return;
    }
    let (x, y, z) = decompress(packed);
    *out = x;
    *out.add(1) = y;
    *out.add(2) = z;
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn initializes_table() {
        initialize();
        assert!(table()[0] > 0.0);
        assert!(table()[TABLE_SIZE - 1] > 0.0);
    }

    #[test]
    fn round_trips_axis_normals() {
        let packed = compress(0.0, 0.0, 1.0);
        let (x, y, z) = decompress(packed);
        assert!((x * x + y * y + z * z - 1.0).abs() < 0.0001);
        assert!(z > 0.0);

        let packed = compress(0.0, 0.0, -1.0);
        let (_, _, z) = decompress(packed);
        assert!(z < 0.0);
    }

    #[test]
    fn preserves_signs() {
        let (x, y, z) = decompress(0xe000);
        assert!(x <= 0.0);
        assert!(y <= 0.0);
        assert!(z <= 0.0);
    }

    #[test]
    fn sdir_normalizes_and_handles_zero() {
        let mut packed = 0u16;
        let mut magnitude = 0.0f32;
        unsafe {
            xr_pv_compress_sdir(0.0, 0.0, 0.0, &mut packed, &mut magnitude);
        }
        assert_eq!(magnitude, 0.0);
        let (_, _, z) = decompress(packed);
        assert!(z > 0.9);

        unsafe {
            xr_pv_compress_sdir(0.0, 0.0, 2.0, &mut packed, &mut magnitude);
        }
        assert!((magnitude - 2.0).abs() < 0.000001);
        let (_, _, z) = decompress(packed);
        assert!(z > 0.9);
    }
}
