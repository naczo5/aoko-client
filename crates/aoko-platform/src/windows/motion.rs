//! Thread-local raw mouse reader for adaptive aim. The low-level hook reports
//! desktop coordinates, which games can recenter between two physical moves.
use std::mem::size_of;
use windows::core::w;
use windows::Win32::Foundation::HWND;
use windows::Win32::UI::Input::{
    GetRawInputData, GetRegisteredRawInputDevices, RegisterRawInputDevices, HRAWINPUT,
    MOUSE_MOVE_ABSOLUTE, RAWINPUT, RAWINPUTDEVICE, RAWINPUTHEADER, RAWMOUSE, RIDEV_INPUTSINK,
    RIDEV_REMOVE, RID_INPUT, RIM_TYPEMOUSE,
};
use windows::Win32::UI::WindowsAndMessaging::{
    CreateWindowExW, DestroyWindow, DispatchMessageW, PeekMessageW, HWND_MESSAGE, MSG, PM_REMOVE,
    WM_INPUT,
};

pub(super) const MOVE_TAG: u32 = 0x414f4b4f;
const DEVICE_SIZE: u32 = size_of::<RAWINPUTDEVICE>() as u32;

// Never replace another component's mouse registration.
fn registered_mouse() -> Option<Option<HWND>> {
    let mut devices = [RAWINPUTDEVICE::default(); 32];
    let mut count = devices.len() as u32;
    // SAFETY: count describes the writable array, with the size of one entry.
    let n = unsafe {
        GetRegisteredRawInputDevices(Some(devices.as_mut_ptr()), &mut count, DEVICE_SIZE)
    };
    let entries = devices.get(..n as usize)?;
    Some(
        entries
            .iter()
            .find(|d| d.usUsagePage == 1 && d.usUsage == 2)
            .map(|d| d.hwndTarget),
    )
}

struct Reader(HWND);

pub(super) fn open() -> Option<Box<dyn FnMut() -> (i32, i32)>> {
    if registered_mouse()?.is_some() {
        return None;
    }
    // SAFETY: STATIC is a system class. The message-only window has no
    // user-data pointer and is destroyed on this same thread by Reader.
    let window = unsafe {
        CreateWindowExW(
            Default::default(),
            w!("STATIC"),
            w!(""),
            Default::default(),
            0,
            0,
            0,
            0,
            HWND_MESSAGE,
            None,
            None,
            None,
        )
    }
    .ok()?;
    let reader = Reader(window);
    let device = RAWINPUTDEVICE {
        usUsagePage: 1,
        usUsage: 2,
        dwFlags: RIDEV_INPUTSINK,
        hwndTarget: window,
    };
    // SAFETY: window is live and the single registration uses the mouse usage.
    unsafe { RegisterRawInputDevices(&[device], DEVICE_SIZE) }.ok()?;
    Some(Box::new(move || reader.read()))
}

impl Reader {
    fn read(&self) -> (i32, i32) {
        let mut delta = (0_i32, 0_i32);
        let mut msg = MSG::default();
        for _ in 0..256 {
            // SAFETY: only messages for our thread's live window are removed.
            if !unsafe { PeekMessageW(&mut msg, self.0, WM_INPUT, WM_INPUT, PM_REMOVE) }.as_bool() {
                break;
            }
            let mut raw = RAWINPUT::default();
            let mut size = size_of::<RAWINPUT>() as u32;
            // SAFETY: the WM_INPUT handle remains valid until dispatch. The
            // destination is aligned and size is its full byte capacity.
            let bytes = unsafe {
                GetRawInputData(
                    HRAWINPUT(msg.lParam.0 as _),
                    RID_INPUT,
                    Some(std::ptr::addr_of_mut!(raw).cast()),
                    &mut size,
                    size_of::<RAWINPUTHEADER>() as u32,
                )
            };
            let min_size = std::mem::offset_of!(RAWINPUT, data) + size_of::<RAWMOUSE>();
            if bytes != u32::MAX
                && (bytes as usize) >= min_size
                && raw.header.dwType == RIM_TYPEMOUSE.0
            {
                // SAFETY: the size and device type identify the mouse union member.
                let mouse = unsafe { raw.data.mouse };
                if !raw.header.hDevice.is_invalid() && physical_relative(&mouse) {
                    delta.0 = delta.0.saturating_add(mouse.lLastX);
                    delta.1 = delta.1.saturating_add(mouse.lLastY);
                }
            }
            // SAFETY: dispatch the original message for default raw input cleanup.
            unsafe { DispatchMessageW(&msg) };
        }
        delta
    }
}

impl Drop for Reader {
    fn drop(&mut self) {
        if registered_mouse() == Some(Some(self.0)) {
            let remove = RAWINPUTDEVICE {
                usUsagePage: 1,
                usUsage: 2,
                dwFlags: RIDEV_REMOVE,
                hwndTarget: HWND::default(),
            };
            // SAFETY: removal requires a null target and the same usage.
            let _ = unsafe { RegisterRawInputDevices(&[remove], DEVICE_SIZE) };
        }
        // SAFETY: Reader owns the window and cannot move to another thread.
        let _ = unsafe { DestroyWindow(self.0) };
    }
}

fn physical_relative(mouse: &windows::Win32::UI::Input::RAWMOUSE) -> bool {
    mouse.usFlags.0 & MOUSE_MOVE_ABSOLUTE.0 == 0 && mouse.ulExtraInformation != MOVE_TAG
}

#[cfg(test)]
mod tests {
    use super::*;
    use windows::Win32::UI::Input::RAWMOUSE;

    #[test]
    fn injected_and_absolute_moves_are_not_training_data() {
        let mouse = RAWMOUSE {
            lLastX: 9,
            ..Default::default()
        };
        assert!(physical_relative(&mouse));
        assert!(!physical_relative(&RAWMOUSE {
            ulExtraInformation: MOVE_TAG,
            ..mouse
        }));
        assert!(!physical_relative(&RAWMOUSE {
            usFlags: MOUSE_MOVE_ABSOLUTE,
            ..mouse
        }));
    }

    #[test]
    fn raw_mouse_reader_opens_and_releases_the_registration() {
        let mut reader = open().expect("raw mouse reader should register cleanly");
        assert_eq!(reader(), (0, 0));
        assert!(registered_mouse().and_then(|hwnd| hwnd).is_some());
        drop(reader);
        assert_eq!(registered_mouse(), Some(None));
    }
}
