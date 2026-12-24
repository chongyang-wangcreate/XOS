/*****************
    development Started:2025
    All rights reserved
    author :wangchongyang
    email:rockywang599@gmail.com

    Copyright (c) 2025 - 2028 wangchongyang

    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.
*************************************************/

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
    检查描述符的读能力，再分派到具体文件或设备的 read 操作。
    普通文件读取与写入共用全局锁，避免读取期间文件数据被并发修改。
*/
ssize_t do_sys_read(int fd,void *buf,ssize_t count)
{
    struct file *cur_file;
    cur_file = get_file_by_fd(fd);
    if(!cur_file){
        return -EBADF;
    }
    if (fd < 0){
        return -EBADF;
    }
    if(count < 0){
        return -EINVAL;
    }
    /*
        Check file permissions  very important
    */
    if (cur_file->f_mode & FMODE_READ){
        if(cur_file->f_ops && cur_file->f_ops->read){
            ssize_t result;
            int regular = cur_file->f_dentry && cur_file->f_dentry->file_node &&
                          S_ISREG(cur_file->f_dentry->file_node->node_mode);
            /*
                只为普通文件持锁。串口和管道可能等待输入，不能在等待时
                占住文件系统全局锁，否则会阻塞其他文件操作。
            */
            if(regular){
                fs_namespace_lock();
            }
            result = cur_file->f_ops->read(cur_file, buf, count, &cur_file->f_pos);
            if(regular){
                fs_namespace_unlock();
            }
            return result;
        }
    }

    return -EBADF;
}

