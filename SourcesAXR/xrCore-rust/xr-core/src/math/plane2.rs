use super::vector::{Fvector2, EPS, EPS_S};

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Plane2 {
    pub n: Fvector2,
    pub d: f32,
}

pub type Fplane2 = Plane2;

impl Plane2 {
    pub const fn new(n: Fvector2, d: f32) -> Self {
        Self { n, d }
    }

    pub fn build(self, point: Fvector2, normal: Fvector2) -> Self {
        let n = normal.normalize();
        Self {
            n,
            d: -n.dot(point),
        }
    }

    pub fn project(self, point: Fvector2) -> Fvector2 {
        point.mad(self.n, -self.classify(point))
    }

    pub fn classify(self, point: Fvector2) -> f32 {
        self.n.dot(point) + self.d
    }

    pub fn normalize(self) -> Self {
        let denom = 1.0 / self.n.magnitude();
        Self {
            n: self.n * denom,
            d: self.d * denom,
        }
    }

    pub fn distance(self, point: Fvector2) -> f32 {
        self.classify(point).abs()
    }

    pub fn ray_distance(self, point: Fvector2, direction: Fvector2) -> Option<f32> {
        let numer = self.classify(point);
        let denom = self.n.dot(direction);
        if denom.abs() < EPS_S {
            return None;
        }
        Some(-(numer / denom))
    }

    pub fn intersect_ray_dist(
        self,
        point: Fvector2,
        direction: Fvector2,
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
        point: Fvector2,
        direction: Fvector2,
        destination: &mut Fvector2,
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

    pub fn intersect_segment(self, u: Fvector2, v: Fvector2) -> Option<Fvector2> {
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

    pub fn intersect_segment_2(self, u: Fvector2, v: Fvector2) -> Option<Fvector2> {
        let dist1 = self.n.dot(u) + self.d;
        let dist2 = self.n.dot(v) + self.d;
        if dist1 * dist2 < 0.0 {
            return None;
        }
        let direction = v - u;
        let distance = dist1 / (dist1 - dist2).abs();
        Some(u.mad(direction, distance))
    }
}

unsafe fn plane2_from_raw(normal: *const f32, d: f32) -> Plane2 {
    let normal = std::slice::from_raw_parts(normal, 2);
    Plane2::new(Fvector2::new(normal[0], normal[1]), d)
}

unsafe fn vector2_from_raw(value: *const f32) -> Fvector2 {
    let value = std::slice::from_raw_parts(value, 2);
    Fvector2::new(value[0], value[1])
}

unsafe fn write_vector2(value: Fvector2, out: *mut f32) {
    if !out.is_null() {
        std::ptr::copy_nonoverlapping(value.to_array().as_ptr(), out, 2);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane2_build_raw(
    point: *const f32,
    normal: *const f32,
    out_normal: *mut f32,
    out_d: *mut f32,
) -> i32 {
    if point.is_null() || normal.is_null() || out_normal.is_null() || out_d.is_null() {
        return 0;
    }
    let plane = Plane2::default().build(vector2_from_raw(point), vector2_from_raw(normal));
    write_vector2(plane.n, out_normal);
    *out_d = plane.d;
    1
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane2_project_raw(
    normal: *const f32,
    d: f32,
    point: *const f32,
    destination: *mut f32,
) -> i32 {
    if normal.is_null() || point.is_null() || destination.is_null() {
        return 0;
    }
    let plane = plane2_from_raw(normal, d);
    write_vector2(plane.project(vector2_from_raw(point)), destination);
    1
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane2_classify_raw(
    normal: *const f32,
    d: f32,
    point: *const f32,
) -> f32 {
    if normal.is_null() || point.is_null() {
        return 0.0;
    }
    plane2_from_raw(normal, d).classify(vector2_from_raw(point))
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane2_normalize_raw(
    normal: *const f32,
    d: f32,
    out_normal: *mut f32,
    out_d: *mut f32,
) -> i32 {
    if normal.is_null() || out_normal.is_null() || out_d.is_null() {
        return 0;
    }
    let plane = plane2_from_raw(normal, d).normalize();
    write_vector2(plane.n, out_normal);
    *out_d = plane.d;
    1
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane2_distance_raw(
    normal: *const f32,
    d: f32,
    point: *const f32,
) -> f32 {
    if normal.is_null() || point.is_null() {
        return 0.0;
    }
    plane2_from_raw(normal, d).distance(vector2_from_raw(point))
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane2_intersect_ray_dist_raw(
    normal: *const f32,
    d: f32,
    point: *const f32,
    direction: *const f32,
    distance: *mut f32,
) -> i32 {
    if normal.is_null() || point.is_null() || direction.is_null() || distance.is_null() {
        return 0;
    }
    let plane = plane2_from_raw(normal, d);
    let Some(value) = plane.ray_distance(vector2_from_raw(point), vector2_from_raw(direction))
    else {
        return 0;
    };
    *distance = value;
    i32::from(value > 0.0 || value.abs() < EPS_S)
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane2_intersect_ray_point_raw(
    normal: *const f32,
    d: f32,
    point: *const f32,
    direction: *const f32,
    destination: *mut f32,
) -> i32 {
    if normal.is_null() || point.is_null() || direction.is_null() || destination.is_null() {
        return 0;
    }
    let plane = plane2_from_raw(normal, d);
    let mut value = Fvector2::default();
    let hit = plane.intersect_ray_point(
        vector2_from_raw(point),
        vector2_from_raw(direction),
        &mut value,
    );
    write_vector2(value, destination);
    i32::from(hit)
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane2_intersect_segment_raw(
    normal: *const f32,
    d: f32,
    u: *const f32,
    v: *const f32,
    intersection: *mut f32,
) -> i32 {
    if normal.is_null() || u.is_null() || v.is_null() || intersection.is_null() {
        return 0;
    }
    let plane = plane2_from_raw(normal, d);
    match plane.intersect_segment(vector2_from_raw(u), vector2_from_raw(v)) {
        Some(value) => {
            write_vector2(value, intersection);
            1
        }
        None => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_fplane2_intersect_segment_2_raw(
    normal: *const f32,
    d: f32,
    u: *const f32,
    v: *const f32,
    intersection: *mut f32,
) -> i32 {
    if normal.is_null() || u.is_null() || v.is_null() || intersection.is_null() {
        return 0;
    }
    let plane = plane2_from_raw(normal, d);
    match plane.intersect_segment_2(vector2_from_raw(u), vector2_from_raw(v)) {
        Some(value) => {
            write_vector2(value, intersection);
            1
        }
        None => 0,
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::mem::size_of;

    fn close(a: f32, b: f32) -> bool {
        (a - b).abs() < 1.0e-5
    }

    #[test]
    fn layout_matches_cpp_plane2() {
        assert_eq!(size_of::<Plane2>(), 12);
    }

    #[test]
    fn build_project_and_classify() {
        let plane = Plane2::default().build(Fvector2::new(0.0, 2.0), Fvector2::new(0.0, 2.0));
        assert!(close(plane.n.x, 0.0));
        assert!(close(plane.n.y, 1.0));
        assert!(close(plane.d, -2.0));
        assert!(close(plane.classify(Fvector2::new(3.0, 5.0)), 3.0));
        let projected = plane.project(Fvector2::new(3.0, 5.0));
        assert!(close(projected.x, 3.0));
        assert!(close(projected.y, 2.0));
        assert!(close(plane.distance(Fvector2::new(4.0, 0.0)), 2.0));
    }

    #[test]
    fn ray_and_segment_intersections() {
        let plane = Plane2::new(Fvector2::new(0.0, 1.0), 0.0);
        let mut distance = 10.0;
        assert!(plane.intersect_ray_dist(
            Fvector2::new(1.0, 5.0),
            Fvector2::new(0.0, -1.0),
            &mut distance
        ));
        assert!(close(distance, 5.0));
        let mut destination = Fvector2::default();
        assert!(plane.intersect_ray_point(
            Fvector2::new(1.0, 5.0),
            Fvector2::new(0.0, -1.0),
            &mut destination
        ));
        assert!(close(destination.y, 0.0));
        let hit = plane.intersect_segment(Fvector2::new(0.0, 2.0), Fvector2::new(0.0, -2.0));
        assert!(hit.is_some());
        assert!(close(hit.unwrap().y, 0.0));
        assert!(plane
            .intersect_segment(Fvector2::new(0.0, 2.0), Fvector2::new(0.0, 1.0))
            .is_none());
    }

    #[test]
    fn segment_2_extrapolates_same_side_and_rejects_crossing() {
        let plane = Plane2::new(Fvector2::new(0.0, 1.0), 0.0);
        let hit = plane.intersect_segment_2(Fvector2::new(0.0, 2.0), Fvector2::new(0.0, 1.0));
        assert!(hit.is_some());
        assert!(close(hit.unwrap().y, 0.0));
        assert!(plane
            .intersect_segment_2(Fvector2::new(0.0, 2.0), Fvector2::new(0.0, -2.0))
            .is_none());
    }
}
