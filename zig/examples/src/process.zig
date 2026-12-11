const std = @import("std");

pub fn main(init: std.process.Init) !void {
    const io = init.io;
    const arena = init.arena.allocator();
    const args = try init.minimal.args.toSlice(arena);

    const default_argv = [_][]const u8{ "ls", "-l", "/" };
    var argv_list: std.ArrayList([]const u8) = .empty;
    defer argv_list.deinit(arena);

    if (args.len > 1) {
        for (args[1..]) |arg|
            try argv_list.append(arena, arg);
    } else {
        try argv_list.appendSlice(arena, &default_argv);
    }

    var child = try std.process.spawn(io, .{
        .argv = argv_list.items,
        .stdin = .inherit,
        .stdout = .inherit,
        .stderr = .inherit,
    });

    const term = try child.wait(io);
    switch (term) {
        .exited => |code| std.debug.print("child exited with code {d}\n", .{code}),
        .signal => |sig| std.debug.print("child killed by {t}\n", .{sig}),
        .stopped => |sig| std.debug.print("child stopped by {t}\n", .{sig}),
        .unknown => |code| std.debug.print("child ended with status {d}\n", .{code}),
    }
}
