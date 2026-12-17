use std::ops::{Add, Div, Index, IndexMut, Mul, Neg, Sub};

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Vector2<T> {
    pub x: T,
    pub y: T,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Vector3<T> {
    pub x: T,
    pub y: T,
    pub z: T,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Vector4<T> {
    pub x: T,
    pub y: T,
    pub z: T,
    pub w: T,
}

pub type Fvector2 = Vector2<f32>;
pub type Fvector3 = Vector3<f32>;
pub type Fvector4 = Vector4<f32>;
pub type Dvector2 = Vector2<f64>;
pub type Dvector3 = Vector3<f64>;
pub type Dvector4 = Vector4<f64>;
pub type Ivector2 = Vector2<i32>;
pub type Ivector3 = Vector3<i32>;
pub type Ivector4 = Vector4<i32>;

pub type Fvector = Fvector3;
pub type Dvector = Dvector3;
pub type Ivector = Ivector3;

pub const EPS_S: f32 = 1.0e-7;
pub const EPS: f32 = 1.0e-5;
pub const EPS_L: f32 = 1.0e-3;
pub const PI: f32 = std::f32::consts::PI;
pub const PI_MUL_2: f32 = PI * 2.0;
pub const PI_DIV_2: f32 = PI / 2.0;

impl<T> Vector2<T> {
    pub const fn new(x: T, y: T) -> Self {
        Self { x, y }
    }

    pub fn from_array(value: [T; 2]) -> Self {
        let [x, y] = value;
        Self { x, y }
    }

    pub fn to_array(self) -> [T; 2] {
        [self.x, self.y]
    }

    pub fn map<U>(self, mut map: impl FnMut(T) -> U) -> Vector2<U> {
        Vector2 {
            x: map(self.x),
            y: map(self.y),
        }
    }
}

impl<T> Vector3<T> {
    pub const fn new(x: T, y: T, z: T) -> Self {
        Self { x, y, z }
    }

    pub fn from_array(value: [T; 3]) -> Self {
        let [x, y, z] = value;
        Self { x, y, z }
    }

    pub fn to_array(self) -> [T; 3] {
        [self.x, self.y, self.z]
    }

    pub fn map<U>(self, mut map: impl FnMut(T) -> U) -> Vector3<U> {
        Vector3 {
            x: map(self.x),
            y: map(self.y),
            z: map(self.z),
        }
    }
}

impl<T> Vector4<T> {
    pub const fn new(x: T, y: T, z: T, w: T) -> Self {
        Self { x, y, z, w }
    }

    pub fn from_array(value: [T; 4]) -> Self {
        let [x, y, z, w] = value;
        Self { x, y, z, w }
    }

    pub fn to_array(self) -> [T; 4] {
        [self.x, self.y, self.z, self.w]
    }

    pub fn map<U>(self, mut map: impl FnMut(T) -> U) -> Vector4<U> {
        Vector4 {
            x: map(self.x),
            y: map(self.y),
            z: map(self.z),
            w: map(self.w),
        }
    }
}

impl<T> Index<usize> for Vector2<T> {
    type Output = T;

    fn index(&self, index: usize) -> &Self::Output {
        match index {
            0 => &self.x,
            1 => &self.y,
            _ => panic!("Vector2 index out of range"),
        }
    }
}

impl<T> IndexMut<usize> for Vector2<T> {
    fn index_mut(&mut self, index: usize) -> &mut Self::Output {
        match index {
            0 => &mut self.x,
            1 => &mut self.y,
            _ => panic!("Vector2 index out of range"),
        }
    }
}

impl<T> Index<usize> for Vector3<T> {
    type Output = T;

    fn index(&self, index: usize) -> &Self::Output {
        match index {
            0 => &self.x,
            1 => &self.y,
            2 => &self.z,
            _ => panic!("Vector3 index out of range"),
        }
    }
}

impl<T> IndexMut<usize> for Vector3<T> {
    fn index_mut(&mut self, index: usize) -> &mut Self::Output {
        match index {
            0 => &mut self.x,
            1 => &mut self.y,
            2 => &mut self.z,
            _ => panic!("Vector3 index out of range"),
        }
    }
}

impl<T> Index<usize> for Vector4<T> {
    type Output = T;

    fn index(&self, index: usize) -> &Self::Output {
        match index {
            0 => &self.x,
            1 => &self.y,
            2 => &self.z,
            3 => &self.w,
            _ => panic!("Vector4 index out of range"),
        }
    }
}

impl<T> IndexMut<usize> for Vector4<T> {
    fn index_mut(&mut self, index: usize) -> &mut Self::Output {
        match index {
            0 => &mut self.x,
            1 => &mut self.y,
            2 => &mut self.z,
            3 => &mut self.w,
            _ => panic!("Vector4 index out of range"),
        }
    }
}

impl<T: Add<Output = T>> Add for Vector2<T> {
    type Output = Self;

    fn add(self, rhs: Self) -> Self {
        Self {
            x: self.x + rhs.x,
            y: self.y + rhs.y,
        }
    }
}

impl<T: Sub<Output = T>> Sub for Vector2<T> {
    type Output = Self;

    fn sub(self, rhs: Self) -> Self {
        Self {
            x: self.x - rhs.x,
            y: self.y - rhs.y,
        }
    }
}

impl<T: Mul<Output = T>> Mul for Vector2<T> {
    type Output = Self;

    fn mul(self, rhs: Self) -> Self {
        Self {
            x: self.x * rhs.x,
            y: self.y * rhs.y,
        }
    }
}

impl<T: Div<Output = T>> Div for Vector2<T> {
    type Output = Self;

    fn div(self, rhs: Self) -> Self {
        Self {
            x: self.x / rhs.x,
            y: self.y / rhs.y,
        }
    }
}

impl<T: Add<Output = T>> Add for Vector3<T> {
    type Output = Self;

    fn add(self, rhs: Self) -> Self {
        Self {
            x: self.x + rhs.x,
            y: self.y + rhs.y,
            z: self.z + rhs.z,
        }
    }
}

impl<T: Sub<Output = T>> Sub for Vector3<T> {
    type Output = Self;

    fn sub(self, rhs: Self) -> Self {
        Self {
            x: self.x - rhs.x,
            y: self.y - rhs.y,
            z: self.z - rhs.z,
        }
    }
}

impl<T: Mul<Output = T>> Mul for Vector3<T> {
    type Output = Self;

    fn mul(self, rhs: Self) -> Self {
        Self {
            x: self.x * rhs.x,
            y: self.y * rhs.y,
            z: self.z * rhs.z,
        }
    }
}

impl<T: Div<Output = T>> Div for Vector3<T> {
    type Output = Self;

    fn div(self, rhs: Self) -> Self {
        Self {
            x: self.x / rhs.x,
            y: self.y / rhs.y,
            z: self.z / rhs.z,
        }
    }
}

impl<T: Add<Output = T>> Add for Vector4<T> {
    type Output = Self;

    fn add(self, rhs: Self) -> Self {
        Self {
            x: self.x + rhs.x,
            y: self.y + rhs.y,
            z: self.z + rhs.z,
            w: self.w + rhs.w,
        }
    }
}

impl<T: Sub<Output = T>> Sub for Vector4<T> {
    type Output = Self;

    fn sub(self, rhs: Self) -> Self {
        Self {
            x: self.x - rhs.x,
            y: self.y - rhs.y,
            z: self.z - rhs.z,
            w: self.w - rhs.w,
        }
    }
}

impl<T: Mul<Output = T>> Mul for Vector4<T> {
    type Output = Self;

    fn mul(self, rhs: Self) -> Self {
        Self {
            x: self.x * rhs.x,
            y: self.y * rhs.y,
            z: self.z * rhs.z,
            w: self.w * rhs.w,
        }
    }
}

impl<T: Div<Output = T>> Div for Vector4<T> {
    type Output = Self;

    fn div(self, rhs: Self) -> Self {
        Self {
            x: self.x / rhs.x,
            y: self.y / rhs.y,
            z: self.z / rhs.z,
            w: self.w / rhs.w,
        }
    }
}

macro_rules! impl_scalar_ops {
    ($vector:ident { $($field:ident),+ }) => {
        impl<T: Copy + Add<Output = T>> Add<T> for $vector<T> {
            type Output = Self;

            fn add(self, rhs: T) -> Self {
                Self { $($field: self.$field + rhs),+ }
            }
        }

        impl<T: Copy + Sub<Output = T>> Sub<T> for $vector<T> {
            type Output = Self;

            fn sub(self, rhs: T) -> Self {
                Self { $($field: self.$field - rhs),+ }
            }
        }

        impl<T: Copy + Mul<Output = T>> Mul<T> for $vector<T> {
            type Output = Self;

            fn mul(self, rhs: T) -> Self {
                Self { $($field: self.$field * rhs),+ }
            }
        }

        impl<T: Copy + Div<Output = T>> Div<T> for $vector<T> {
            type Output = Self;

            fn div(self, rhs: T) -> Self {
                Self { $($field: self.$field / rhs),+ }
            }
        }
    };
}

impl_scalar_ops!(Vector2 { x, y });
impl_scalar_ops!(Vector3 { x, y, z });
impl_scalar_ops!(Vector4 { x, y, z, w });

impl<T: Neg<Output = T>> Neg for Vector2<T> {
    type Output = Self;

    fn neg(self) -> Self {
        Self {
            x: -self.x,
            y: -self.y,
        }
    }
}

impl<T: Neg<Output = T>> Neg for Vector3<T> {
    type Output = Self;

    fn neg(self) -> Self {
        Self {
            x: -self.x,
            y: -self.y,
            z: -self.z,
        }
    }
}

impl<T: Neg<Output = T>> Neg for Vector4<T> {
    type Output = Self;

    fn neg(self) -> Self {
        Self {
            x: -self.x,
            y: -self.y,
            z: -self.z,
            w: -self.w,
        }
    }
}

impl<T: Copy + Add<Output = T> + Mul<Output = T>> Vector2<T> {
    pub fn dot(self, rhs: Self) -> T {
        self.x * rhs.x + self.y * rhs.y
    }

    pub fn square_magnitude(self) -> T {
        self.dot(self)
    }
}

impl<T: Copy + PartialOrd> Vector2<T> {
    pub fn min(self, rhs: Self) -> Self {
        Self {
            x: min_value(self.x, rhs.x),
            y: min_value(self.y, rhs.y),
        }
    }

    pub fn max(self, rhs: Self) -> Self {
        Self {
            x: max_value(self.x, rhs.x),
            y: max_value(self.y, rhs.y),
        }
    }
}

impl<T: Copy + Sub<Output = T> + Add<Output = T> + Mul<Output = T> + NumericOne> Vector2<T> {
    pub fn mad(self, direction: Self, scale: T) -> Self {
        self + direction * scale
    }

    pub fn lerp(self, rhs: Self, t: T) -> Self {
        let inv = T::one() - t;
        self * inv + rhs * t
    }
}

impl<T: Copy + Add<Output = T> + Mul<Output = T>> Vector3<T> {
    pub fn dot(self, rhs: Self) -> T {
        self.x * rhs.x + self.y * rhs.y + self.z * rhs.z
    }

    pub fn square_magnitude(self) -> T {
        self.dot(self)
    }
}

impl<T: Copy + Sub<Output = T> + Mul<Output = T>> Vector3<T> {
    pub fn cross(self, rhs: Self) -> Self {
        Self {
            x: self.y * rhs.z - self.z * rhs.y,
            y: self.z * rhs.x - self.x * rhs.z,
            z: self.x * rhs.y - self.y * rhs.x,
        }
    }
}

impl<T: Copy + PartialOrd> Vector3<T> {
    pub fn min(self, rhs: Self) -> Self {
        Self {
            x: min_value(self.x, rhs.x),
            y: min_value(self.y, rhs.y),
            z: min_value(self.z, rhs.z),
        }
    }

    pub fn max(self, rhs: Self) -> Self {
        Self {
            x: max_value(self.x, rhs.x),
            y: max_value(self.y, rhs.y),
            z: max_value(self.z, rhs.z),
        }
    }
}

impl<T: Copy + Sub<Output = T> + Add<Output = T> + Mul<Output = T> + NumericOne> Vector3<T> {
    pub fn mad(self, direction: Self, scale: T) -> Self {
        self + direction * scale
    }

    pub fn lerp(self, rhs: Self, t: T) -> Self {
        let inv = T::one() - t;
        self * inv + rhs * t
    }

    pub fn from_bary(v1: Self, v2: Self, v3: Self, u: T, v: T, w: T) -> Self {
        v1 * u + v2 * v + v3 * w
    }
}

impl<T: Copy + Add<Output = T> + Mul<Output = T>> Vector4<T> {
    pub fn dot(self, rhs: Self) -> T {
        self.x * rhs.x + self.y * rhs.y + self.z * rhs.z + self.w * rhs.w
    }

    pub fn square_magnitude(self) -> T {
        self.dot(self)
    }
}

impl<T: Copy + Sub<Output = T> + Add<Output = T> + Mul<Output = T> + NumericOne> Vector4<T> {
    pub fn lerp(self, rhs: Self, t: T) -> Self {
        let inv = T::one() - t;
        self * inv + rhs * t
    }
}

pub trait NumericOne {
    fn one() -> Self;
}

impl NumericOne for f32 {
    fn one() -> Self {
        1.0
    }
}

impl NumericOne for f64 {
    fn one() -> Self {
        1.0
    }
}

impl NumericOne for i32 {
    fn one() -> Self {
        1
    }
}

fn min_value<T: PartialOrd>(a: T, b: T) -> T {
    if a < b {
        a
    } else {
        b
    }
}

fn max_value<T: PartialOrd>(a: T, b: T) -> T {
    if a > b {
        a
    } else {
        b
    }
}

macro_rules! impl_float_vectors {
    ($t:ty) => {
        impl Vector2<$t> {
            pub fn magnitude(self) -> $t {
                self.square_magnitude().sqrt()
            }

            pub fn normalize(self) -> Self {
                let inv = 1.0 / self.magnitude();
                self * inv
            }

            pub fn normalize_safe(self) -> Self {
                let magnitude = self.square_magnitude();
                if magnitude > <$t>::MIN_POSITIVE {
                    self * (1.0 / magnitude.sqrt())
                } else {
                    self
                }
            }

            pub fn distance_to(self, rhs: Self) -> $t {
                (self - rhs).magnitude()
            }

            pub fn get_h(self) -> $t {
                if self.y.abs() < EPS_S as $t {
                    if self.x.abs() < EPS_S as $t {
                        0.0
                    } else if self.x > 0.0 {
                        -PI_DIV_2 as $t
                    } else {
                        PI_DIV_2 as $t
                    }
                } else if self.y < 0.0 {
                    -((self.x / self.y).atan() - PI as $t)
                } else {
                    -(self.x / self.y).atan()
                }
            }

            pub fn rot90(self) -> Self {
                Self {
                    x: self.y,
                    y: -self.x,
                }
            }
        }

        impl Vector3<$t> {
            pub fn magnitude(self) -> $t {
                self.square_magnitude().sqrt()
            }

            pub fn normalize(self) -> Self {
                self * (1.0 / self.square_magnitude()).sqrt()
            }

            pub fn normalize_safe(self) -> Self {
                let magnitude = self.square_magnitude();
                if magnitude > <$t>::MIN_POSITIVE {
                    self * (1.0 / magnitude).sqrt()
                } else {
                    self
                }
            }

            pub fn set_length(self, length: $t) -> Self {
                self * (length / self.magnitude())
            }

            pub fn distance_to(self, rhs: Self) -> $t {
                (self - rhs).magnitude()
            }

            pub fn distance_to_sqr(self, rhs: Self) -> $t {
                (self - rhs).square_magnitude()
            }

            pub fn distance_to_xz(self, rhs: Self) -> $t {
                let x = self.x - rhs.x;
                let z = self.z - rhs.z;
                (x * x + z * z).sqrt()
            }

            pub fn distance_to_xz_sqr(self, rhs: Self) -> $t {
                let x = self.x - rhs.x;
                let z = self.z - rhs.z;
                x * x + z * z
            }

            pub fn reflect(self, direction: Self, normal: Self) -> Self {
                self.mad(direction, -2.0 * direction.dot(normal))
            }

            pub fn slide(self, direction: Self, normal: Self) -> Self {
                self.mad(direction, -direction.dot(normal))
            }

            pub fn get_h(self) -> $t {
                if self.x.abs() < EPS_S as $t && self.z.abs() < EPS_S as $t {
                    0.0
                } else if self.z.abs() < EPS_S as $t {
                    if self.x > 0.0 {
                        -PI_DIV_2 as $t
                    } else {
                        PI_DIV_2 as $t
                    }
                } else if self.z < 0.0 {
                    -((self.x / self.z).atan() - PI as $t)
                } else {
                    -(self.x / self.z).atan()
                }
            }

            pub fn get_p(self) -> $t {
                if self.x.abs() < EPS_S as $t && self.z.abs() < EPS_S as $t {
                    if self.y.abs() < EPS_S as $t {
                        0.0
                    } else if self.y > 0.0 {
                        PI_DIV_2 as $t
                    } else {
                        -PI_DIV_2 as $t
                    }
                } else {
                    let hyp = (self.x * self.x + self.z * self.z).sqrt();
                    if hyp.abs() < EPS_S as $t {
                        if self.y > 0.0 {
                            PI_DIV_2 as $t
                        } else {
                            -PI_DIV_2 as $t
                        }
                    } else {
                        (self.y / hyp).atan()
                    }
                }
            }

            pub fn set_hp(self, h: $t, p: $t) -> Self {
                let ch = h.cos();
                let cp = p.cos();
                let sh = h.sin();
                let sp = p.sin();
                Self {
                    x: -cp * sh,
                    y: sp,
                    z: cp * ch,
                }
            }
        }

        impl Vector4<$t> {
            pub fn magnitude(self) -> $t {
                self.square_magnitude().sqrt()
            }

            pub fn normalize(self) -> Self {
                self * (1.0 / self.magnitude())
            }

            pub fn normalize_as_plane(self) -> Self {
                self * (1.0 / (self.x * self.x + self.y * self.y + self.z * self.z).sqrt())
            }
        }
    };
}

impl_float_vectors!(f32);
impl_float_vectors!(f64);

impl Fvector3 {
    pub fn exact_normalize(self) -> (Self, bool) {
        let a0 = self.x as f64;
        let a1 = self.y as f64;
        let a2 = self.z as f64;
        let sqr_magnitude = a0 * a0 + a1 * a1 + a2 * a2;
        if sqr_magnitude > 1.192092896e-5 {
            let l = 1.0 / sqr_magnitude.sqrt();
            return (
                Self::new((a0 * l) as f32, (a1 * l) as f32, (a2 * l) as f32),
                true,
            );
        }

        let aa0 = a0.abs();
        let aa1 = a1.abs();
        let aa2 = a2.abs();
        if aa1 > aa0 {
            if aa2 > aa1 {
                let a0 = a0 / aa2;
                let a1 = a1 / aa2;
                let l = 1.0 / (a0 * a0 + a1 * a1 + 1.0).sqrt();
                return (
                    Self::new((a0 * l) as f32, (a1 * l) as f32, l.copysign(a2) as f32),
                    true,
                );
            }
            let a0 = a0 / aa1;
            let a2 = a2 / aa1;
            let l = 1.0 / (a0 * a0 + a2 * a2 + 1.0).sqrt();
            return (
                Self::new((a0 * l) as f32, l.copysign(a1) as f32, (a2 * l) as f32),
                true,
            );
        }

        if aa2 > aa0 {
            let a0 = a0 / aa2;
            let a1 = a1 / aa2;
            let l = 1.0 / (a0 * a0 + a1 * a1 + 1.0).sqrt();
            return (
                Self::new((a0 * l) as f32, (a1 * l) as f32, l.copysign(a2) as f32),
                true,
            );
        }

        if aa0 <= 0.0 {
            return (Self::new(0.0, 1.0, 0.0), false);
        }

        let a1 = a1 / aa0;
        let a2 = a2 / aa0;
        let l = 1.0 / (a1 * a1 + a2 * a2 + 1.0).sqrt();
        (
            Self::new(l.copysign(a0) as f32, (a1 * l) as f32, (a2 * l) as f32),
            true,
        )
    }
}

impl From<[f32; 2]> for Fvector2 {
    fn from(value: [f32; 2]) -> Self {
        Self::from_array(value)
    }
}

impl From<[f32; 3]> for Fvector3 {
    fn from(value: [f32; 3]) -> Self {
        Self::from_array(value)
    }
}

impl From<[f32; 4]> for Fvector4 {
    fn from(value: [f32; 4]) -> Self {
        Self::from_array(value)
    }
}

impl From<Fvector2> for [f32; 2] {
    fn from(value: Fvector2) -> Self {
        value.to_array()
    }
}

impl From<Fvector3> for [f32; 3] {
    fn from(value: Fvector3) -> Self {
        value.to_array()
    }
}

impl From<Fvector4> for [f32; 4] {
    fn from(value: Fvector4) -> Self {
        value.to_array()
    }
}

impl From<Dvector3> for Fvector3 {
    fn from(value: Dvector3) -> Self {
        Self {
            x: value.x as f32,
            y: value.y as f32,
            z: value.z as f32,
        }
    }
}

impl From<Fvector3> for Dvector3 {
    fn from(value: Fvector3) -> Self {
        Self {
            x: value.x as f64,
            y: value.y as f64,
            z: value.z as f64,
        }
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_fvector_exact_normalize_raw(value: *mut f32) -> i32 {
    if value.is_null() {
        return 0;
    }
    let vector = Fvector3::new(*value, *value.add(1), *value.add(2));
    let (normalized, ok) = vector.exact_normalize();
    *value = normalized.x;
    *value.add(1) = normalized.y;
    *value.add(2) = normalized.z;
    i32::from(ok)
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::mem::{align_of, size_of};

    fn close(a: f32, b: f32) -> bool {
        (a - b).abs() < 1.0e-5
    }

    #[test]
    fn layout_matches_cpp_vectors() {
        assert_eq!(size_of::<Fvector2>(), 8);
        assert_eq!(size_of::<Fvector3>(), 12);
        assert_eq!(size_of::<Fvector4>(), 16);
        assert_eq!(align_of::<Fvector3>(), 4);
        assert_eq!(size_of::<Ivector4>(), 16);
    }

    #[test]
    fn vector_arithmetic_and_indexing() {
        let a = Fvector3::new(1.0, 2.0, 3.0);
        let b = Fvector3::new(4.0, 5.0, 6.0);
        assert_eq!(a + b, Fvector3::new(5.0, 7.0, 9.0));
        assert_eq!(b - a, Fvector3::new(3.0, 3.0, 3.0));
        assert_eq!(a * 2.0, Fvector3::new(2.0, 4.0, 6.0));
        assert_eq!(b / 2.0, Fvector3::new(2.0, 2.5, 3.0));
        assert_eq!(a.dot(b), 32.0);
        assert_eq!(a.cross(b), Fvector3::new(-3.0, 6.0, -3.0));
        assert_eq!(a[1], 2.0);
        let mut c = a;
        c[2] = 7.0;
        assert_eq!(c.z, 7.0);
    }

    #[test]
    fn vector_normalization_and_distance() {
        let v = Fvector3::new(3.0, 4.0, 0.0);
        assert!(close(v.magnitude(), 5.0));
        let n = v.normalize();
        assert!(close(n.x, 0.6));
        assert!(close(n.y, 0.8));
        assert!(close(n.z, 0.0));
        assert!(close(v.distance_to(Fvector3::new(0.0, 0.0, 0.0)), 5.0));
        assert_eq!(Fvector3::default().normalize_safe(), Fvector3::default());
        assert!(close(v.set_length(10.0).magnitude(), 10.0));
        assert!(close(v.distance_to_xz(Fvector3::new(0.0, 0.0, 0.0)), 3.0));
    }

    #[test]
    fn exact_normalize_matches_cpp_contract() {
        let v = Fvector3::new(3.0, 4.0, 0.0);
        let (normalized, ok) = v.exact_normalize();
        assert!(ok);
        assert!(close(normalized.magnitude(), 1.0));
        assert!(close(normalized.x, 0.6));
        assert!(close(normalized.y, 0.8));

        let (fallback, ok) = Fvector3::default().exact_normalize();
        assert!(!ok);
        assert_eq!(fallback, Fvector3::new(0.0, 1.0, 0.0));
    }

    #[test]
    fn vector_interpolation_and_barycentric() {
        let a = Fvector3::new(0.0, 0.0, 0.0);
        let b = Fvector3::new(10.0, 20.0, 30.0);
        assert_eq!(a.lerp(b, 0.25), Fvector3::new(2.5, 5.0, 7.5));
        assert_eq!(a.mad(b, 2.0), Fvector3::new(20.0, 40.0, 60.0));
        assert_eq!(
            Fvector3::from_bary(a, b, b, 0.5, 0.25, 0.25),
            Fvector3::new(5.0, 10.0, 15.0)
        );
    }

    #[test]
    fn integer_vectors_keep_integer_semantics() {
        let a = Ivector2::new(5, 7);
        let b = Ivector2::new(2, 3);
        assert_eq!(a + b, Ivector2::new(7, 10));
        assert_eq!(a - b, Ivector2::new(3, 4));
        assert_eq!(a * b, Ivector2::new(10, 21));
        assert_eq!(a.dot(b), 31);
        assert_eq!(-a, Ivector2::new(-5, -7));
    }

    #[test]
    fn vector2_angle_and_rotation() {
        assert!(close(Fvector2::new(0.0, 1.0).get_h(), 0.0));
        assert!(close(Fvector2::new(1.0, 0.0).get_h(), -PI_DIV_2));
        assert_eq!(Fvector2::new(1.0, 0.0).rot90(), Fvector2::new(0.0, -1.0));
    }

    #[test]
    fn vector4_plane_and_lerp() {
        let v = Fvector4::new(0.0, 3.0, 4.0, 7.0);
        let n = v.normalize_as_plane();
        assert!(close(n.x, 0.0));
        assert!(close(n.y, 0.6));
        assert!(close(n.z, 0.8));
        assert!(close(n.w, 1.4));
        assert_eq!(
            Fvector4::new(0.0, 0.0, 0.0, 0.0).lerp(Fvector4::new(2.0, 4.0, 6.0, 8.0), 0.5),
            Fvector4::new(1.0, 2.0, 3.0, 4.0)
        );
    }

    #[test]
    fn double_conversion_preserves_components() {
        let f = Fvector3::new(1.25, -2.5, 3.75);
        let d = Dvector3::from(f);
        assert_eq!(Fvector3::from(d), f);
    }
}
