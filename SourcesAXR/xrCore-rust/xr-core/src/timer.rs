use std::ffi::c_void;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Mutex;

#[repr(C)]
pub struct TimerState {
    pub start_time: u64,
    pub paused_time: u64,
    pub pause_accum: u64,
    pub save_clock: u64,
    pub real_ticks: u64,
    pub ticks: u64,
    pub time_factor: f32,
    pub paused: u32,
}

impl TimerState {
    pub fn init(&mut self) {
        self.start_time = 0;
        self.paused_time = 0;
        self.pause_accum = 0;
        self.save_clock = 0;
        self.real_ticks = 0;
        self.ticks = 0;
        self.time_factor = 1.0;
        self.paused = 0;
    }

    pub fn base_start(&mut self, now: u64) {
        if self.paused != 0 {
            return;
        }
        self.start_time = now.wrapping_sub(self.pause_accum);
    }

    pub fn base_elapsed_ticks(&self, now: u64) -> u64 {
        if self.paused != 0 {
            self.paused_time
        } else {
            now.wrapping_sub(self.start_time)
                .wrapping_sub(self.pause_accum)
        }
    }

    pub fn scaled_elapsed_ticks(&self, current: u64) -> u64 {
        let delta = current.wrapping_sub(self.real_ticks);
        let time = (delta as f64 * self.time_factor as f64 + 0.5) as u64;
        self.ticks.wrapping_add(time)
    }

    pub fn start(&mut self, now: u64) {
        if self.paused != 0 {
            return;
        }
        self.base_start(now);
        self.real_ticks = 0;
        self.ticks = 0;
    }

    pub fn elapsed_ticks(&self, now: u64) -> u64 {
        self.scaled_elapsed_ticks(self.base_elapsed_ticks(now))
    }

    pub fn set_time_factor(&mut self, factor: f32, now: u64) {
        let current = self.base_elapsed_ticks(now);
        self.ticks = self.scaled_elapsed_ticks(current);
        self.real_ticks = current;
        self.time_factor = factor;
    }

    pub fn pause(&mut self, pause: bool, now: u64) {
        if (self.paused != 0) == pause {
            return;
        }
        if pause {
            self.save_clock = now;
            self.paused_time = self.base_elapsed_ticks(now);
        } else {
            self.pause_accum = self
                .pause_accum
                .wrapping_add(now.wrapping_sub(self.save_clock));
        }
        self.paused = u32::from(pause);
    }
}

pub fn elapsed_ms(ticks: u64, frequency: u64) -> u32 {
    if frequency == 0 {
        return 0;
    }
    match ticks.checked_mul(1000) {
        Some(scaled) => (scaled / frequency) as u32,
        None => (ticks as u128 * 1000 / frequency as u128) as u32,
    }
}

pub fn elapsed_sec(ticks: u64, frequency: u64) -> f32 {
    if frequency == 0 {
        return 0.0;
    }
    (ticks as f64 / frequency as f64) as f32
}

pub fn stat_frame_end(accum: u64, result: f32, qpc_freq: u64) -> f32 {
    if qpc_freq == 0 {
        return result;
    }
    let time = 1000.0 * ((accum as f64 / qpc_freq as f64) as f32);
    if time > result {
        time
    } else {
        0.99 * result + 0.01 * time
    }
}

struct PauseRegistry {
    timers: Vec<usize>,
    paused: bool,
}

static PAUSE_REGISTRY: Mutex<PauseRegistry> = Mutex::new(PauseRegistry {
    timers: Vec::new(),
    paused: false,
});

static PAUSED: AtomicBool = AtomicBool::new(false);

unsafe extern "C" {
    fn xr_timer_pause_callback(timer: *mut c_void, paused: i32);
}

pub fn pause_register(timer: *mut c_void) {
    if let Ok(mut registry) = PAUSE_REGISTRY.lock() {
        let pointer = timer as usize;
        if !registry.timers.contains(&pointer) {
            registry.timers.push(pointer);
        }
    }
}

pub fn pause_unregister(timer: *mut c_void) {
    if let Ok(mut registry) = PAUSE_REGISTRY.lock() {
        let pointer = timer as usize;
        if let Some(index) = registry.timers.iter().position(|item| *item == pointer) {
            registry.timers.remove(index);
        }
    }
}

pub fn pause_paused() -> bool {
    PAUSED.load(Ordering::Relaxed)
}

pub fn pause_set(paused: bool) {
    let timers = match PAUSE_REGISTRY.lock() {
        Ok(mut registry) => {
            if registry.paused == paused {
                return;
            }
            registry.paused = paused;
            registry.timers.clone()
        }
        Err(_) => return,
    };
    for timer in timers {
        unsafe { xr_timer_pause_callback(timer as *mut c_void, i32::from(paused)) };
    }
    PAUSED.store(paused, Ordering::Relaxed);
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reports_peak_when_frame_is_slower() {
        let result = stat_frame_end(500, 10.0, 1000);
        assert!((result - 500.0).abs() < 1e-4);
    }

    #[test]
    fn smooths_when_frame_is_faster() {
        let result = stat_frame_end(0, 10.0, 1000);
        assert!((result - 9.9).abs() < 1e-4);
    }

    #[test]
    fn zero_frequency_keeps_previous_result() {
        assert_eq!(stat_frame_end(100, 7.0, 0), 7.0);
    }

    #[test]
    fn base_timer_respects_pause() {
        let mut timer = TimerState {
            start_time: 0,
            paused_time: 0,
            pause_accum: 0,
            save_clock: 0,
            real_ticks: 0,
            ticks: 0,
            time_factor: 1.0,
            paused: 0,
        };
        timer.base_start(100);
        assert_eq!(timer.base_elapsed_ticks(150), 50);
        timer.pause(true, 150);
        assert_eq!(timer.base_elapsed_ticks(900), 50);
        timer.pause(false, 900);
        assert_eq!(timer.base_elapsed_ticks(950), 100);
    }

    #[test]
    fn time_factor_scales_elapsed() {
        let mut timer = TimerState {
            start_time: 0,
            paused_time: 0,
            pause_accum: 0,
            save_clock: 0,
            real_ticks: 0,
            ticks: 0,
            time_factor: 1.0,
            paused: 0,
        };
        timer.start(10);
        timer.set_time_factor(2.0, 30);
        assert_eq!(timer.elapsed_ticks(40), 40);
    }
}
