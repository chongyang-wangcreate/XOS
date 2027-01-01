/********************************************************
    
    development start: 2026.11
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
#include "namei.h"

#define REMOVE_DEPTH_MAX 64

typedef struct remove_frame {
    xdentry *entry;
    dlist_t *next;
}rm_frame_t;

static int removable_directory(xdentry *entry)
{
    xinode *node = entry->file_node;
    int access;
    int busy;
    if(entry->parent_dentry == entry || !entry->parent_dentry ||
       entry->is_mount || entry->cur_mnt_count){
        return -EBUSY;
    }
    if(!node || !S_ISDIR(node->node_mode)){
        return -ENOTDIR;
    }
    access = inode_may_remove(entry->parent_dentry->file_node, node);
    if(access){
        return access;
    }
    if(IS_RDONLY(node) || IS_RDONLY(entry->parent_dentry->file_node)){
        return -EROFS;
    }
    if(IS_IMMUTABLE(node) || IS_APPEND(node) ||
       IS_IMMUTABLE(entry->parent_dentry->file_node) ||
       IS_APPEND(entry->parent_dentry->file_node)){
        return -EPERM;
    }
    if(!node->inode_ops || node->inode_ops->rmdir != ramfs_rmdir ||
       !entry->parent_dentry->file_node->inode_ops ||
       entry->parent_dentry->file_node->inode_ops->rmdir != ramfs_rmdir){
        return -EOPNOTSUPP;
    }
    xos_spinlock(&inode_lock);
    busy = node->ref_count || node->context_refs;
    xos_unspinlock(&inode_lock);
    return busy ? -EBUSY : 0;
}

int ramfs_rmdir(xinode *parent, xdentry *entry)
{
    dlist_t *cursor;
    int ret;
    ret = removable_directory(entry);
    if(ret){
        return ret;
    }
    cursor = entry->children_list_head.next;
    while(cursor != &entry->children_list_head){
        xdentry *child = list_entry(cursor, xdentry, ch_at_parent_list);
        cursor = cursor->next;
        if(child->file_node){
            return -ENOTEMPTY;
        }
    }
    while(!list_is_empty(&entry->children_list_head)){
        xdentry *child = list_entry(entry->children_list_head.next, xdentry, ch_at_parent_list);
        xos_spinlock(&dentry_lock);
        list_del(&child->ch_at_parent_list);
        entry->ref_count--;
        xos_unspinlock(&dentry_lock);
        free_dentry_cache(child);
    }
    xos_spinlock(&dentry_lock);
    if(entry->ref_count != 1){
        xos_unspinlock(&dentry_lock);
        return -EBUSY;
    }
    list_del(&entry->ch_at_parent_list);
    xos_unspinlock(&dentry_lock);
    if(parent->link_cnt){
        parent->link_cnt--;
    }
    entry->file_node->link_cnt = 0;
    entry->file_node->unlinked = 1;
    reclaim_unlinked_file(entry);
    return 0;
}

static int check_tree_file(xdentry *entry)
{
    xinode *node;
    xinode *parent;
    int access;

    node = entry->file_node;
    parent = entry->parent_dentry->file_node;
    access = inode_may_remove(parent, node);

    if(access){
        return access;
    }
    if(entry->is_mount || entry->cur_mnt_count){
        return -EBUSY;
    }
    if(!S_ISREG(node->node_mode)){
        return -EOPNOTSUPP;
    }
    if(IS_RDONLY(node) || IS_RDONLY(parent)){
        return -EROFS;
    }
    if(IS_IMMUTABLE(node) || IS_APPEND(node) || IS_IMMUTABLE(parent) || IS_APPEND(parent)){
        return -EPERM;
    }
    if(!parent->inode_ops || parent->inode_ops->unlink != ramfs_unlink){
        return -EOPNOTSUPP;
    }
    return 0;
}

/*
    使用有界显式栈遍历目录树，避免深目录消耗内核调用栈。
    remove 为 0 时只预检查权限、类型和占用状态；为 1 时按子节点优先删除。
    调用方在两次遍历期间持续持有全局锁，防止预检查后目录树被并发修改。
*/
static int walk_remove_tree(xdentry *root, rm_frame_t *frames, int remove)
{
    unsigned int depth = 0;
    int ret;
    rm_frame_t *frame;
    xdentry *entry;
    xdentry *child;

    frames[0].entry = root;
    frames[0].next = root->children_list_head.next;
    for(;;){
        frame = &frames[depth];
        entry = frame->entry;
        ret = inode_permission(entry->file_node, MAY_READ | MAY_WRITE | MAY_EXEC);
        if(ret){
            return ret;
        }
        if(frame->next == &entry->children_list_head){
            if(remove){
                ret = ramfs_rmdir(entry->parent_dentry->file_node, entry);
                if(ret){
                    return ret;
                }
            }
            if(!depth){
                return 0;
            }
            depth--;
            continue;
        }
        child = list_entry(frame->next, xdentry, ch_at_parent_list);
        frame->next = frame->next->next;
        if(!child->file_node){
            continue;
        }
        if(S_ISDIR(child->file_node->node_mode)){
            ret = removable_directory(child);
            if(ret){
                return ret;
            }
            if(depth + 1 == REMOVE_DEPTH_MAX){
                return -ELOOP;
            }
            depth++;
            frames[depth].entry = child;
            frames[depth].next = child->children_list_head.next;
        }else{
            ret = check_tree_file(child);
            if(ret){
                return ret;
            }
            if(remove){
                ret = ramfs_unlink(entry->file_node, child);
                if(ret){
                    return ret;
                }
            }
        }
    }
}

static int remove_directory(const char *user_path, int recursive)
{
    char path[XOS_USER_PATH_SIZE];
    unsigned int length;
    unsigned int end;
    unsigned int start;
    lookup_path_t lookup = {0};
    rm_frame_t *frames = NULL;
    int ret;
    ret = copy_user_path(path, user_path, sizeof(path));
    if(ret < 0){
        return ret;
    }
    length = ret;
    end = length;
    while(end && path[end - 1] == '/') end--;
    start = end;
    while(start && path[start - 1] != '/') start--;
    if(!end){
        return -EBUSY;
    }
    if((end - start == 1 && path[start] == '.') ||
       (end - start == 2 && path[start] == '.' && path[start + 1] == '.')){
        return -EINVAL;
    }
    path[end] = 0;
    if(recursive){
        frames = xos_kmalloc(sizeof(*frames) * REMOVE_DEPTH_MAX);
        if(!frames){
            return -ENOMEM;
        }
    }
    fs_namespace_lock();
    ret = resolve_path(path, 0, &lookup);
    if(ret){
        goto out;
    }
    if(lookup.look_mnt->mnt_flags & MNT_READONLY){
        ret = -EROFS;
        goto out;
    }
    if(!lookup.look_dentry || !lookup.look_dentry->file_node){
        ret = -ENOENT;
        goto out;
    }
    if(lookup.look_dentry == lookup.look_mnt->root_dentry){
        ret = -EBUSY;
        goto out;
    }
    ret = removable_directory(lookup.look_dentry);
    if(ret){
        goto out;
    }
    if(recursive){
        ret = walk_remove_tree(lookup.look_dentry, frames, 0);
        if(!ret){
            ret = walk_remove_tree(lookup.look_dentry, frames, 1);
        }
    }else{
        ret = ramfs_rmdir(lookup.look_dentry->parent_dentry->file_node, lookup.look_dentry);
    }
out:
    fs_namespace_unlock();
    if(frames){
        xos_kfree(frames);
    }
    return ret;
}

int do_sys_rmdir(const char *user_path)
{
    return remove_directory(user_path, 0);
}

int do_sys_rmtree(const char *user_path)
{
    return remove_directory(user_path, 1);
}
