#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int g_initialized = 42;        /* .data */
int g_uninitialized;           /* .bss  */
static int s_initialized = 7;  /* .data */
static int s_uninitialized;    /* .bss  */

static void marker(void)
{
    /* 函数地址位于代码段附近 */
}

int main(void)
{
    int local = 1;                     /* 栈 */
    int local2 = 2;                    /* 栈，地址与 local 相邻 */
    int *small = malloc(16);           /* 小分配：通常来自堆（brk） */
    int *large = malloc(1024 * 1024);  /* 大分配：通常单独 mmap */
    const char *literal = "a string literal";  /* 字符串常量在 rodata */

    if (small == NULL || large == NULL) {
        perror("malloc");
        return EXIT_FAILURE;
    }

    printf("text (marker)     : %p\n", (void *)(uintptr_t)&marker);
    printf("rodata (literal)  : %p\n", (const void *)literal);
    printf("data  (g_init)    : %p\n", (void *)&g_initialized);
    printf("bss   (g_uninit)  : %p\n", (void *)&g_uninitialized);
    printf("data  (s_init)    : %p\n", (void *)&s_initialized);
    printf("bss   (s_uninit)  : %p\n", (void *)&s_uninitialized);
    printf("heap  (malloc 16) : %p\n", (void *)small);
    printf("mmap  (malloc 1M) : %p\n", (void *)large);
    printf("stack (local)     : %p\n", (void *)&local);
    printf("stack (local2)    : %p\n", (void *)&local2);

    printf("\npid=%d, inspect: /proc/%d/maps\n",
           (int)getpid(), (int)getpid());

    free(small);
    free(large);
    return EXIT_SUCCESS;
}
