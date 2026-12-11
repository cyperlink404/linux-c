#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static void print_affinity(const char *label)
{
    cpu_set_t set;
    if (sched_getaffinity(0, sizeof set, &set) == -1) {
        perror("sched_getaffinity");
        exit(EXIT_FAILURE);
    }

    printf("%s: ", label);
    for (int i = 0; i < CPU_SETSIZE; i++) {
        if (CPU_ISSET(i, &set))
            printf("%d ", i);
    }
    putchar('\n');
}

int main(void)
{
    cpu_set_t original, one;
    if (sched_getaffinity(0, sizeof original, &original) == -1) {
        perror("sched_getaffinity");
        return EXIT_FAILURE;
    }

    print_affinity("allowed CPUs");

    CPU_ZERO(&one);
    int chosen = -1;
    for (int i = 0; i < CPU_SETSIZE; i++) {
        if (CPU_ISSET(i, &original)) {
            chosen = i;
            CPU_SET(i, &one);
            break;
        }
    }

    if (chosen == -1) {
        fprintf(stderr, "no CPU available\n");
        return EXIT_FAILURE;
    }

    if (sched_setaffinity(0, sizeof one, &one) == -1) {
        perror("sched_setaffinity");
        return EXIT_FAILURE;
    }
    printf("pinned to CPU %d\n", chosen);

    if (sched_setaffinity(0, sizeof original, &original) == -1) {
        perror("restore affinity");
        return EXIT_FAILURE;
    }
    print_affinity("restored CPUs");
    return EXIT_SUCCESS;
}
