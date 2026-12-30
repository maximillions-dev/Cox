// SPDX-License-Identifier: MIT
//! Small, standalone Rust references for the Cox arithmetic workloads.
#![no_std]

use core::arch::wasm32::unreachable;
use core::panic::PanicInfo;

#[panic_handler]
fn panic(_: &PanicInfo) -> ! {
    unreachable()
}

#[unsafe(no_mangle)]
pub extern "C" fn loop_case(n: u32) -> i64 {
    let mut x = 17_i64;
    for i in 0..i64::from(n) {
        x = (x * 48_271 + i) % 2_147_483_647;
    }
    x
}

const CAPACITY: usize = 1_000_000;
static mut SCRATCH: [i64; CAPACITY] = [0; CAPACITY];

#[unsafe(no_mangle)]
pub extern "C" fn array_case(n: u32) -> i64 {
    let n = n as usize;
    assert!(n <= CAPACITY);
    // SAFETY: each benchmark process has private, unshared memory. No imports, callbacks
    // or threads can access the buffer during this call. The bound is checked.
    let a = unsafe {
        core::slice::from_raw_parts_mut((&raw mut SCRATCH).cast::<i64>(), n)
    };
    a.fill(0);
    for i in 0..n as i64 {
        a[i as usize] = (i * 17 + 3) % 1_000_003;
    }
    let mut total = 0_i64;
    for i in 0..n as i64 {
        total += a[((i * 8191) % n as i64) as usize];
    }
    total
}
