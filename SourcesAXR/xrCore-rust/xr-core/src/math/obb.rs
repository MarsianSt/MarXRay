use super::matrix::Matrix4;
use super::vector::Fvector3;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Obb {
    pub rotate: [Fvector3; 3],
    pub translate: Fvector3,
    pub halfsize: Fvector3,
}

pub type Fobb = Obb;

impl Obb {
    fn clip(denom: f32, numer: f32, t0: &mut f32, t1: &mut f32) -> bool {
        if denom > 0.0 {
            if numer > denom * *t1 {
                return false;
            }
            if numer > denom * *t0 {
                *t0 = numer / denom;
            }
            true
        } else if denom < 0.0 {
            if numer > denom * *t0 {
                return false;
            }
            if numer > denom * *t1 {
                *t1 = numer / denom;
            }
            true
        } else {
            numer <= 0.0
        }
    }

    fn intersect_box(
        start: Fvector3,
        direction: Fvector3,
        extent: Fvector3,
        t0: &mut f32,
        t1: &mut f32,
    ) -> bool {
        let save_t0 = *t0;
        let save_t1 = *t1;
        let not_clipped = Self::clip(direction.x, -start.x - extent.x, t0, t1)
            && Self::clip(-direction.x, start.x - extent.x, t0, t1)
            && Self::clip(direction.y, -start.y - extent.y, t0, t1)
            && Self::clip(-direction.y, start.y - extent.y, t0, t1)
            && Self::clip(direction.z, -start.z - extent.z, t0, t1)
            && Self::clip(-direction.z, start.z - extent.z, t0, t1);
        not_clipped && (*t0 != save_t0 || *t1 != save_t1)
    }

    pub fn xform_get(self) -> Matrix4 {
        let mut matrix = Matrix4::identity();
        matrix.m[0][0..3].copy_from_slice(&self.rotate[0].to_array());
        matrix.m[1][0..3].copy_from_slice(&self.rotate[1].to_array());
        matrix.m[2][0..3].copy_from_slice(&self.rotate[2].to_array());
        matrix.m[3][0..3].copy_from_slice(&self.translate.to_array());
        matrix
    }

    pub fn xform_set(self, matrix: Matrix4) -> Self {
        Self {
            rotate: [
                Fvector3::new(matrix.m[0][0], matrix.m[0][1], matrix.m[0][2]),
                Fvector3::new(matrix.m[1][0], matrix.m[1][1], matrix.m[1][2]),
                Fvector3::new(matrix.m[2][0], matrix.m[2][1], matrix.m[2][2]),
            ],
            translate: Fvector3::new(matrix.m[3][0], matrix.m[3][1], matrix.m[3][2]),
            halfsize: self.halfsize,
        }
    }

    pub fn xform_full(self) -> Matrix4 {
        let rotation = self.xform_get();
        let scale = Matrix4::identity().scale(self.halfsize);
        rotation.mul_43(scale)
    }

    pub fn transform(self, source: Self, matrix: Matrix4) -> Self {
        let mut out = self.xform_set(matrix.mul_43(source.xform_get()));
        out.halfsize = source.halfsize;
        out
    }

    pub fn intersect(self, start: Fvector3, direction: Fvector3, distance: &mut f32) -> bool {
        let diff = start - self.translate;
        let origin = Fvector3::new(
            diff.dot(self.rotate[0]),
            diff.dot(self.rotate[1]),
            diff.dot(self.rotate[2]),
        );
        let local_direction = Fvector3::new(
            direction.dot(self.rotate[0]),
            direction.dot(self.rotate[1]),
            direction.dot(self.rotate[2]),
        );
        let mut t0 = 0.0f32;
        let mut t1 = f32::MAX;
        if !Self::intersect_box(origin, local_direction, self.halfsize, &mut t0, &mut t1) {
            return false;
        }
        let mut picked = false;
        if t0 > 0.0 {
            if t0 < *distance {
                *distance = t0;
                picked = true;
            }
            if t1 < *distance {
                *distance = t1;
                picked = true;
            }
        } else if t1 < *distance {
            *distance = t1;
            picked = true;
        }
        picked
    }
}

unsafe fn vector3_from_raw(value: *const f32) -> Fvector3 {
    let value = std::slice::from_raw_parts(value, 3);
    Fvector3::new(value[0], value[1], value[2])
}

#[no_mangle]
pub unsafe extern "C" fn xr_fobb_intersect_raw(
    rotate_i: *const f32,
    rotate_j: *const f32,
    rotate_k: *const f32,
    translate: *const f32,
    halfsize: *const f32,
    start: *const f32,
    direction: *const f32,
    distance: *mut f32,
) -> i32 {
    if rotate_i.is_null()
        || rotate_j.is_null()
        || rotate_k.is_null()
        || translate.is_null()
        || halfsize.is_null()
        || start.is_null()
        || direction.is_null()
        || distance.is_null()
    {
        return 0;
    }
    let obb = Obb {
        rotate: [
            vector3_from_raw(rotate_i),
            vector3_from_raw(rotate_j),
            vector3_from_raw(rotate_k),
        ],
        translate: vector3_from_raw(translate),
        halfsize: vector3_from_raw(halfsize),
    };
    let mut value = *distance;
    let hit = obb.intersect(
        vector3_from_raw(start),
        vector3_from_raw(direction),
        &mut value,
    );
    if hit {
        *distance = value;
        1
    } else {
        0
    }
}

fn matrix_from_raw(matrix: *const f32) -> Matrix4 {
    let values = unsafe { std::slice::from_raw_parts(matrix, 16) };
    let mut rows = [[0.0f32; 4]; 4];
    for row in 0..4 {
        rows[row].copy_from_slice(&values[row * 4..row * 4 + 4]);
    }
    Matrix4::new(rows)
}

fn matrix_to_raw(matrix: Matrix4, out: *mut f32) {
    let mut values = [0.0f32; 16];
    for row in 0..4 {
        values[row * 4..row * 4 + 4].copy_from_slice(&matrix.m[row]);
    }
    unsafe { std::ptr::copy_nonoverlapping(values.as_ptr(), out, 16) };
}

fn obb_from_raw(
    rotate_i: *const f32,
    rotate_j: *const f32,
    rotate_k: *const f32,
    rest: *const f32,
) -> Obb {
    Obb {
        rotate: [
            unsafe { vector3_from_raw(rotate_i) },
            unsafe { vector3_from_raw(rotate_j) },
            unsafe { vector3_from_raw(rotate_k) },
        ],
        translate: unsafe { vector3_from_raw(rest) },
        halfsize: unsafe { vector3_from_raw(rest.add(3)) },
    }
}

fn write_obb_state(value: Obb, out: *mut f32) {
    let mut values = [0.0f32; 15];
    for (index, row) in value.rotate.iter().enumerate() {
        values[index * 3..index * 3 + 3].copy_from_slice(&row.to_array());
    }
    values[9..12].copy_from_slice(&value.translate.to_array());
    values[12..15].copy_from_slice(&value.halfsize.to_array());
    unsafe { std::ptr::copy_nonoverlapping(values.as_ptr(), out, 15) };
}

#[no_mangle]
pub unsafe extern "C" fn xr_fobb_xform_get_raw(
    rotate_i: *const f32,
    rotate_j: *const f32,
    rotate_k: *const f32,
    translate: *const f32,
    out: *mut f32,
) {
    if rotate_i.is_null()
        || rotate_j.is_null()
        || rotate_k.is_null()
        || translate.is_null()
        || out.is_null()
    {
        return;
    }
    let obb = Obb {
        rotate: [
            vector3_from_raw(rotate_i),
            vector3_from_raw(rotate_j),
            vector3_from_raw(rotate_k),
        ],
        translate: vector3_from_raw(translate),
        halfsize: Fvector3::default(),
    };
    matrix_to_raw(obb.xform_get(), out);
}

#[no_mangle]
pub unsafe extern "C" fn xr_fobb_xform_set_raw(matrix: *const f32, out: *mut f32) {
    if matrix.is_null() || out.is_null() {
        return;
    }
    let obb = Obb::default().xform_set(matrix_from_raw(matrix));
    let mut values = [0.0f32; 12];
    for (index, row) in obb.rotate.iter().enumerate() {
        values[index * 3..index * 3 + 3].copy_from_slice(&row.to_array());
    }
    values[9..12].copy_from_slice(&obb.translate.to_array());
    std::ptr::copy_nonoverlapping(values.as_ptr(), out, 12);
}

#[no_mangle]
pub unsafe extern "C" fn xr_fobb_xform_full_raw(
    rotate_i: *const f32,
    rotate_j: *const f32,
    rotate_k: *const f32,
    translate: *const f32,
    halfsize: *const f32,
    out: *mut f32,
) {
    if rotate_i.is_null()
        || rotate_j.is_null()
        || rotate_k.is_null()
        || translate.is_null()
        || halfsize.is_null()
        || out.is_null()
    {
        return;
    }
    let obb = Obb {
        rotate: [
            vector3_from_raw(rotate_i),
            vector3_from_raw(rotate_j),
            vector3_from_raw(rotate_k),
        ],
        translate: vector3_from_raw(translate),
        halfsize: vector3_from_raw(halfsize),
    };
    matrix_to_raw(obb.xform_full(), out);
}

#[no_mangle]
pub unsafe extern "C" fn xr_fobb_transform_raw(
    source: *const f32,
    matrix: *const f32,
    out: *mut f32,
) {
    if source.is_null() || matrix.is_null() || out.is_null() {
        return;
    }
    let source = obb_from_raw(source, source.add(3), source.add(6), source.add(9));
    write_obb_state(
        Obb::default().transform(source, matrix_from_raw(matrix)),
        out,
    );
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::mem::size_of;

    fn close(a: f32, b: f32) -> bool {
        (a - b).abs() < 1.0e-4
    }

    fn unit_obb() -> Obb {
        Obb {
            rotate: [
                Fvector3::new(1.0, 0.0, 0.0),
                Fvector3::new(0.0, 1.0, 0.0),
                Fvector3::new(0.0, 0.0, 1.0),
            ],
            translate: Fvector3::new(0.0, 0.0, 0.0),
            halfsize: Fvector3::new(1.0, 1.0, 1.0),
        }
    }

    #[test]
    fn layout_matches_cpp_obb() {
        assert_eq!(size_of::<Obb>(), 60);
    }

    #[test]
    fn xform_full_applies_halfsize_and_keeps_translation() {
        let obb = Obb {
            rotate: unit_obb().rotate,
            translate: Fvector3::new(10.0, 0.0, 0.0),
            halfsize: Fvector3::new(2.0, 3.0, 4.0),
        };
        let matrix = obb.xform_full();
        assert!(close(matrix.m[0][0], 2.0));
        assert!(close(matrix.m[1][1], 3.0));
        assert!(close(matrix.m[2][2], 4.0));
        assert_eq!(matrix.m[3][0], 10.0);
    }

    #[test]
    fn transform_combines_rotation_and_translation() {
        let source = Obb {
            rotate: unit_obb().rotate,
            translate: Fvector3::new(1.0, 0.0, 0.0),
            halfsize: Fvector3::new(2.0, 3.0, 4.0),
        };
        let matrix = Matrix4::identity().translate(Fvector3::new(5.0, 0.0, 0.0));
        let transformed = Obb::default().transform(source, matrix);
        assert_eq!(transformed.translate, Fvector3::new(6.0, 0.0, 0.0));
        assert_eq!(transformed.halfsize, source.halfsize);
    }

    #[test]
    fn ray_hits_box() {
        let mut distance = 10.0;
        assert!(unit_obb().intersect(
            Fvector3::new(-5.0, 0.0, 0.0),
            Fvector3::new(1.0, 0.0, 0.0),
            &mut distance
        ));
        assert!(close(distance, 4.0));
    }

    #[test]
    fn ray_misses_box() {
        let mut distance = 10.0;
        assert!(!unit_obb().intersect(
            Fvector3::new(-5.0, 2.0, 0.0),
            Fvector3::new(1.0, 0.0, 0.0),
            &mut distance
        ));
        assert!(close(distance, 10.0));
    }

    #[test]
    fn translated_and_rotated_box() {
        let obb = Obb {
            rotate: [
                Fvector3::new(0.0, 1.0, 0.0),
                Fvector3::new(-1.0, 0.0, 0.0),
                Fvector3::new(0.0, 0.0, 1.0),
            ],
            translate: Fvector3::new(10.0, 0.0, 0.0),
            halfsize: Fvector3::new(2.0, 1.0, 1.0),
        };
        let mut distance = 20.0;
        assert!(obb.intersect(
            Fvector3::new(0.0, 0.0, 0.0),
            Fvector3::new(1.0, 0.0, 0.0),
            &mut distance
        ));
        assert!(close(distance, 9.0));
    }
}
