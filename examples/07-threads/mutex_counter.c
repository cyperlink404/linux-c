#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NTHREADS 4
#define INCS 1000000L

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static long counter = 0;
static int use_mutex = 1;

static void *worker(void *arg)
{
    (void)arg;

    for (long i = 0; i < INCS; i++) {
        if (use_mutex)
            pthread_mutex_lock(&lock);
        counter++;              /* 非原子操作，需锁保护 */
        if (use_mutex)
            pthread_mutex_unlock(&lock);
    }
    return NULL;
}

int main(int argc, char *argv[])
{
    if (argc > 1 && strcmp(argv[1], "--race") == 0)
        use_mutex = 0;

    pthread_t tids[NTHREADS];
    for (int i = 0; i < NTHREADS; i++) {
        int err = pthread_create(&tids[i], NULL, worker, NULL);
        if (err != 0) {
            fprintf(stderr, "pthread_create: %s\n", strerror(err));
            return EXIT_FAILURE;
        }
    }

    for (int i = 0; i < NTHREADS; i++) {
        int err = pthread_join(tids[i], NULL);
        if (err != 0) {
            fprintf(stderr, "pthread_join: %s\n", strerror(err));
            return EXIT_FAILURE;
        }
    }

    long expected = NTHREADS * INCS;
    printf("counter  = %ld\n", counter);
    printf("expected = %ld\n", expected);
    printf("lock     = %s\n", use_mutex ? "yes" : "no (data race!)");

    return counter == expected ? EXIT_SUCCESS : EXIT_FAILURE;
}
