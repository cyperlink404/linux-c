const std = @import("std");

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});

    const static_module = b.createModule(.{
        .root_source_file = b.path("src/cfs.zig"),
        .target = target,
        .optimize = optimize,
        .link_libc = true,
    });
    const static_lib = b.addLibrary(.{
        .name = "cfs",
        .linkage = .static,
        .root_module = static_module,
    });
    b.installArtifact(static_lib);

    const shared_module = b.createModule(.{
        .root_source_file = b.path("src/cfs.zig"),
        .target = target,
        .optimize = optimize,
        .link_libc = true,
    });
    const shared_lib = b.addLibrary(.{
        .name = "cfs",
        .linkage = .dynamic,
        .root_module = shared_module,
    });
    b.installArtifact(shared_lib);

    b.installFile("include/cfs.h", "include/cfs.h");
}
