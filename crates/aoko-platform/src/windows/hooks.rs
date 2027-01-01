//! The dedicated input-hook thread: both low-level hooks and a real `GetMessageW` pump.
//!
//! Ground truth is `Aoko/Core/InputHooks.cs` `Install`: `SetWindowsHookExW(WH_KEYBOARD_LL)` and
//! `SetWindowsHookExW(WH_MOUSE_LL)` with the host module handle, called from the WPF UI thread.
//! A low-level hook is delivered by the OS *as a message to the thread that installed it*, so
//! that thread has to pump or the hook never fires. The managed host got its pump for free: the
//! WPF dispatcher ran `GetMessage`/`DispatchMessage` on that same thread (`App.xaml.cs`), which
//! is why the hooks kept working while the Aoko window was minimised — a minimised window still
//! pumps.
//!
//! This port cannot borrow that pump. The shell is a Tauri WebView host, whose Windows backend
//! runs its own message loop and may block it on a modal step or a long frame, and `install_hooks`
//! is called from a worker ([`crate::runtime`]'s surfaces build), not the UI thread at all. A hook
//! whose thread is not pumping is a hook that delivers nothing, silently: keybinds stop toggling,
//! held buttons read as released, and the action keys never send. So the hooks own a thread of
//! their own — the smallest possible one, which installs both hooks, reports the result, and then
//! does nothing but `GetMessageW`/`DispatchMessageW` until it is told to stop.
//!
//! The lifetime is a process-global slot ([`HOOKS`]), exactly as it was when the hooks were
//! installed inline: [`install_hooks`] is idempotent, [`uninstall_hooks`] is safe on an empty
//! slot, and concurrent callers serialise on the mutex instead of leaking the losing handle.
//!
//! Stopping is `PostThreadMessageW(WM_QUIT)`, the documented way to end another thread's message
//! loop. `GetMessageW` returns `0` for it, so the pump exits, the guard drops, and
//! `UnhookWindowsHookEx` runs on the thread that installed the hooks — which is where Windows
//! expects it.

use std::sync::Mutex;
use std::thread::JoinHandle;

use windows::Win32::Foundation::{LPARAM, WPARAM};
use windows::Win32::System::Threading::GetCurrentThreadId;
use windows::Win32::UI::WindowsAndMessaging::{
    DispatchMessageW, GetMessageW, PostThreadMessageW, TranslateMessage, MSG, WM_QUIT,
};

use crate::error::PlatformError;

use super::input::HookGuard;

/// The process-global hook thread, `None` when no hooks are installed.
///
/// Same shape as the slot it replaces: one owner, an idempotent install, and an uninstall that
/// takes the value before tearing it down so a second call cannot touch a dead thread id.
static HOOKS: Mutex<Option<HookThread>> = Mutex::new(None);

/// One running hook thread: the id its pump listens on, and the join handle that proves it
/// ended.
struct HookThread {
    /// The id `PostThreadMessageW` addresses, read on the hook thread itself.
    ///
    /// Not the main thread's, and not the caller's: thread messages are delivered to the queue
    /// of the thread named here, and a `WM_QUIT` sent anywhere else leaves the pump running with
    /// two live hooks for the life of the process.
    thread_id: u32,
    /// The pump thread, joined by [`uninstall_hooks`] so the hooks are gone when it returns.
    join: Option<JoinHandle<()>>,
}

/// Installs both low-level hooks on their own thread and starts its message pump.
///
/// Idempotent, and it does not return until the hooks are actually installed: a caller that
/// connects the bridge immediately after this can rely on a press being seen. A failed install
/// leaves the slot empty, so the next call tries again rather than reporting success for a
/// thread that already gave up.
pub fn install_hooks() -> Result<(), PlatformError> {
    // A poisoned lock still owns the thread, so recover rather than install a second pair.
    let mut installed = match HOOKS.lock() {
        Ok(slot) => slot,
        Err(poisoned) => poisoned.into_inner(),
    };
    if installed.is_some() {
        return Ok(());
    }

    let (ready, report) = std::sync::mpsc::channel::<Result<u32, PlatformError>>();
    let joined = std::thread::Builder::new()
        .name("aoko-input-hooks".to_owned())
        .spawn(move || {
            let thread_id = unsafe { GetCurrentThreadId() };
            match HookGuard::install() {
                Ok(guard) => {
                    // Both hooks are live, so the observation window starts now: a flag left
                    // over from an earlier install would report a button the user is not
                    // holding, which is the direction that silently disables the clicker.
                    super::input::reset_observation_window();
                    // The answer is sent after the install, so the caller's next line cannot
                    // race it.
                    let _ = ready.send(Ok(thread_id));
                    pump();
                    // Unhooks on the installing thread, which is where Windows wants it.
                    drop(guard);
                }
                Err(error) => {
                    let _ = ready.send(Err(error));
                }
            }
        })
        .map_err(|error| PlatformError::os("spawn(aoko-input-hooks)", error.to_string()))?;

    // Nothing else can reach the slot yet, so waiting here cannot deadlock against a second
    // installer: the mutex is the serialisation point, and this thread holds it.
    match report.recv() {
        Ok(Ok(thread_id)) => {
            *installed = Some(HookThread {
                thread_id,
                join: Some(joined),
            });
            Ok(())
        }
        Ok(Err(error)) => {
            let _ = joined.join();
            Err(error)
        }
        // The thread died before it answered, which only happens if `GetCurrentThreadId`
        // itself was unwound.
        Err(error) => {
            let _ = joined.join();
            Err(PlatformError::os(
                "aoko-input-hooks",
                format!("the hook thread ended without reporting: {error}"),
            ))
        }
    }
}

/// Removes both hooks and waits for the thread that owned them.
///
/// Safe to call when nothing is installed. The `WM_QUIT` is what ends the pump: without it the
/// thread blocks in `GetMessageW` forever and this join never returns.
pub fn uninstall_hooks() {
    // A poisoned lock still holds the thread, so recover rather than leaking the hooks.
    let taken = match HOOKS.lock() {
        Ok(mut slot) => slot.take(),
        Err(poisoned) => poisoned.into_inner().take(),
    };
    let Some(mut thread) = taken else {
        return;
    };
    // SAFETY: `thread_id` came from `GetCurrentThreadId` on that same thread, and a
    // `PostThreadMessageW` for a thread that has already exited is a plain `false`, not
    // undefined behaviour.
    let _ = unsafe { PostThreadMessageW(thread.thread_id, WM_QUIT, WPARAM(0), LPARAM(0)) };
    if let Some(join) = thread.join.take() {
        let _ = join.join();
    }
}

/// Whether the process-wide hook pair is installed, and so whether the observed button flags
/// are being maintained.
///
/// Stays `pub(super)`: it is the backend's own question ([`super::input`]'s mouse probe reads
/// the hook-maintained flags only while it is true), not part of the platform's public surface.
pub(super) fn hooks_installed() -> bool {
    match HOOKS.lock() {
        Ok(slot) => slot.is_some(),
        // A poisoned lock still owns the thread, so the hooks are still delivering.
        Err(poisoned) => poisoned.into_inner().is_some(),
    }
}

/// Blocks the hook thread on the Windows message queue for the life of the install.
///
/// `GetMessageW` returns `0` for `WM_QUIT`, negative for an error; either way the loop ends and
/// the caller drops the guard. `TranslateMessage`/`DispatchMessageW` are the other half of the
/// managed dispatcher: a low-level hook's callback is supplied by `user32` inside the
/// `DispatchMessageW` call, so a loop that only called `GetMessageW` would consume the messages
/// and deliver nothing.
fn pump() {
    let mut message = MSG::default();
    loop {
        // SAFETY: `message` is a live `MSG` for the duration of the call, and a null window
        // filter is the documented "every message on this thread" form.
        let result = unsafe { GetMessageW(&mut message, None, 0, 0) };
        if result.0 <= 0 {
            return;
        }
        // SAFETY: the message came from `GetMessageW` above and has not been handled yet.
        unsafe {
            let _ = TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Serialises the tests that share the process-global hook slot, so they do not observe
    /// each other's installs.
    static HOOK_TEST_LOCK: Mutex<()> = Mutex::new(());

    #[test]
    fn uninstalling_twice_is_idempotent_and_never_underflows() {
        let _serialised = HOOK_TEST_LOCK.lock().ok();
        uninstall_hooks();
        uninstall_hooks();
        assert!(!hooks_installed());
    }

    /// The round trip: install brings the pump thread up, and uninstall joins it.
    ///
    /// This is the property the port needs and the inline install never had — a hook pair with
    /// a live pump while the caller's own thread does something else. It runs under Wine in the
    /// gate, which reports `SetWindowsHookExW` failing rather than hanging, so a machine that
    /// refuses global hooks fails here with the OS error instead of a timeout.
    #[test]
    fn the_hook_pump_runs_on_its_own_thread_and_stops_on_uninstall() {
        let _serialised = HOOK_TEST_LOCK.lock().ok();
        install_hooks().expect("the hook thread starts and installs both hooks");
        assert!(hooks_installed(), "the slot owns the running thread");

        let caller = std::thread::current().id();
        let hook_thread = {
            let slot = HOOKS.lock().expect("slot");
            let thread = slot.as_ref().expect("installed");
            assert_ne!(
                thread.thread_id,
                unsafe { GetCurrentThreadId() },
                "the hooks must not be installed on the caller's thread"
            );
            thread.thread_id
        };
        assert!(hook_thread != 0);

        // The pump is still alive a moment later: a thread that exited after installing would
        // have left the hooks registered but delivering nothing.
        std::thread::sleep(std::time::Duration::from_millis(50));
        assert!(hooks_installed());

        uninstall_hooks();
        assert!(!hooks_installed(), "the slot is empty again");
        assert_eq!(caller, std::thread::current().id());
    }

    #[test]
    fn concurrent_installs_never_leave_more_than_one_pair() {
        let _serialised = HOOK_TEST_LOCK.lock().ok();
        let barrier = std::sync::Arc::new(std::sync::Barrier::new(4));
        let workers: Vec<_> = (0..4)
            .map(|_| {
                let barrier = std::sync::Arc::clone(&barrier);
                std::thread::spawn(move || {
                    barrier.wait();
                    install_hooks().is_ok()
                })
            })
            .collect();

        let installed: Vec<bool> = workers
            .into_iter()
            .map(|worker| worker.join().unwrap_or(false))
            .collect();

        // One slot, so at most one thread can be owned however many callers raced; the losers
        // either saw it filled or failed outright.
        let count = match HOOKS.lock() {
            Ok(slot) => usize::from(slot.is_some()),
            Err(poisoned) => usize::from(poisoned.into_inner().is_some()),
        };
        assert!(count <= 1, "{count} hook threads owned");
        if installed.iter().all(|ok| *ok) {
            assert_eq!(count, 1, "a successful install must be owned");
        }

        uninstall_hooks();
        assert!(!hooks_installed());
    }
}
