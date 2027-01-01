/********************************************************
    
    development start: 2026.11.20
    All rights reserved
    author :wangchongyang
    email:rockywang599@gmail.com
    
   Copyright (c) 2026 - 2028 wangchongyang

   This program is licensed under the GPL v2 License. See LICENSE for more details.

********************************************************/

#include "types.h"
#include "list.h"
#include "bit_map.h"
#include "spinlock.h"
#include "xos_mutex.h"
#include "fs.h"
#include "xos_cache.h"
#include "mount.h"
#include "xnode.h"
#include "path.h"
#include "error.h"
#include "uio.h"
#include "xos_page.h"
#include "xos_zone.h"
#include "mem_layout.h"
#include "namei.h"
#include "xos_file.h"

/*
    回收已脱离目录树且不再被打开引用的文件对象。
    unlink 只先移除名字，仍被打开的文件延迟到最后一次关闭时回收。
*/
void reclaim_unlinked_file(xdentry *dentry)
{
    xinode *node = dentry->file_node;
    xos_clear_cached_pages(node);
    xos_spinlock(&dentry_lock);
    if(dentry->parent_dentry && dentry->parent_dentry != dentry){
        dentry->parent_dentry->ref_count--;
    }
    xos_unspinlock(&dentry_lock);
    list_del(&node->bind_xsuper_list);
    dentry->file_node = NULL;
    free_cache_xinode(node);
    free_dentry_cache(dentry);
}

/*
    调用方持有文件系统全局锁，摘除目录项并标记 inode 已删除。
    有打开引用时保留 inode 和数据，已有 fd 仍可继续访问。
*/
int ramfs_unlink(xinode *parent, xdentry *dentry)
{
    xinode *node = dentry->file_node;
    int unused;

    if(!S_ISREG(node->node_mode)){
        return -EOPNOTSUPP;
    }
    xos_spinlock(&dentry_lock);
    list_del(&dentry->ch_at_parent_list);
    list_init(&dentry->ch_at_parent_list);
    xos_unspinlock(&dentry_lock);
    xos_spinlock(&inode_lock);
    node->link_cnt = 0;
    node->unlinked = 1;
    unused = node->ref_count == 0;
    xos_unspinlock(&inode_lock);
    if(unused){
        reclaim_unlinked_file(dentry);
    }
    return 0;
}

int do_sys_unlink(const char *user_path)
{
    char path[XOS_USER_PATH_SIZE];
    unsigned int length;
    lookup_path_t lookup = {0};
    xdentry *dentry;
    xinode *parent;
    int ret;
    ret = copy_user_path(path, user_path, sizeof(path));
    if(ret < 0){
        return ret;
    }
    length = ret;
    fs_namespace_lock();
    ret = resolve_path(path, 0, &lookup);
    if(ret < 0){
        goto out;
    }
    dentry = lookup.look_dentry;
    if(!dentry || !dentry->file_node){
        ret = -ENOENT;
        goto out;
    }
    if(S_ISDIR(dentry->file_node->node_mode)){
        ret = -EISDIR;
        goto out;
    }
    if(path[length - 1] == '/'){
        ret = -ENOTDIR;
        goto out;
    }
    if(dentry->is_mount || dentry->cur_mnt_count || !dentry->parent_dentry){
        ret = -EBUSY;
        goto out;
    }
    parent = dentry->parent_dentry->file_node;
    ret = inode_may_remove(parent, dentry->file_node);
    if(ret){
        goto out;
    }
    if(lookup.look_mnt->mnt_flags & MNT_READONLY){
        ret = -EROFS;
        goto out;
    }
    if(IS_RDONLY(parent) || IS_RDONLY(dentry->file_node)){
        ret = -EROFS;
        goto out;
    }
    if(IS_IMMUTABLE(parent) || IS_APPEND(parent) ||
       IS_IMMUTABLE(dentry->file_node) || IS_APPEND(dentry->file_node)){
        ret = -EPERM;
        goto out;
    }
    if(!parent->inode_ops || !parent->inode_ops->unlink){
        ret = -EOPNOTSUPP;
        goto out;
    }
    ret = parent->inode_ops->unlink(parent, dentry);
out:
    fs_namespace_unlock();
    return ret;
}
