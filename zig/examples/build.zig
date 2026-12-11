const std = @import("std");

const names = [_][]const u8{
    "hello",
    "cat",
    "copy",
    "stat",
    "process",
    "pipeline",
    "signals",
    "threads",
    "echo_server",
    "echo_client",
};

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});

    for (names) |name| {
        const exe = b.addExecutable(.{
            .name = name,
            .root_module = b.createModule(.{
                .root_source_file = b.path(b.fmt("src/{s}.zig", .{name})),
                .target = target,
                .optimize = optimize,
            }),
        });
        b.installArtifact(exe);
    }
}
