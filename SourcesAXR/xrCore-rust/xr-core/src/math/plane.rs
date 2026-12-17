use super::matrix::Matrix4;
use super::vector::{Fvector3, EPS, EPS_S};

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Plane {
    pub n: Fvector3,
    pub d: f32,
}

pub type Fplane = Plane;

impl Plane {
    pub const fn new(n: Fvector3, d: f32) -> Self {
        Self { n, d }
    }

    pub fn build_points(self, v1: Fvector3, v2: Fvector3, v3: Fvector3) -> Self {
        let n = (v1 - v2).cross(v1 - v3).normalize();
        Self { n, d: -n.dot(v1) }
    }

    pub fn build_points_precise(self, v1: Fvector3, v2: Fvector3, v3: Fvector3) -> Self {
        let (n, _) = (v1 - v2).cross(v1 - v3).exact_normalize();
        Self { n, d: -n.dot(v1) }
    }

    pub fn build_point_normal(self, point: Fvector3, normal: Fvector3) -> Self {
        let n = normal.normalize();
        Self {
            d: -n.dot(point),
            n,
        }
    }

    pub fn build_unit_normal(self, point: Fvector3, normal: Fvector3) -> Self {
        Self {
            d: -normal.dot(point),
            n: normal,
        }
    }

    pub fn classify(self, value: Fvector3) -> f32 {
        self.n.dot(value) + self.d
    }

    pub fn project(self, value: Fvector3) -> Fvector3 {
        value.mad(self.n, -self.classify(value))
    }

    pub fn normalize(self) -> Self {
        let inv = 1.0 / self.n.magnitude();
        Self {
            n: self.n * inv,
            d: self.d * inv,
        }
    }

    pub fn distance(self, value: Fvector3) -> f32 {
        self.classify(value).abs()
    }

    pub fn ray_distance(self, point: Fvector3, direction: Fvector3) -> Option<f32> {
        let numer = self.classify(point);
        let denom = self.n.dot(direction);
        if denom.abs() < EPS_S {
            return None;
        }
        Some(-(numer / denom))
    }

    pub fn intersect_ray_dist(
        self,
        point: Fvector3,
        direction: Fvector3,
        distance: &mut f32,
    ) -> bool {
        let Some(value) = self.ray_distance(point, direction) else {
            return false;
        };
        *distance = value;
        value > 0.0 || value.abs() < EPS_S
    }

    pub fn intersect_ray_point(
        self,
        point: Fvector3,
        direction: Fvector3,
        destination: &mut Fvector3,
    ) -> bool {
        let numer = self.classify(point);
        let denom = self.n.dot(direction);
        if denom.abs() < EPS_S {
            return false;
        }
        let distance = -(numer / denom);
        *destination = point.mad(direction, distance);
        distance > 0.0 || distance.abs() < EPS_S
    }

    pub fn intersect_segment(self, u: Fvector3, v: Fvector3) -> Option<Fvector3> {
        let direction = v - u;
        let denom = self.n.dot(direction);
        if denom.abs() < EPS {
            return None;
        }
        let distance = -(self.n.dot(u) + self.d) / denom;
        if distance < -EPS || distance > 1.0 + EPS {
            return None;
        }
        Some(u.mad(direction, distance))
    }

    pub fn intersect_segment_2(self, u: Fvector3, v: Fvector3) -> Option<Fvector3> {
        let dist1 = self.n.dot(u) + self.d;
        let dist2 = self.n.dot(v) + self.d;
        if dist1 * dist2 < 0.0 {
            return None;
        }
        let direction = v - u;
        let distance = dist1 / (dist1 - dist2).abs();
        Some(u.mad(direction, distance))
    }

    pub fn transform(self, matrix: Matrix4) -> Self {
        let n = matrix.transform_dir(self.n);
        let translation = Fvector3::new(matrix.m[3][0], matrix.m[3][1], matrix.m[3][2]);
        Self {
            n,
            d: self.d - translation.dot(n),
        }
    }
}

unsafe fn plane_from_raw(normal: *const f32, d: f32) -> Plane {
    let normal = std::slice::from_raw_parts(normal, 3);
    Plane::new(Fvector3::new(normal[0], normal[1], normal[2]), d)
}

unsafe fn vector_from_raw(value: *const f32) -> Fvector3 {
    let value = std::slice::from_raw_parts(value, 3);
    Fvector3::new(value[0], value[1], value[2])
}

unsafe fn write_vector(value: Fvector3, out: *mut f32) {
    if !out.is_null() {
        std::ptr::copy_nonoverlapping(value.to_array().as_ptr(), out, 3);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane_intersect_ray_dist_raw(
    normal: *const f32,
    d: f32,
    point: *const f32,
    direction: *const f32,
    distance: *mut f32,
) -> i32 {
    if normal.is_null() || point.is_null() || direction.is_null() || distance.is_null() {
        return 0;
    }
    let plane = plane_from_raw(normal, d);
    let Some(value) = plane.ray_distance(vector_from_raw(point), vector_from_raw(direction)) else {
        return 0;
    };
    *distance = value;
    i32::from(value > 0.0 || value.abs() < EPS_S)
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane_intersect_ray_point_raw(
    normal: *const f32,
    d: f32,
    point: *const f32,
    direction: *const f32,
    destination: *mut f32,
) -> i32 {
    if normal.is_null() || point.is_null() || direction.is_null() || destination.is_null() {
        return 0;
    }
    let plane = plane_from_raw(normal, d);
    let mut value = Fvector3::default();
    let hit = plane.intersect_ray_point(
        vector_from_raw(point),
        vector_from_raw(direction),
        &mut value,
    );
    write_vector(value, destination);
    i32::from(hit)
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane_intersect_segment_raw(
    normal: *const f32,
    d: f32,
    u: *const f32,
    v: *const f32,
    intersection: *mut f32,
) -> i32 {
    if normal.is_null() || u.is_null() || v.is_null() || intersection.is_null() {
        return 0;
    }
    let plane = plane_from_raw(normal, d);
    match plane.intersect_segment(vector_from_raw(u), vector_from_raw(v)) {
        Some(value) => {
            write_vector(value, intersection);
            1
        }
        None => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane_intersect_segment_2_raw(
    normal: *const f32,
    d: f32,
    u: *const f32,
    v: *const f32,
    intersection: *mut f32,
) -> i32 {
    if normal.is_null() || u.is_null() || v.is_null() || intersection.is_null() {
        return 0;
    }
    let plane = plane_from_raw(normal, d);
    match plane.intersect_segment_2(vector_from_raw(u), vector_from_raw(v)) {
        Some(value) => {
            write_vector(value, intersection);
            1
        }
        None => 0,
    }
}

unsafe fn write_plane(value: Plane, normal: *mut f32, d: *mut f32) {
    if normal.is_null() || d.is_null() {
        return;
    }
    write_vector(value.n, normal);
    *d = value.d;
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane_build_points_raw(
    v1: *const f32,
    v2: *const f32,
    v3: *const f32,
    normal: *mut f32,
    d: *mut f32,
) {
    if v1.is_null() || v2.is_null() || v3.is_null() {
        return;
    }
    write_plane(
        Plane::default().build_points(
            vector_from_raw(v1),
            vector_from_raw(v2),
            vector_from_raw(v3),
        ),
        normal,
        d,
    );
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane_build_points_precise_raw(
    v1: *const f32,
    v2: *const f32,
    v3: *const f32,
    normal: *mut f32,
    d: *mut f32,
) {
    if v1.is_null() || v2.is_null() || v3.is_null() {
        return;
    }
    write_plane(
        Plane::default().build_points_precise(
            vector_from_raw(v1),
            vector_from_raw(v2),
            vector_from_raw(v3),
        ),
        normal,
        d,
    );
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane_build_point_normal_raw(
    point: *const f32,
    normal: *const f32,
    out_normal: *mut f32,
    out_d: *mut f32,
) {
    if point.is_null() || normal.is_null() {
        return;
    }
    write_plane(
        Plane::default().build_point_normal(vector_from_raw(point), vector_from_raw(normal)),
        out_normal,
        out_d,
    );
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane_build_unit_normal_raw(
    point: *const f32,
    normal: *const f32,
    out_normal: *mut f32,
    out_d: *mut f32,
) {
    if point.is_null() || normal.is_null() {
        return;
    }
    write_plane(
        Plane::default().build_unit_normal(vector_from_raw(point), vector_from_raw(normal)),
        out_normal,
        out_d,
    );
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane_project_raw(
    normal: *const f32,
    d: f32,
    point: *const f32,
    destination: *mut f32,
) {
    if normal.is_null() || point.is_null() || destination.is_null() {
        return;
    }
    write_vector(
        plane_from_raw(normal, d).project(vector_from_raw(point)),
        destination,
    );
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane_classify_raw(
    normal: *const f32,
    d: f32,
    point: *const f32,
) -> f32 {
    if normal.is_null() || point.is_null() {
        return 0.0;
    }
    plane_from_raw(normal, d).classify(vector_from_raw(point))
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane_normalize_raw(
    normal: *const f32,
    d: f32,
    out_normal: *mut f32,
    out_d: *mut f32,
) {
    if normal.is_null() {
        return;
    }
    write_plane(plane_from_raw(normal, d).normalize(), out_normal, out_d);
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane_distance_raw(
    normal: *const f32,
    d: f32,
    point: *const f32,
) -> f32 {
    if normal.is_null() || point.is_null() {
        return 0.0;
    }
    plane_from_raw(normal, d).distance(vector_from_raw(point))
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::mem::size_of;

    fn close(a: f32, b: f32) -> bool {
        (a - b).abs() < 1.0e-5
    }

    #[test]
    fn layout_matches_cpp_plane() {
        assert_eq!(size_of::<Plane>(), 16);
    }

    #[test]
    fn builds_and_classifies_points() {
        let plane = Plane::default().build_points(
            Fvector3::new(0.0, 0.0, 0.0),
            Fvector3::new(1.0, 0.0, 0.0),
            Fvector3::new(0.0, 1.0, 0.0),
        );
        assert!(close(plane.n.x, 0.0));
        assert!(close(plane.n.y, 0.0));
        assert!(close(plane.n.z, 1.0));
        assert!(close(plane.classify(Fvector3::new(0.0, 0.0, 2.0)), 2.0));
        let projected = plane.project(Fvector3::new(1.0, 2.0, 3.0));
        assert!(close(projected.z, 0.0));
    }

    #[test]
    fn precise_build_matches_regular_build_for_unit_cross() {
        let v1 = Fvector3::new(0.0, 0.0, 0.0);
        let v2 = Fvector3::new(1.0, 0.0, 0.0);
        let v3 = Fvector3::new(0.0, 1.0, 0.0);
        let regular = Plane::default().build_points(v1, v2, v3);
        let precise = Plane::default().build_points_precise(v1, v2, v3);
        assert!(close(regular.n.x, precise.n.x));
        assert!(close(regular.n.y, precise.n.y));
        assert!(close(regular.n.z, precise.n.z));
        assert!(close(regular.d, precise.d));
    }

    #[test]
    fn ray_and_segment_intersections() {
        let plane = Plane::new(Fvector3::new(0.0, 0.0, 1.0), 0.0);
        let mut distance = 10.0;
        assert!(plane.intersect_ray_dist(
            Fvector3::new(0.0, 0.0, 5.0),
            Fvector3::new(0.0, 0.0, -1.0),
            &mut distance
        ));
        assert!(close(distance, 5.0));
        let mut destination = Fvector3::default();
        assert!(plane.intersect_ray_point(
            Fvector3::new(1.0, 2.0, 5.0),
            Fvector3::new(0.0, 0.0, -1.0),
            &mut destination
        ));
        assert!(close(destination.z, 0.0));
        let hit =
            plane.intersect_segment(Fvector3::new(0.0, 0.0, 2.0), Fvector3::new(0.0, 0.0, -2.0));
        assert!(hit.is_some());
        assert!(close(hit.unwrap().z, 0.0));
        assert!(plane
            .intersect_segment(Fvector3::new(0.0, 0.0, 2.0), Fvector3::new(0.0, 0.0, 1.0))
            .is_none());
    }

    #[test]
    fn segment_2_extrapolates_same_side_and_rejects_crossing() {
        let plane = Plane::new(Fvector3::new(0.0, 0.0, 1.0), 0.0);
        let hit =
            plane.intersect_segment_2(Fvector3::new(0.0, 0.0, 2.0), Fvector3::new(0.0, 0.0, 1.0));
        assert!(hit.is_some());
        assert!(close(hit.unwrap().z, 0.0));
        assert!(plane
            .intersect_segment_2(Fvector3::new(0.0, 0.0, 2.0), Fvector3::new(0.0, 0.0, -2.0))
            .is_none());
    }

    #[test]
    fn normalization_and_transform() {
        let plane = Plane::new(Fvector3::new(0.0, 0.0, 2.0), 4.0).normalize();
        assert!(close(plane.n.z, 1.0));
        assert!(close(plane.d, 2.0));
        let transformed =
            plane.transform(Matrix4::identity().translate(Fvector3::new(0.0, 0.0, 3.0)));
        assert!(close(transformed.d, -1.0));
    }
}
