//! Cross-thread primitives: deferred delivery and cancellation.
//!
//! Both are injected seams ([`Scheduler`], [`CancelToken`]) so neither depends
//! on a wall clock or an executor.

mod cancel;
mod scheduler;

pub use cancel::CancelToken;
pub use scheduler::{ScheduledTask, Scheduler, TimerScheduler};
