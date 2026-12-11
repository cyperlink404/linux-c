#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <semaphore.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

struct shared {
    int value;
    char text[64];
};

static void die(const char *what)
{
    perror(what);
    exit(EXIT_FAILURE);
}

static void sem_wait_retry(sem_t *sem)
{
    while (sem_wait(sem) == -1) {
        if (errno != EINTR)
            die("sem_wait");
    }
}

int main(void)
{
    char shm_name[64], ready_name[64], done_name[64];
    snprintf(shm_name, sizeof shm_name, "/lcs_shm_%d", (int)getpid());
    snprintf(ready_name, sizeof ready_name, "/lcs_ready_%d", (int)getpid());
    snprintf(done_name, sizeof done_name, "/lcs_done_%d", (int)getpid());

    int fd = shm_open(shm_name, O_CREAT | O_RDWR | O_EXCL, 0600);
    if (fd == -1)
        die("shm_open");
    if (ftruncate(fd, sizeof(struct shared)) == -1)
        die("ftruncate");

    struct shared *sh = mmap(NULL, sizeof *sh,
                             PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (sh == MAP_FAILED)
        die("mmap");
    close(fd);

    sem_t *ready = sem_open(ready_name, O_CREAT | O_EXCL, 0600, 0);
    if (ready == SEM_FAILED)
        die("sem_open ready");
    sem_t *done = sem_open(done_name, O_CREAT | O_EXCL, 0600, 0);
    if (done == SEM_FAILED)
        die("sem_open done");

    pid_t pid = fork();
    if (pid == -1)
        die("fork");

    if (pid == 0) {
        sem_wait_retry(ready);
        printf("child read: value=%d text=\"%s\"\n", sh->value, sh->text);
        fflush(stdout);
        if (sem_post(done) == -1)
            die("sem_post done");

        munmap(sh, sizeof *sh);
        sem_close(ready);
        sem_close(done);
        _exit(EXIT_SUCCESS);
    }

    sh->value = 42;
    snprintf(sh->text, sizeof sh->text, "hello from parent");
    if (sem_post(ready) == -1)
        die("sem_post ready");

    sem_wait_retry(done);
    printf("parent: child has read the data\n");

    int status;
    if (waitpid(pid, &status, 0) == -1)
        die("waitpid");

    munmap(sh, sizeof *sh);
    sem_close(ready);
    sem_close(done);
    sem_unlink(ready_name);
    sem_unlink(done_name);
    shm_unlink(shm_name);

    return WIFEXITED(status) && WEXITSTATUS(status) == 0
               ? EXIT_SUCCESS : EXIT_FAILURE;
}
