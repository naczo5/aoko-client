//! Cross-thread primitives: cancellation.
//!
//! [`CancelToken`] is an injected seam so callers do not depend on a wall clock
//! or an executor.

mod cancel;

pub use cancel::CancelToken;
