#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Random32 {
    seed: u32,
}

impl Random32 {
    pub fn new(seed: u32) -> Self {
        Self { seed }
    }

    pub fn seed(&self) -> u32 {
        self.seed
    }

    pub fn set_seed(&mut self, seed: u32) {
        self.seed = seed;
    }

    pub fn random(&mut self, range: u32) -> u32 {
        self.seed = 0x0808_8405u32.wrapping_mul(self.seed).wrapping_add(1);
        ((self.seed as u64 * range as u64) >> 32) as u32
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn matches_original_sequence() {
        let mut rng = Random32::new(1);
        assert_eq!(rng.random(256), 8);
        assert_eq!(rng.random(256), 220);
        assert_eq!(rng.random(256), 51);
        assert_eq!(rng.random(256), 69);
        assert_eq!(rng.random(256), 171);
    }

    #[test]
    fn full_range_uses_high_word() {
        let mut rng = Random32::new(0x1234_5678);
        let value = rng.random(0xffff_ffff);
        assert_eq!(value >> 24, rng.seed() >> 24);
    }
}
