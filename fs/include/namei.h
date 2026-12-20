#ifndef __XOS_NAMEI_H__
#define __XOS_NAMEI_H__

struct xos_inode;
struct xos_dentry;

void fs_namespace_lock(void);
void fs_namespace_unlock(void);
int inode_permission(struct xos_inode *node, int mask);
int inode_may_remove(struct xos_inode *parent, struct xos_inode *node);
int ramfs_unlink(struct xos_inode *parent, struct xos_dentry *entry);
void reclaim_unlinked_file(struct xos_dentry *entry);
int do_sys_unlink(const char *user_path);
int ramfs_rmdir(struct xos_inode *parent, struct xos_dentry *entry);
//int do_sys_rmdir(const char *user_path);
//int do_sys_rmtree(const char *user_path);
//int do_sys_rename(const char *old_path, const char *new_path);
int ramfs_rename(struct xos_dentry *source, struct xos_dentry *parent,
                 struct xos_dentry *target, const path_name_t *name);

#endif
