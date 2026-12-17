use super::matrix::Matrix4;
use super::vector::{Fvector3, EPS, EPS_S};

const UNIT_TOLERANCE: f32 = 0.001;
const QZERO_TOLERANCE: f32 = 0.00001;
const TRACE_QZERO_TOLERANCE: f32 = 0.1;

#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Quaternion {
    pub x: f32,
    pub y: f32,
    pub z: f32,
    pub w: f32,
}

pub type Fquaternion = Quaternion;

impl Default for Quaternion {
    fn default() -> Self {
        Self::identity()
    }
}

impl Quaternion {
    pub const fn new(x: f32, y: f32, z: f32, w: f32) -> Self {
        Self { x, y, z, w }
    }

    pub const fn from_wxyz(w: f32, x: f32, y: f32, z: f32) -> Self {
        Self { x, y, z, w }
    }

    pub const fn identity() -> Self {
        Self {
            x: 0.0,
            y: 0.0,
            z: 0.0,
            w: 1.0,
        }
    }

    pub fn set(self, w: f32, x: f32, y: f32, z: f32) -> Self {
        Self { x, y, z, w }
    }

    pub fn magnitude(self) -> f32 {
        self.w * self.w + self.x * self.x + self.y * self.y + self.z * self.z
    }

    pub fn length(self) -> f32 {
        self.magnitude().sqrt()
    }

    pub fn normalize(self) -> Self {
        let length = self.length();
        if length.abs() < QZERO_TOLERANCE {
            return self;
        }
        self * (1.0 / length)
    }

    pub fn is_unit(self) -> bool {
        let magnitude = self.length();
        magnitude < 1.0 + UNIT_TOLERANCE && magnitude > 1.0 - UNIT_TOLERANCE
    }

    pub fn conjugate(self) -> Self {
        Self {
            x: -self.x,
            y: -self.y,
            z: -self.z,
            w: self.w,
        }
    }

    pub fn inverse(self) -> Self {
        self.conjugate()
    }

    pub fn inverse_with_w(self) -> Self {
        Self {
            x: -self.x,
            y: -self.y,
            z: -self.z,
            w: -self.w,
        }
    }

    pub fn rotation(axis: Fvector3, angle: f32) -> Self {
        let half = angle * 0.5;
        let sin = half.sin();
        Self {
            x: sin * axis.x,
            y: sin * axis.y,
            z: sin * axis.z,
            w: half.cos(),
        }
    }

    pub fn rotation_yaw_pitch_roll(yaw: f32, pitch: f32, roll: f32) -> Self {
        let sin_yaw = (yaw * 0.5).sin();
        let cos_yaw = (yaw * 0.5).cos();
        let sin_pitch = (pitch * 0.5).sin();
        let cos_pitch = (pitch * 0.5).cos();
        let sin_roll = (roll * 0.5).sin();
        let cos_roll = (roll * 0.5).cos();
        Self {
            x: sin_roll * cos_pitch * cos_yaw - cos_roll * sin_pitch * sin_yaw,
            y: cos_roll * sin_pitch * cos_yaw + sin_roll * cos_pitch * sin_yaw,
            z: cos_roll * cos_pitch * sin_yaw - sin_roll * sin_pitch * cos_yaw,
            w: cos_roll * cos_pitch * cos_yaw + sin_roll * sin_pitch * sin_yaw,
        }
    }

    pub fn mul(self, rhs: Self) -> Self {
        Self {
            w: self.w * rhs.w - self.x * rhs.x - self.y * rhs.y - self.z * rhs.z,
            x: self.w * rhs.x + self.x * rhs.w + self.y * rhs.z - self.z * rhs.y,
            y: self.w * rhs.y - self.x * rhs.z + self.y * rhs.w + self.z * rhs.x,
            z: self.w * rhs.z + self.x * rhs.y - self.y * rhs.x + self.z * rhs.w,
        }
    }

    pub fn dot(self, rhs: Self) -> f32 {
        self.x * rhs.x + self.y * rhs.y + self.z * rhs.z + self.w * rhs.w
    }

    pub fn rotate_vector(self, value: Fvector3) -> Fvector3 {
        self.to_matrix().transform_dir(value)
    }

    pub fn to_matrix(self) -> Matrix4 {
        Matrix4::identity().rotation_from_quat(self)
    }

    pub fn from_matrix(matrix: Matrix4) -> Self {
        Self::try_from_matrix(matrix).unwrap_or_else(Self::identity)
    }

    pub fn set_matrix_cpp(self, matrix: Matrix4) -> Self {
        Self::try_from_matrix(matrix).unwrap_or(self)
    }

    fn try_from_matrix(matrix: Matrix4) -> Option<Self> {
        let m = matrix.m;
        let trace = m[0][0] + m[1][1] + m[2][2];
        if trace > 0.0 {
            let s = (trace + 1.0).sqrt();
            let inv = 0.5 / s;
            return Some(Self {
                x: (m[2][1] - m[1][2]) * inv,
                y: (m[0][2] - m[2][0]) * inv,
                z: (m[1][0] - m[0][1]) * inv,
                w: s * 0.5,
            });
        }

        let biggest = if m[0][0] > m[1][1] {
            if m[2][2] > m[0][0] {
                2
            } else {
                0
            }
        } else if m[2][2] > m[1][1] {
            2
        } else {
            1
        };

        let from_x = || {
            let s = (m[0][0] - (m[1][1] + m[2][2]) + 1.0).sqrt();
            if s > TRACE_QZERO_TOLERANCE {
                let inv = 0.5 / s;
                Some(Self {
                    x: s * 0.5,
                    y: (m[0][1] + m[1][0]) * inv,
                    z: (m[0][2] + m[2][0]) * inv,
                    w: (m[2][1] - m[1][2]) * inv,
                })
            } else {
                None
            }
        };
        let from_y = || {
            let s = (m[1][1] - (m[2][2] + m[0][0]) + 1.0).sqrt();
            if s > TRACE_QZERO_TOLERANCE {
                let inv = 0.5 / s;
                Some(Self {
                    x: (m[0][1] + m[1][0]) * inv,
                    y: s * 0.5,
                    z: (m[1][2] + m[2][1]) * inv,
                    w: (m[0][2] - m[2][0]) * inv,
                })
            } else {
                None
            }
        };
        let from_z = || {
            let s = (m[2][2] - (m[0][0] + m[1][1]) + 1.0).sqrt();
            if s > TRACE_QZERO_TOLERANCE {
                let inv = 0.5 / s;
                Some(Self {
                    x: (m[0][2] + m[2][0]) * inv,
                    y: (m[1][2] + m[2][1]) * inv,
                    z: s * 0.5,
                    w: (m[1][0] - m[0][1]) * inv,
                })
            } else {
                None
            }
        };

        match biggest {
            0 => from_x().or_else(from_z).or_else(from_y),
            1 => from_y().or_else(from_z).or_else(from_x),
            _ => from_z().or_else(from_x).or_else(from_y),
        }
    }

    pub fn get_axis_angle(self) -> Option<(Fvector3, f32)> {
        let s = (self.x * self.x + self.y * self.y + self.z * self.z).sqrt();
        if s <= EPS_S {
            return None;
        }
        let inv = 1.0 / s;
        Some((
            Fvector3::new(self.x * inv, self.y * inv, self.z * inv),
            2.0 * s.atan2(self.w),
        ))
    }

    pub fn slerp(self, rhs: Self, t: f32) -> Self {
        let mut cos = self.dot(rhs);
        let sign;
        if cos < 0.0 {
            cos = -cos;
            sign = -1.0;
        } else {
            sign = 1.0;
        }
        let (scale0, scale1) = if 1.0 - cos > EPS {
            let omega = cos.acos();
            let inv_sin = 1.0 / omega.sin();
            let t_omega = t * omega;
            ((omega - t_omega).sin() * inv_sin, t_omega.sin() * inv_sin)
        } else {
            (1.0 - t, t)
        };
        let scale1 = scale1 * sign;
        Self {
            x: scale0 * self.x + scale1 * rhs.x,
            y: scale0 * self.y + scale1 * rhs.y,
            z: scale0 * self.z + scale1 * rhs.z,
            w: scale0 * self.w + scale1 * rhs.w,
        }
    }

    pub fn is_unit_cpp(self) -> bool {
        let magnitude = self.magnitude();
        magnitude < 1.0 + UNIT_TOLERANCE && magnitude > 1.0 - UNIT_TOLERANCE
    }

    pub fn slerp_cpp(self, rhs: Self, t: f32) -> Self {
        let mut cos = self.dot(rhs);
        let sign;
        if cos < 0.0 {
            cos = -cos;
            sign = -1.0;
        } else {
            sign = 1.0;
        }
        let (scale0, scale1) = if 1.0 - cos > EPS {
            let omega = acos_cpp(cos);
            let inv_sin = 1.0 / omega.sin();
            let t_omega = t * omega;
            ((omega - t_omega).sin() * inv_sin, t_omega.sin() * inv_sin)
        } else {
            (1.0 - t, t)
        };
        let scale1 = scale1 * sign;
        Self {
            x: scale0 * self.x + scale1 * rhs.x,
            y: scale0 * self.y + scale1 * rhs.y,
            z: scale0 * self.z + scale1 * rhs.z,
            w: scale0 * self.w + scale1 * rhs.w,
        }
    }

    pub fn ln(self) -> Self {
        let n = self.x * self.x + self.y * self.y + self.z * self.z;
        let r = n.sqrt();
        let t = if r > EPS_S { r.atan2(self.w) / r } else { 0.0 };
        Self {
            x: t * self.x,
            y: t * self.y,
            z: t * self.z,
            w: 0.5 * (n + self.w * self.w).ln(),
        }
    }

    pub fn exp(self) -> Self {
        let r = (self.x * self.x + self.y * self.y + self.z * self.z).sqrt();
        let et = self.w.exp();
        let s = if r >= EPS_S { et * r.sin() / r } else { 0.0 };
        Self {
            x: s * self.x,
            y: s * self.y,
            z: s * self.z,
            w: et * r.cos(),
        }
    }

    pub fn cmp(self, rhs: Self, tolerance: f32) -> bool {
        let same = (self.x - rhs.x).abs() <= tolerance
            && (self.y - rhs.y).abs() <= tolerance
            && (self.z - rhs.z).abs() <= tolerance
            && (self.w - rhs.w).abs() <= tolerance;
        let opposite = (self.x + rhs.x).abs() <= tolerance
            && (self.y + rhs.y).abs() <= tolerance
            && (self.z + rhs.z).abs() <= tolerance
            && (self.w + rhs.w).abs() <= tolerance;
        same || opposite
    }
}

fn acos_cpp(xx: f32) -> f32 {
    const C1: f32 = 0.892399;
    const C3: f32 = 1.693204;
    const C5: f32 = -3.853735;
    const C7: f32 = 2.838933;
    let x2 = xx * xx;
    let asin = xx * (C1 + x2 * (C3 + x2 * (C5 + x2 * C7)));
    std::f32::consts::FRAC_PI_2 - asin
}

unsafe fn quat_from_raw(value: *const f32) -> Quaternion {
    Quaternion {
        x: *value,
        y: *value.add(1),
        z: *value.add(2),
        w: *value.add(3),
    }
}

unsafe fn quat_to_raw(value: Quaternion, out: *mut f32) {
    *out = value.x;
    *out.add(1) = value.y;
    *out.add(2) = value.z;
    *out.add(3) = value.w;
}

#[no_mangle]
pub unsafe extern "C" fn xr_fquat_set_matrix_raw(matrix: *const f32, out: *mut f32) {
    if matrix.is_null() || out.is_null() {
        return;
    }
    let values = std::slice::from_raw_parts(matrix, 16);
    let mut rows = [[0.0f32; 4]; 4];
    for row in 0..4 {
        rows[row].copy_from_slice(&values[row * 4..row * 4 + 4]);
    }
    quat_to_raw(quat_from_raw(out).set_matrix_cpp(Matrix4::new(rows)), out);
}

#[no_mangle]
pub unsafe extern "C" fn xr_fquat_rotation_raw(axis: *const f32, angle: f32, out: *mut f32) {
    if axis.is_null() || out.is_null() {
        return;
    }
    let axis = Fvector3::new(*axis, *axis.add(1), *axis.add(2));
    quat_to_raw(Quaternion::rotation(axis, angle), out);
}

#[no_mangle]
pub unsafe extern "C" fn xr_fquat_rotation_ypr_raw(yaw: f32, pitch: f32, roll: f32, out: *mut f32) {
    if !out.is_null() {
        quat_to_raw(Quaternion::rotation_yaw_pitch_roll(yaw, pitch, roll), out);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_fquat_normalize_raw(value: *const f32, out: *mut f32) {
    if value.is_null() || out.is_null() {
        return;
    }
    quat_to_raw(quat_from_raw(value).normalize(), out);
}

#[no_mangle]
pub unsafe extern "C" fn xr_fquat_is_unit_raw(value: *const f32) -> i32 {
    if value.is_null() {
        return 0;
    }
    quat_from_raw(value).is_unit_cpp() as i32
}

#[no_mangle]
pub unsafe extern "C" fn xr_fquat_slerp_raw(q0: *const f32, q1: *const f32, t: f32, out: *mut f32) {
    if q0.is_null() || q1.is_null() || out.is_null() {
        return;
    }
    quat_to_raw(quat_from_raw(q0).slerp_cpp(quat_from_raw(q1), t), out);
}

#[no_mangle]
pub unsafe extern "C" fn xr_fquat_ln_raw(value: *const f32, out: *mut f32) {
    if value.is_null() || out.is_null() {
        return;
    }
    quat_to_raw(quat_from_raw(value).ln(), out);
}

#[no_mangle]
pub unsafe extern "C" fn xr_fquat_exp_raw(value: *const f32, out: *mut f32) {
    if value.is_null() || out.is_null() {
        return;
    }
    quat_to_raw(quat_from_raw(value).exp(), out);
}

impl std::ops::Add for Quaternion {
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

impl std::ops::Sub for Quaternion {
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

impl std::ops::Mul<f32> for Quaternion {
    type Output = Self;

    fn mul(self, rhs: f32) -> Self {
        Self {
            x: self.x * rhs,
            y: self.y * rhs,
            z: self.z * rhs,
            w: self.w * rhs,
        }
    }
}

unsafe fn quaternion_from_raw(value: *const f32) -> Quaternion {
    let value = std::slice::from_raw_parts(value, 4);
    Quaternion::new(value[0], value[1], value[2], value[3])
}

#[no_mangle]
pub unsafe extern "C" fn xr_fquat_get_axis_angle_raw(
    quaternion: *const f32,
    axis: *mut f32,
    angle: *mut f32,
) -> i32 {
    if quaternion.is_null() || axis.is_null() || angle.is_null() {
        return 0;
    }
    match quaternion_from_raw(quaternion).get_axis_angle() {
        Some((value, result_angle)) => {
            let value = value.to_array();
            std::ptr::copy_nonoverlapping(value.as_ptr(), axis, 3);
            *angle = result_angle;
            1
        }
        None => {
            std::ptr::write_bytes(axis, 0, 3);
            *angle = 0.0;
            0
        }
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_fquat_cmp_raw(lhs: *const f32, rhs: *const f32, tolerance: f32) -> i32 {
    if lhs.is_null() || rhs.is_null() {
        return 0;
    }
    i32::from(quaternion_from_raw(lhs).cmp(quaternion_from_raw(rhs), tolerance))
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::mem::size_of;

    fn close(a: f32, b: f32) -> bool {
        (a - b).abs() < 1.0e-5
    }

    fn close_vec(a: Fvector3, b: Fvector3) -> bool {
        close(a.x, b.x) && close(a.y, b.y) && close(a.z, b.z)
    }

    #[test]
    fn layout_matches_cpp_quaternion() {
        assert_eq!(size_of::<Quaternion>(), 16);
        assert_eq!(Quaternion::default(), Quaternion::identity());
    }

    #[test]
    fn identity_and_axis_rotation() {
        let value = Fvector3::new(1.0, 0.0, 0.0);
        assert!(close_vec(
            Quaternion::identity().rotate_vector(value),
            value
        ));
        let q = Quaternion::rotation(Fvector3::new(0.0, 0.0, 1.0), std::f32::consts::FRAC_PI_2);
        assert!(close_vec(
            q.rotate_vector(value),
            Fvector3::new(0.0, -1.0, 0.0)
        ));
        assert!(q.is_unit());
        assert!(close(q.length(), 1.0));
    }

    #[test]
    fn quaternion_matrix_roundtrip() {
        let q = Quaternion::rotation(Fvector3::new(1.0, 2.0, 3.0).normalize(), 0.7);
        let restored = Quaternion::from_matrix(q.to_matrix());
        assert!(q.cmp(restored, 1.0e-4));
        let m = q.to_matrix();
        let p = Fvector3::new(2.0, -3.0, 4.0);
        assert!(close_vec(m.transform_dir(p), q.rotate_vector(p)));
    }

    #[test]
    fn quaternion_mul_matches_rotation_composition() {
        let qx = Quaternion::rotation(Fvector3::new(1.0, 0.0, 0.0), std::f32::consts::FRAC_PI_2);
        let qz = Quaternion::rotation(Fvector3::new(0.0, 0.0, 1.0), std::f32::consts::FRAC_PI_2);
        let value = Fvector3::new(1.0, 0.0, 0.0);
        assert!(close_vec(
            qz.mul(qx).rotate_vector(value),
            qx.rotate_vector(qz.rotate_vector(value))
        ));
    }

    #[test]
    fn slerp_endpoints_and_midpoint() {
        let a = Quaternion::identity();
        let b = Quaternion::rotation(Fvector3::new(0.0, 0.0, 1.0), std::f32::consts::FRAC_PI_2);
        assert!(a.slerp(b, 0.0).cmp(a, 1.0e-5));
        assert!(a.slerp(b, 1.0).cmp(b, 1.0e-5));
        let mid = a.slerp(b, 0.5).normalize();
        let expected =
            Quaternion::rotation(Fvector3::new(0.0, 0.0, 1.0), std::f32::consts::FRAC_PI_4);
        assert!(mid.cmp(expected, 1.0e-4));
    }

    #[test]
    fn cpp_slerp_endpoints_and_unit_check() {
        let a = Quaternion::identity();
        let b = Quaternion::rotation(Fvector3::new(0.0, 0.0, 1.0), std::f32::consts::FRAC_PI_2);
        assert!(a.slerp_cpp(b, 0.0).cmp(a, 1.0e-5));
        assert!(a.slerp_cpp(b, 1.0).cmp(b, 1.0e-5));
        assert!(a.is_unit_cpp());
    }

    #[test]
    fn set_matrix_preserves_rotation_and_fallback() {
        let source = Quaternion::rotation(Fvector3::new(0.0, 1.0, 0.0), 0.7);
        let matrix = source.to_matrix();
        let parsed = Quaternion::identity().set_matrix_cpp(matrix);
        assert!(parsed.cmp(source, 1.0e-4));

        let invalid = Quaternion::new(0.25, 0.5, 0.75, 1.0);
        let degenerate = Matrix4::new([[f32::NAN; 4]; 4]);
        assert_eq!(invalid.set_matrix_cpp(degenerate), invalid);
    }

    #[test]
    fn quaternion_ln_exp_roundtrip() {
        let q = Quaternion::rotation(Fvector3::new(0.0, 1.0, 0.0), 1.0);
        let roundtrip = q.ln().exp();
        assert!(roundtrip.cmp(q, 1.0e-4));
    }

    #[test]
    fn axis_angle_roundtrip() {
        let q = Quaternion::rotation(Fvector3::new(0.0, 1.0, 0.0), 0.4);
        let (axis, angle) = q.get_axis_angle().unwrap();
        assert!(close_vec(axis, Fvector3::new(0.0, 1.0, 0.0)));
        assert!(close(angle, 0.4));
        assert!(Quaternion::identity().get_axis_angle().is_none());
    }
}
