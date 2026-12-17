use super::vector::{Fvector2, Vector2, EPS, EPS_S};

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Box2 {
    pub min: Fvector2,
    pub max: Fvector2,
}

pub type Fbox2 = Box2;

impl Box2 {
    pub const fn new(min: Fvector2, max: Fvector2) -> Self {
        Self { min, max }
    }

    pub fn pick(self, start: Fvector2, dir: Fvector2) -> bool {
        let min = self.min.to_array();
        let max = self.max.to_array();
        let start = start.to_array();
        let dir = dir.to_array();
        let rvmin = [min[0] - start[0], min[1] - start[1]];
        let rvmax = [max[0] - start[0], max[1] - start[1]];

        for axis in 0..2 {
            if dir[axis].abs() < EPS_S {
                continue;
            }
            let other = 1 - axis;
            for boundary in [rvmin[axis], rvmax[axis]] {
                let alpha = boundary / dir[axis];
                let coord = alpha * dir[other];
                if coord >= rvmin[other] && coord <= rvmax[other] {
                    return true;
                }
            }
        }
        false
    }

    pub fn pick_exact(self, start: Fvector2, dir: Fvector2) -> bool {
        let min = self.min.to_array();
        let max = self.max.to_array();
        let start = start.to_array();
        let dir = dir.to_array();
        let rvmin = [min[0] - start[0], min[1] - start[1]];
        let rvmax = [max[0] - start[0], max[1] - start[1]];

        for axis in 0..2 {
            if dir[axis].abs() == 0.0 {
                continue;
            }
            let other = 1 - axis;
            for boundary in [rvmin[axis], rvmax[axis]] {
                let alpha = boundary / dir[axis];
                let coord = alpha * dir[other];
                if coord >= rvmin[other] - EPS && coord <= rvmax[other] + EPS {
                    return true;
                }
            }
        }
        false
    }

    pub fn pick2(self, origin: Fvector2, dir: Fvector2) -> (bool, Fvector2) {
        let min = self.min.to_array();
        let max = self.max.to_array();
        let origin = origin.to_array();
        let dir = dir.to_array();
        let mut coord = [0.0f32; 2];
        let mut max_t = [-1.0f32; 2];
        let mut inside = true;

        for axis in 0..2 {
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
            return (true, Fvector2::from_array(origin));
        }

        let plane = usize::from(max_t[1] > max_t[0]);
        if max_t[plane].to_bits() & 0x8000_0000 != 0 {
            return (false, Fvector2::from_array(coord));
        }

        let other = 1 - plane;
        coord[other] = origin[other] + max_t[plane] * dir[other];
        if coord[other] < min[other] || coord[other] > max[other] {
            return (false, Fvector2::from_array(coord));
        }

        (true, Fvector2::from_array(coord))
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_fbox2_pick_raw(
    bounds: *const f32,
    start: *const f32,
    direction: *const f32,
) -> i32 {
    if bounds.is_null() || start.is_null() || direction.is_null() {
        return 0;
    }
    let bounds = std::slice::from_raw_parts(bounds, 4);
    let start = std::slice::from_raw_parts(start, 2);
    let direction = std::slice::from_raw_parts(direction, 2);
    let box2 = Box2::new(
        Vector2::new(bounds[0], bounds[1]),
        Vector2::new(bounds[2], bounds[3]),
    );
    i32::from(box2.pick(
        Vector2::new(start[0], start[1]),
        Vector2::new(direction[0], direction[1]),
    ))
}

#[no_mangle]
pub unsafe extern "C" fn xr_fbox2_pick_exact_raw(
    bounds: *const f32,
    start: *const f32,
    direction: *const f32,
) -> i32 {
    if bounds.is_null() || start.is_null() || direction.is_null() {
        return 0;
    }
    let bounds = std::slice::from_raw_parts(bounds, 4);
    let start = std::slice::from_raw_parts(start, 2);
    let direction = std::slice::from_raw_parts(direction, 2);
    let box2 = Box2::new(
        Vector2::new(bounds[0], bounds[1]),
        Vector2::new(bounds[2], bounds[3]),
    );
    i32::from(box2.pick_exact(
        Vector2::new(start[0], start[1]),
        Vector2::new(direction[0], direction[1]),
    ))
}

#[no_mangle]
pub unsafe extern "C" fn xr_fbox2_pick2_raw(
    bounds: *const f32,
    origin: *const f32,
    direction: *const f32,
    coord: *mut f32,
) -> i32 {
    if bounds.is_null() || origin.is_null() || direction.is_null() || coord.is_null() {
        return 0;
    }
    let bounds = std::slice::from_raw_parts(bounds, 4);
    let origin = std::slice::from_raw_parts(origin, 2);
    let direction = std::slice::from_raw_parts(direction, 2);
    let box2 = Box2::new(
        Vector2::new(bounds[0], bounds[1]),
        Vector2::new(bounds[2], bounds[3]),
    );
    let (hit, point) = box2.pick2(
        Vector2::new(origin[0], origin[1]),
        Vector2::new(direction[0], direction[1]),
    );
    let point = point.to_array();
    std::ptr::copy_nonoverlapping(point.as_ptr(), coord, 2);
    i32::from(hit)
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::mem::size_of;

    #[test]
    fn layout_matches_cpp_box2() {
        assert_eq!(size_of::<Box2>(), 16);
    }

    #[test]
    fn pick2_detects_inside_and_outside() {
        let box2 = Box2::new(Fvector2::new(-1.0, -1.0), Fvector2::new(1.0, 1.0));
        let origin = Fvector2::new(0.25, -0.5);
        let (hit, coord) = box2.pick2(origin, Fvector2::new(1.0, 0.0));
        assert!(hit);
        assert_eq!(coord, origin);

        let (hit, coord) = box2.pick2(Fvector2::new(-2.0, 0.0), Fvector2::new(1.0, 0.0));
        assert!(hit);
        assert_eq!(coord, Fvector2::new(-1.0, 0.0));

        let (hit, _) = box2.pick2(Fvector2::new(2.0, 0.0), Fvector2::new(0.0, 0.0));
        assert!(!hit);
    }

    #[test]
    fn pick_exact_accepts_boundary_hits_and_rejects_zero_dir() {
        let box2 = Box2::new(Fvector2::new(-1.0, -1.0), Fvector2::new(1.0, 1.0));
        assert!(box2.pick_exact(Fvector2::new(-2.0, 1.0), Fvector2::new(1.0, 0.0)));
        assert!(!box2.pick_exact(Fvector2::new(-2.0, 1.1), Fvector2::new(1.0, 0.0)));
        assert!(!box2.pick_exact(Fvector2::new(2.0, 0.0), Fvector2::new(0.0, 0.0)));
    }

    #[test]
    fn pick_rejects_parallel_misses() {
        let box2 = Box2::new(Fvector2::new(-1.0, -1.0), Fvector2::new(1.0, 1.0));
        assert!(box2.pick(Fvector2::new(-2.0, 0.0), Fvector2::new(1.0, 0.0)));
        assert!(!box2.pick(Fvector2::new(-2.0, 2.0), Fvector2::new(1.0, 0.0)));
        assert!(!box2.pick(Fvector2::new(2.0, 0.0), Fvector2::new(0.0, 0.0)));
    }
}
