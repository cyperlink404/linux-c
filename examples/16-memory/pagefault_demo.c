#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>

static void print_faults(const char *label, const struct rusage *before,
                         const struct rusage *after)
{
    printf("%s: minor=%ld major=%ld\n", label,
           after->ru_minflt - before->ru_minflt,
           after->ru_majflt - before->ru_majflt);
}

int main(void)
{
    const size_t len = 64UL << 20;      /* 64 MiB */
    size_t page = (size_t)sysconf(_SC_PAGESIZE);

    char *p = mmap(NULL, len, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) {
        perror("mmap");
        return EXIT_FAILURE;
    }

    struct rusage before, after;
    if (getrusage(RUSAGE_SELF, &before) == -1) {
        perror("getrusage");
        return EXIT_FAILURE;
    }

    for (size_t i = 0; i < len; i += page)
        p[i] = 1;

    if (getrusage(RUSAGE_SELF, &after) == -1) {
        perror("getrusage");
        return EXIT_FAILURE;
    }
    print_faults("first touch", &before, &after);

    if (getrusage(RUSAGE_SELF, &before) == -1) {
        perror("getrusage");
        return EXIT_FAILURE;
    }

    if (madvise(p, len, MADV_DONTNEED) == -1) {
        perror("madvise DONTNEED");
    }

    for (size_t i = 0; i < len; i += page)
        p[i] = 2;

    if (getrusage(RUSAGE_SELF, &after) == -1) {
        perror("getrusage");
        return EXIT_FAILURE;
    }
    print_faults("after DONTNEED", &before, &after);

    if (munmap(p, len) == -1) {
        perror("munmap");
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
