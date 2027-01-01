/********************************************************
    
    development start: 2026.11.22
    All rights reserved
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

#include "types.h"
#include "list.h"
#include "bit_map.h"
#include "spinlock.h"
#include "xos_mutex.h"
#include "fs.h"
#include "mount.h"
#include "xdentry.h"
#include "path.h"
#include "error.h"
#include "string.h"
#include "uio.h"
#include "namei.h"

static int copy_rename_path(const char *user, char *path, int *trailing)
{
    int ret;
    unsigned int length;

    ret = copy_user_path(path, user, XOS_USER_PATH_SIZE);

    if(ret < 0){
        return ret;
    }
    length = ret;
    *trailing = path[length - 1] == '/';
    while(length > 1 && path[length - 1] == '/') {
        path[--length] = 0;
    }
    return 0;
}

static int rename_parent(char *path, lookup_path_t *lookup)
{
    int ret = resolve_path(path, LOOKUP_PARENT, lookup);
    if(ret){
        return ret;
    }
    if(lookup->path_type == PATH_ROOT){
        return -EBUSY;
    }
    if(lookup->path_type != PATH_NORMAL){
        return -EINVAL;
    }
    if(!lookup->look_dentry->file_node){
        return -ENOENT;
    }
    if(!S_ISDIR(lookup->look_dentry->file_node->node_mode)){
        return -ENOTDIR;
    }
    if(lookup->last_path.len >= XOS_DENTRY_NAME_MAX){
        return -ENAMETOOLONG;
    }
    return 0;
}

static int writable_rename_node(xinode *node)
{
    if(IS_RDONLY(node)){
        return -EROFS;
    }
    if(IS_IMMUTABLE(node) || IS_APPEND(node)){
        return -EPERM;
    }
    return 0;
}

/*
    调用方持有文件系统全局锁，先移除可替换的目标，再移动源目录项。
    跨父目录移动时同步更新父目录引用及目录链接计数，不复制文件内容。
*/
int ramfs_rename(xdentry *source, xdentry *parent, xdentry *target,
                  const path_name_t *name)
{
    xdentry *old_parent = source->parent_dentry;
    int directory = S_ISDIR(source->file_node->node_mode);
    int ret;
    if(target && target->file_node){
        if(S_ISDIR(target->file_node->node_mode)){
            ret = ramfs_rmdir(parent->file_node, target);
        }
        else{
            ret = ramfs_unlink(parent->file_node, target);
        }
        if(ret){
            return ret;
        }
    }else if(target){
        xos_spinlock(&dentry_lock);
        list_del(&target->ch_at_parent_list);
        parent->ref_count--;
        xos_unspinlock(&dentry_lock);
        free_dentry_cache(target);
    }
    xos_spinlock(&dentry_lock);
    list_del(&source->ch_at_parent_list);
    if(old_parent != parent){
        old_parent->ref_count--;
        parent->ref_count++;
        source->parent_dentry = parent;
        if(directory){
            if(old_parent->file_node->link_cnt){
                old_parent->file_node->link_cnt--;
            }
            parent->file_node->link_cnt++;
        }
    }
    memcpy(source->name_buf, name->path_name, name->len);
    source->name_buf[name->len] = 0;
    source->file_name.path_name = source->name_buf;
    source->file_name.len = name->len;
    list_add_back(&source->ch_at_parent_list, &parent->children_list_head);
    xos_unspinlock(&dentry_lock);
    return 0;
}

/*
    在同一临界区内解析源和目标、检查权限及目录层级关系，再执行重命名。
    不允许跨挂载点移动，也不允许把目录移动到自己的子目录中。
    所有持锁后的失败分支统一到 out 解锁，避免部分检查失败后遗留全局锁。
*/
int do_sys_rename(const char *old_path, const char *new_path)
{
    char old_name[XOS_USER_PATH_SIZE];
    char new_name[XOS_USER_PATH_SIZE];
    lookup_path_t old_lookup = {0};
    lookup_path_t new_lookup = {0};
    xdentry *src_dentry;
    xdentry *dst_dentry;
    xdentry *parent;
    xdentry *cur_dentry;
    xinode *old_node;
    xinode *new_node;
    int old_trailing;
    int new_trailing;
    int ret = copy_rename_path(old_path, old_name, &old_trailing);
    if(ret){
        return ret;
    }
    ret = copy_rename_path(new_path, new_name, &new_trailing);
    if(ret){
        return ret;
    }
    fs_namespace_lock();
    ret = rename_parent(old_name, &old_lookup);
    if(ret){
        goto out;
    }
    ret = rename_parent(new_name, &new_lookup);
    if(ret){
        goto out;
    }
    old_node = old_lookup.look_dentry->file_node;
    parent = new_lookup.look_dentry;
    new_node = parent->file_node;
    src_dentry = find_in_pdentry_unlock(old_lookup.look_dentry, &old_lookup.last_path);
    if(src_dentry && (src_dentry->is_mount || src_dentry->cur_mnt_count)){
        ret = -EBUSY;
        goto out;
    }
    if(old_lookup.look_mnt != new_lookup.look_mnt || old_node->p_super != new_node->p_super){
        ret = -EXDEV;
        goto out;
    }
    ret = writable_rename_node(old_node);
    if(!ret){
        ret = writable_rename_node(new_node);
    }
    if(ret){
        goto out;
    }
    if(!old_node->inode_ops || old_node->inode_ops->rename != ramfs_rename ||
       !new_node->inode_ops || new_node->inode_ops->rename != ramfs_rename){
        ret = -EOPNOTSUPP;
        goto out;
    }
    if(!src_dentry || !src_dentry->file_node){
        ret = -ENOENT;
        goto out;
    }
    if(src_dentry == old_lookup.look_mnt->root_dentry || src_dentry->parent_dentry == src_dentry){
        ret = -EBUSY;
        goto out;
    }
    dst_dentry = find_in_pdentry_unlock(parent, &new_lookup.last_path);
    ret = inode_may_remove(old_node, src_dentry->file_node);
    if(!ret){
        ret = inode_permission(new_node, MAY_WRITE | MAY_EXEC);
    }
    if(!ret && dst_dentry && dst_dentry->file_node){
        ret = inode_may_remove(new_node, dst_dentry->file_node);
    }
    if(!ret && (old_lookup.look_mnt->mnt_flags & MNT_READONLY)){
        ret = -EROFS;
    }
    if(!ret && S_ISDIR(src_dentry->file_node->node_mode) && old_node != new_node){
        ret = inode_permission(src_dentry->file_node, MAY_WRITE);
    }
    if(ret){
        goto out;
    }
    if(dst_dentry && (dst_dentry->is_mount || dst_dentry->cur_mnt_count)){
        ret = -EBUSY;
        goto out;
    }
    if(!S_ISREG(src_dentry->file_node->node_mode) && !S_ISDIR(src_dentry->file_node->node_mode)){
        ret = -EOPNOTSUPP;
        goto out;
    }
    if(old_trailing && !S_ISDIR(src_dentry->file_node->node_mode)){
        ret = -ENOTDIR;
        goto out;
    }
    if(new_trailing){
        if(!dst_dentry || !dst_dentry->file_node){
            ret = -ENOENT;
        }
        else if(!S_ISDIR(dst_dentry->file_node->node_mode)){
            ret = -ENOTDIR;
        }
        if(ret){
            goto out;
        }
    }
    ret = writable_rename_node(src_dentry->file_node);
    if(!ret && dst_dentry && dst_dentry->file_node){
        ret = writable_rename_node(dst_dentry->file_node);
    }
    if(ret){
        goto out;
    }
    if(src_dentry == dst_dentry){
        ret = 0;
        goto out;
    }
    if(S_ISDIR(src_dentry->file_node->node_mode)){
        for(cur_dentry = parent; cur_dentry; cur_dentry = cur_dentry->parent_dentry){
            if(cur_dentry == src_dentry){
                ret = -EINVAL;
                goto out;
            }
            if(cur_dentry == cur_dentry->parent_dentry){
                break;
            }
        }
    }
    if(dst_dentry && dst_dentry->file_node){
        if(S_ISDIR(src_dentry->file_node->node_mode) && !S_ISDIR(dst_dentry->file_node->node_mode)){
            ret = -ENOTDIR;
        }
        else if(!S_ISDIR(src_dentry->file_node->node_mode) && S_ISDIR(dst_dentry->file_node->node_mode)){
            ret = -EISDIR;
        }
        else if(!S_ISREG(dst_dentry->file_node->node_mode) && !S_ISDIR(dst_dentry->file_node->node_mode)){
            ret = -EOPNOTSUPP;
        }
        if(ret){
            goto out;
        }
    }
    ret = old_node->inode_ops->rename(src_dentry, parent, dst_dentry, &new_lookup.last_path);
out:
    fs_namespace_unlock();
    return ret;
}
