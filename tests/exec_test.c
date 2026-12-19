#include <stdio.h>
#include <string.h>
#include "error.h"

#define __USYS_H__
#define execve xos_test_execve
#define execv xos_test_execv
#define execvp xos_test_execvp
#define execvpe xos_test_execvpe
#define environ xos_test_environ

enum { NR_EXECVE = 14 };

static char captured_paths[8][256];
static const char **captured_argv;
static const char **captured_envp;
static int captured_number;
static int results[8];
static int calls;
static int failures;

static long SYS_CALL_DEF3(int number, unsigned long path,
                          unsigned long argv, unsigned long envp)
{
    int index = calls++;
    captured_number = number;
    captured_argv = (const char **)argv;
    captured_envp = (const char **)envp;
    if(index >= 8){
        return -EIO;
    }
    snprintf(captured_paths[index], sizeof(captured_paths[index]), "%s", (const char *)path);
    return results[index];
}

#include "../usr/libc/exec.c"

static void reset(void)
{
    int index;
    calls = 0;
    memset(captured_paths, 0, sizeof(captured_paths));
    for(index = 0; index < 8; index++){
        results[index] = -ENOENT;
    }
}

static void check(int passed, const char *name)
{
    printf("%s: %s\n", passed ? "PASS" : "FAIL", name);
    failures += !passed;
}

int main(void)
{
    const char *arguments[] = {"app", "argument", NULL};
    const char *environment[] = {"OTHER=ok", "P", "PATH=/first:/second", NULL};
    const char *empty_path[] = {"PATH=", NULL};
    const char *empty_components[] = {"PATH=:/first:", NULL};
    const char *relative_path[] = {"PATH=tools:/bin", NULL};
    const char *absent_path[] = {"PATHOLOGY=/wrong", "", NULL};
    char *const *saved_environment = environ;
    int result;
    reset();
    results[0] = -EFAULT;
    result = execve("/app", arguments, environment);
    check(result == -EFAULT && calls == 1 && captured_number == NR_EXECVE &&
          captured_argv == arguments && captured_envp == environment,
          "execve forwards path, argv, envp and syscall result");
    reset();
    result = execv("/app", arguments);
    check(result == -ENOENT && calls == 1 && captured_envp == (const char **)environ &&
          !strcmp(environ[0], "PATH=/bin:/usr/bin"),
          "execv forwards the current environment without path search");
    reset();
    results[1] = 0;
    result = execvp("app", arguments);
    check(result == 0 && calls == 2 && !strcmp(captured_paths[0], "/bin/app") &&
          !strcmp(captured_paths[1], "/usr/bin/app") && captured_argv == arguments &&
          captured_envp == (const char **)environ,
          "execvp searches default directories and preserves original argv");
    reset();
    results[1] = 0;
    result = execvpe("app", arguments, environment);
    check(result == 0 && calls == 2 && !strcmp(captured_paths[0], "/first/app") &&
          !strcmp(captured_paths[1], "/second/app") && captured_envp == environment,
          "execvpe searches the explicit PATH and forwards the same environment");
    reset();
    result = execvpe("./app", arguments, environment);
    check(result == -ENOENT && calls == 1 && !strcmp(captured_paths[0], "./app"),
          "relative path containing slash bypasses PATH");
    reset();
    result = execvpe("/absolute/app", arguments, environment);
    check(result == -ENOENT && calls == 1 && !strcmp(captured_paths[0], "/absolute/app"),
          "absolute path bypasses PATH");
    reset();
    result = execvpe("app", arguments, empty_path);
    check(result == -ENOENT && calls == 1 && !strcmp(captured_paths[0], "app"),
          "empty PATH searches only current directory");
    reset();
    result = execvpe("app", arguments, empty_components);
    check(result == -ENOENT && calls == 3 && !strcmp(captured_paths[0], "app") &&
          !strcmp(captured_paths[1], "/first/app") && !strcmp(captured_paths[2], "app"),
          "leading and trailing empty PATH components denote current directory");
    reset();
    result = execvpe("app", arguments, relative_path);
    check(result == -ENOENT && calls == 2 && !strcmp(captured_paths[0], "tools/app"),
          "relative PATH directory remains relative to current working directory");
    reset();
    result = execvpe("app", arguments, absent_path);
    check(result == -ENOENT && calls == 2 && !strcmp(captured_paths[0], "/bin/app"),
          "missing PATH uses defaults and does not match similarly named variables");
    reset();
    result = execvpe("app", arguments, NULL);
    check(result == -ENOENT && calls == 2 && captured_envp == NULL,
          "null environment uses default search without synthesizing envp");
    reset();
    environ = (char **)environment;
    results[1] = 0;
    result = execvp("app", arguments);
    check(result == 0 && calls == 2 && !strcmp(captured_paths[0], "/first/app"),
          "execvp observes changes to environ");
    environ = (char **)saved_environment;
    reset();
    results[0] = -EACCES;
    results[1] = 0;
    result = execvpe("app", arguments, environment);
    check(result == 0 && calls == 2, "permission denied candidate does not hide a later executable");
    reset();
    results[0] = -EACCES;
    result = execvpe("app", arguments, environment);
    check(result == -EACCES && calls == 2, "permission error wins over later missing candidates");
    reset();
    results[0] = -ENOTDIR;
    results[1] = 0;
    result = execvpe("app", arguments, environment);
    check(result == 0 && calls == 2, "non-directory PATH component is skipped");
    reset();
    results[0] = -ENOEXEC;
    result = execvpe("app", arguments, environment);
    check(result == -ENOEXEC && calls == 1, "invalid executable stops search without script fallback");
    reset();
    results[0] = -ENOMEM;
    result = execvpe("app", arguments, environment);
    check(result == -ENOMEM && calls == 1, "resource failure stops search immediately");
    reset();
    check(execvpe(NULL, arguments, environment) == -EFAULT &&
          execvpe("", arguments, environment) == -ENOENT && calls == 0,
          "null and empty names are rejected before any syscall");
    char long_name[257];
    memset(long_name, 'x', sizeof(long_name));
    long_name[256] = 0;
    reset();
    check(execvpe(long_name, arguments, environment) == -ENAMETOOLONG && calls == 0,
          "overlong command name cannot overflow candidate storage");
    char long_path[280];
    const char *long_environment[] = {long_path, NULL};
    memcpy(long_path, "PATH=", 5);
    memset(long_path + 5, 'x', 260);
    memcpy(long_path + 265, ":/ok", 5);
    reset();
    results[0] = 0;
    result = execvpe("app", arguments, long_environment);
    check(result == 0 && calls == 1 && !strcmp(captured_paths[0], "/ok/app"),
          "overlong PATH component is skipped when a later candidate succeeds");
    long_path[265] = 0;
    reset();
    check(execvpe("app", arguments, long_environment) == -ENAMETOOLONG && calls == 0,
          "only overlong candidates report filename too long");
    char boundary_name[251];
    memset(boundary_name, 'x', 250);
    boundary_name[250] = 0;
    reset();
    result = execvpe(boundary_name, arguments, NULL);
    check(result == -ENAMETOOLONG && calls == 1 && strlen(captured_paths[0]) == 255,
          "255-byte candidate fits exactly and larger candidate is skipped");
    return failures ? 1 : 0;
}
