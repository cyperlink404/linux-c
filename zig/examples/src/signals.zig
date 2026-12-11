const std = @import("std");

var stop = std.atomic.Value(bool).init(false);

fn onSignal(sig: std.posix.SIG) callconv(.c) void {
    _ = sig;
    stop.store(true, .monotonic);
    _ = std.os.linux.write(
        std.posix.STDOUT_FILENO,
        "caught signal, stopping\n",
        24,
    );
}

pub fn main(init: std.process.Init) !void {
    const io = init.io;

    var sa = std.posix.Sigaction{
        .handler = .{ .handler = onSignal },
        .mask = std.posix.sigemptyset(),
        .flags = 0,
    };
    std.posix.sigaction(.INT, &sa, null);
    std.posix.sigaction(.TERM, &sa, null);

    var buf: [64]u8 = undefined;
    const line = try std.fmt.bufPrint(&buf, "pid {d} waiting for SIGINT/SIGTERM...\n", .{std.os.linux.getpid()});
    try std.Io.File.stdout().writeStreamingAll(io, line);

    while (!stop.load(.monotonic)) {
        _ = std.os.linux.pause();
    }

    try std.Io.File.stdout().writeStreamingAll(io, "done\n");
}
