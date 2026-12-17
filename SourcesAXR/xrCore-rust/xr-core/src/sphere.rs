use crate::math::Vector3;
pub type Vec3 = Vector3<f32>;
#[derive(Clone, Copy, Debug, Default)]
pub struct Sphere {
    pub center: Vec3,
    pub radius: f32,
}
struct Basis {
    m: usize,
    q0: Vec3,
    z: [f32; 4],
    f: [f32; 4],
    v: [Vec3; 4],
    a: [[f32; 4]; 4],
    c: [Vec3; 4],
    sqr_r: [f32; 4],
    current_c: Vec3,
    current_sqr_r: f32,
}
impl Basis {
    fn new() -> Self {
        let mut basis = Self {
            m: 0,
            q0: Vec3::default(),
            z: [0.0; 4],
            f: [0.0; 4],
            v: [Vec3::default(); 4],
            a: [[0.0; 4]; 4],
            c: [Vec3::default(); 4],
            sqr_r: [0.0; 4],
            current_c: Vec3::default(),
            current_sqr_r: -1.0,
        };
        basis.reset();
        basis
    }
    fn center(&self) -> Vec3 {
        self.current_c
    }
    fn squared_radius(&self) -> f32 {
        self.current_sqr_r
    }
    fn size(&self) -> usize {
        self.m
    }
    fn excess(&self, point: Vec3) -> f32 {
        -self.current_sqr_r + point.distance_to_sqr(self.current_c)
    }
    fn reset(&mut self) {
        self.m = 0;
        self.c[0] = Vec3::default();
        self.current_c = self.c[0];
        self.current_sqr_r = -1.0;
    }
    fn pop(&mut self) {
        if self.m > 0 {
            self.m -= 1;
        }
    }
    fn push(&mut self, point: Vec3) -> bool {
        if self.m >= 4 {
            return false;
        }
        if self.m == 0 {
            self.q0 = point;
            self.c[0] = self.q0;
            self.sqr_r[0] = 0.0;
        } else {
            let m = self.m;
            self.v[m] = point - self.q0;
            for i in 1..m {
                self.a[m][i] = self.v[i].dot(self.v[m]) * (2.0 / self.z[i]);
            }
            for i in 1..m {
                self.v[m] = self.v[m].mad(self.v[i], -self.a[m][i]);
            }
            self.z[m] = 2.0 * self.v[m].square_magnitude();
            if self.z[m] < 1e-16 * self.current_sqr_r {
                return false;
            }
            let e = -self.sqr_r[m - 1] + point.distance_to_sqr(self.c[m - 1]);
            self.f[m] = e / self.z[m];
            self.c[m] = self.c[m - 1].mad(self.v[m], self.f[m]);
            self.sqr_r[m] = self.sqr_r[m - 1] + e * self.f[m] / 2.0;
        }
        self.current_c = self.c[self.m];
        self.current_sqr_r = self.sqr_r[self.m];
        self.m += 1;
        true
    }
}
struct Node {
    point: Vec3,
    next: Option<usize>,
    prev: Option<usize>,
}
struct PointList {
    nodes: Vec<Node>,
    head: Option<usize>,
    tail: Option<usize>,
}
impl PointList {
    fn new() -> Self {
        Self {
            nodes: Vec::new(),
            head: None,
            tail: None,
        }
    }
    fn push(&mut self, point: Vec3) {
        let index = self.nodes.len();
        let prev = self.tail;
        self.nodes.push(Node {
            point,
            next: None,
            prev,
        });
        if let Some(prev) = prev {
            self.nodes[prev].next = Some(index);
        } else {
            self.head = Some(index);
        }
        self.tail = Some(index);
    }
    fn point(&self, index: usize) -> Vec3 {
        self.nodes[index].point
    }
    fn next(&self, index: usize) -> Option<usize> {
        self.nodes[index].next
    }
    fn move_to_front(&mut self, index: usize) {
        if self.head == Some(index) {
            return;
        }
        let next = self.nodes[index].next;
        let prev = self.nodes[index].prev;
        if let Some(prev) = prev {
            self.nodes[prev].next = next;
        } else {
            self.head = next;
        }
        if let Some(next) = next {
            self.nodes[next].prev = prev;
        } else {
            self.tail = prev;
        }
        let old_head = self.head;
        self.nodes[index].prev = None;
        self.nodes[index].next = old_head;
        if let Some(old_head) = old_head {
            self.nodes[old_head].prev = Some(index);
        } else {
            self.tail = Some(index);
        }
        self.head = Some(index);
    }
}
struct Miniball {
    points: PointList,
    basis: Basis,
    support_end: Option<usize>,
}
impl Miniball {
    fn new() -> Self {
        Self {
            points: PointList::new(),
            basis: Basis::new(),
            support_end: None,
        }
    }
    fn check_in(&mut self, point: Vec3) {
        self.points.push(point);
    }
    fn build(&mut self) {
        self.basis.reset();
        self.support_end = self.points.head;
        if self.points.head.is_some() {
            self.pivot_mb(None);
        }
    }
    fn move_to_front(&mut self, index: usize) {
        if self.support_end == Some(index) {
            self.support_end = self.points.next(index);
        }
        self.points.move_to_front(index);
    }
    fn mtf_mb(&mut self, end: Option<usize>) {
        self.support_end = self.points.head;
        if self.basis.size() == 4 {
            return;
        }
        let mut k = self.points.head;
        while k != end {
            let index = match k {
                Some(index) => index,
                None => break,
            };
            k = self.points.next(index);
            if self.basis.excess(self.points.point(index)) > 0.0
                && self.basis.push(self.points.point(index))
            {
                self.mtf_mb(Some(index));
                self.basis.pop();
                self.move_to_front(index);
            }
        }
    }
    fn pivot_mb(&mut self, end: Option<usize>) {
        let mut t = self.points.head.and_then(|head| self.points.next(head));
        self.mtf_mb(t);
        let mut old_sqr_r = 0.0;
        loop {
            let mut pivot = self.points.head;
            let max_e = self.max_excess(t, end, &mut pivot);
            if max_e > 0.0 {
                t = self.support_end;
                if t == pivot {
                    t = t.and_then(|index| self.points.next(index));
                }
                old_sqr_r = self.basis.squared_radius();
                if let Some(index) = pivot {
                    self.basis.push(self.points.point(index));
                }
                self.mtf_mb(self.support_end);
                self.basis.pop();
                if let Some(index) = pivot {
                    self.move_to_front(index);
                }
            }
            if max_e <= 0.0 || self.basis.squared_radius() <= old_sqr_r {
                break;
            }
        }
    }
    fn max_excess(
        &self,
        start: Option<usize>,
        end: Option<usize>,
        pivot: &mut Option<usize>,
    ) -> f32 {
        let center = self.basis.center();
        let sqr_r = self.basis.squared_radius();
        let mut max_e = 0.0;
        let mut k = start;
        while k != end {
            let index = match k {
                Some(index) => index,
                None => break,
            };
            let e = -sqr_r + self.points.point(index).distance_to_sqr(center);
            if e > max_e {
                max_e = e;
                *pivot = Some(index);
            }
            k = self.points.next(index);
        }
        max_e
    }
    fn result(&self) -> Sphere {
        if self.points.head.is_none() {
            return Sphere::default();
        }
        let radius = self.basis.squared_radius().max(0.0).sqrt();
        Sphere {
            center: self.basis.center(),
            radius,
        }
    }
}
pub fn compute(vertices: &[f32]) -> Sphere {
    let mut miniball = Miniball::new();
    for point in vertices.chunks_exact(3) {
        miniball.check_in(Vec3 {
            x: point[0],
            y: point[1],
            z: point[2],
        });
    }
    miniball.build();
    miniball.result()
}
#[no_mangle]
pub unsafe extern "C" fn xr_sphere_compute(dest: *mut f32, verts: *const f32, count: usize) {
    if dest.is_null() {
        return;
    }
    let vertices = if verts.is_null() || count == 0 {
        &[][..]
    } else {
        std::slice::from_raw_parts(verts, count.saturating_mul(3))
    };
    let sphere = compute(vertices);
    *dest = sphere.center.x;
    *dest.add(1) = sphere.center.y;
    *dest.add(2) = sphere.center.z;
    *dest.add(3) = sphere.radius;
}
#[cfg(test)]
mod tests {
    use super::*;
    fn assert_close(a: Vec3, b: Vec3) {
        assert!((a.x - b.x).abs() < 1e-4);
        assert!((a.y - b.y).abs() < 1e-4);
        assert!((a.z - b.z).abs() < 1e-4);
    }
    fn contains(sphere: Sphere, points: &[Vec3]) -> bool {
        points.iter().all(|point| {
            sphere.center.distance_to_sqr(*point) <= sphere.radius * sphere.radius + 1e-4
        })
    }
    #[test]
    fn empty_sphere_is_zero() {
        let sphere = compute(&[]);
        assert_eq!(sphere.center, Vec3::default());
        assert_eq!(sphere.radius, 0.0);
    }
    #[test]
    fn single_point_is_zero_radius() {
        let sphere = compute(&[1.0, 2.0, 3.0]);
        assert_close(
            sphere.center,
            Vec3 {
                x: 1.0,
                y: 2.0,
                z: 3.0,
            },
        );
        assert_eq!(sphere.radius, 0.0);
    }
    #[test]
    fn two_points_form_diameter() {
        let sphere = compute(&[1.0, 0.0, 0.0, 2.0, 0.0, 0.0]);
        assert_close(
            sphere.center,
            Vec3 {
                x: 1.5,
                y: 0.0,
                z: 0.0,
            },
        );
        assert!((sphere.radius - 0.5).abs() < 1e-5);
    }
    #[test]
    fn cube_points_fit_in_circumsphere() {
        let mut vertices = Vec::new();
        for x in [-1.0, 1.0] {
            for y in [-1.0, 1.0] {
                for z in [-1.0, 1.0] {
                    vertices.extend_from_slice(&[x, y, z]);
                }
            }
        }
        let sphere = compute(&vertices);
        assert_close(sphere.center, Vec3::default());
        assert!((sphere.radius - 3.0f32.sqrt()).abs() < 1e-4);
        let points: Vec<Vec3> = vertices
            .chunks_exact(3)
            .map(|point| Vec3 {
                x: point[0],
                y: point[1],
                z: point[2],
            })
            .collect();
        assert!(contains(sphere, &points));
    }
    #[test]
    fn interior_points_do_not_expand_sphere() {
        let sphere = compute(&[
            -1.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 0.1, 0.1, 0.1,
        ]);
        assert!(sphere.radius >= 0.7);
        let points = [
            Vec3 {
                x: -1.0,
                y: 0.0,
                z: 0.0,
            },
            Vec3 {
                x: 1.0,
                y: 0.0,
                z: 0.0,
            },
            Vec3 {
                x: 0.0,
                y: 1.0,
                z: 0.0,
            },
            Vec3 {
                x: 0.0,
                y: 0.0,
                z: 1.0,
            },
            Vec3 {
                x: 0.1,
                y: 0.1,
                z: 0.1,
            },
        ];
        assert!(contains(sphere, &points));
    }
}
