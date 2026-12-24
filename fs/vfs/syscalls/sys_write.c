/********************************************************
    
    development start: 2025
    All rights reserved
    author :wangchongyang
    email:rockywang599@gmail.com
    
   Copyright (c) 2025 - 2028 wangchongyang

   This program is licensed under the GPL v2 License. See LICENSE for more details.

********************************************************/

#include "types.h"
#include "error.h"
#include "string.h"
#include "list.h"
#include "xos_fcntl.h"
#include "printk.h"
#include "spinlock.h"
#include "xos_mutex.h"
#include "bit_map.h"
#include "xos_cache.h"
#include "fs.h"
#include "mount.h"
#include "tick_timer.h"
#include "task.h"
#include "path.h"
#include "xdentry.h"
#include "xos_file.h"
#include "namei.h"


/*
    检查描述符的写能力，再调用文件或设备的 write 操作。
    普通文件的追加定位与实际写入在同一临界区内完成。
*/
ssize_t do_sys_write(int fd,void *buf,ssize_t count){

    ssize_t ret = -EBADF;
    int regular;
    struct file *new_file;
    if (fd < 0) {
        return -EBADF;
    }
   
    if (count < 0){
        return -EINVAL;
    }
    new_file = get_file_by_fd(fd);
    if (!new_file){
        return -EBADF;
    }
    /*
        重要：调试发现这个问题，定位了很久
        regular 表示普通文件，不是访问权限。设备和管道可能阻塞，
        不让它们持有这把用于普通文件和目录操作的全局锁。
    */
    regular = new_file->f_dentry && new_file->f_dentry->file_node &&
              S_ISREG(new_file->f_dentry->file_node->node_mode);
    if(regular) {
        fs_namespace_lock();
    }
    if(new_file->f_mode & FMODE_WRITE){
        if(new_file->f_ops && new_file->f_ops->write){
            /*
                O_APPEND 每次写入前重新取文件末尾，定位和写入不能分开加锁，
                否则并发追加可能取得相同偏移并覆盖彼此的数据。
            */
            if(regular && (new_file->f_flags & O_APPEND)){
                new_file->f_pos = new_file->f_dentry->file_node->file_size;
            }
            ret =new_file->f_ops->write(new_file,buf,count,&new_file->f_pos);
        }
    }
    
    if(regular) {
        fs_namespace_unlock();
    }
    return ret;
}

