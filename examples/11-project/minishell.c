#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAXTOKENS 256
#define MAXCMDS 16
#define MAXARGS 64

enum token_type {
    TOK_WORD,
    TOK_PIPE,
    TOK_IN,
    TOK_OUT,
    TOK_APPEND,
};

struct token {
    enum token_type type;
    char *text;
};

struct command {
    char *argv[MAXARGS + 1];
    int argc;
    char *infile;
    char *outfile;
    int append;
};

struct parsed {
    char *storage;
    struct token toks[MAXTOKENS];
    int ntoks;
    struct command cmds[MAXCMDS];
    int ncmds;
};

static int g_exit_requested;
static int g_exit_code;

static int add_token(struct parsed *p, enum token_type type, char *text)
{
    if (p->ntoks >= MAXTOKENS) {
        fprintf(stderr, "mysh: too many tokens\n");
        return -1;
    }
    p->toks[p->ntoks].type = type;
    p->toks[p->ntoks].text = text;
    p->ntoks++;
    return 0;
}

/*
 * 分词：支持空格分隔、单/双引号、反斜杠转义、| < > >>。
 * 去掉引号后的内容写入 p->storage，token 的 text 指向其中。
 */
static int tokenize(const char *line, struct parsed *p)
{
    size_t len = strlen(line);
    p->storage = malloc(len + 1);
    if (p->storage == NULL) {
        perror("malloc");
        return -1;
    }

    size_t out = 0;
    size_t word_start = 0;
    bool in_word = false;
    char quote = 0;

    for (size_t i = 0; line[i] != '\0'; ) {
        unsigned char c = (unsigned char)line[i];

        if (quote != 0) {
            if (c == (unsigned char)quote) {
                quote = 0;
                i++;
            } else if (c == '\\' && quote == '"' && line[i + 1] != '\0') {
                i++;
                p->storage[out++] = line[i++];
            } else {
                p->storage[out++] = line[i++];
            }
            continue;
        }

        if (isspace(c)) {
            i++;
            if (in_word) {
                p->storage[out++] = '\0';
                if (add_token(p, TOK_WORD, p->storage + word_start) == -1)
                    return -1;
                in_word = false;
            }
            continue;
        }

        if (c == '#' && !in_word) {
            break;                      /* 行尾注释 */
        }

        if (c == '|' || c == '<' || c == '>') {
            if (in_word) {
                p->storage[out++] = '\0';
                if (add_token(p, TOK_WORD, p->storage + word_start) == -1)
                    return -1;
                in_word = false;
            }

            enum token_type type;
            i++;
            if (c == '|') {
                if (line[i] == '|') {
                    fprintf(stderr, "mysh: '||' is not supported\n");
                    return -1;
                }
                type = TOK_PIPE;
            } else if (c == '<') {
                type = TOK_IN;
            } else {
                type = TOK_OUT;
                if (line[i] == '>') {
                    type = TOK_APPEND;
                    i++;
                }
            }

            if (add_token(p, type, NULL) == -1)
                return -1;
            continue;
        }

        if (c == '\'' || c == '"') {
            if (!in_word) {
                word_start = out;
                in_word = true;
            }
            quote = (char)c;
            i++;
            continue;
        }

        if (c == '\\') {
            if (!in_word) {
                word_start = out;
                in_word = true;
            }
            i++;
            if (line[i] == '\0') {
                fprintf(stderr, "mysh: trailing backslash\n");
                return -1;
            }
            p->storage[out++] = line[i++];
            continue;
        }

        if (!in_word) {
            word_start = out;
            in_word = true;
        }
        p->storage[out++] = line[i++];
    }

    if (quote != 0) {
        fprintf(stderr, "mysh: unterminated quote\n");
        return -1;
    }

    if (in_word) {
        p->storage[out++] = '\0';
        if (add_token(p, TOK_WORD, p->storage + word_start) == -1)
            return -1;
    }

    return 0;
}

static int parse_tokens(struct parsed *p)
{
    if (p->ntoks == 0)
        return 0;

    int ci = 0;
    memset(&p->cmds[0], 0, sizeof p->cmds[0]);

    for (int i = 0; i < p->ntoks; i++) {
        struct token *t = &p->toks[i];
        struct command *cmd = &p->cmds[ci];

        switch (t->type) {
        case TOK_WORD:
            if (cmd->argc >= MAXARGS) {
                fprintf(stderr, "mysh: too many arguments\n");
                return -1;
            }
            cmd->argv[cmd->argc++] = t->text;
            cmd->argv[cmd->argc] = NULL;
            break;

        case TOK_PIPE:
            if (cmd->argc == 0) {
                fprintf(stderr, "mysh: syntax error near '|'\n");
                return -1;
            }
            if (ci >= MAXCMDS - 1) {
                fprintf(stderr, "mysh: too many commands in pipeline\n");
                return -1;
            }
            ci++;
            memset(&p->cmds[ci], 0, sizeof p->cmds[ci]);
            break;

        case TOK_IN:
        case TOK_OUT:
        case TOK_APPEND:
            if (i + 1 >= p->ntoks || p->toks[i + 1].type != TOK_WORD) {
                fprintf(stderr, "mysh: syntax error: redirection needs a file\n");
                return -1;
            }
            if (t->type == TOK_IN)
                cmd->infile = p->toks[i + 1].text;
            else {
                cmd->outfile = p->toks[i + 1].text;
                cmd->append = (t->type == TOK_APPEND);
            }
            i++;
            break;
        }
    }

    if (p->cmds[ci].argc == 0) {
        fprintf(stderr, "mysh: syntax error: empty command\n");
        return -1;
    }

    p->ncmds = ci + 1;
    return 0;
}

static int handle_builtin(struct command *cmd, int *status)
{
    const char *name = cmd->argv[0];

    if (strcmp(name, "cd") == 0) {
        const char *dir = cmd->argc > 1 ? cmd->argv[1] : getenv("HOME");
        if (dir == NULL) {
            fprintf(stderr, "mysh: cd: HOME not set\n");
            *status = 1;
        } else if (chdir(dir) == -1) {
            fprintf(stderr, "mysh: cd: %s: %s\n", dir, strerror(errno));
            *status = 1;
        } else {
            char cwd[4096];
            if (getcwd(cwd, sizeof cwd) != NULL)
                setenv("PWD", cwd, 1);
            *status = 0;
        }
        return 1;
    }

    if (strcmp(name, "exit") == 0) {
        int code = *status;

        if (cmd->argc > 2) {
            fprintf(stderr, "mysh: exit: too many arguments\n");
            *status = 1;
            return 1;
        }
        if (cmd->argc == 2) {
            char *end;
            errno = 0;
            long v = strtol(cmd->argv[1], &end, 10);
            if (errno != 0 || *end != '\0' || end == cmd->argv[1]) {
                fprintf(stderr, "mysh: exit: %s: numeric argument required\n",
                        cmd->argv[1]);
                code = 2;
            } else {
                code = (int)v;
            }
        }
        g_exit_requested = 1;
        g_exit_code = code & 0xff;
        return 1;
    }

    if (strcmp(name, "help") == 0) {
        printf("mysh builtins: cd [dir], exit [status], help\n");
        printf("syntax: cmd [args] [< in] [> out] [>> out] [| cmd ...]\n");
        *status = 0;
        return 1;
    }

    return 0;
}

static void child_exec(const struct command *cmd, int idx, int ncmds,
                       int pfd[][2])
{
    /* exec 会保留被忽略的信号处置，必须恢复默认。 */
    signal(SIGINT, SIG_DFL);
    signal(SIGQUIT, SIG_DFL);

    if (idx > 0 && dup2(pfd[idx - 1][0], STDIN_FILENO) == -1) {
        perror("dup2 stdin");
        _exit(1);
    }
    if (idx < ncmds - 1 && dup2(pfd[idx][1], STDOUT_FILENO) == -1) {
        perror("dup2 stdout");
        _exit(1);
    }

    /* 显式重定向覆盖管道方向。 */
    if (cmd->infile != NULL) {
        int fd = open(cmd->infile, O_RDONLY | O_CLOEXEC);
        if (fd == -1) {
            fprintf(stderr, "mysh: %s: %s\n", cmd->infile, strerror(errno));
            _exit(1);
        }
        if (dup2(fd, STDIN_FILENO) == -1) {
            perror("dup2 infile");
            _exit(1);
        }
        close(fd);
    }

    if (cmd->outfile != NULL) {
        int flags = O_WRONLY | O_CREAT | O_CLOEXEC |
                    (cmd->append ? O_APPEND : O_TRUNC);
        int fd = open(cmd->outfile, flags, 0666);
        if (fd == -1) {
            fprintf(stderr, "mysh: %s: %s\n", cmd->outfile, strerror(errno));
            _exit(1);
        }
        if (dup2(fd, STDOUT_FILENO) == -1) {
            perror("dup2 outfile");
            _exit(1);
        }
        close(fd);
    }

    for (int j = 0; j < ncmds - 1; j++) {
        close(pfd[j][0]);
        close(pfd[j][1]);
    }

    execvp(cmd->argv[0], cmd->argv);

    if (errno == ENOENT)
        fprintf(stderr, "mysh: %s: command not found\n", cmd->argv[0]);
    else
        fprintf(stderr, "mysh: %s: %s\n", cmd->argv[0], strerror(errno));
    _exit(127);
}

static int run_pipeline(struct command *cmds, int ncmds)
{
    int pfd[MAXCMDS][2];
    pid_t pids[MAXCMDS];
    int spawned = 0;
    int status = 1;
    int fork_failed = 0;

    for (int i = 0; i < ncmds - 1; i++) {
        if (pipe(pfd[i]) == -1) {
            perror("pipe");
            for (int j = 0; j < i; j++) {
                close(pfd[j][0]);
                close(pfd[j][1]);
            }
            return 1;
        }
    }

    for (int i = 0; i < ncmds; i++) {
        pid_t pid = fork();
        if (pid == -1) {
            perror("fork");
            fork_failed = 1;
            break;
        }
        if (pid == 0)
            child_exec(&cmds[i], i, ncmds, pfd);
        pids[spawned++] = pid;
    }

    for (int i = 0; i < ncmds - 1; i++) {
        close(pfd[i][0]);
        close(pfd[i][1]);
    }

    for (int i = 0; i < spawned; i++) {
        int st;
        pid_t done;

        do {
            done = waitpid(pids[i], &st, 0);
        } while (done == -1 && errno == EINTR);

        if (done == -1) {
            perror("waitpid");
            status = 1;
            continue;
        }

        if (WIFEXITED(st)) {
            status = WEXITSTATUS(st);
        } else if (WIFSIGNALED(st)) {
            int sig = WTERMSIG(st);
            status = 128 + sig;
            if (sig != SIGINT && sig != SIGPIPE) {
                fprintf(stderr, "mysh: %s: %s\n",
                        cmds[i].argv[0], strsignal(sig));
            }
        }
    }

    if (fork_failed)
        status = 1;

    return status;
}

int main(void)
{
    struct sigaction ign;
    memset(&ign, 0, sizeof ign);
    ign.sa_handler = SIG_IGN;
    sigemptyset(&ign.sa_mask);
    sigaction(SIGINT, &ign, NULL);
    sigaction(SIGQUIT, &ign, NULL);

    bool interactive = isatty(STDIN_FILENO);
    char *line = NULL;
    size_t cap = 0;
    int last_status = 0;

    while (!g_exit_requested) {
        if (interactive) {
            printf("mysh> ");
            fflush(stdout);
        }

        ssize_t n = getline(&line, &cap, stdin);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            if (interactive)
                putchar('\n');
            break;
        }

        struct parsed p;
        memset(&p, 0, sizeof p);

        if (tokenize(line, &p) == -1) {
            free(p.storage);
            last_status = 2;
            continue;
        }

        if (parse_tokens(&p) == -1 || p.ncmds == 0) {
            free(p.storage);
            last_status = 2;
            continue;
        }

        if (p.ncmds == 1 &&
            handle_builtin(&p.cmds[0], &last_status)) {
            free(p.storage);
            continue;
        }

        last_status = run_pipeline(p.cmds, p.ncmds);
        free(p.storage);
    }

    free(line);
    if (interactive)
        printf("bye\n");
    return g_exit_requested ? g_exit_code : last_status;
}
