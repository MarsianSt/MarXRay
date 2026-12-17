pub mod box2;
pub mod box3;
pub mod cylinder;
pub mod matrix;
pub mod obb;
pub mod plane;
pub mod plane2;
pub mod quat;
pub mod rect;
pub mod sphere;
pub mod vector;

pub use box3::{Box3, Fbox};
pub use cylinder::{Cylinder, Fcylinder};
pub use matrix::{Fmatrix, Fmatrix33, Matrix3, Matrix4};
pub use obb::{Fobb, Obb};
pub use plane::{Fplane, Plane};
pub use plane2::{Fplane2, Plane2};
pub use quat::{Fquaternion, Quaternion};
pub use rect::{Drect, Frect, Irect, Rect};
pub use sphere::{Dsphere, ErpResult, Fsphere, Sphere};
pub use vector::{
    Dvector, Dvector2, Dvector3, Dvector4, Fvector, Fvector2, Fvector3, Fvector4, Ivector,
    Ivector2, Ivector3, Ivector4, Vector2, Vector3, Vector4, EPS, EPS_L, EPS_S, PI, PI_DIV_2,
    PI_MUL_2,
};

pub fn valid_f32(value: f32) -> bool {
    (value as f64).is_finite()
}

pub fn valid_f64(value: f64) -> bool {
    value.is_finite() && (value == 0.0 || value.abs() >= f64::MIN_POSITIVE)
}

#[no_mangle]
pub extern "C" fn xr_math_valid_f32(value: f32) -> i32 {
    i32::from(valid_f32(value))
}

#[no_mangle]
pub extern "C" fn xr_math_valid_f64(value: f64) -> i32 {
    i32::from(valid_f64(value))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rejects_non_finite_values() {
        assert!(!valid_f32(f32::NAN));
        assert!(!valid_f32(f32::INFINITY));
        assert!(!valid_f64(f64::NEG_INFINITY));
    }

    #[test]
    fn accepts_zero_and_normal_values() {
        assert!(valid_f32(0.0));
        assert!(valid_f32(-0.0));
        assert!(valid_f32(1.5));
        assert!(valid_f64(0.0));
        assert!(valid_f64(-0.0));
        assert!(valid_f64(1.0e-300));
    }

    #[test]
    fn float_subnormals_promote_to_finite_double() {
        assert!(valid_f32(f32::MIN_POSITIVE / 2.0));
        assert!(valid_f32(f32::from_bits(1)));
    }

    #[test]
    fn double_subnormals_are_rejected() {
        assert!(!valid_f64(f64::MIN_POSITIVE / 2.0));
        assert!(!valid_f64(f64::from_bits(1)));
    }
}
