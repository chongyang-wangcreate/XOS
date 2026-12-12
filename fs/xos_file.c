/********************************************************
    
    development started:2024
    All rights reserved
    author :wangchongyang
    email:rockywang599@gmail.com

    Copyright (c) 2024 ~ 2028 wangchongyang

********************************************************/


#include "types.h"
#include "list.h"
#include "setup_map.h"
#include "string.h"
#include "tick_timer.h"
#include "bit_map.h"
#include "spinlock.h"
#include "xos_mutex.h"
#include "xos_kern_def.h"
#include "fs.h"
#include "xos_cache.h"
#include "xos_file.h"
#include "task.h"
#include "error.h"
#include "xos_fcntl.h"
//#include "namespace.h"

/*
 * Compatibility for this older tree: the newer xos_file.c references the
 * namespace lock and unlink reclaim hook, but this project has no separate
 * namespace.c implementation yet. Keep the behavior unchanged (no-op).
 */
static void reclaim_unlinked_file(struct xos_dentry *entry) { (void)entry; }
static void fs_namespace_lock(void) { }
static void fs_namespace_unlock(void) { }

void xos_file_get(struct file *filp)
{
    if (filp == NULL) {
        return;
    }

    xos_spinlock(&filp->f_lock);
    filp->ref_count++;
    xos_unspinlock(&filp->f_lock);
}

/*
    释放打开文件对象的引用，只有最后一个引用消失时才调用 release 并释放。
    dup/fork 共享同一 struct file；已 unlink 文件的 inode 也在引用耗尽后回收。
*/
void xos_file_put(struct file *filp)
{
    int comp_ret;

    if (filp == NULL) {
        return;
    }
    xos_spinlock(&filp->f_lock);
    if (filp->ref_count == 0) {
        xos_unspinlock(&filp->f_lock);
        return;
    }
    filp->ref_count--;
    comp_ret = filp->ref_count == 0;
    xos_unspinlock(&filp->f_lock);
    if (!comp_ret) {
        return;
    }

    if (filp->f_ops != NULL && filp->f_ops->release != NULL) {
        filp->f_ops->release(filp->f_dentry ? filp->f_dentry->file_node : NULL, filp);
    }
    if (filp->f_dentry != NULL) {
        int reclaim = 0;
        xos_spinlock(&inode_lock);
        if (filp->f_dentry->file_node != NULL) {
            xinode *node = filp->f_dentry->file_node;
            node->ref_count--;
            reclaim = node->unlinked && !node->ref_count;
        }
        xos_unspinlock(&inode_lock);
        if(reclaim){
            reclaim_unlinked_file(filp->f_dentry);
        }
    }
    xos_kfree(filp);
}

ssize_t xos_kernel_pread(struct file *filp, void *buffer, size_t count,
                         uint64 offset)
{
    long position;
    ssize_t result;
    if(!filp || !buffer || offset > 0x7fffffffffffffffUL){
        return -EINVAL;
    }
    if(!filp->f_ops || !filp->f_ops->read_kernel){
        return -ENOEXEC;
    }
    position = offset;
    fs_namespace_lock();
    result = filp->f_ops->read_kernel(filp, buffer, count, &position);
    fs_namespace_unlock();
    return result;
}

int do_sys_close(int fd)
{
    struct task_struct *task = current_task;
    struct file *filp;

    if (task == NULL || fd < 0 || fd >= MAX_FILE_NR) {
        return -EBADF;
    }
    xos_spinlock(&task->files_set.file_lock);
    filp = task->files_set.file_set[fd];
    if (filp != NULL) {
        task->files_set.file_set[fd] = NULL;
        clear_bit(task->files_set.fd_map.bit_start, fd);
        clear_bit(task->files_set.close_on_exec, fd);
    }
    xos_unspinlock(&task->files_set.file_lock);
    if (filp == NULL){
        return -EBADF;
    } 
    xos_file_put(filp);
    return 0;
}


/*
    need to bind with the current process

    Pay attention to concurrent operations
*/
int alloc_unused_fd(struct task_struct *tsk)
{
    int index;
    xos_spinlock(&(tsk->files_set.file_lock));
    index = find_free_bit(&tsk->files_set.fd_map);
    if(index < 0 || index >= MAX_FILE_NR){
        xos_unspinlock(&tsk->files_set.file_lock);
        return -EMFILE;
    }
    set_bit(tsk->files_set.fd_map.bit_start, index);
    clear_bit(tsk->files_set.close_on_exec, index);
    xos_unspinlock(&tsk->files_set.file_lock);
    return index;

}

struct file *get_free_file(int fd)
{
   struct task_struct *tsk = current_task;

   if(tsk && fd >= 0 && fd < MAX_FILE_NR){
        return tsk->files_set.file_set[fd];
   }
   return NULL;
}


int file_fd_bind(struct file*new_file,int fd)
{
    struct task_struct *tsk = current_task;
    if(!tsk || !new_file || fd < 0 || fd >= MAX_FILE_NR){
        return -EBADF;
    }
    xos_spinlock(&tsk->files_set.file_lock);
    if(tsk->files_set.file_set[fd]){
        xos_unspinlock(&tsk->files_set.file_lock);
        return -EBUSY;
    }
    tsk->files_set.file_set[fd] = new_file;
    set_bit(tsk->files_set.fd_map.bit_start, fd);
    if(new_file->f_flags & O_CLOEXEC){
        set_bit(tsk->files_set.close_on_exec, fd);
    }else{
        clear_bit(tsk->files_set.close_on_exec, fd);
    }
    xos_unspinlock(&tsk->files_set.file_lock);
    return 0;
}

struct file * get_file_by_fd(int fd){
    struct file *file_node;
    struct task_struct *tsk = current_task;
    if(!tsk || fd < 0 || fd >= MAX_FILE_NR){
        return NULL;
    }
    xos_spinlock(&tsk->files_set.file_lock);
    if(fd < MAX_FILE_NR){
        file_node = tsk->files_set.file_set[fd];
        xos_unspinlock(&tsk->files_set.file_lock);
        return file_node;
    }
    xos_unspinlock(&tsk->files_set.file_lock);
    return NULL;
}

/*
    调用方持有当前任务的文件表锁，且源文件引用已由有效槽位保证。
    从 minimum 起寻找最低空闲位，不覆盖已有描述符，也不占用预留中的槽位。
    安装文件引用和 CLOEXEC 位在同一锁内完成，避免先复制再设置标志的窗口。
*/
static int duplicate_fd_locked(struct task_struct *task, struct file *file,
                                unsigned long minimum, int cloexec)
{
    int new_fd;
    if(minimum >= MAX_FILE_NR){
        return -EINVAL;
    }
    for(new_fd = (int)minimum; new_fd < MAX_FILE_NR; new_fd++){
        if(!(task->files_set.fd_map.bit_start[new_fd / 8] & (1U << (new_fd % 8)))){
            xos_file_get(file);
            task->files_set.file_set[new_fd] = file;
            set_bit(task->files_set.fd_map.bit_start, new_fd);
            if(cloexec){
                set_bit(task->files_set.close_on_exec, new_fd);
            }else{
                clear_bit(task->files_set.close_on_exec, new_fd);
            }
            return new_fd;
        }
    }
    return -EMFILE;
}

int do_sys_dup(int old_fd)
{
    struct task_struct *task = current_task;
    struct file *file;
    int new_fd;
    if(!task || old_fd < 0 || old_fd >= MAX_FILE_NR){
        return -EBADF;
    }
    xos_spinlock(&task->files_set.file_lock);
    file = task->files_set.file_set[old_fd];
    if(!file){
        xos_unspinlock(&task->files_set.file_lock);
        return -EBADF;
    }
    new_fd = duplicate_fd_locked(task, file, 0, 0);
    xos_unspinlock(&task->files_set.file_lock);
    return new_fd;
}

/*
    在描述符表锁内取得源引用并替换目标槽位，再在锁外释放旧目标。
    old_fd 等于 new_fd 时只检查有效性，不关闭原描述符或修改其标志。
*/
int do_sys_dup2(int old_fd, int new_fd)
{
    struct task_struct *task = current_task;
    struct file *source;
    struct file *replaced;
    if(!task || old_fd < 0 || old_fd >= MAX_FILE_NR ||
       new_fd < 0 || new_fd >= MAX_FILE_NR){
        return -EBADF;
    }
    xos_spinlock(&task->files_set.file_lock);
    source = task->files_set.file_set[old_fd];
    if(!source){
        xos_unspinlock(&task->files_set.file_lock);
        return -EBADF;
    }
    if(old_fd == new_fd){
        xos_unspinlock(&task->files_set.file_lock);
        return new_fd;
    }
    replaced = task->files_set.file_set[new_fd];
    xos_file_get(source);
    task->files_set.file_set[new_fd] = source;
    set_bit(task->files_set.fd_map.bit_start, new_fd);
    clear_bit(task->files_set.close_on_exec, new_fd);
    xos_unspinlock(&task->files_set.file_lock);
    xos_file_put(replaced);
    return new_fd;
}

/*
    FD_CLOEXEC 属于描述符槽位，在文件表锁内操作，dup/fork 各自维护位图。
    O_APPEND 属于共享 struct file，dup/fork 后的描述符应看到相同状态。
    状态操作先取得文件引用再释放表锁，等待全局锁期间不悬挂文件指针，
    并与普通文件的追加定位/写入共用全局锁，避免中途切换追加状态。
*/
int do_sys_fcntl(int fd, int command, unsigned long argument)
{
    struct task_struct *task = current_task;
    struct file *file;
    int result;
    if(!task || fd < 0 || fd >= MAX_FILE_NR){
        return -EBADF;
    }
    xos_spinlock(&task->files_set.file_lock);
    file = task->files_set.file_set[fd];
    if(!file){
        xos_unspinlock(&task->files_set.file_lock);
        return -EBADF;
    }
    if(command == F_DUPFD || command == F_DUPFD_CLOEXEC){
        result = duplicate_fd_locked(task, file, argument, command == F_DUPFD_CLOEXEC);
    }else if(command == F_GETFD){
        result = (task->files_set.close_on_exec[fd / 8] & (1U << (fd % 8))) ?
                 FD_CLOEXEC : 0;
    }else if(command == F_SETFD){
        result = 0;
        if(argument & ~((unsigned long)FD_CLOEXEC)){
            result = -EINVAL;
        }else if(argument & FD_CLOEXEC){
            set_bit(task->files_set.close_on_exec, fd);
        }else{
            clear_bit(task->files_set.close_on_exec, fd);
        }
    }else if(command == F_GETFL || command == F_SETFL){
        xos_file_get(file);
        xos_unspinlock(&task->files_set.file_lock);
        if(file->f_ops && file->f_ops->fcntl){
            result = file->f_ops->fcntl(file, command, argument);
            xos_file_put(file);
            return result;
        }
        fs_namespace_lock();
        result = 0;
        if(command == F_GETFL){
            result = file->f_flags & ~O_CLOEXEC;
        }else if(argument > 0x7fffffffUL){
            result = -EINVAL;
        }else if(argument & (O_NONBLOCK | FASYNC | O_DIRECT | O_NOATIME)){
            /*
                尚无非阻塞、异步通知或直接 I/O 实现，不能只记录标志而假装支持。
                访问模式、创建标志等不可变参数不用于修改已有文件的打开能力。
            */
            result = -EOPNOTSUPP;
        }else if((file->f_mode & FMODE_WRITE) && file->f_dentry &&
                 file->f_dentry->file_node && IS_APPEND(file->f_dentry->file_node) &&
                 !(argument & O_APPEND)){
            result = -EPERM;
        }else{
            file->f_flags = (file->f_flags & ~O_APPEND) | (argument & O_APPEND);
        }
        fs_namespace_unlock();
        xos_file_put(file);
        return result;
    }else{
        result = -EINVAL;
    }
    xos_unspinlock(&task->files_set.file_lock);
    return result;
}

void xos_close_exec_files(struct task_struct *task)
{
    int fd;
    for(fd = 0; fd < MAX_FILE_NR; fd++){
        struct file *file = NULL;
        xos_spinlock(&task->files_set.file_lock);
        if(task->files_set.close_on_exec[fd / 8] & (1U << (fd % 8))){
            file = task->files_set.file_set[fd];
            task->files_set.file_set[fd] = NULL;
            clear_bit(task->files_set.fd_map.bit_start, fd);
            clear_bit(task->files_set.close_on_exec, fd);
        }
        xos_unspinlock(&task->files_set.file_lock);
        xos_file_put(file);
    }
}


loff_t xos_file_seek(struct file *filp, loff_t offset, int whence,
                       loff_t limit)
{
    loff_t base;
    if(!filp || !filp->f_dentry || !filp->f_dentry->file_node){
        return -EINVAL;
    }
    switch(whence){
    case SEEK_SET: base = 0; break;
    case SEEK_CUR: base = filp->f_pos; break;
    case SEEK_END: base = filp->f_dentry->file_node->file_size; break;
    default: return -EINVAL;
    }
    if(base < 0 || base > limit || offset < -base){
        return -EINVAL;
    }
    if(offset > limit - base){
        return -EOVERFLOW;
    }
    filp->f_pos = base + offset;
    return filp->f_pos;
}

loff_t generic_ram_file_llseek(struct file *filp, loff_t offset, int whence)
{
    return xos_file_seek(filp, offset, whence, 0x7fffffffffffffffLL);
}

long do_sys_llseek(int fd, loff_t offset, int whence)
{
    struct file *filp = get_file_by_fd(fd);
    loff_t result;
    if(!filp){
        return -EBADF;
    }
    if(!filp->f_ops || !filp->f_ops->llseek){
        return -ESPIPE;
    }
    fs_namespace_lock();
    result = filp->f_ops->llseek(filp, offset, whence);
    fs_namespace_unlock();
    return result;
}

