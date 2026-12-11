const std = @import("std");

const allocator = std.heap.c_allocator;

const CFS_OK: c_int = 0;
const CFS_END: c_int = 1;
const CFS_ERR_INVALID_ARGUMENT: c_int = 2;
const CFS_ERR_NOT_FOUND: c_int = 3;
const CFS_ERR_ALREADY_EXISTS: c_int = 4;
const CFS_ERR_ACCESS_DENIED: c_int = 5;
const CFS_ERR_NOT_A_DIRECTORY: c_int = 6;
const CFS_ERR_IS_A_DIRECTORY: c_int = 7;
const CFS_ERR_NOT_EMPTY: c_int = 8;
const CFS_ERR_NO_SPACE: c_int = 9;
const CFS_ERR_NAME_TOO_LONG: c_int = 10;
const CFS_ERR_INVALID_PATH: c_int = 11;
const CFS_ERR_IO: c_int = 12;
const CFS_ERR_NO_MEMORY: c_int = 13;
const CFS_ERR_UNSUPPORTED: c_int = 14;

const CFS_TYPE_UNKNOWN: c_int = 0;
const CFS_TYPE_FILE: c_int = 1;
const CFS_TYPE_DIR: c_int = 2;
const CFS_TYPE_SYMLINK: c_int = 3;
const CFS_TYPE_OTHER: c_int = 4;

const CfsStat = extern struct {
    type: c_int,
    size: u64,
    mode: u32,
    mtime_ns: i64,
};

const CfsBuffer = extern struct {
    data: ?[*]u8,
    len: usize,
    cap: usize,
};

const CfsDirent = extern struct {
    name: ?[*:0]const u8,
    type: c_int,
};

const CfsDir = struct {
    dir: std.Io.Dir,
    iter: std.Io.Dir.Iterator,
    name: std.ArrayList(u8),
};

var g_threaded: std.Io.Threaded = undefined;
var g_io: std.Io = undefined;
var g_state = std.atomic.Value(u8).init(0); // 0 = uninit, 1 = initializing, 2 = ready

threadlocal var g_error: [512]u8 = @splat(0);
fn clearError() void {
    g_error[0] = 0;
}

fn setError(comptime fmt: []const u8, args: anytype) void {
    _ = std.mem.printSentinel(g_error[0..], fmt, args, 0) catch {};
}

fn errorCode(err: anyerror) c_int {
    const name = @errorName(err);

    const mappings = [_]struct { name: []const u8, code: c_int }{
        .{ .name = "FileNotFound", .code = CFS_ERR_NOT_FOUND },
        .{ .name = "PathNotFound", .code = CFS_ERR_NOT_FOUND },
        .{ .name = "AccessDenied", .code = CFS_ERR_ACCESS_DENIED },
        .{ .name = "PermissionDenied", .code = CFS_ERR_ACCESS_DENIED },
        .{ .name = "PathAlreadyExists", .code = CFS_ERR_ALREADY_EXISTS },
        .{ .name = "NotDir", .code = CFS_ERR_NOT_A_DIRECTORY },
        .{ .name = "IsDir", .code = CFS_ERR_IS_A_DIRECTORY },
        .{ .name = "DirNotEmpty", .code = CFS_ERR_NOT_EMPTY },
        .{ .name = "NoSpaceLeft", .code = CFS_ERR_NO_SPACE },
        .{ .name = "DiskQuota", .code = CFS_ERR_NO_SPACE },
        .{ .name = "NameTooLong", .code = CFS_ERR_NAME_TOO_LONG },
        .{ .name = "BadPathName", .code = CFS_ERR_INVALID_PATH },
        .{ .name = "InvalidUtf8", .code = CFS_ERR_INVALID_PATH },
        .{ .name = "OutOfMemory", .code = CFS_ERR_NO_MEMORY },
        .{ .name = "OperationUnsupported", .code = CFS_ERR_UNSUPPORTED },
        .{ .name = "Unsupported", .code = CFS_ERR_UNSUPPORTED },
    };

    for (mappings) |m| {
        if (std.mem.eql(u8, name, m.name))
            return m.code;
    }
    return CFS_ERR_IO;
}

fn fail(err: anyerror, path: []const u8) c_int {
    setError("cfs: {s}: {s}", .{ path, @errorName(err) });
    return errorCode(err);
}

fn pathFromC(path: ?[*:0]const u8) ?[]const u8 {
    const ptr = path orelse return null;
    return std.mem.span(ptr);
}

fn isAbsolute(path: []const u8) bool {
    return std.fs.path.isAbsolute(path);
}

fn kindToC(kind: std.Io.File.Kind) c_int {
    return switch (kind) {
        .file => CFS_TYPE_FILE,
        .directory => CFS_TYPE_DIR,
        .sym_link => CFS_TYPE_SYMLINK,
        else => CFS_TYPE_OTHER,
    };
}

fn modeOf(perms: std.Io.File.Permissions) u32 {
    if (comptime @hasDecl(@TypeOf(perms), "toMode"))
        return @intCast(perms.toMode());
    return 0;
}

fn mtimeOf(timestamp: std.Io.Timestamp) i64 {
    return std.math.cast(i64, timestamp.toNanoseconds()) orelse 0;
}

fn getIo() !std.Io {
    if (g_state.load(.acquire) == 2)
        return g_io;

    if (cfs_init() != CFS_OK)
        return error.NotInitialized;

    return g_io;
}

fn openRead(io: std.Io, path: []const u8) !std.Io.File {
    if (isAbsolute(path))
        return std.Io.Dir.openFileAbsolute(io, path, .{});
    return std.Io.Dir.cwd().openFile(io, path, .{});
}

fn createWrite(io: std.Io, path: []const u8, options: std.Io.Dir.CreateFileOptions) !std.Io.File {
    if (isAbsolute(path))
        return std.Io.Dir.createFileAbsolute(io, path, options);
    return std.Io.Dir.cwd().createFile(io, path, options);
}

fn statPath(io: std.Io, path: []const u8) !std.Io.File.Stat {
    return std.Io.Dir.cwd().statFile(io, path, .{});
}

fn renamePath(io: std.Io, old_path: []const u8, new_path: []const u8) !void {
    const abs_old = try std.fs.path.resolve(allocator, &.{old_path});
    defer allocator.free(abs_old);
    const abs_new = try std.fs.path.resolve(allocator, &.{new_path});
    defer allocator.free(abs_new);

    try std.Io.Dir.renameAbsolute(abs_old, abs_new, io);
}

fn deleteFileAt(io: std.Io, path: []const u8) !void {
    if (isAbsolute(path))
        return std.Io.Dir.deleteFileAbsolute(io, path);
    return std.Io.Dir.cwd().deleteFile(io, path);
}

fn deleteDirAt(io: std.Io, path: []const u8) !void {
    if (isAbsolute(path))
        return std.Io.Dir.deleteDirAbsolute(io, path);
    return std.Io.Dir.cwd().deleteDir(io, path);
}

export fn cfs_init() c_int {
    if (g_state.load(.acquire) == 2)
        return CFS_OK;

    while (true) {
        if (g_state.cmpxchgStrong(0, 1, .acquire, .monotonic) == null) {
            g_threaded = std.Io.Threaded.init(allocator, .{});
            g_io = g_threaded.io();
            g_state.store(2, .release);
            clearError();
            return CFS_OK;
        }

        if (g_state.load(.acquire) == 2)
            return CFS_OK;

        std.Thread.yield() catch {};
    }
}

export fn cfs_deinit() void {
    if (g_state.cmpxchgStrong(2, 1, .acq_rel, .monotonic) == null) {
        g_threaded.deinit();
        g_state.store(0, .release);
    }
}

export fn cfs_last_error() [*:0]const u8 {
    return @ptrCast(&g_error);
}

export fn cfs_strerror(status: c_int) [*:0]const u8 {
    return switch (status) {
        CFS_OK => "success",
        CFS_END => "end of directory",
        CFS_ERR_INVALID_ARGUMENT => "invalid argument",
        CFS_ERR_NOT_FOUND => "not found",
        CFS_ERR_ALREADY_EXISTS => "already exists",
        CFS_ERR_ACCESS_DENIED => "access denied",
        CFS_ERR_NOT_A_DIRECTORY => "not a directory",
        CFS_ERR_IS_A_DIRECTORY => "is a directory",
        CFS_ERR_NOT_EMPTY => "directory not empty",
        CFS_ERR_NO_SPACE => "no space left",
        CFS_ERR_NAME_TOO_LONG => "name too long",
        CFS_ERR_INVALID_PATH => "invalid path",
        CFS_ERR_IO => "I/O error",
        CFS_ERR_NO_MEMORY => "out of memory",
        CFS_ERR_UNSUPPORTED => "unsupported operation",
        else => "unknown error",
    };
}

export fn cfs_stat_path(path_c: ?[*:0]const u8, out: ?*CfsStat) c_int {
    clearError();
    const path = pathFromC(path_c) orelse {
        setError("cfs_stat_path: path is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };
    const result = out orelse {
        setError("cfs_stat_path: output is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };
    const io = getIo() catch |err| return fail(err, path);

    const st = statPath(io, path) catch |err| return fail(err, path);
    result.* = .{
        .type = kindToC(st.kind),
        .size = st.size,
        .mode = modeOf(st.permissions),
        .mtime_ns = mtimeOf(st.mtime),
    };
    return CFS_OK;
}

export fn cfs_exists(path_c: ?[*:0]const u8, out: ?*c_int) c_int {
    clearError();
    const path = pathFromC(path_c) orelse {
        setError("cfs_exists: path is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };
    const result = out orelse {
        setError("cfs_exists: output is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };
    const io = getIo() catch |err| return fail(err, path);

    _ = statPath(io, path) catch |err| {
        if (std.mem.eql(u8, @errorName(err), "FileNotFound")) {
            result.* = 0;
            return CFS_OK;
        }
        return fail(err, path);
    };
    result.* = 1;
    return CFS_OK;
}

export fn cfs_read_file(path_c: ?[*:0]const u8, out: ?*CfsBuffer) c_int {
    clearError();
    const path = pathFromC(path_c) orelse {
        setError("cfs_read_file: path is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };
    const result = out orelse {
        setError("cfs_read_file: output is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };
    result.* = .{ .data = null, .len = 0, .cap = 0 };

    const io = getIo() catch |err| return fail(err, path);
    var file = openRead(io, path) catch |err| return fail(err, path);
    defer file.close(io);

    const st = file.stat(io) catch |err| return fail(err, path);
    if (st.kind != .file) {
        setError("cfs_read_file: {s}: not a regular file", .{path});
        return CFS_ERR_INVALID_ARGUMENT;
    }

    const len = std.math.cast(usize, st.size) orelse {
        setError("cfs_read_file: {s}: file too large", .{path});
        return CFS_ERR_NO_SPACE;
    };
    if (len == 0)
        return CFS_OK;

    var data = allocator.alloc(u8, len) catch |err| return fail(err, path);
    errdefer allocator.free(data);

    var reader_buffer: [64 * 1024]u8 = undefined;
    var reader = file.reader(io, &reader_buffer);
    var got: usize = 0;

    while (got < len) {
        const n = reader.interface.readSliceShort(data[got..]) catch |err| return fail(err, path);
        if (n == 0)
            break;
        got += n;
    }

    if (got != len) {
        if (got == 0) {
            allocator.free(data);
            return CFS_OK;
        }
        data = allocator.realloc(data, got) catch |err| return fail(err, path);
    }

    result.* = .{
        .data = @ptrCast(data.ptr),
        .len = got,
        .cap = got,
    };
    return CFS_OK;
}

export fn cfs_write_file(path_c: ?[*:0]const u8, data_c: ?*const anyopaque, len: usize) c_int {
    clearError();
    const path = pathFromC(path_c) orelse {
        setError("cfs_write_file: path is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };
    if (len > 0 and data_c == null) {
        setError("cfs_write_file: data is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    }

    const io = getIo() catch |err| return fail(err, path);
    var file = createWrite(io, path, .{ .truncate = true }) catch |err| return fail(err, path);
    defer file.close(io);

    if (len > 0) {
        const bytes: []const u8 = @as([*]const u8, @ptrCast(data_c.?))[0..len];
        file.writeStreamingAll(io, bytes) catch |err| return fail(err, path);
    }
    return CFS_OK;
}

export fn cfs_append_file(path_c: ?[*:0]const u8, data_c: ?*const anyopaque, len: usize) c_int {
    clearError();
    const path = pathFromC(path_c) orelse {
        setError("cfs_append_file: path is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };
    if (len > 0 and data_c == null) {
        setError("cfs_append_file: data is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    }

    const io = getIo() catch |err| return fail(err, path);
    var file = createWrite(io, path, .{ .truncate = false }) catch |err| return fail(err, path);
    defer file.close(io);

    const st = file.stat(io) catch |err| return fail(err, path);
    if (st.kind != .file) {
        setError("cfs_append_file: {s}: not a regular file", .{path});
        return CFS_ERR_INVALID_ARGUMENT;
    }

    if (len > 0) {
        const bytes: []const u8 = @as([*]const u8, @ptrCast(data_c.?))[0..len];
        file.writePositionalAll(io, bytes, st.size) catch |err| return fail(err, path);
    }
    return CFS_OK;
}

export fn cfs_copy_file(src_c: ?[*:0]const u8, dst_c: ?[*:0]const u8, overwrite: c_int) c_int {
    clearError();
    const src = pathFromC(src_c) orelse {
        setError("cfs_copy_file: source is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };
    const dst = pathFromC(dst_c) orelse {
        setError("cfs_copy_file: destination is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };

    const io = getIo() catch |err| return fail(err, src);
    var input = openRead(io, src) catch |err| return fail(err, src);
    defer input.close(io);

    var output = createWrite(io, dst, .{
        .truncate = overwrite != 0,
        .exclusive = overwrite == 0,
    }) catch |err| return fail(err, dst);
    defer output.close(io);

    var reader_buffer: [64 * 1024]u8 = undefined;
    var reader = input.reader(io, &reader_buffer);
    var buffer: [64 * 1024]u8 = undefined;

    while (true) {
        const n = reader.interface.readSliceShort(&buffer) catch |err| return fail(err, src);
        if (n == 0)
            break;
        output.writeStreamingAll(io, buffer[0..n]) catch |err| return fail(err, dst);
    }

    return CFS_OK;
}

export fn cfs_rename(old_c: ?[*:0]const u8, new_c: ?[*:0]const u8) c_int {
    clearError();
    const old_path = pathFromC(old_c) orelse {
        setError("cfs_rename: old path is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };
    const new_path = pathFromC(new_c) orelse {
        setError("cfs_rename: new path is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };

    const io = getIo() catch |err| return fail(err, old_path);
    renamePath(io, old_path, new_path) catch |err| return fail(err, old_path);
    return CFS_OK;
}

export fn cfs_remove(path_c: ?[*:0]const u8) c_int {
    clearError();
    const path = pathFromC(path_c) orelse {
        setError("cfs_remove: path is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };

    const io = getIo() catch |err| return fail(err, path);
    const st = statPath(io, path) catch |err| return fail(err, path);

    if (st.kind == .directory)
        deleteDirAt(io, path) catch |err| return fail(err, path)
    else
        deleteFileAt(io, path) catch |err| return fail(err, path);

    return CFS_OK;
}

export fn cfs_remove_all(path_c: ?[*:0]const u8) c_int {
    clearError();
    const path = pathFromC(path_c) orelse {
        setError("cfs_remove_all: path is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };

    const io = getIo() catch |err| return fail(err, path);
    std.Io.Dir.cwd().deleteTree(io, path) catch |err| return fail(err, path);
    return CFS_OK;
}

export fn cfs_create_dir(path_c: ?[*:0]const u8) c_int {
    clearError();
    const path = pathFromC(path_c) orelse {
        setError("cfs_create_dir: path is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };

    const io = getIo() catch |err| return fail(err, path);
    if (isAbsolute(path))
        std.Io.Dir.createDirAbsolute(io, path, .default_dir) catch |err| return fail(err, path)
    else
        std.Io.Dir.cwd().createDir(io, path, .default_dir) catch |err| return fail(err, path);

    return CFS_OK;
}

export fn cfs_create_dirs(path_c: ?[*:0]const u8) c_int {
    clearError();
    const path = pathFromC(path_c) orelse {
        setError("cfs_create_dirs: path is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };

    const io = getIo() catch |err| return fail(err, path);
    std.Io.Dir.cwd().createDirPath(io, path) catch |err| return fail(err, path);
    return CFS_OK;
}

export fn cfs_dir_open(path_c: ?[*:0]const u8, out: ?*?*CfsDir) c_int {
    clearError();
    const path = pathFromC(path_c) orelse {
        setError("cfs_dir_open: path is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };
    const result = out orelse {
        setError("cfs_dir_open: output is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };
    result.* = null;

    const io = getIo() catch |err| return fail(err, path);
    var dir: std.Io.Dir = if (isAbsolute(path))
        std.Io.Dir.openDirAbsolute(io, path, .{ .iterate = true }) catch |err| return fail(err, path)
    else
        std.Io.Dir.cwd().openDir(io, path, .{ .iterate = true }) catch |err| return fail(err, path);

    const handle = allocator.create(CfsDir) catch |err| {
        dir.close(io);
        return fail(err, path);
    };

    handle.* = .{
        .dir = dir,
        .iter = dir.iterate(),
        .name = .empty,
    };
    result.* = @ptrCast(handle);
    return CFS_OK;
}

export fn cfs_dir_next(dir_c: ?*CfsDir, out: ?*CfsDirent) c_int {
    clearError();
    const handle = dir_c orelse {
        setError("cfs_dir_next: directory is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };
    const result = out orelse {
        setError("cfs_dir_next: output is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };

    const io = getIo() catch |err| {
        setError("cfs_dir_next: {s}", .{@errorName(err)});
        return errorCode(err);
    };

    const entry = handle.iter.next(io) catch |err| {
        setError("cfs_dir_next: {s}", .{@errorName(err)});
        return errorCode(err);
    };

    const e = entry orelse return CFS_END;

    handle.name.clearRetainingCapacity();
    handle.name.appendSlice(allocator, e.name) catch |err| {
        setError("cfs_dir_next: {s}", .{@errorName(err)});
        return errorCode(err);
    };
    handle.name.append(allocator, 0) catch |err| {
        setError("cfs_dir_next: {s}", .{@errorName(err)});
        return errorCode(err);
    };

    result.* = .{
        .name = @ptrCast(handle.name.items.ptr),
        .type = kindToC(e.kind),
    };
    return CFS_OK;
}

export fn cfs_dir_close(dir_c: ?*CfsDir) void {
    const handle = dir_c orelse return;
    const io = getIo() catch return;

    handle.name.deinit(allocator);
    handle.dir.close(io);
    allocator.destroy(handle);
}

export fn cfs_buffer_free(buffer: ?*CfsBuffer) void {
    const b = buffer orelse return;
    if (b.data) |ptr| {
        if (b.cap > 0)
            allocator.free(ptr[0..b.cap]);
    }
    b.* = .{ .data = null, .len = 0, .cap = 0 };
}

export fn cfs_path_join(a_c: ?[*:0]const u8, b_c: ?[*:0]const u8, out: ?*CfsBuffer) c_int {
    clearError();
    const a = pathFromC(a_c) orelse {
        setError("cfs_path_join: first path is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };
    const b = pathFromC(b_c) orelse {
        setError("cfs_path_join: second path is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };
    const result = out orelse {
        setError("cfs_path_join: output is null", .{});
        return CFS_ERR_INVALID_ARGUMENT;
    };
    result.* = .{ .data = null, .len = 0, .cap = 0 };

    const joined = std.fs.path.join(allocator, &.{ a, b }) catch |err| {
        setError("cfs_path_join: {s}", .{@errorName(err)});
        return errorCode(err);
    };
    defer allocator.free(joined);

    const data = allocator.alloc(u8, joined.len + 1) catch |err| {
        setError("cfs_path_join: {s}", .{@errorName(err)});
        return errorCode(err);
    };
    @memcpy(data[0..joined.len], joined);
    data[joined.len] = 0;

    result.* = .{
        .data = @ptrCast(data.ptr),
        .len = joined.len,
        .cap = data.len,
    };
    return CFS_OK;
}
