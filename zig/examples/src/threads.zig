const std = @import("std");

const Queue = struct {
    mutex: std.Io.Mutex = .init,
    not_empty: std.Io.Condition = .init,
    not_full: std.Io.Condition = .init,
    buffer: [4]u64 = undefined,
    head: usize = 0,
    tail: usize = 0,
    count: usize = 0,
    sum: u64 = 0,
};

fn push(io: std.Io, queue: *Queue, value: u64) void {
    queue.mutex.lock(io) catch return;
    while (queue.count == queue.buffer.len) {
        queue.not_full.wait(io, &queue.mutex) catch {
            queue.mutex.unlock(io);
            return;
        };
    }

    queue.buffer[queue.tail] = value;
    queue.tail = (queue.tail + 1) % queue.buffer.len;
    queue.count += 1;
    queue.not_empty.signal(io);
    queue.mutex.unlock(io);
}

fn pop(io: std.Io, queue: *Queue) void {
    queue.mutex.lock(io) catch return;
    while (queue.count == 0) {
        queue.not_empty.wait(io, &queue.mutex) catch {
            queue.mutex.unlock(io);
            return;
        };
    }

    const value = queue.buffer[queue.head];
    queue.head = (queue.head + 1) % queue.buffer.len;
    queue.count -= 1;
    queue.sum += value;
    queue.not_full.signal(io);
    queue.mutex.unlock(io);
}

fn producer(io: std.Io, queue: *Queue) void {
    for (0..1000) |i|
        push(io, queue, i);
}

fn consumer(io: std.Io, queue: *Queue) void {
    for (0..1000) |_|
        pop(io, queue);
}

pub fn main(init: std.process.Init) !void {
    const io = init.io;
    var queue = Queue{};

    const producer_thread = try std.Thread.spawn(.{}, producer, .{ io, &queue });
    const consumer_thread = try std.Thread.spawn(.{}, consumer, .{ io, &queue });

    producer_thread.join();
    consumer_thread.join();

    var buf: [64]u8 = undefined;
    const line = try std.fmt.bufPrint(&buf, "sum={d}\n", .{queue.sum});
    try std.Io.File.stdout().writeStreamingAll(io, line);
}
