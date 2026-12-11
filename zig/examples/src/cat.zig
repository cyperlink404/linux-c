const std = @import("std");

pub fn main(init: std.process.Init) !void {
    const io = init.io;
    const arena = init.arena.allocator();
    const args = try init.minimal.args.toSlice(arena);

    if (args.len != 2) {
        std.debug.print("usage: {s} FILE\n", .{args[0]});
        return error.InvalidArgs;
    }

    var file = try std.Io.Dir.cwd().openFile(io, args[1], .{});
    defer file.close(io);

    var reader_buffer: [4096]u8 = undefined;
    var reader = file.reader(io, &reader_buffer);

    var buffer: [4096]u8 = undefined;
    const stdout = std.Io.File.stdout();
    while (true) {
        const n = try reader.interface.readSliceShort(&buffer);
        if (n == 0)
            break;
        try stdout.writeStreamingAll(io, buffer[0..n]);
    }
}
