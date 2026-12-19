//! Keeps the engine process at full speed while the app's window is hidden
//! (§6.3): Windows throttles the execution speed of processes it judges
//! to be in the background (EcoQoS), and macOS App Nap slows hidden apps.
//! The engine is idle between requests, so opting out for its whole life
//! costs nothing then.

/// Opts this process out of background throttling, where the system has
/// any. Failures are ignored: the engine still runs, only slower.
pub(crate) fn opt_out_of_background_throttling() {
    imp::opt_out();
}

#[cfg(windows)]
mod imp {
    use std::ffi::c_void;

    /// `PROCESS_POWER_THROTTLING_STATE`.
    #[repr(C)]
    struct PowerThrottlingState {
        version: u32,
        control_mask: u32,
        state_mask: u32,
    }

    /// `ProcessPowerThrottling` in `PROCESS_INFORMATION_CLASS`.
    const PROCESS_POWER_THROTTLING: i32 = 4;
    const PROCESS_POWER_THROTTLING_CURRENT_VERSION: u32 = 1;
    const PROCESS_POWER_THROTTLING_EXECUTION_SPEED: u32 = 0x1;

    #[link(name = "kernel32")]
    extern "system" {
        fn GetCurrentProcess() -> *mut c_void;
        fn SetProcessInformation(
            process: *mut c_void,
            class: i32,
            information: *const c_void,
            size: u32,
        ) -> i32;
    }

    pub(super) fn opt_out() {
        // Controlling execution speed with its state bit clear turns the
        // throttling off.
        let state = PowerThrottlingState {
            version: PROCESS_POWER_THROTTLING_CURRENT_VERSION,
            control_mask: PROCESS_POWER_THROTTLING_EXECUTION_SPEED,
            state_mask: 0,
        };
        // SAFETY: the pseudo-handle needs no closing, and the state outlives
        // the call, which only reads it.
        unsafe {
            SetProcessInformation(
                GetCurrentProcess(),
                PROCESS_POWER_THROTTLING,
                (&state as *const PowerThrottlingState).cast(),
                std::mem::size_of::<PowerThrottlingState>() as u32,
            );
        }
    }
}

#[cfg(target_os = "macos")]
mod imp {
    use std::ffi::{c_char, c_void};

    /// `NSActivityUserInitiatedAllowingIdleSystemSleep`: no App Nap and no
    /// timer coalescing, while the Mac may still sleep when idle.
    const ACTIVITY_OPTIONS: u64 = 0x00FF_FFFF & !(1 << 20);

    #[link(name = "Foundation", kind = "framework")]
    extern "C" {
        fn objc_getClass(name: *const c_char) -> *mut c_void;
        fn sel_registerName(name: *const c_char) -> *mut c_void;
        fn objc_msgSend();
    }

    pub(super) fn opt_out() {
        type SendId = unsafe extern "C" fn(*mut c_void, *mut c_void) -> *mut c_void;
        type SendText =
            unsafe extern "C" fn(*mut c_void, *mut c_void, *const c_char) -> *mut c_void;
        type SendActivity =
            unsafe extern "C" fn(*mut c_void, *mut c_void, u64, *mut c_void) -> *mut c_void;
        // SAFETY: each objc_msgSend is called through the signature of the
        // method it sends; the activity token is kept for the process's life
        // (never released), which is what ends the activity.
        unsafe {
            let send = objc_msgSend as *const ();
            let send_id: SendId = std::mem::transmute(send);
            let send_text: SendText = std::mem::transmute(send);
            let send_activity: SendActivity = std::mem::transmute(send);
            let process_info_class = objc_getClass(c"NSProcessInfo".as_ptr());
            let string_class = objc_getClass(c"NSString".as_ptr());
            if process_info_class.is_null() || string_class.is_null() {
                return;
            }
            let process_info = send_id(
                process_info_class,
                sel_registerName(c"processInfo".as_ptr()),
            );
            let reason = send_text(
                string_class,
                sel_registerName(c"stringWithUTF8String:".as_ptr()),
                c"MAGPIE analysis".as_ptr(),
            );
            if process_info.is_null() || reason.is_null() {
                return;
            }
            let token = send_activity(
                process_info,
                sel_registerName(c"beginActivityWithOptions:reason:".as_ptr()),
                ACTIVITY_OPTIONS,
                reason,
            );
            // Retain it, so the autorelease pool this thread never drains
            // can't end the activity either.
            if !token.is_null() {
                send_id(token, sel_registerName(c"retain".as_ptr()));
            }
        }
    }
}

#[cfg(not(any(windows, target_os = "macos")))]
mod imp {
    /// Linux has no background throttling to opt out of.
    pub(super) fn opt_out() {}
}
