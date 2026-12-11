const std = @import("std");

pub fn main(init: std.process.Init) !void {
    const io = init.io;
    const arena = init.arena.allocator();
    const args = try init.minimal.args.toSlice(arena);

    const stdout = std.Io.File.stdout();
    try stdout.writeStreamingAll(io, "hello, Zig system programming!\n");

    for (args, 0..) |arg, i| {
        var buf: [256]u8 = undefined;
        const line = try std.fmt.bufPrint(&buf, "argv[{d}] = {s}\n", .{ i, arg });
        try stdout.writeStreamingAll(io, line);
    }
}
