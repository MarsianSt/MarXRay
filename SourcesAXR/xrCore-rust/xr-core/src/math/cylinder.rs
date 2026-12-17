use super::vector::Fvector3;

pub const CYL_CAP: i32 = 0;
pub const CYL_WALL: i32 = 1;
pub const CYL_NONE: i32 = 2;

pub const RP_NONE: i32 = 0;
pub const RP_ORIGIN_INSIDE: i32 = 1;
pub const RP_ORIGIN_OUTSIDE: i32 = 2;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Cylinder {
    pub center: Fvector3,
    pub direction: Fvector3,
    pub height: f32,
    pub radius: f32,
}

pub type Fcylinder = Cylinder;

fn orthonormal_basis(direction: Fvector3) -> (Fvector3, Fvector3) {
    let up;
    if direction.x.abs() >= direction.y.abs() {
        let inv_length = 1.0 / (direction.x * direction.x + direction.z * direction.z).sqrt();
        up = Fvector3::new(-direction.z * inv_length, 0.0, direction.x * inv_length);
    } else {
        let inv_length = 1.0 / (direction.y * direction.y + direction.z * direction.z).sqrt();
        up = Fvector3::new(0.0, direction.z * inv_length, -direction.y * inv_length);
    }
    let right = up.cross(direction);
    (up, right)
}

impl Cylinder {
    pub fn intersect(
        self,
        start: Fvector3,
        direction: Fvector3,
        t: &mut [f32; 2],
        code: &mut [i32; 2],
    ) -> i32 {
        let epsilon = 1.0e-12f32;
        let (up, right) = orthonormal_basis(self.direction);
        let axis = self.direction;
        let mut local_direction =
            Fvector3::new(up.dot(direction), right.dot(direction), axis.dot(direction));
        let direction_length = local_direction.magnitude();
        let inv_direction_length = 1.0 / direction_length;
        local_direction = local_direction * inv_direction_length;
        let local_start = start - self.center;
        let point = Fvector3::new(
            up.dot(local_start),
            right.dot(local_start),
            axis.dot(local_start),
        );
        let half_height = 0.5 * self.height;
        let radius_sqr = self.radius * self.radius;

        if local_direction.z.abs() >= 1.0 - epsilon {
            if point.x * point.x + point.y * point.y <= radius_sqr {
                let scale = inv_direction_length / local_direction.z;
                t[0] = (half_height - point.z) * scale;
                t[1] = (-half_height - point.z) * scale;
                code[0] = CYL_CAP;
                code[1] = CYL_CAP;
                return 2;
            }
            return 0;
        }

        if local_direction.z.abs() <= epsilon {
            if point.z.abs() > half_height {
                return 0;
            }
            let a = local_direction.x * local_direction.x + local_direction.y * local_direction.y;
            let b = point.x * local_direction.x + point.y * local_direction.y;
            let c = point.x * point.x + point.y * point.y - radius_sqr;
            let discriminant = b * b - a * c;
            if discriminant < 0.0 {
                return 0;
            } else if discriminant > 0.0 {
                let root = discriminant.sqrt();
                let scale = inv_direction_length / a;
                t[0] = (-b - root) * scale;
                t[1] = (-b + root) * scale;
                code[0] = CYL_WALL;
                code[1] = CYL_WALL;
                return 2;
            } else {
                t[0] = -b * inv_direction_length / a;
                code[0] = CYL_WALL;
                return 1;
            }
        }

        let mut quantity = 0;
        let inv_z = 1.0 / local_direction.z;
        let t0 = (half_height - point.z) * inv_z;
        let tx0 = point.x + t0 * local_direction.x;
        let ty0 = point.y + t0 * local_direction.y;
        if tx0 * tx0 + ty0 * ty0 <= radius_sqr {
            code[quantity] = CYL_CAP;
            t[quantity] = t0 * inv_direction_length;
            quantity += 1;
        }

        let t1 = (-half_height - point.z) * inv_z;
        let tx1 = point.x + t1 * local_direction.x;
        let ty1 = point.y + t1 * local_direction.y;
        if tx1 * tx1 + ty1 * ty1 <= radius_sqr {
            code[quantity] = CYL_CAP;
            t[quantity] = t1 * inv_direction_length;
            quantity += 1;
        }

        if quantity == 2 {
            return 2;
        }

        let a = local_direction.x * local_direction.x + local_direction.y * local_direction.y;
        let b = point.x * local_direction.x + point.y * local_direction.y;
        let c = point.x * point.x + point.y * point.y - radius_sqr;
        let discriminant = b * b - a * c;
        if discriminant < 0.0 {
            return 0;
        } else if discriminant > 0.0 {
            let root = discriminant.sqrt();
            let inv_a = 1.0 / a;
            let mut wall_t = (-b - root) * inv_a;
            if (t0 <= t1 && t0 <= wall_t && wall_t <= t1)
                || (t1 <= t0 && t1 <= wall_t && wall_t <= t0)
            {
                code[quantity] = CYL_WALL;
                t[quantity] = wall_t * inv_direction_length;
                quantity += 1;
            }

            if quantity == 2 {
                return 2;
            }

            wall_t = (-b + root) * inv_a;
            if (t0 <= t1 && t0 <= wall_t && wall_t <= t1)
                || (t1 <= t0 && t1 <= wall_t && wall_t <= t0)
            {
                code[quantity] = CYL_WALL;
                t[quantity] = wall_t * inv_direction_length;
                quantity += 1;
            }
        } else {
            let wall_t = -b / a;
            if (t0 <= t1 && t0 <= wall_t && wall_t <= t1)
                || (t1 <= t0 && t1 <= wall_t && wall_t <= t0)
            {
                code[quantity] = CYL_WALL;
                t[quantity] = wall_t * inv_direction_length;
                quantity += 1;
            }
        }

        quantity as i32
    }

    pub fn intersect_distance(
        self,
        start: Fvector3,
        direction: Fvector3,
        distance: &mut f32,
    ) -> i32 {
        let mut t = [0.0f32; 2];
        let mut code = [CYL_NONE; 2];
        let count = self.intersect(start, direction, &mut t, &mut code);
        if count == 0 {
            return RP_NONE;
        }
        let mut origin_inside = false;
        let mut result = false;
        for index in 0..count as usize {
            if t[index] < 0.0 {
                if count == 2 {
                    origin_inside = true;
                }
                continue;
            }
            if t[index] < *distance {
                *distance = t[index];
                result = true;
            }
        }
        if !result {
            RP_NONE
        } else if origin_inside {
            RP_ORIGIN_INSIDE
        } else {
            RP_ORIGIN_OUTSIDE
        }
    }
}

unsafe fn vector3_from_raw(value: *const f32) -> Fvector3 {
    let value = std::slice::from_raw_parts(value, 3);
    Fvector3::new(value[0], value[1], value[2])
}

unsafe fn write_array(value: &[f32; 2], out: *mut f32) {
    if !out.is_null() {
        std::ptr::copy_nonoverlapping(value.as_ptr(), out, 2);
    }
}

unsafe fn write_codes(value: &[i32; 2], out: *mut i32) {
    if !out.is_null() {
        std::ptr::copy_nonoverlapping(value.as_ptr(), out, 2);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_fcylinder_intersect_raw(
    center: *const f32,
    direction: *const f32,
    height: f32,
    radius: f32,
    start: *const f32,
    ray_direction: *const f32,
    t: *mut f32,
    code: *mut i32,
) -> i32 {
    if center.is_null()
        || direction.is_null()
        || start.is_null()
        || ray_direction.is_null()
        || t.is_null()
        || code.is_null()
    {
        return 0;
    }
    let cylinder = Cylinder {
        center: vector3_from_raw(center),
        direction: vector3_from_raw(direction),
        height,
        radius,
    };
    let mut values = [0.0f32; 2];
    let mut codes = [CYL_NONE; 2];
    let count = cylinder.intersect(
        vector3_from_raw(start),
        vector3_from_raw(ray_direction),
        &mut values,
        &mut codes,
    );
    write_array(&values, t);
    write_codes(&codes, code);
    count
}

#[no_mangle]
pub unsafe extern "C" fn xr_fcylinder_intersect_distance_raw(
    center: *const f32,
    direction: *const f32,
    height: f32,
    radius: f32,
    start: *const f32,
    ray_direction: *const f32,
    distance: *mut f32,
) -> i32 {
    if center.is_null()
        || direction.is_null()
        || start.is_null()
        || ray_direction.is_null()
        || distance.is_null()
    {
        return RP_NONE;
    }
    let cylinder = Cylinder {
        center: vector3_from_raw(center),
        direction: vector3_from_raw(direction),
        height,
        radius,
    };
    let mut value = *distance;
    let result = cylinder.intersect_distance(
        vector3_from_raw(start),
        vector3_from_raw(ray_direction),
        &mut value,
    );
    *distance = value;
    result
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::mem::size_of;

    fn close(a: f32, b: f32) -> bool {
        (a - b).abs() < 1.0e-4
    }

    #[test]
    fn layout_matches_cpp_cylinder() {
        assert_eq!(size_of::<Cylinder>(), 32);
    }

    #[test]
    fn axis_parallel_ray_hits_caps() {
        let cylinder = Cylinder {
            center: Fvector3::new(0.0, 0.0, 0.0),
            direction: Fvector3::new(0.0, 0.0, 1.0),
            height: 4.0,
            radius: 1.0,
        };
        let mut t = [0.0f32; 2];
        let mut code = [CYL_NONE; 2];
        let count = cylinder.intersect(
            Fvector3::new(0.0, 0.0, 10.0),
            Fvector3::new(0.0, 0.0, -1.0),
            &mut t,
            &mut code,
        );
        assert_eq!(count, 2);
        assert_eq!(code, [CYL_CAP, CYL_CAP]);
        assert!(close(t[0], 8.0));
        assert!(close(t[1], 12.0));
    }

    #[test]
    fn side_ray_hits_wall() {
        let cylinder = Cylinder {
            center: Fvector3::new(0.0, 0.0, 0.0),
            direction: Fvector3::new(0.0, 0.0, 1.0),
            height: 4.0,
            radius: 1.0,
        };
        let mut t = [0.0f32; 2];
        let mut code = [CYL_NONE; 2];
        let count = cylinder.intersect(
            Fvector3::new(-5.0, 0.0, 0.0),
            Fvector3::new(1.0, 0.0, 0.0),
            &mut t,
            &mut code,
        );
        assert_eq!(count, 2);
        assert_eq!(code, [CYL_WALL, CYL_WALL]);
        assert!(close(t[0], 4.0));
        assert!(close(t[1], 6.0));
    }

    #[test]
    fn distance_reports_origin_inside() {
        let cylinder = Cylinder {
            center: Fvector3::new(0.0, 0.0, 0.0),
            direction: Fvector3::new(0.0, 0.0, 1.0),
            height: 4.0,
            radius: 2.0,
        };
        let mut distance = 10.0;
        let result = cylinder.intersect_distance(
            Fvector3::new(0.0, 0.0, 0.0),
            Fvector3::new(1.0, 0.0, 0.0),
            &mut distance,
        );
        assert_eq!(result, RP_ORIGIN_INSIDE);
        assert!(close(distance, 2.0));
    }
}
