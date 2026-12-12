#ifndef __XOS_FILE_H__
#define __XOS_FILE_H__

struct task_struct;
int xos_open_exec(char *path);


struct open_flags {
	int open_flag;
	int mode;
	int acc_mode;
	int intent;
	int lookup_flags;
};

extern ssize_t sys_read(int fd,void *buf,ssize_t count);


extern int alloc_unused_fd(struct task_struct *tsk);
extern struct file *get_free_file(int fd);

extern int file_fd_bind(struct file* new_file,int fd);
extern struct file * get_file_by_fd(int fd);
void xos_file_get(struct file *filp);
void xos_file_put(struct file *filp);
int do_sys_close(int fd);
int do_sys_dup2(int old_fd, int new_fd);
int do_sys_fcntl(int fd, int command, unsigned long argument);
void xos_close_exec_files(struct task_struct *task);
ssize_t xos_kernel_pread(struct file *filp, void *buffer, size_t count,
                         uint64 offset);

void xos_clear_cached_pages(struct xos_inode *node);
loff_t xos_file_seek(struct file *filp, loff_t offset, int whence, loff_t limit);
extern loff_t generic_ram_file_llseek(struct file *, loff_t , int);

#endif
