use super::matrix::Matrix4;
use super::vector::{Fvector3, EPS_S};

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Box3 {
    pub min: Fvector3,
    pub max: Fvector3,
}

#[repr(i32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum RayPickResult {
    None = 0,
    OriginInside = 1,
    OriginOutside = 2,
}

pub type Fbox = Box3;

impl Box3 {
    pub const fn new(min: Fvector3, max: Fvector3) -> Self {
        Self { min, max }
    }

    pub fn set(self, min: Fvector3, max: Fvector3) -> Self {
        Self { min, max }
    }

    pub fn set_center_dim(self, center: Fvector3, dimensions: Fvector3) -> Self {
        Self {
            min: center - dimensions,
            max: center + dimensions,
        }
    }

    pub fn null(self) -> Self {
        Self {
            min: Fvector3::default(),
            max: Fvector3::default(),
        }
    }

    pub fn identity(self) -> Self {
        Self {
            min: Fvector3::new(-0.5, -0.5, -0.5),
            max: Fvector3::new(0.5, 0.5, 0.5),
        }
    }

    pub fn invalidate(self) -> Self {
        Self {
            min: Fvector3::new(f32::MAX, f32::MAX, f32::MAX),
            max: Fvector3::new(f32::MIN, f32::MIN, f32::MIN),
        }
    }

    pub fn is_valid(self) -> bool {
        self.max.x >= self.min.x && self.max.y >= self.min.y && self.max.z >= self.min.z
    }

    pub fn shrink(self, amount: Fvector3) -> Self {
        Self {
            min: self.min + amount,
            max: self.max - amount,
        }
    }

    pub fn grow(self, amount: Fvector3) -> Self {
        Self {
            min: self.min - amount,
            max: self.max + amount,
        }
    }

    pub fn add(self, point: Fvector3) -> Self {
        Self {
            min: self.min + point,
            max: self.max + point,
        }
    }

    pub fn sub(self, point: Fvector3) -> Self {
        Self {
            min: self.min - point,
            max: self.max - point,
        }
    }

    pub fn contains_point(self, point: Fvector3) -> bool {
        point.x >= self.min.x
            && point.x <= self.max.x
            && point.y >= self.min.y
            && point.y <= self.max.y
            && point.z >= self.min.z
            && point.z <= self.max.z
    }

    pub fn contains_box(self, other: Self) -> bool {
        self.contains_point(other.min) && self.contains_point(other.max)
    }

    pub fn modify(self, point: Fvector3) -> Self {
        Self {
            min: self.min.min(point),
            max: self.max.max(point),
        }
    }

    pub fn merge(self, other: Self) -> Self {
        self.modify(other.min).modify(other.max)
    }

    pub fn merge_two(a: Self, b: Self) -> Self {
        a.invalidate().merge(a).merge(b)
    }

    pub fn size(self) -> Fvector3 {
        self.max - self.min
    }

    pub fn radius(self) -> Fvector3 {
        self.size() * 0.5
    }

    pub fn radius_magnitude(self) -> f32 {
        self.radius().magnitude()
    }

    pub fn volume(self) -> f32 {
        let size = self.size();
        size.x * size.y * size.z
    }

    pub fn center(self) -> Fvector3 {
        (self.min + self.max) * 0.5
    }

    pub fn center_dimensions(self) -> (Fvector3, Fvector3) {
        let dimensions = self.size() * 0.5;
        (self.min + dimensions, dimensions)
    }

    pub fn sphere(self) -> (Fvector3, f32) {
        let center = self.center();
        (center, center.distance_to(self.max))
    }

    pub fn intersect(self, other: Self) -> bool {
        !(self.max.x < other.min.x
            || self.max.y < other.min.y
            || self.max.z < other.min.z
            || self.min.x > other.max.x
            || self.min.y > other.max.y
            || self.min.z > other.max.z)
    }

    pub fn pick(self, start: Fvector3, dir: Fvector3) -> bool {
        let min = self.min.to_array();
        let max = self.max.to_array();
        let start = start.to_array();
        let dir = dir.to_array();
        let rvmin = [min[0] - start[0], min[1] - start[1], min[2] - start[2]];
        let rvmax = [max[0] - start[0], max[1] - start[1], max[2] - start[2]];

        for axis in 0..3 {
            if dir[axis].abs() < EPS_S {
                continue;
            }
            let (first, second) = match axis {
                0 => (1, 2),
                1 => (0, 2),
                _ => (0, 1),
            };
            for boundary in [rvmin[axis], rvmax[axis]] {
                let alpha = boundary / dir[axis];
                let first_coord = alpha * dir[first];
                if first_coord >= rvmin[first] && first_coord <= rvmax[first] {
                    let second_coord = alpha * dir[second];
                    if second_coord >= rvmin[second] && second_coord <= rvmax[second] {
                        return true;
                    }
                }
            }
        }
        false
    }

    pub fn pick2(self, origin: Fvector3, dir: Fvector3) -> (RayPickResult, Fvector3) {
        let min = self.min.to_array();
        let max = self.max.to_array();
        let origin = origin.to_array();
        let dir = dir.to_array();
        let mut coord = [0.0f32; 3];
        let mut max_t = [-1.0f32; 3];
        let mut inside = true;

        for axis in 0..3 {
            if origin[axis] < min[axis] {
                coord[axis] = min[axis];
                inside = false;
                if dir[axis].to_bits() != 0 {
                    max_t[axis] = (min[axis] - origin[axis]) / dir[axis];
                }
            } else if origin[axis] > max[axis] {
                coord[axis] = max[axis];
                inside = false;
                if dir[axis].to_bits() != 0 {
                    max_t[axis] = (max[axis] - origin[axis]) / dir[axis];
                }
            }
        }

        if inside {
            return (RayPickResult::OriginInside, Fvector3::from_array(origin));
        }

        let mut plane = 0;
        if max_t[1] > max_t[0] {
            plane = 1;
        }
        if max_t[2] > max_t[plane] {
            plane = 2;
        }
        if max_t[plane].to_bits() & 0x8000_0000 != 0 {
            return (RayPickResult::None, Fvector3::from_array(coord));
        }

        for axis in 0..3 {
            if axis == plane {
                continue;
            }
            coord[axis] = origin[axis] + max_t[plane] * dir[axis];
            if coord[axis] < min[axis] || coord[axis] > max[axis] {
                return (RayPickResult::None, Fvector3::from_array(coord));
            }
        }

        (RayPickResult::OriginOutside, Fvector3::from_array(coord))
    }

    pub fn xform_cpp(self, matrix: Matrix4) -> Self {
        let size = self.size();
        let vx = Fvector3::new(
            matrix.m[0][0] * size.x,
            matrix.m[0][1] * size.x,
            matrix.m[0][2] * size.x,
        );
        let vy = Fvector3::new(
            matrix.m[1][0] * size.y,
            matrix.m[1][1] * size.y,
            matrix.m[1][2] * size.y,
        );
        let vz = Fvector3::new(
            matrix.m[2][0] * size.z,
            matrix.m[2][1] * size.z,
            matrix.m[2][2] * size.z,
        );
        let mut min = matrix.transform_tiny(self.min);
        let mut max = min;
        for edge in [vx, vy, vz] {
            if edge.x < 0.0 {
                min.x += edge.x;
            } else {
                max.x += edge.x;
            }
            if edge.y < 0.0 {
                min.y += edge.y;
            } else {
                max.y += edge.y;
            }
            if edge.z < 0.0 {
                min.z += edge.z;
            } else {
                max.z += edge.z;
            }
        }
        Self { min, max }
    }

    pub fn modify_transformed(self, source: Self, matrix: Matrix4) -> Self {
        let mut out = self;
        let corners = [
            Fvector3::new(source.min.x, source.min.y, source.min.z),
            Fvector3::new(source.min.x, source.min.y, source.max.z),
            Fvector3::new(source.max.x, source.min.y, source.max.z),
            Fvector3::new(source.max.x, source.min.y, source.min.z),
            Fvector3::new(source.min.x, source.max.y, source.min.z),
            Fvector3::new(source.min.x, source.max.y, source.max.z),
            Fvector3::new(source.max.x, source.max.y, source.max.z),
            Fvector3::new(source.max.x, source.max.y, source.min.z),
        ];
        for corner in corners {
            out = out.modify(matrix.transform_tiny(corner));
        }
        out
    }

    pub fn xform(self, matrix: Matrix4) -> Self {
        let corners = [
            Fvector3::new(self.min.x, self.min.y, self.min.z),
            Fvector3::new(self.max.x, self.min.y, self.min.z),
            Fvector3::new(self.min.x, self.max.y, self.min.z),
            Fvector3::new(self.max.x, self.max.y, self.min.z),
            Fvector3::new(self.min.x, self.min.y, self.max.z),
            Fvector3::new(self.max.x, self.min.y, self.max.z),
            Fvector3::new(self.min.x, self.max.y, self.max.z),
            Fvector3::new(self.max.x, self.max.y, self.max.z),
        ];
        corners
            .iter()
            .fold(Self::default().invalidate(), |acc, corner| {
                acc.modify(matrix.transform_tiny(*corner))
            })
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_fbox_pick_raw(
    bounds: *const f32,
    start: *const f32,
    direction: *const f32,
) -> i32 {
    if bounds.is_null() || start.is_null() || direction.is_null() {
        return 0;
    }
    let bounds = std::slice::from_raw_parts(bounds, 6);
    let start = std::slice::from_raw_parts(start, 3);
    let direction = std::slice::from_raw_parts(direction, 3);
    let box3 = Box3::new(
        Fvector3::new(bounds[0], bounds[1], bounds[2]),
        Fvector3::new(bounds[3], bounds[4], bounds[5]),
    );
    i32::from(box3.pick(
        Fvector3::new(start[0], start[1], start[2]),
        Fvector3::new(direction[0], direction[1], direction[2]),
    ))
}

#[no_mangle]
pub unsafe extern "C" fn xr_fbox_pick2_raw(
    bounds: *const f32,
    origin: *const f32,
    direction: *const f32,
    coord: *mut f32,
) -> i32 {
    if bounds.is_null() || origin.is_null() || direction.is_null() || coord.is_null() {
        return RayPickResult::None as i32;
    }
    let bounds = std::slice::from_raw_parts(bounds, 6);
    let origin = std::slice::from_raw_parts(origin, 3);
    let direction = std::slice::from_raw_parts(direction, 3);
    let box3 = Box3::new(
        Fvector3::new(bounds[0], bounds[1], bounds[2]),
        Fvector3::new(bounds[3], bounds[4], bounds[5]),
    );
    let (result, point) = box3.pick2(
        Fvector3::new(origin[0], origin[1], origin[2]),
        Fvector3::new(direction[0], direction[1], direction[2]),
    );
    std::ptr::copy_nonoverlapping(point.to_array().as_ptr(), coord, 3);
    result as i32
}

fn box3_from_raw(bounds: *const f32) -> Box3 {
    let bounds = unsafe { std::slice::from_raw_parts(bounds, 6) };
    Box3::new(
        Fvector3::new(bounds[0], bounds[1], bounds[2]),
        Fvector3::new(bounds[3], bounds[4], bounds[5]),
    )
}

fn box3_to_raw(value: Box3, out: *mut f32) {
    let values = [
        value.min.x,
        value.min.y,
        value.min.z,
        value.max.x,
        value.max.y,
        value.max.z,
    ];
    unsafe { std::ptr::copy_nonoverlapping(values.as_ptr(), out, 6) };
}

fn matrix_from_raw(matrix: *const f32) -> Matrix4 {
    let values = unsafe { std::slice::from_raw_parts(matrix, 16) };
    let mut rows = [[0.0f32; 4]; 4];
    for row in 0..4 {
        rows[row].copy_from_slice(&values[row * 4..row * 4 + 4]);
    }
    Matrix4::new(rows)
}

#[no_mangle]
pub unsafe extern "C" fn xr_fbox_xform_raw(bounds: *const f32, matrix: *const f32, out: *mut f32) {
    if bounds.is_null() || matrix.is_null() || out.is_null() {
        return;
    }
    box3_to_raw(
        box3_from_raw(bounds).xform_cpp(matrix_from_raw(matrix)),
        out,
    );
}

#[no_mangle]
pub unsafe extern "C" fn xr_fbox_modify_transform_raw(
    bounds: *const f32,
    source: *const f32,
    matrix: *const f32,
    out: *mut f32,
) {
    if bounds.is_null() || source.is_null() || matrix.is_null() || out.is_null() {
        return;
    }
    box3_to_raw(
        box3_from_raw(bounds).modify_transformed(box3_from_raw(source), matrix_from_raw(matrix)),
        out,
    );
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::mem::size_of;

    fn close(a: f32, b: f32) -> bool {
        (a - b).abs() < 1.0e-5
    }

    #[test]
    fn layout_matches_cpp_box() {
        assert_eq!(size_of::<Box3>(), 24);
    }

    #[test]
    fn contains_modify_and_merge() {
        let mut box3 = Box3::default().invalidate();
        assert!(!box3.is_valid());
        box3 = box3.modify(Fvector3::new(1.0, 2.0, 3.0));
        box3 = box3.modify(Fvector3::new(4.0, 5.0, 6.0));
        assert_eq!(box3.min, Fvector3::new(1.0, 2.0, 3.0));
        assert_eq!(box3.max, Fvector3::new(4.0, 5.0, 6.0));
        assert!(box3.contains_point(Fvector3::new(2.0, 3.0, 4.0)));
        assert!(!box3.contains_point(Fvector3::new(0.0, 3.0, 4.0)));
        assert!(box3.contains_box(Box3::new(
            Fvector3::new(2.0, 3.0, 4.0),
            Fvector3::new(3.0, 4.0, 5.0)
        )));
        let merged = box3.merge(Box3::new(
            Fvector3::new(-1.0, 0.0, 0.0),
            Fvector3::new(0.0, 0.0, 0.0),
        ));
        assert_eq!(merged.min.x, -1.0);
    }

    #[test]
    fn geometry_values() {
        let box3 = Box3::new(
            Fvector3::new(-1.0, -1.0, -1.0),
            Fvector3::new(1.0, 1.0, 1.0),
        );
        assert_eq!(box3.size(), Fvector3::new(2.0, 2.0, 2.0));
        assert_eq!(box3.center(), Fvector3::default());
        assert!(close(box3.volume(), 8.0));
        let (center, radius) = box3.sphere();
        assert_eq!(center, Fvector3::default());
        assert!(close(radius, 3.0f32.sqrt()));
        assert!(box3.intersect(Box3::new(
            Fvector3::new(0.0, 0.0, 0.0),
            Fvector3::new(2.0, 2.0, 2.0)
        )));
    }

    #[test]
    fn transform_expands_to_corners() {
        let box3 = Box3::new(
            Fvector3::new(-1.0, -1.0, -1.0),
            Fvector3::new(1.0, 1.0, 1.0),
        );
        let transformed = box3.xform(Matrix4::identity().translate(Fvector3::new(3.0, 0.0, 0.0)));
        assert_eq!(transformed.min, Fvector3::new(2.0, -1.0, -1.0));
        assert_eq!(transformed.max, Fvector3::new(4.0, 1.0, 1.0));
    }

    #[test]
    fn cpp_transform_matches_corner_extents() {
        let box3 = Box3::new(
            Fvector3::new(-1.0, -2.0, -3.0),
            Fvector3::new(2.0, 3.0, 4.0),
        );
        let matrix = Matrix4::identity()
            .rotate_z(std::f32::consts::FRAC_PI_2)
            .translate(Fvector3::new(5.0, 6.0, 7.0));
        let extents = box3.xform_cpp(matrix);
        let corners = box3.xform(matrix);
        assert!(close(extents.min.x, corners.min.x));
        assert!(close(extents.min.y, corners.min.y));
        assert!(close(extents.min.z, corners.min.z));
        assert!(close(extents.max.x, corners.max.x));
        assert!(close(extents.max.y, corners.max.y));
        assert!(close(extents.max.z, corners.max.z));
    }

    #[test]
    fn modify_transformed_unions_source_corners() {
        let initial = Box3::new(
            Fvector3::new(10.0, 10.0, 10.0),
            Fvector3::new(11.0, 11.0, 11.0),
        );
        let source = Box3::new(
            Fvector3::new(-1.0, -1.0, -1.0),
            Fvector3::new(1.0, 1.0, 1.0),
        );
        let matrix = Matrix4::identity().translate(Fvector3::new(-5.0, 0.0, 0.0));
        let result = initial.modify_transformed(source, matrix);
        assert_eq!(result.min, Fvector3::new(-6.0, -1.0, -1.0));
        assert_eq!(result.max, Fvector3::new(11.0, 11.0, 11.0));
    }

    #[test]
    fn pick2_detects_inside_origin() {
        let box3 = Box3::new(
            Fvector3::new(-1.0, -1.0, -1.0),
            Fvector3::new(1.0, 1.0, 1.0),
        );
        let origin = Fvector3::new(0.25, -0.5, 0.75);
        let (result, coord) = box3.pick2(origin, Fvector3::new(1.0, 0.0, 0.0));
        assert_eq!(result, RayPickResult::OriginInside);
        assert_eq!(coord, origin);
    }

    #[test]
    fn pick2_detects_outside_hit_and_parallel_miss() {
        let box3 = Box3::new(
            Fvector3::new(-1.0, -1.0, -1.0),
            Fvector3::new(1.0, 1.0, 1.0),
        );
        let (result, coord) =
            box3.pick2(Fvector3::new(-2.0, 0.0, 0.0), Fvector3::new(1.0, 0.0, 0.0));
        assert_eq!(result, RayPickResult::OriginOutside);
        assert_eq!(coord, Fvector3::new(-1.0, 0.0, 0.0));

        let (result, _) = box3.pick2(Fvector3::new(2.0, 0.0, 0.0), Fvector3::new(0.0, 0.0, 0.0));
        assert_eq!(result, RayPickResult::None);
    }

    #[test]
    fn pick_detects_hits_and_rejects_parallel_misses() {
        let box3 = Box3::new(
            Fvector3::new(-1.0, -1.0, -1.0),
            Fvector3::new(1.0, 1.0, 1.0),
        );
        assert!(box3.pick(Fvector3::new(-2.0, 0.0, 0.0), Fvector3::new(1.0, 0.0, 0.0)));
        assert!(!box3.pick(Fvector3::new(-2.0, 2.0, 0.0), Fvector3::new(1.0, 0.0, 0.0)));
        assert!(!box3.pick(Fvector3::new(2.0, 0.0, 0.0), Fvector3::new(0.0, 0.0, 0.0)));
    }
}
