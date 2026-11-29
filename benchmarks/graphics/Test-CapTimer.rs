// Build for Windows with rustc -O --crate-name cap_timer. This isolated process
// replays the current present deadline rule and never opens a GPU device.
use std::ffi::c_void;
use std::io;
use std::ptr::{null, null_mut};
use std::time::{Duration, Instant};

type Handle = *mut c_void;

#[link(name = "kernel32")]
unsafe extern "system" {
    fn GetCurrentProcess() -> Handle;
    fn SetProcessInformation(process: Handle, class: i32, info: *const c_void, length: u32) -> i32;
    fn CreateWaitableTimerExW(attributes: *const c_void, name: *const u16, flags: u32, access: u32) -> Handle;
    fn SetWaitableTimer(timer: Handle, due: *const i64, period: i32, routine: *const c_void, arg: *const c_void, resume: i32) -> i32;
    fn WaitForSingleObject(object: Handle, timeout: u32) -> u32;
    fn CloseHandle(object: Handle) -> i32;
}
#[link(name = "winmm")]
unsafe extern "system" {
    fn timeBeginPeriod(ms: u32) -> u32;
    fn timeEndPeriod(ms: u32) -> u32;
}

fn wait_high_resolution(timer: Handle, duration: Duration) {
    let relative = -(duration.as_nanos().div_ceil(100).max(1) as i64);
    unsafe {
        assert_ne!(SetWaitableTimer(timer, &relative, 0, null(), null(), 0), 0, "{}", io::Error::last_os_error());
        assert_eq!(WaitForSingleObject(timer, u32::MAX), 0);
    }
}

fn run(block: usize, high: bool, workload: &str, preparation: &[u64], timer: Handle) {
    let period = Duration::from_nanos(33_333_333);
    let mode = if high { "high_resolution" } else { "rust_sleep" };
    let mut before = Instant::now();
    let mut turn = before + period;
    let mut rows = Vec::new();
    for i in 0..52 {
        std::thread::sleep(Duration::from_millis(preparation[i % preparation.len()]));
        let now = Instant::now();
        let wait = turn.saturating_duration_since(now);
        let deadline = if !wait.is_zero() {
            if high { wait_high_resolution(timer, wait); } else { std::thread::sleep(wait); }
            turn
        } else {
            now
        };
        let finished = Instant::now();
        let wake_us = finished.saturating_duration_since(deadline).as_micros();
        let interval_us = finished.duration_since(before).as_micros();
        turn = deadline + period;
        before = finished;
        if i >= 4 {
            rows.push((i, wait.as_micros(), wake_us, interval_us));
        }
    }
    for (frame, requested, overshoot, interval) in rows {
        println!("{block},{mode},{workload},{frame},{requested},{overshoot},{interval}");
    }
}

fn main() {
    // The same process-local timer request and hidden-window behavior as use_console_timers().
    let power_policy = [1u32, 4, 0];
    unsafe {
        assert_ne!(SetProcessInformation(GetCurrentProcess(), 4, power_policy.as_ptr().cast(), 12), 0, "{}", io::Error::last_os_error());
        assert_eq!(timeBeginPeriod(1), 0);
    }
    // CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, with SYNCHRONIZE | TIMER_MODIFY_STATE.
    let timer = unsafe { CreateWaitableTimerExW(null(), null(), 2, 0x0010_0002) };
    assert_ne!(timer, null_mut(), "{}", io::Error::last_os_error());
    println!("block,mode,workload,frame,requested_us,wake_error_us,frame_interval_us");
    for (block, high) in [false, true, true, false].into_iter().enumerate() {
        run(block, high, "steady", &[18], timer);
        run(block, high, "variable", &[22, 38, 18, 64, 16, 103, 21, 27], timer);
    }
    unsafe {
        assert_ne!(CloseHandle(timer), 0);
        assert_eq!(timeEndPeriod(1), 0);
    }
}
