#[cfg(windows)]
pub mod mspace;

#[cfg(windows)]
pub mod xr_memory;
#[cfg(windows)]
pub use xr_memory::*;

#[cfg(not(windows))]
mod portable;
#[cfg(not(windows))]
pub use portable::*;
