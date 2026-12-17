use super::vector::Vector2;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Rect<T> {
    pub x1: T,
    pub y1: T,
    pub x2: T,
    pub y2: T,
}

pub type Frect = Rect<f32>;
pub type Drect = Rect<f64>;
pub type Irect = Rect<i32>;

impl<T> Rect<T> {
    pub const fn new(x1: T, y1: T, x2: T, y2: T) -> Self {
        Self { x1, y1, x2, y2 }
    }

    pub fn set(self, x1: T, y1: T, x2: T, y2: T) -> Self {
        Self { x1, y1, x2, y2 }
    }

    pub fn set_points(self, min: Vector2<T>, max: Vector2<T>) -> Self {
        Self {
            x1: min.x,
            y1: min.y,
            x2: max.x,
            y2: max.y,
        }
    }

    pub fn null(self) -> Self
    where
        T: Default,
    {
        Self {
            x1: T::default(),
            y1: T::default(),
            x2: T::default(),
            y2: T::default(),
        }
    }

    pub fn is_valid(self) -> bool
    where
        T: PartialOrd,
    {
        self.x2 >= self.x1 && self.y2 >= self.y1
    }

    pub fn is_empty(self) -> bool
    where
        T: PartialOrd,
    {
        !self.is_valid()
    }

    pub fn add(self, x: T, y: T) -> Self
    where
        T: Copy + std::ops::Add<Output = T>,
    {
        Self {
            x1: self.x1 + x,
            y1: self.y1 + y,
            x2: self.x2 + x,
            y2: self.y2 + y,
        }
    }

    pub fn sub(self, x: T, y: T) -> Self
    where
        T: Copy + std::ops::Sub<Output = T>,
    {
        Self {
            x1: self.x1 - x,
            y1: self.y1 - y,
            x2: self.x2 - x,
            y2: self.y2 - y,
        }
    }

    pub fn mul(self, x: T, y: T) -> Self
    where
        T: Copy + std::ops::Mul<Output = T>,
    {
        Self {
            x1: self.x1 * x,
            y1: self.y1 * y,
            x2: self.x2 * x,
            y2: self.y2 * y,
        }
    }

    pub fn div(self, x: T, y: T) -> Self
    where
        T: Copy + std::ops::Div<Output = T>,
    {
        Self {
            x1: self.x1 / x,
            y1: self.y1 / y,
            x2: self.x2 / x,
            y2: self.y2 / y,
        }
    }

    pub fn contains(self, x: T, y: T) -> bool
    where
        T: PartialOrd,
    {
        x >= self.x1 && x <= self.x2 && y >= self.y1 && y <= self.y2
    }

    pub fn contains_point(self, point: Vector2<T>) -> bool
    where
        T: PartialOrd,
    {
        self.contains(point.x, point.y)
    }

    pub fn width(self) -> T
    where
        T: Copy + std::ops::Sub<Output = T>,
    {
        self.x2 - self.x1
    }

    pub fn height(self) -> T
    where
        T: Copy + std::ops::Sub<Output = T>,
    {
        self.y2 - self.y1
    }

    pub fn intersected(self, other: Self) -> bool
    where
        T: PartialOrd,
    {
        !(self.x1 > other.x2 || self.x2 < other.x1 || self.y1 > other.y2 || self.y2 < other.y1)
    }

    pub fn intersection(self, other: Self) -> Option<Self>
    where
        T: PartialOrd + Copy,
    {
        if !self.intersected(other) {
            return None;
        }
        Some(Self {
            x1: max_value(self.x1, other.x1),
            y1: max_value(self.y1, other.y1),
            x2: min_value(self.x2, other.x2),
            y2: min_value(self.y2, other.y2),
        })
    }
}

impl Frect {
    pub fn invalidate(self) -> Self {
        Self {
            x1: f32::MAX,
            y1: f32::MAX,
            x2: f32::MIN,
            y2: f32::MIN,
        }
    }
}

impl Irect {
    pub fn invalidate(self) -> Self {
        Self {
            x1: i32::MAX,
            y1: i32::MAX,
            x2: i32::MIN,
            y2: i32::MIN,
        }
    }
}

fn min_value<T: PartialOrd>(a: T, b: T) -> T {
    if a < b {
        a
    } else {
        b
    }
}

fn max_value<T: PartialOrd>(a: T, b: T) -> T {
    if a > b {
        a
    } else {
        b
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::mem::size_of;

    #[test]
    fn layout_matches_cpp_rect() {
        assert_eq!(size_of::<Frect>(), 16);
        assert_eq!(size_of::<Irect>(), 16);
    }

    #[test]
    fn rect_contains_and_dimensions() {
        let rect = Frect::new(1.0, 2.0, 5.0, 7.0);
        assert!(rect.contains(1.0, 2.0));
        assert!(rect.contains(5.0, 7.0));
        assert!(!rect.contains(0.0, 3.0));
        assert_eq!(rect.width(), 4.0);
        assert_eq!(rect.height(), 5.0);
        assert_eq!(Irect::new(1, 2, 5, 7).width(), 4);
    }

    #[test]
    fn rect_intersection_and_invalid() {
        let a = Frect::new(0.0, 0.0, 4.0, 4.0);
        let b = Frect::new(2.0, 2.0, 6.0, 6.0);
        assert!(a.intersected(b));
        assert_eq!(a.intersection(b), Some(Frect::new(2.0, 2.0, 4.0, 4.0)));
        assert!(!a.intersected(Frect::new(5.0, 5.0, 6.0, 6.0)));
        assert!(Frect::default().invalidate().is_empty());
        assert!(Irect::default().invalidate().is_empty());
    }
}
