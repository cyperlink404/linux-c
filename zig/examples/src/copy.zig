const std = @import("std");

pub fn main(init: std.process.Init) !void {
    const io = init.io;
    const arena = init.arena.allocator();
    const args = try init.minimal.args.toSlice(arena);

    if (args.len != 3) {
        std.debug.print("usage: {s} SRC DST\n", .{args[0]});
        return error.InvalidArgs;
    }

    const cwd = std.Io.Dir.cwd();
    var src = try cwd.openFile(io, args[1], .{});
    defer src.close(io);

    var dst = try cwd.createFile(io, args[2], .{});
    defer dst.close(io);

    var reader_buffer: [64 * 1024]u8 = undefined;
    var reader = src.reader(io, &reader_buffer);
    var buffer: [64 * 1024]u8 = undefined;

    while (true) {
        const n = try reader.interface.readSliceShort(&buffer);
        if (n == 0)
            break;
        try dst.writeStreamingAll(io, buffer[0..n]);
    }
}
