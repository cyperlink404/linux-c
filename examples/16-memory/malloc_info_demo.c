#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);

    void *small[2000];
    for (size_t i = 0; i < 2000; i++) {
        small[i] = malloc(64);
        if (small[i] == NULL) {
            perror("malloc small");
            return EXIT_FAILURE;
        }
        memset(small[i], i & 0xff, 64);
    }

    void *medium = malloc(2UL << 20);
    void *large = malloc(32UL << 20);
    if (medium == NULL || large == NULL) {
        perror("malloc large");
        return EXIT_FAILURE;
    }

    printf("=== after allocations ===\n");
    fflush(stdout);
    malloc_stats();
    fflush(stdout);

    printf("\n=== malloc_info ===\n");
    fflush(stdout);
    if (malloc_info(0, stdout) != 0) {
        perror("malloc_info");
        return EXIT_FAILURE;
    }

    for (size_t i = 0; i < 2000; i++)
        free(small[i]);
    free(medium);
    free(large);

    printf("\n=== after free + malloc_trim ===\n");
    fflush(stdout);
    malloc_trim(0);
    malloc_stats();
    fflush(stdout);

    return EXIT_SUCCESS;
}
