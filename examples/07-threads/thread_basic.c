#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NTHREADS 4

static void *worker(void *arg)
{
    int id = (int)(intptr_t)arg;

    printf("thread %d: tid=%lu\n", id, (unsigned long)pthread_self());
    return (void *)(intptr_t)(id * 10);
}

int main(void)
{
    pthread_t tids[NTHREADS];

    for (int i = 0; i < NTHREADS; i++) {
        int err = pthread_create(&tids[i], NULL, worker, (void *)(intptr_t)i);
        if (err != 0) {
            fprintf(stderr, "pthread_create: %s\n", strerror(err));
            return EXIT_FAILURE;
        }
    }

    for (int i = 0; i < NTHREADS; i++) {
        void *ret;
        int err = pthread_join(tids[i], &ret);
        if (err != 0) {
            fprintf(stderr, "pthread_join: %s\n", strerror(err));
            return EXIT_FAILURE;
        }
        printf("joined thread %d, ret=%ld\n", i, (long)(intptr_t)ret);
    }

    return EXIT_SUCCESS;
}
