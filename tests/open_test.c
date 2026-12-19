#include <stdio.h>

#define __USYS_H__
#define open xos_test_open

enum { NR_OPEN = 1 };

static int captured_number;
static unsigned long captured_path;
static unsigned long captured_flags;
static unsigned long captured_mode;
static long syscall_result;
static int syscall_count;

static long SYS_CALL_DEF3(int number, unsigned long path,
                          unsigned long flags, unsigned long mode)
{
    captured_number = number;
    captured_path = path;
    captured_flags = flags;
    captured_mode = mode;
    syscall_count++;
    return syscall_result;
}

#include "../usr/libc/open.c"

#undef open

static int check_call(const char *name, const char *path, int flags,
                      int mode, int result)
{
    if(captured_number != NR_OPEN || captured_path != (unsigned long)path ||
       captured_flags != (unsigned long)flags ||
       captured_mode != (unsigned long)mode || result != syscall_result ||
       syscall_count != 1){
        fprintf(stderr, "FAIL: %s\n", name);
        return 1;
    }
    syscall_count = 0;
    printf("PASS: %s\n", name);
    return 0;
}

int main(void)
{
    const char *path = "/dev/console";
    int failures = 0;

    syscall_result = 7;
    failures += check_call("readonly two arguments", path, O_RDONLY, 0,
                           xos_test_open(path, O_RDONLY));
    failures += check_call("writeonly two arguments", path, O_WRONLY, 0,
                           xos_test_open(path, O_WRONLY));
    failures += check_call("readwrite two arguments", path, O_RDWR, 0,
                           xos_test_open(path, O_RDWR));
    failures += check_call("directory two arguments", path, O_RDONLY | O_DIRECTORY, 0,
                           xos_test_open(path, O_RDONLY | O_DIRECTORY));
    failures += check_call("noncreate ignores extra mode", path, O_WRONLY, 0,
                           xos_test_open(path, O_WRONLY, 0777));
    failures += check_call("create permissions", path, O_WRONLY | O_CREAT, 0666,
                           xos_test_open(path, O_WRONLY | O_CREAT, 0666));
    failures += check_call("create zero permissions", path, O_RDONLY | O_CREAT, 0,
                           xos_test_open(path, O_RDONLY | O_CREAT, 0));
    failures += check_call("create with flags", path,
                           O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600,
                           xos_test_open(path, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC,
                                         0600));
    syscall_result = -13;
    failures += check_call("syscall error preserved", path, O_RDONLY, 0,
                           xos_test_open(path, O_RDONLY));
    return failures ? 1 : 0;
}
