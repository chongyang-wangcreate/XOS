#ifndef XOS_MOUNT_INFO_H
#define XOS_MOUNT_INFO_H

#define XOS_MOUNT_LIMIT 256U
#define XOS_MOUNT_PATH_SIZE 512U
#define XOS_MOUNT_SOURCE_SIZE 128U
#define XOS_MOUNT_TYPE_SIZE 32U

#define XOS_MOUNT_RDONLY 0x01U
#define XOS_MOUNT_NOSUID 0x02U
#define XOS_MOUNT_NODEV  0x04U
#define XOS_MOUNT_NOEXEC 0x08U

struct xos_mount_info {
    char target[XOS_MOUNT_PATH_SIZE];
    char source[XOS_MOUNT_SOURCE_SIZE];
    char type[XOS_MOUNT_TYPE_SIZE];
    unsigned int flags;
};

#endif
