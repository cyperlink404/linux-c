#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

static void die(const char *what)
{
    perror(what);
    exit(EXIT_FAILURE);
}

int main(void)
{
    int local = 1;              /* 父子各一份（写时复制） */
    int *shared = mmap(NULL, sizeof *shared,
                       PROT_READ | PROT_WRITE,
                       MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (shared == MAP_FAILED)
        die("mmap");

    *shared = 1;

    pid_t pid = fork();
    if (pid == -1)
        die("fork");

    if (pid == 0) {
        local = 2;
        *shared = 42;
        printf("child : local=%d shared=%d\n", local, *shared);
        _exit(EXIT_SUCCESS);
    }

    int status;
    if (waitpid(pid, &status, 0) == -1)
        die("waitpid");

    printf("parent: local=%d shared=%d\n", local, *shared);

    if (munmap(shared, sizeof *shared) == -1)
        die("munmap");

    return WIFEXITED(status) && WEXITSTATUS(status) == 0
               ? EXIT_SUCCESS : EXIT_FAILURE;
}
