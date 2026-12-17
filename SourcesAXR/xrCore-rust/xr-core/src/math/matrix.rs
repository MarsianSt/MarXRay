use super::quat::Quaternion;
use super::vector::{Fvector2, Fvector3, Fvector4};

#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Matrix3 {
    pub m: [[f32; 3]; 3],
}

#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Matrix4 {
    pub m: [[f32; 4]; 4],
}

pub type Fmatrix33 = Matrix3;
pub type Fmatrix = Matrix4;

impl Default for Matrix3 {
    fn default() -> Self {
        Self::identity()
    }
}

impl Default for Matrix4 {
    fn default() -> Self {
        Self::identity()
    }
}

impl Matrix3 {
    pub const fn new(m: [[f32; 3]; 3]) -> Self {
        Self { m }
    }

    pub const fn identity() -> Self {
        Self {
            m: [[1.0, 0.0, 0.0], [0.0, 1.0, 0.0], [0.0, 0.0, 1.0]],
        }
    }

    pub const fn zero() -> Self {
        Self { m: [[0.0; 3]; 3] }
    }

    pub fn from_rows(r0: Fvector3, r1: Fvector3, r2: Fvector3) -> Self {
        Self {
            m: [r0.to_array(), r1.to_array(), r2.to_array()],
        }
    }

    pub fn from_columns(c0: Fvector3, c1: Fvector3, c2: Fvector3) -> Self {
        Self {
            m: [[c0.x, c1.x, c2.x], [c0.y, c1.y, c2.y], [c0.z, c1.z, c2.z]],
        }
    }

    pub fn transpose(self) -> Self {
        let mut out = Self::zero();
        for row in 0..3 {
            for col in 0..3 {
                out.m[row][col] = self.m[col][row];
            }
        }
        out
    }

    pub fn mul(self, rhs: Self) -> Self {
        let mut out = Self::zero();
        for row in 0..3 {
            for col in 0..3 {
                out.m[row][col] = (0..3)
                    .map(|index| self.m[row][index] * rhs.m[index][col])
                    .sum();
            }
        }
        out
    }

    pub fn transform_dir(self, value: Fvector3) -> Fvector3 {
        Fvector3 {
            x: value.x * self.m[0][0] + value.y * self.m[1][0] + value.z * self.m[2][0],
            y: value.x * self.m[0][1] + value.y * self.m[1][1] + value.z * self.m[2][1],
            z: value.x * self.m[0][2] + value.y * self.m[1][2] + value.z * self.m[2][2],
        }
    }

    pub fn transform_dir2(self, value: Fvector2) -> Fvector3 {
        Fvector3 {
            x: value.x * self.m[0][0] + value.y * self.m[1][0],
            y: value.x * self.m[0][1] + value.y * self.m[1][1],
            z: value.x * self.m[0][2] + value.y * self.m[1][2],
        }
    }

    pub fn m_x_v(self, value: Fvector3) -> Fvector3 {
        Fvector3 {
            x: self.m[0][0] * value.x + self.m[0][1] * value.y + self.m[0][2] * value.z,
            y: self.m[1][0] * value.x + self.m[1][1] * value.y + self.m[1][2] * value.z,
            z: self.m[2][0] * value.x + self.m[2][1] * value.y + self.m[2][2] * value.z,
        }
    }

    pub fn m_x_v_add(self, value: Fvector3, add: Fvector3) -> Fvector3 {
        self.m_x_v(value) + add
    }

    pub fn m_t_x_v(self, value: Fvector3) -> Fvector3 {
        Fvector3 {
            x: self.m[0][0] * value.x + self.m[1][0] * value.y + self.m[2][0] * value.z,
            y: self.m[0][1] * value.x + self.m[1][1] * value.y + self.m[2][1] * value.z,
            z: self.m[0][2] * value.x + self.m[1][2] * value.y + self.m[2][2] * value.z,
        }
    }

    pub fn m_t_x_v_add(self, value: Fvector3, add: Fvector3) -> Fvector3 {
        self.m_t_x_v(value) + add
    }

    pub fn determinant(self) -> f32 {
        self.m[0][0] * (self.m[1][1] * self.m[2][2] - self.m[1][2] * self.m[2][1])
            - self.m[0][1] * (self.m[1][0] * self.m[2][2] - self.m[1][2] * self.m[2][0])
            + self.m[0][2] * (self.m[1][0] * self.m[2][1] - self.m[1][1] * self.m[2][0])
    }

    pub fn invert(self) -> Option<Self> {
        let det = self.determinant();
        if det.abs() <= f32::MIN_POSITIVE {
            return None;
        }
        let inv = 1.0 / det;
        Some(Self {
            m: [
                [
                    (self.m[1][1] * self.m[2][2] - self.m[1][2] * self.m[2][1]) * inv,
                    (self.m[0][2] * self.m[2][1] - self.m[0][1] * self.m[2][2]) * inv,
                    (self.m[0][1] * self.m[1][2] - self.m[0][2] * self.m[1][1]) * inv,
                ],
                [
                    (self.m[1][2] * self.m[2][0] - self.m[1][0] * self.m[2][2]) * inv,
                    (self.m[0][0] * self.m[2][2] - self.m[0][2] * self.m[2][0]) * inv,
                    (self.m[0][2] * self.m[1][0] - self.m[0][0] * self.m[1][2]) * inv,
                ],
                [
                    (self.m[1][0] * self.m[2][1] - self.m[1][1] * self.m[2][0]) * inv,
                    (self.m[0][1] * self.m[2][0] - self.m[0][0] * self.m[2][1]) * inv,
                    (self.m[0][0] * self.m[1][1] - self.m[0][1] * self.m[1][0]) * inv,
                ],
            ],
        })
    }
}

impl Matrix4 {
    pub const fn new(m: [[f32; 4]; 4]) -> Self {
        Self { m }
    }

    pub const fn identity() -> Self {
        Self {
            m: [
                [1.0, 0.0, 0.0, 0.0],
                [0.0, 1.0, 0.0, 0.0],
                [0.0, 0.0, 1.0, 0.0],
                [0.0, 0.0, 0.0, 1.0],
            ],
        }
    }

    pub const fn zero() -> Self {
        Self { m: [[0.0; 4]; 4] }
    }

    pub fn from_rows(r0: Fvector4, r1: Fvector4, r2: Fvector4, r3: Fvector4) -> Self {
        Self {
            m: [r0.to_array(), r1.to_array(), r2.to_array(), r3.to_array()],
        }
    }

    pub fn from_columns(c0: Fvector4, c1: Fvector4, c2: Fvector4, c3: Fvector4) -> Self {
        Self {
            m: [
                [c0.x, c1.x, c2.x, c3.x],
                [c0.y, c1.y, c2.y, c3.y],
                [c0.z, c1.z, c2.z, c3.z],
                [c0.w, c1.w, c2.w, c3.w],
            ],
        }
    }

    pub fn transpose(self) -> Self {
        let mut out = Self::zero();
        for row in 0..4 {
            for col in 0..4 {
                out.m[row][col] = self.m[col][row];
            }
        }
        out
    }

    pub fn mul(self, rhs: Self) -> Self {
        let mut out = Self::zero();
        for row in 0..4 {
            for col in 0..4 {
                out.m[row][col] = (0..4)
                    .map(|index| self.m[index][col] * rhs.m[row][index])
                    .sum();
            }
        }
        out
    }

    pub fn mul_43(self, rhs: Self) -> Self {
        let mut out = Self::zero();
        for row in 0..3 {
            for col in 0..3 {
                out.m[row][col] = (0..3)
                    .map(|index| self.m[index][col] * rhs.m[row][index])
                    .sum();
            }
        }
        out.m[3][0] = self.m[0][0] * rhs.m[3][0]
            + self.m[1][0] * rhs.m[3][1]
            + self.m[2][0] * rhs.m[3][2]
            + self.m[3][0];
        out.m[3][1] = self.m[0][1] * rhs.m[3][0]
            + self.m[1][1] * rhs.m[3][1]
            + self.m[2][1] * rhs.m[3][2]
            + self.m[3][1];
        out.m[3][2] = self.m[0][2] * rhs.m[3][0]
            + self.m[1][2] * rhs.m[3][1]
            + self.m[2][2] * rhs.m[3][2]
            + self.m[3][2];
        out.m[3][3] = 1.0;
        out
    }

    pub fn translate(self, value: Fvector3) -> Self {
        let mut out = Self::identity();
        out.m[3][0] = value.x;
        out.m[3][1] = value.y;
        out.m[3][2] = value.z;
        out
    }

    pub fn translate_over(self, value: Fvector3) -> Self {
        let mut out = self;
        out.m[3][0] = value.x;
        out.m[3][1] = value.y;
        out.m[3][2] = value.z;
        out
    }

    pub fn translate_add(self, value: Fvector3) -> Self {
        let mut out = self;
        out.m[3][0] += value.x;
        out.m[3][1] += value.y;
        out.m[3][2] += value.z;
        out
    }

    pub fn scale(self, value: Fvector3) -> Self {
        let mut out = Self::identity();
        out.m[0][0] = value.x;
        out.m[1][1] = value.y;
        out.m[2][2] = value.z;
        out
    }

    pub fn rotate_x(self, angle: f32) -> Self {
        let (sin, cos) = angle.sin_cos();
        let mut out = Self::identity();
        out.m[1][1] = cos;
        out.m[1][2] = sin;
        out.m[2][1] = -sin;
        out.m[2][2] = cos;
        out
    }

    pub fn rotate_y(self, angle: f32) -> Self {
        let (sin, cos) = angle.sin_cos();
        let mut out = Self::identity();
        out.m[0][0] = cos;
        out.m[0][2] = -sin;
        out.m[2][0] = sin;
        out.m[2][2] = cos;
        out
    }

    pub fn rotate_z(self, angle: f32) -> Self {
        let (sin, cos) = angle.sin_cos();
        let mut out = Self::identity();
        out.m[0][0] = cos;
        out.m[0][1] = sin;
        out.m[1][0] = -sin;
        out.m[1][1] = cos;
        out
    }

    pub fn rotation_axis(self, axis: Fvector3, angle: f32) -> Self {
        let (sin, cos) = angle.sin_cos();
        let one_minus_cos = 1.0 - cos;
        let mut out = Self::identity();
        out.m[0][0] = axis.x * axis.x + (1.0 - axis.x * axis.x) * cos;
        out.m[0][1] = axis.x * axis.y * one_minus_cos + axis.z * sin;
        out.m[0][2] = axis.x * axis.z * one_minus_cos - axis.y * sin;
        out.m[1][0] = axis.x * axis.y * one_minus_cos - axis.z * sin;
        out.m[1][1] = axis.y * axis.y + (1.0 - axis.y * axis.y) * cos;
        out.m[1][2] = axis.y * axis.z * one_minus_cos + axis.x * sin;
        out.m[2][0] = axis.x * axis.z * one_minus_cos + axis.y * sin;
        out.m[2][1] = axis.y * axis.z * one_minus_cos - axis.x * sin;
        out.m[2][2] = axis.z * axis.z + (1.0 - axis.z * axis.z) * cos;
        out
    }

    pub fn rotation_from_quat(self, q: Quaternion) -> Self {
        let xx = q.x * q.x;
        let yy = q.y * q.y;
        let zz = q.z * q.z;
        let xy = q.x * q.y;
        let xz = q.x * q.z;
        let yz = q.y * q.z;
        let wx = q.w * q.x;
        let wy = q.w * q.y;
        let wz = q.w * q.z;
        Self {
            m: [
                [1.0 - 2.0 * (yy + zz), 2.0 * (xy - wz), 2.0 * (xz + wy), 0.0],
                [2.0 * (xy + wz), 1.0 - 2.0 * (xx + zz), 2.0 * (yz - wx), 0.0],
                [2.0 * (xz - wy), 2.0 * (yz + wx), 1.0 - 2.0 * (xx + yy), 0.0],
                [0.0, 0.0, 0.0, 1.0],
            ],
        }
    }

    pub fn mk_xform(self, q: Quaternion, translation: Fvector3) -> Self {
        let mut out = self.rotation_from_quat(q);
        out.m[3][0] = translation.x;
        out.m[3][1] = translation.y;
        out.m[3][2] = translation.z;
        out
    }

    pub fn transform_tiny(self, value: Fvector3) -> Fvector3 {
        Fvector3 {
            x: value.x * self.m[0][0]
                + value.y * self.m[1][0]
                + value.z * self.m[2][0]
                + self.m[3][0],
            y: value.x * self.m[0][1]
                + value.y * self.m[1][1]
                + value.z * self.m[2][1]
                + self.m[3][1],
            z: value.x * self.m[0][2]
                + value.y * self.m[1][2]
                + value.z * self.m[2][2]
                + self.m[3][2],
        }
    }

    pub fn transform_tiny32(self, value: Fvector3) -> Fvector2 {
        Fvector2 {
            x: value.x * self.m[0][0]
                + value.y * self.m[1][0]
                + value.z * self.m[2][0]
                + self.m[3][0],
            y: value.x * self.m[0][1]
                + value.y * self.m[1][1]
                + value.z * self.m[2][1]
                + self.m[3][1],
        }
    }

    pub fn transform_tiny23(self, value: Fvector2) -> Fvector3 {
        Fvector3 {
            x: value.x * self.m[0][0] + value.y * self.m[1][0] + self.m[3][0],
            y: value.x * self.m[0][1] + value.y * self.m[1][1] + self.m[3][1],
            z: value.x * self.m[0][2] + value.y * self.m[1][2] + self.m[3][2],
        }
    }

    pub fn transform_dir(self, value: Fvector3) -> Fvector3 {
        Fvector3 {
            x: value.x * self.m[0][0] + value.y * self.m[1][0] + value.z * self.m[2][0],
            y: value.x * self.m[0][1] + value.y * self.m[1][1] + value.z * self.m[2][1],
            z: value.x * self.m[0][2] + value.y * self.m[1][2] + value.z * self.m[2][2],
        }
    }

    pub fn transform_point(self, value: Fvector3) -> Fvector4 {
        let w =
            value.x * self.m[0][3] + value.y * self.m[1][3] + value.z * self.m[2][3] + self.m[3][3];
        let inv = 1.0 / w;
        Fvector4 {
            x: (value.x * self.m[0][0]
                + value.y * self.m[1][0]
                + value.z * self.m[2][0]
                + self.m[3][0])
                * inv,
            y: (value.x * self.m[0][1]
                + value.y * self.m[1][1]
                + value.z * self.m[2][1]
                + self.m[3][1])
                * inv,
            z: (value.x * self.m[0][2]
                + value.y * self.m[1][2]
                + value.z * self.m[2][2]
                + self.m[3][2])
                * inv,
            w,
        }
    }

    pub fn transform_vector4(self, value: Fvector4) -> Fvector4 {
        Fvector4 {
            x: value.x * self.m[0][0]
                + value.y * self.m[1][0]
                + value.z * self.m[2][0]
                + value.w * self.m[3][0],
            y: value.x * self.m[0][1]
                + value.y * self.m[1][1]
                + value.z * self.m[2][1]
                + value.w * self.m[3][1],
            z: value.x * self.m[0][2]
                + value.y * self.m[1][2]
                + value.z * self.m[2][2]
                + value.w * self.m[3][2],
            w: value.x * self.m[0][3]
                + value.y * self.m[1][3]
                + value.z * self.m[2][3]
                + value.w * self.m[3][3],
        }
    }

    pub fn determinant(self) -> f32 {
        self.m[0][0] * (self.m[1][1] * self.m[2][2] - self.m[1][2] * self.m[2][1])
            - self.m[0][1] * (self.m[1][0] * self.m[2][2] - self.m[1][2] * self.m[2][0])
            + self.m[0][2] * (self.m[1][0] * self.m[2][1] - self.m[1][1] * self.m[2][0])
    }

    pub fn invert_affine(self) -> Option<Self> {
        let det = self.m[0][0] * (self.m[1][1] * self.m[2][2] - self.m[1][2] * self.m[2][1])
            - self.m[0][1] * (self.m[1][0] * self.m[2][2] - self.m[1][2] * self.m[2][0])
            + self.m[0][2] * (self.m[1][0] * self.m[2][1] - self.m[1][1] * self.m[2][0]);
        if det.abs() <= f32::MIN_POSITIVE {
            return None;
        }
        let inv = 1.0 / det;
        let mut out = Self::zero();
        out.m[0][0] = inv * (self.m[1][1] * self.m[2][2] - self.m[1][2] * self.m[2][1]);
        out.m[0][1] = -inv * (self.m[0][1] * self.m[2][2] - self.m[0][2] * self.m[2][1]);
        out.m[0][2] = inv * (self.m[0][1] * self.m[1][2] - self.m[0][2] * self.m[1][1]);
        out.m[0][3] = 0.0;
        out.m[1][0] = -inv * (self.m[1][0] * self.m[2][2] - self.m[1][2] * self.m[2][0]);
        out.m[1][1] = inv * (self.m[0][0] * self.m[2][2] - self.m[0][2] * self.m[2][0]);
        out.m[1][2] = -inv * (self.m[0][0] * self.m[1][2] - self.m[0][2] * self.m[1][0]);
        out.m[1][3] = 0.0;
        out.m[2][0] = inv * (self.m[1][0] * self.m[2][1] - self.m[1][1] * self.m[2][0]);
        out.m[2][1] = -inv * (self.m[0][0] * self.m[2][1] - self.m[0][1] * self.m[2][0]);
        out.m[2][2] = inv * (self.m[0][0] * self.m[1][1] - self.m[0][1] * self.m[1][0]);
        out.m[2][3] = 0.0;
        out.m[3][0] =
            -(self.m[3][0] * out.m[0][0] + self.m[3][1] * out.m[1][0] + self.m[3][2] * out.m[2][0]);
        out.m[3][1] =
            -(self.m[3][0] * out.m[0][1] + self.m[3][1] * out.m[1][1] + self.m[3][2] * out.m[2][1]);
        out.m[3][2] =
            -(self.m[3][0] * out.m[0][2] + self.m[3][1] * out.m[1][2] + self.m[3][2] * out.m[2][2]);
        out.m[3][3] = 1.0;
        Some(out)
    }

    pub fn invert(self) -> Self {
        self.invert_affine().unwrap_or_else(Self::zero)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::mem::{align_of, size_of};

    fn close(a: f32, b: f32) -> bool {
        (a - b).abs() < 1.0e-5
    }

    fn close_vec(a: Fvector3, b: Fvector3) -> bool {
        close(a.x, b.x) && close(a.y, b.y) && close(a.z, b.z)
    }

    #[test]
    fn layout_matches_cpp_matrices() {
        assert_eq!(size_of::<Matrix3>(), 36);
        assert_eq!(size_of::<Matrix4>(), 64);
        assert_eq!(align_of::<Matrix3>(), 4);
        assert_eq!(align_of::<Matrix4>(), 4);
    }

    #[test]
    fn matrix3_multiply_and_transform() {
        let a = Matrix3::from_rows(
            Fvector3::new(1.0, 2.0, 3.0),
            Fvector3::new(0.0, 1.0, 0.0),
            Fvector3::new(0.0, 0.0, 1.0),
        );
        let b = Matrix3::from_rows(
            Fvector3::new(1.0, 0.0, 0.0),
            Fvector3::new(4.0, 1.0, 0.0),
            Fvector3::new(0.0, 0.0, 1.0),
        );
        let c = a.mul(b);
        assert_eq!(c.m[0][0], 9.0);
        assert_eq!(c.m[0][1], 2.0);
        assert_eq!(c.m[0][2], 3.0);
        assert!(close_vec(
            a.transform_dir(Fvector3::new(1.0, 2.0, 3.0)),
            Fvector3::new(1.0, 4.0, 6.0)
        ));
        assert!(close_vec(
            a.m_x_v(Fvector3::new(1.0, 2.0, 3.0)),
            Fvector3::new(14.0, 2.0, 3.0)
        ));
        assert!(close(a.determinant(), 1.0));
        let inv = a.invert().unwrap();
        assert!(close_vec(
            inv.transform_dir(a.transform_dir(Fvector3::new(2.0, 3.0, 4.0))),
            Fvector3::new(2.0, 3.0, 4.0)
        ));
    }

    #[test]
    fn matrix4_translation_and_rotation_match_engine_convention() {
        let translated = Matrix4::identity().translate(Fvector3::new(1.0, 2.0, 3.0));
        assert!(close_vec(
            translated.transform_tiny(Fvector3::new(4.0, 5.0, 6.0)),
            Fvector3::new(5.0, 7.0, 9.0)
        ));
        assert!(close_vec(
            translated.transform_dir(Fvector3::new(4.0, 5.0, 6.0)),
            Fvector3::new(4.0, 5.0, 6.0)
        ));

        let rotated = Matrix4::identity().rotate_z(std::f32::consts::FRAC_PI_2);
        assert!(close_vec(
            rotated.transform_tiny(Fvector3::new(1.0, 0.0, 0.0)),
            Fvector3::new(0.0, 1.0, 0.0)
        ));
    }

    #[test]
    fn matrix4_mul_engine_order_and_invert() {
        let a = Matrix4::identity().translate(Fvector3::new(1.0, 2.0, 3.0));
        let b = Matrix4::identity().rotate_z(std::f32::consts::FRAC_PI_2);
        let c = a.mul(b);
        let point = Fvector3::new(1.0, 0.0, 0.0);
        assert!(close_vec(
            c.transform_tiny(point),
            a.transform_tiny(b.transform_tiny(point))
        ));
        let inv = c.invert_affine().unwrap();
        assert!(close_vec(
            inv.transform_tiny(c.transform_tiny(point)),
            point
        ));
        assert!(c.invert_affine().is_some());
        assert!(Matrix4::zero().invert_affine().is_none());
    }

    #[test]
    fn matrix4_projection_point_and_vector4() {
        let m = Matrix4::new([
            [2.0, 0.0, 0.0, 0.0],
            [0.0, 4.0, 0.0, 0.0],
            [0.0, 0.0, 5.0, 0.0],
            [1.0, 2.0, 3.0, 1.0],
        ]);
        let point = m.transform_point(Fvector3::new(1.0, 2.0, 3.0));
        assert_eq!(point.w, 1.0);
        assert!(close(point.x, 3.0));
        assert!(close(point.y, 10.0));
        assert!(close(point.z, 18.0));
        let vector = m.transform_vector4(Fvector4::new(1.0, 2.0, 3.0, 1.0));
        assert!(close(vector.x, 3.0));
        assert!(close(vector.y, 10.0));
        assert!(close(vector.z, 18.0));
        assert!(close(vector.w, 1.0));
    }
}
