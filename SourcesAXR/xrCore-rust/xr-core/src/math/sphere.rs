use super::vector::Fvector3;

pub const EPS_S: f32 = 0.0000001;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Sphere {
    pub center: Fvector3,
    pub radius: f32,
}

pub type Fsphere = Sphere;
pub type Dsphere = Sphere;

#[repr(i32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ErpResult {
    None = 0,
    OriginInside = 1,
    OriginOutside = 2,
}

impl Sphere {
    pub fn intersect_range(
        self,
        start: Fvector3,
        direction: Fvector3,
        range: f32,
        quantity: &mut i32,
        times: &mut [f32; 2],
    ) -> ErpResult {
        let diff = start - self.center;
        let a = range * range;
        let b = diff.dot(direction) * range;
        let c = diff.square_magnitude() - self.radius * self.radius;
        let discr = b * b - a * c;
        if discr < 0.0 {
            *quantity = 0;
        } else if discr > 0.0 {
            let root = discr.sqrt();
            let inv_a = 1.0 / a;
            times[0] = range * (-b - root) * inv_a;
            times[1] = range * (-b + root) * inv_a;
            if times[0] >= 0.0 {
                *quantity = 2;
                return ErpResult::OriginOutside;
            } else if times[1] >= 0.0 {
                *quantity = 1;
                times[0] = times[1];
                return ErpResult::OriginInside;
            }
            *quantity = 0;
        } else {
            times[0] = range * (-b / a);
            if times[0] >= 0.0 {
                *quantity = 1;
                return ErpResult::OriginOutside;
            }
            *quantity = 0;
        }
        ErpResult::None
    }

    pub fn intersect_full(
        self,
        start: Fvector3,
        direction: Fvector3,
        distance: &mut f32,
    ) -> ErpResult {
        let mut quantity = 0;
        let mut times = [0.0; 2];
        let result = self.intersect_range(start, direction, *distance, &mut quantity, &mut times);
        if result == ErpResult::OriginInside
            || (result == ErpResult::OriginOutside && times[0] < *distance)
        {
            match result {
                ErpResult::OriginInside => {
                    if times[0] < *distance {
                        *distance = times[0];
                    }
                }
                ErpResult::OriginOutside => *distance = times[0],
                ErpResult::None => {}
            }
        }
        result
    }

    pub fn intersect_distance(
        self,
        start: Fvector3,
        direction: Fvector3,
        distance: &mut f32,
    ) -> ErpResult {
        let mut quantity = 0;
        let mut times = [0.0; 2];
        let result = self.intersect_range(start, direction, *distance, &mut quantity, &mut times);
        if result != ErpResult::None && quantity > 0 && times[0] < *distance {
            *distance = times[0];
            return result;
        }
        ErpResult::None
    }

    pub fn intersect2(self, start: Fvector3, direction: Fvector3, range: &mut f32) -> ErpResult {
        let q = self.center - start;
        let radius2 = self.radius * self.radius;
        let c2 = q.square_magnitude();
        let v = q.dot(direction);
        let d = radius2 - (c2 - v * v);
        if d > 0.0 {
            let new_range = v - d.sqrt();
            if new_range < *range {
                *range = new_range;
                return if c2 < radius2 {
                    ErpResult::OriginInside
                } else {
                    ErpResult::OriginOutside
                };
            }
        }
        ErpResult::None
    }

    pub fn intersects_ray(self, start: Fvector3, direction: Fvector3) -> bool {
        let q = self.center - start;
        let c = q.magnitude();
        let v = q.dot(direction);
        let d = self.radius * self.radius - (c * c - v * v);
        d > 0.0
    }

    pub fn intersects_sphere(self, other: Sphere) -> bool {
        let sum = self.radius + other.radius;
        self.center.distance_to_sqr(other.center) < sum * sum
    }

    pub fn contains_point(self, point: Fvector3) -> bool {
        self.center.distance_to_sqr(point) <= self.radius * self.radius + EPS_S
    }

    pub fn contains_sphere(self, other: Sphere) -> bool {
        let radius_diff = self.radius - other.radius;
        if radius_diff < 0.0 {
            return false;
        }
        self.center.distance_to_sqr(other.center) <= radius_diff * radius_diff
    }

    pub fn volume(self) -> f32 {
        (12.566370614359172953850573533118 / 3.0) * (self.radius * self.radius * self.radius)
    }
}

unsafe fn write_erp_result(result: ErpResult) -> i32 {
    result as i32
}

#[no_mangle]
pub unsafe extern "C" fn xr_fsphere_intersect_raw(
    center: *const f32,
    radius: f32,
    start: *const f32,
    direction: *const f32,
    range: f32,
    quantity: *mut i32,
    times: *mut f32,
) -> i32 {
    if center.is_null()
        || start.is_null()
        || direction.is_null()
        || quantity.is_null()
        || times.is_null()
    {
        return 0;
    }
    let sphere = Sphere {
        center: Fvector3::new(*center, *center.add(1), *center.add(2)),
        radius,
    };
    let mut out_quantity = 0;
    let mut out_times = [0.0; 2];
    let result = sphere.intersect_range(
        Fvector3::new(*start, *start.add(1), *start.add(2)),
        Fvector3::new(*direction, *direction.add(1), *direction.add(2)),
        range,
        &mut out_quantity,
        &mut out_times,
    );
    *quantity = out_quantity;
    *times = out_times[0];
    *times.add(1) = out_times[1];
    write_erp_result(result)
}

#[no_mangle]
pub unsafe extern "C" fn xr_fsphere_intersect_full_raw(
    center: *const f32,
    radius: f32,
    start: *const f32,
    direction: *const f32,
    distance: *mut f32,
) -> i32 {
    if center.is_null() || start.is_null() || direction.is_null() || distance.is_null() {
        return 0;
    }
    let sphere = Sphere {
        center: Fvector3::new(*center, *center.add(1), *center.add(2)),
        radius,
    };
    let mut value = *distance;
    let result = sphere.intersect_full(
        Fvector3::new(*start, *start.add(1), *start.add(2)),
        Fvector3::new(*direction, *direction.add(1), *direction.add(2)),
        &mut value,
    );
    *distance = value;
    write_erp_result(result)
}

#[no_mangle]
pub unsafe extern "C" fn xr_fsphere_intersect_distance_raw(
    center: *const f32,
    radius: f32,
    start: *const f32,
    direction: *const f32,
    distance: *mut f32,
) -> i32 {
    if center.is_null() || start.is_null() || direction.is_null() || distance.is_null() {
        return 0;
    }
    let sphere = Sphere {
        center: Fvector3::new(*center, *center.add(1), *center.add(2)),
        radius,
    };
    let mut value = *distance;
    let result = sphere.intersect_distance(
        Fvector3::new(*start, *start.add(1), *start.add(2)),
        Fvector3::new(*direction, *direction.add(1), *direction.add(2)),
        &mut value,
    );
    *distance = value;
    write_erp_result(result)
}

#[no_mangle]
pub unsafe extern "C" fn xr_fsphere_intersect2_raw(
    center: *const f32,
    radius: f32,
    start: *const f32,
    direction: *const f32,
    range: *mut f32,
) -> i32 {
    if center.is_null() || start.is_null() || direction.is_null() || range.is_null() {
        return 0;
    }
    let sphere = Sphere {
        center: Fvector3::new(*center, *center.add(1), *center.add(2)),
        radius,
    };
    let mut value = *range;
    let result = sphere.intersect2(
        Fvector3::new(*start, *start.add(1), *start.add(2)),
        Fvector3::new(*direction, *direction.add(1), *direction.add(2)),
        &mut value,
    );
    *range = value;
    write_erp_result(result)
}

#[no_mangle]
pub unsafe extern "C" fn xr_fsphere_intersects_ray_raw(
    center: *const f32,
    radius: f32,
    start: *const f32,
    direction: *const f32,
) -> i32 {
    if center.is_null() || start.is_null() || direction.is_null() {
        return 0;
    }
    let sphere = Sphere {
        center: Fvector3::new(*center, *center.add(1), *center.add(2)),
        radius,
    };
    sphere.intersects_ray(
        Fvector3::new(*start, *start.add(1), *start.add(2)),
        Fvector3::new(*direction, *direction.add(1), *direction.add(2)),
    ) as i32
}

#[no_mangle]
pub unsafe extern "C" fn xr_fsphere_intersects_sphere_raw(
    center: *const f32,
    radius: f32,
    other_center: *const f32,
    other_radius: f32,
) -> i32 {
    if center.is_null() || other_center.is_null() {
        return 0;
    }
    let sphere = Sphere {
        center: Fvector3::new(*center, *center.add(1), *center.add(2)),
        radius,
    };
    let other = Sphere {
        center: Fvector3::new(*other_center, *other_center.add(1), *other_center.add(2)),
        radius: other_radius,
    };
    sphere.intersects_sphere(other) as i32
}

#[no_mangle]
pub unsafe extern "C" fn xr_fsphere_contains_point_raw(
    center: *const f32,
    radius: f32,
    point: *const f32,
) -> i32 {
    if center.is_null() || point.is_null() {
        return 0;
    }
    let sphere = Sphere {
        center: Fvector3::new(*center, *center.add(1), *center.add(2)),
        radius,
    };
    sphere.contains_point(Fvector3::new(*point, *point.add(1), *point.add(2))) as i32
}

#[no_mangle]
pub unsafe extern "C" fn xr_fsphere_contains_sphere_raw(
    center: *const f32,
    radius: f32,
    other_center: *const f32,
    other_radius: f32,
) -> i32 {
    if center.is_null() || other_center.is_null() {
        return 0;
    }
    let sphere = Sphere {
        center: Fvector3::new(*center, *center.add(1), *center.add(2)),
        radius,
    };
    let other = Sphere {
        center: Fvector3::new(*other_center, *other_center.add(1), *other_center.add(2)),
        radius: other_radius,
    };
    sphere.contains_sphere(other) as i32
}

#[no_mangle]
pub unsafe extern "C" fn xr_fsphere_volume_raw(center: *const f32, radius: f32) -> f32 {
    if center.is_null() {
        return 0.0;
    }
    let sphere = Sphere {
        center: Fvector3::new(*center, *center.add(1), *center.add(2)),
        radius,
    };
    sphere.volume()
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::mem::size_of;

    fn close(a: f32, b: f32) -> bool {
        (a - b).abs() < 1.0e-4
    }

    #[test]
    fn layout_matches_cpp_sphere() {
        assert_eq!(size_of::<Sphere>(), 16);
    }

    #[test]
    fn ray_outside_hits_twice() {
        let sphere = Sphere {
            center: Fvector3::new(0.0, 0.0, 0.0),
            radius: 1.0,
        };
        let mut quantity = 0;
        let mut times = [0.0; 2];
        let result = sphere.intersect_range(
            Fvector3::new(-5.0, 0.0, 0.0),
            Fvector3::new(1.0, 0.0, 0.0),
            10.0,
            &mut quantity,
            &mut times,
        );
        assert_eq!(result, ErpResult::OriginOutside);
        assert_eq!(quantity, 2);
        assert!(close(times[0], 4.0));
        assert!(close(times[1], 6.0));
    }

    #[test]
    fn ray_inside_hits_once() {
        let sphere = Sphere {
            center: Fvector3::new(0.0, 0.0, 0.0),
            radius: 1.0,
        };
        let mut quantity = 0;
        let mut times = [0.0; 2];
        let result = sphere.intersect_range(
            Fvector3::new(0.0, 0.0, 0.0),
            Fvector3::new(1.0, 0.0, 0.0),
            10.0,
            &mut quantity,
            &mut times,
        );
        assert_eq!(result, ErpResult::OriginInside);
        assert_eq!(quantity, 1);
        assert!(close(times[0], 1.0));
    }

    #[test]
    fn ray_misses() {
        let sphere = Sphere {
            center: Fvector3::new(0.0, 0.0, 0.0),
            radius: 1.0,
        };
        let mut quantity = 0;
        let mut times = [0.0; 2];
        assert_eq!(
            sphere.intersect_range(
                Fvector3::new(-5.0, 2.0, 0.0),
                Fvector3::new(1.0, 0.0, 0.0),
                10.0,
                &mut quantity,
                &mut times
            ),
            ErpResult::None
        );
    }

    #[test]
    fn full_and_distance_variants() {
        let sphere = Sphere {
            center: Fvector3::new(0.0, 0.0, 0.0),
            radius: 1.0,
        };
        let mut distance = 10.0;
        assert_eq!(
            sphere.intersect_full(
                Fvector3::new(-5.0, 0.0, 0.0),
                Fvector3::new(1.0, 0.0, 0.0),
                &mut distance
            ),
            ErpResult::OriginOutside
        );
        assert!(close(distance, 4.0));

        let mut distance = 3.0;
        assert_eq!(
            sphere.intersect_distance(
                Fvector3::new(-5.0, 0.0, 0.0),
                Fvector3::new(1.0, 0.0, 0.0),
                &mut distance
            ),
            ErpResult::None
        );
        let mut distance = 10.0;
        assert_eq!(
            sphere.intersect_distance(
                Fvector3::new(-5.0, 0.0, 0.0),
                Fvector3::new(1.0, 0.0, 0.0),
                &mut distance
            ),
            ErpResult::OriginOutside
        );
        assert!(close(distance, 4.0));
    }

    #[test]
    fn intersect2_and_bool() {
        let sphere = Sphere {
            center: Fvector3::new(0.0, 0.0, 0.0),
            radius: 1.0,
        };
        let mut range = 10.0;
        assert_eq!(
            sphere.intersect2(
                Fvector3::new(-5.0, 0.0, 0.0),
                Fvector3::new(1.0, 0.0, 0.0),
                &mut range
            ),
            ErpResult::OriginOutside
        );
        assert!(close(range, 4.0));
        assert!(sphere.intersects_ray(Fvector3::new(-5.0, 0.0, 0.0), Fvector3::new(1.0, 0.0, 0.0)));
        assert!(!sphere.intersects_ray(Fvector3::new(-5.0, 2.0, 0.0), Fvector3::new(1.0, 0.0, 0.0)));
    }

    #[test]
    fn contains_and_volume() {
        let sphere = Sphere {
            center: Fvector3::new(0.0, 0.0, 0.0),
            radius: 2.0,
        };
        let inner = Sphere {
            center: Fvector3::new(0.5, 0.0, 0.0),
            radius: 1.0,
        };
        assert!(sphere.contains_point(Fvector3::new(0.0, 0.0, 1.9)));
        assert!(!sphere.contains_point(Fvector3::new(0.0, 0.0, 2.1)));
        assert!(sphere.contains_sphere(inner));
        assert!(!inner.contains_sphere(sphere));
        assert!(close(sphere.volume(), 33.51032));
        assert!(sphere.intersects_sphere(inner));
    }
}
