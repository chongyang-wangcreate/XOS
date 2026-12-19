#ifndef __UIO_H__
#define __UIO_H__

#include "xos_uio.h"

struct file;
ssize_t do_sys_pread(int fd, void *buffer, size_t count, off_t offset);
ssize_t do_sys_pwrite(int fd, const void *buffer, size_t count, off_t offset);
ssize_t do_sys_readv(int fd, const struct iovec *iov, int count);
ssize_t do_sys_writev(int fd, const struct iovec *iov, int count);
ssize_t xos_iov_length(const struct iovec *iov, int count);
int xos_iov_copy(void *buffer, const struct iovec *iov, int count,
                 size_t offset, size_t length, int to_user);

typedef struct xos_io {
  void *io_base; 
  size_t io_len; 
} xos_uio_t;

struct io_seg {
    unsigned int type;
    size_t io_offset;
    size_t seg_count;
    xos_uio_t *iov;
    unsigned long nr_segs;
    int idx;
    int start_idx;

};

extern unsigned long copy_from_user(void *to ,const void *from,unsigned long size);
extern unsigned long copy_to_user(void *to ,const void *from,unsigned long size);
int prepare_user_write(void *address, unsigned long size);

#define XOS_USER_PATH_SIZE 512U
int copy_user_path(char *to, const char *from, unsigned int size);


#endif
