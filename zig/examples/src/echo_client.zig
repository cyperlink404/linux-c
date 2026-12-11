const std = @import("std");

pub fn main(init: std.process.Init) !void {
    const io = init.io;
    const arena = init.arena.allocator();
    const args = try init.minimal.args.toSlice(arena);

    const port: u16 = if (args.len > 1)
        try std.fmt.parseInt(u16, args[1], 10)
    else
        9000;
    const message = if (args.len > 2) args[2] else "hello from Zig client";

    const address = try std.Io.net.IpAddress.parse("127.0.0.1", port);
    var stream = try address.connect(io, .{ .mode = .stream });
    defer stream.close(io);

    var writer_buffer: [1024]u8 = undefined;
    var writer = stream.writer(io, &writer_buffer);
    try writer.interface.writeAll(message);
    try writer.interface.flush();

    var data: [4096]u8 = undefined;
    var iovec = [_][]u8{&data};
    const n = try stream.read(io, &iovec);

    try std.Io.File.stdout().writeStreamingAll(io, "echo: ");
    try std.Io.File.stdout().writeStreamingAll(io, data[0..n]);
    try std.Io.File.stdout().writeStreamingAll(io, "\n");
}
