#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CAP 8
#define NPRODUCERS 2
#define NITEMS 20
#define TOTAL (NPRODUCERS * NITEMS)

static int queue[CAP];
static int head, tail, count;
static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t not_empty = PTHREAD_COND_INITIALIZER;
static pthread_cond_t not_full = PTHREAD_COND_INITIALIZER;

static void push(int v)
{
    pthread_mutex_lock(&m);
    while (count == CAP)
        pthread_cond_wait(&not_full, &m);

    queue[tail] = v;
    tail = (tail + 1) % CAP;
    count++;

    pthread_cond_signal(&not_empty);
    pthread_mutex_unlock(&m);
}

static int pop(void)
{
    pthread_mutex_lock(&m);
    while (count == 0)
        pthread_cond_wait(&not_empty, &m);

    int v = queue[head];
    head = (head + 1) % CAP;
    count--;

    pthread_cond_signal(&not_full);
    pthread_mutex_unlock(&m);
    return v;
}

struct producer_arg {
    int id;
};

static void *producer(void *arg)
{
    struct producer_arg *p = arg;

    for (int i = 0; i < NITEMS; i++)
        push(p->id * 1000 + i);
    return NULL;
}

static void *consumer(void *arg)
{
    long *sum = arg;

    for (int i = 0; i < TOTAL; i++) {
        int v = pop();
        *sum += v;
    }
    return NULL;
}

int main(void)
{
    pthread_t prods[NPRODUCERS];
    struct producer_arg args[NPRODUCERS];
    pthread_t cons;
    long sum = 0;

    for (int i = 0; i < NPRODUCERS; i++) {
        args[i].id = i;
        int err = pthread_create(&prods[i], NULL, producer, &args[i]);
        if (err != 0) {
            fprintf(stderr, "pthread_create producer: %s\n", strerror(err));
            return EXIT_FAILURE;
        }
    }

    int err = pthread_create(&cons, NULL, consumer, &sum);
    if (err != 0) {
        fprintf(stderr, "pthread_create consumer: %s\n", strerror(err));
        return EXIT_FAILURE;
    }

    for (int i = 0; i < NPRODUCERS; i++)
        pthread_join(prods[i], NULL);
    pthread_join(cons, NULL);

    long expected = 0;
    for (int id = 0; id < NPRODUCERS; id++)
        for (int i = 0; i < NITEMS; i++)
            expected += id * 1000 + i;

    printf("consumed %d items, sum=%ld, expected=%ld\n",
           TOTAL, sum, expected);
    return sum == expected ? EXIT_SUCCESS : EXIT_FAILURE;
}
