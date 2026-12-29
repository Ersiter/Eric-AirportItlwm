const Overlap = extern struct {
    end_us: i64,
    usable: u64,
};

export fn itl_awdl_overlap(start: i64, end: i64, reference: i64, period: i64) Overlap {
    if (period <= 0 or start >= end) return .{ .end_us = end, .usable = 0 };

    // The peer reference may be ahead of the local slot.
    const phase = @mod(start -% reference, period);
    const next = start +% (period - phase);
    const stop = if (next <= start) end else @min(next, end);
    return .{ .end_us = stop, .usable = @intFromBool(stop -% start >= 8 * 1024) };
}
