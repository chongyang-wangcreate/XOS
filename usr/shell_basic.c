/********************************************************
    
    development started: 2026.12.20
    author :wangchongyang
    email:rockywang599@gmail.com
    
    Copyright (c) 2026 - 2028 wangchongyang

    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

********************************************************/

/*
 * 2026.12.30 12:13  儿子出生。
 
 * 一个值得记一辈子的时间戳。
 * 系统里多了一个新成员，人生里多了一个新线程，
 * 从此以后，优先级最高的永远不是任务，是家。
 *
 * 感谢老婆这一年的付出：怀孕的辛苦、生产的疼痛、
 * 无数个不能安睡的夜晚。她扛下了最难的部分。
 * 记住这一天，也记住她的不易。
 */

#include "types.h"
#include "ulist.h"
#include "shell.h"
#include "shell_cmd.h"
#include "stdlib.h"
#include "ustring.h"
#include "usys.h"
#include "error.h"
#include "printf.h"

extern int xos_shell_cmd_register(char *name, sh_cmd_fun function, char *format,
                                  char *help, char *description);

static int shell_cmd_error(const char *command, const char *path, int error)
{
    printf("%s: '%s' (error %d)\n\r", command, path,error < 0 ? -error : error);
    return 1;
}

static int rm_command(int argc, char **argv)
{
    int force = 0;
    int recursive = 0;
    int end_options = 0;
    int operands = 0;
    int status = 0;
    int i;
    int ret;
    const char *option;

    for(i = 1; i < argc; i++){
        if(!end_options && usr_strcmp(argv[i], "--") == 0){
            end_options = 1;
            continue;
        }
        if(!end_options && argv[i][0] == '-' && argv[i][1]){
            option = argv[index] + 1;
            while(*option){
                if(*option == 'f'){
                    force = 1;
                }else if(*option == 'r' || *option == 'R'){
                    recursive = 1;
                }else{
                    printf("rm: invalid option: %s\n\r", argv[index]);
                    return 2;
                }
                option++;
            }
            continue;
        }
        operands++;
    }
    if(!operands){
        if(force){
            return 0;
        }
        printf("usage: rm [-rfR] [--] path ...\n\r");
        return 2;
    }
    end_options = 0;
    for(i = 1; i < argc; i++){

        if(!end_options && usr_strcmp(argv[i], "--") == 0){
            end_options = 1;
            continue;
        }
        if(!end_options && argv[i][0] == '-' && argv[i][1]){
            continue;
        }
        ret = unlink(argv[i]);
        /*
            删除目录
        */
        if(ret == -EISDIR && recursive){
            ret = rmtree(argv[i]);
        }
        if(ret < 0 && !(force && ret == -ENOENT)){
            shell_cmd_error("rm", argv[i], ret);
            status = 1;
        }
    }
    return status;
}

static int rmdir_command(int argc, char **argv)
{
    int first = 1;
    int i;
    int status = 0;
    int ret = 0;
    if(argc > 1 && usr_strcmp(argv[1], "--") == 0){
        first++;
    }
    if(argc == first){
        printf("usage: rmdir [--] directory ...\n\r");
        return 2;
    }
    for(i = first; i < argc; i++){
        if(first == 1 && argv[i][0] == '-' && argv[i][1]){
            printf("usage: rmdir [--] directory ...\n\r");
            return 2;
        }
    }
    for(i = first; i < argc; i++){
        ret = rmdir(argv[i]);
        if(ret < 0){
            shell_cmd_error("rmdir", argv[i], ret);
            status = 1;
        }
    }
    return status;
}

static int rename_command(int argc, char **argv)
{
    int first = 1;
    int i;
    int ret = 0;;
    if(argc > 1 && usr_strcmp(argv[1], "--") == 0){
        first++;
    }
    if(argc - first != 2){
        printf("usage: rename [--] oldpath newpath\n\r");
        return 2;
    }
    if(first == 1){
        for(i = first; i < argc; i++){
            if(argv[i][0] == '-' && argv[i][1]){
                shell_cmd_error("rename", argv[index], -EINVAL);
                return 2;
            }
        }
    }
    ret = rename(argv[first], argv[first + 1]);
    return ret < 0 ? shell_cmd_error("rename", argv[first], ret) : 0;
}

void shell_basic_commands_init(void)
{
    xos_shell_cmd_register("rm", rm_command,
        "rm [-rfR] [--] path ...",
        "rm [-rfR] [--] path ...",
        "Remove files; -r recursively removes directories\n");
    xos_shell_cmd_register("rmdir", rmdir_command,
        "rmdir [--] directory ...",
        "rmdir [--] directory ...",
        "Remove empty directories\n");
    xos_shell_cmd_register("rename", rename_command,
        "rename [--] oldpath newpath",
        "rename [--] oldpath newpath",
        "Rename a file or directory to an exact path\n");
}
