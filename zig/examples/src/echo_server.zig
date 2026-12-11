const std = @import("std");

pub fn main(init: std.process.Init) !void {
    const io = init.io;
    const arena = init.arena.allocator();
    const args = try init.minimal.args.toSlice(arena);

    const port: u16 = if (args.len > 1)
        try std.fmt.parseInt(u16, args[1], 10)
    else
        9000;

    const address = try std.Io.net.IpAddress.parse("127.0.0.1", port);
    var server = try address.listen(io, .{ .reuse_address = true });
    defer server.deinit(io);

    var buf: [96]u8 = undefined;
    const line = try std.fmt.bufPrint(&buf, "Zig echo server listening on 127.0.0.1:{d}\n", .{port});
    try std.Io.File.stdout().writeStreamingAll(io, line);

    while (true) {
        var stream = try server.accept(io);
        defer stream.close(io);

        var writer_buffer: [4096]u8 = undefined;
        var writer = stream.writer(io, &writer_buffer);

        while (true) {
            var data: [4096]u8 = undefined;
            var iovec = [_][]u8{&data};
            const n = try stream.read(io, &iovec);
            if (n == 0)
                break;
            try writer.interface.writeAll(data[0..n]);
            try writer.interface.flush();
        }
    }
}
