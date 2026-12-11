const std = @import("std");

pub fn main(init: std.process.Init) !void {
    const io = init.io;
    const arena = init.arena.allocator();
    const args = try init.minimal.args.toSlice(arena);

    const path = if (args.len > 1) args[1] else ".";

    var file = try std.Io.Dir.cwd().openFile(io, path, .{});
    defer file.close(io);

    const st = try file.stat(io);

    var buf: [512]u8 = undefined;
    const line = try std.fmt.bufPrint(&buf, "{s}: size={d} kind={s} nlink={d} mode=0{o}\n", .{
        path,
        st.size,
        @tagName(st.kind),
        st.nlink,
        st.permissions.toMode(),
    });
    try std.Io.File.stdout().writeStreamingAll(io, line);
}
