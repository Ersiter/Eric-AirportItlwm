#![no_std]

#[repr(C)]
pub struct Overlap {
    end_us: i64,
    usable: u64,
}

#[no_mangle]
pub extern "C" fn itl_awdl_overlap(start: i64, end: i64, reference: i64, period: i64) -> Overlap {
    if period <= 0 || start >= end {
        return Overlap { end_us: end, usable: 0 };
    }

    // The peer reference may be ahead of the local slot.
    let phase = start.wrapping_sub(reference).rem_euclid(period);
    let next = start.wrapping_add(period - phase);
    let stop = if next <= start { end } else { next.min(end) };
    Overlap { end_us: stop, usable: u64::from(stop.wrapping_sub(start) >= 8 * 1024) }
}
