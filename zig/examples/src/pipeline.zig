const std = @import("std");

pub fn main(init: std.process.Init) !void {
    const io = init.io;

    var child = try std.process.spawn(io, .{
        .argv = &.{ "sh", "-c", "printf 'one\\ntwo\\nthree\\n'" },
        .stdout = .pipe,
    });

    var pipe = child.stdout.?;
    var reader_buffer: [1024]u8 = undefined;
    var reader = pipe.reader(io, &reader_buffer);

    var buffer: [1024]u8 = undefined;
    const stdout = std.Io.File.stdout();
    while (true) {
        const n = try reader.interface.readSliceShort(&buffer);
        if (n == 0)
            break;
        try stdout.writeStreamingAll(io, buffer[0..n]);
    }

    const term = try child.wait(io);
    std.debug.print("pipeline finished: {any}\n", .{term});
}
