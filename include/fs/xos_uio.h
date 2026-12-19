#ifndef XOS_UIO_H
#define XOS_UIO_H

#include "types.h"

#define IOV_MAX 1024

struct iovec {
    void *iov_base;
    size_t iov_len;
};

#endif
