/********************************************************
    
    development Started:2024
    All rights reserved
    author :wangchongyang
    email:rockywang599@gmail.com

    Copyright (c) 2024 - 2028 wangchongyang

    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

********************************************************/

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
#include "setup_map.h"
#include "fs.h"
#include "namei.h"
#include "mount.h"
#include "tick_timer.h"
#include "task.h"
#include "path.h"
#include "xdentry.h"
#include "xos_file.h"
#include "uio.h"

/*
    Starting from simplicity
*/

enum{
    NO_CREATE,
    CREAT_FILE,

};
/*
    检查目标类型、挂载限制和调用者的访问权限。
    acc_mode 是 FMODE 能力位；O_TRUNC 即使搭配只读打开也需要写权限。
*/
static int may_open(lookup_path_t *look_path, int acc_mode,int flag)
{
    xinode *file_node = look_path->look_dentry->file_node;
    xmount_t *mnt = look_path->look_mnt;
    int ret = 0;

	if (!file_node) {
		return -ENOENT;
	}

	if (S_ISLNK(file_node->node_mode)) {
		return -ELOOP;
	}
	
	if (S_ISDIR(file_node->node_mode) && (acc_mode & FMODE_WRITE)) {
		return -EISDIR;
	}

	if (S_ISFIFO(file_node->node_mode) || S_ISSOCK(file_node->node_mode)) {
		flag &= ~O_TRUNC;
	} else if (S_ISBLK(file_node->node_mode) || S_ISCHR(file_node->node_mode)) {
		if (mnt->mnt_flags & MNT_NODEV) {
			return -EACCES;
		}
		flag &= ~O_TRUNC;
	} else if (IS_RDONLY(file_node) &&
	           ((acc_mode & FMODE_WRITE) || (flag & O_TRUNC))) {
		return -EROFS;
	}

	if (IS_APPEND(file_node)) {
		if ((acc_mode & FMODE_WRITE) && !(flag & O_APPEND)) {
			return -EPERM;
		}
		if (flag & O_TRUNC) {
			return -EPERM;
		}
	}
    if(acc_mode & FMODE_EXEC){
        if(!S_ISREG(file_node->node_mode)) {
            return -EACCES;
        }
        if(mnt->mnt_flags & MNT_NOEXEC) {
            return -EACCES;
        }
        ret = inode_permission(file_node, MAY_EXEC);
    }else{
        int mask = 0;
        if(acc_mode & FMODE_READ){
            mask |= MAY_READ;
        }
        if((acc_mode & FMODE_WRITE) || (flag & O_TRUNC)){
            mask |= MAY_WRITE;
        }
        ret = inode_permission(file_node, mask);
    }
    if((mnt->mnt_flags & MNT_READONLY) &&
       ((acc_mode & FMODE_WRITE) || (flag & O_TRUNC)) &&
       !S_ISCHR(file_node->node_mode) && !S_ISBLK(file_node->node_mode)){
        return -EROFS;
    }
    /*
	if (flag & O_NOATIME)
		if (current->fsuid != file_node->uid)
			return -EPERM;
    */
    return ret;
}

/*
    to do lock
*/
struct file *do_open_file(lookup_path_t *look, struct open_flags *op)
{
    xdentry *f_dentry_cache = look->look_dentry;
    xinode *fnode;
    struct file *new_file_ret;
    int error;
    printk(PT_RUN,"%s:%d,look->look_dentry->file_name.path_name=%s\n\r",__FUNCTION__,__LINE__,look->look_dentry->file_name.path_name);
    error = -ENFILE;
    /*
        alloc file
    */
    new_file_ret = xos_kmalloc(sizeof(struct file));
    if(!new_file_ret){
        goto  alloc_fail;
    }
    memset(new_file_ret,0,sizeof(struct file));
    /*
        init file 
    */
    xos_spinlock(&inode_lock);
    xos_spinlock_init(&new_file_ret->f_lock);
    new_file_ret->ref_count = 1;
    new_file_ret->f_flags = op->open_flag;
    new_file_ret->f_mode = op->acc_mode;
    printk(PT_RUN,"WWWWWWWWWW %s:%d,op->acc_mode=%x\n\r",__FUNCTION__,__LINE__,op->acc_mode);
    fnode = f_dentry_cache->file_node;
    if (fnode == NULL) {
        xos_unspinlock(&inode_lock);
        xos_kfree(new_file_ret);
        return NULL; /* 路径查找之后，设备节点可能已被注销。 */
    }
    fnode->ref_count++;
    new_file_ret->f_dentry = f_dentry_cache;
    new_file_ret->f_ops = fnode->file_ops;
    xos_unspinlock(&inode_lock);
    if(!new_file_ret->f_ops){
        printk(PT_RUN,"%s:WWWWWWWWWW %d\n\r",__FUNCTION__,__LINE__);
    }
    /*
        call devfs open crash 
        Because the devfs_open function is undefined
    */
    if (new_file_ret->f_ops && new_file_ret->f_ops->open) {
            error = new_file_ret->f_ops->open(fnode,new_file_ret);
            if (error){
                goto cleanup;
            }
    }
    new_file_ret->f_flags &= ~(O_CREAT | O_EXCL | O_NOCTTY | O_TRUNC);
    printk(PT_RUN,"%s:%d\n\r",__FUNCTION__,__LINE__);

    return new_file_ret;

cleanup:
    xos_spinlock(&inode_lock);
    fnode->ref_count--;
    xos_unspinlock(&inode_lock);
    new_file_ret->f_flags = 0;
    xos_kfree(new_file_ret);

alloc_fail:
    look->ref--;
    
	return NULL;
}

int  do_filp_open(lookup_path_t *path,struct open_flags *op)
{
    int fd = -1;
    int ret = -1;
    struct file *ret_file = NULL;
    ret_file = do_open_file(path, op);
    if(!ret_file){
        return fd;
    }
    fd = alloc_unused_fd(current_task);
    printk(PT_RUN,"%s:%d,fd=%d\n\r",__FUNCTION__,__LINE__,fd);
    if(fd < 0){
        xos_file_put(ret_file);
        return fd;
    }
    ret = file_fd_bind(ret_file,fd);
    if(!ret){
        return fd;
    }
    clear_bit(current_task->files_set.fd_map.bit_start, fd);
    xos_file_put(ret_file);
    return -1;
}

/*
    walk path only
*/

int check_open_file( const char *pathname,lookup_path_t  *look_path,struct open_flags *op)
{
    int ret;
    int fd;
    printk(PT_RUN,"check open start %s:%d\n\r",__FUNCTION__,__LINE__);

    ret = resolve_path((char*)pathname, op->lookup_flags, look_path);
    if(ret < 0){
        printk(PT_DEBUG,"RETRETRETRET%s:%d\n\r",__FUNCTION__,__LINE__);
        return ret;
    }
    if(!look_path->look_dentry || !look_path->look_dentry->file_node){
        return -ENOENT;
    }
    /*
        Attempt to open the file
    */
    ret = may_open(look_path, op->acc_mode,op->open_flag);
    
    if(!ret){

        fd = do_filp_open(look_path,op);
        return fd;

    }
    printk(PT_RUN,"may open fail %s:%d,ret=%d\n\r",__FUNCTION__,__LINE__,ret);
    return ret;
}

int create_open_file( const char *pathname,lookup_path_t  *look_path,struct open_flags *op)
{
    int ret;
    struct open_flags created_op;
    xinode *parent_node;
    xdentry *son_file_dentry;
    /*
        find the parent directory first
        walk path create file node

        发现致命bug, 创建文件也是首先要想检查文件的父目录是否存在，你不确定输入的是否是
        有效目录
        所以它：
        op->lookup_flags |= LOOKUP_FOLLOW;
        ret = resolve_path((char*)pathname, op->lookup_flags, &look_path);
        改成：

        op->lookup_flags |= LOOKUP_PARENT;
        ret = resolve_path((char*)pathname, op->lookup_flags, &look_path);

    */
    /* 已有文件按普通 open 处理；O_EXCL 不跟随最后一个链接。 */
    ret = resolve_path((char *)pathname,
                       (op->open_flag & O_EXCL) ?
                       (op->lookup_flags & ~LOOKUP_FOLLOW) : op->lookup_flags,
                       look_path);
    if (ret == 0) {
        if (op->open_flag & O_EXCL) {
            return -EEXIST;
        }
        ret = may_open(look_path, op->acc_mode, op->open_flag);
        return ret < 0 ? ret : do_filp_open(look_path, op);
    }
    if (ret != -ENOENT) {
        return ret;
    }
    /* 创建普通文件不能接受末尾斜杠，也不能覆盖悬空符号链接。 */
    if (pathname[strlen(pathname) - 1] == '/') {
        return -EISDIR;
    }

    ret = resolve_path((char *)pathname, LOOKUP_PARENT, look_path);
    if (ret < 0) {
        return ret;
    }
    /* 这里只检查末尾分量是否是普通文件名；目标是否存在由下面的 dentry 判断。 */
    if (look_path->path_type != PATH_NORMAL) {
        return -EISDIR;
    }
    parent_node = look_path->look_dentry->file_node;
    if (!parent_node) {
        return -ENOENT;
    }
    if (!S_ISDIR(parent_node->node_mode)) {
        return -ENOTDIR;
    }
    if (IS_RDONLY(parent_node) || (look_path->look_mnt->mnt_flags & MNT_READONLY)) {
        return -EROFS;
    }
    ret = inode_permission(parent_node, MAY_WRITE | MAY_EXEC);
    if(ret < 0){
        return ret;
    }
    if (!parent_node->inode_ops || !parent_node->inode_ops->create) {
        return -EOPNOTSUPP;
    }
    printk(PT_DEBUG,"%s:%d,parent_node_dentry=%s\n\r",__FUNCTION__,__LINE__,look_path->look_dentry->file_name.path_name);

    /*
        获取最后一个路径分量对应的dentry
        /home/test/wcy
        获取的就是wcy对应的 dentry 描述符

        look_path->flags  需要做进一步判断
    */
    ret = lookup_dentry_in_pdentry(&look_path->last_path,
                                   look_path->look_dentry, NULL,
                                   &son_file_dentry);
    if (ret < 0) {
        return ret;
    }
    look_path->look_dentry = son_file_dentry;
    if (son_file_dentry->file_node) {
        return (op->open_flag & O_EXCL) ? -EEXIST : -ELOOP;
    }
    ret = parent_node->inode_ops->create(parent_node, son_file_dentry,
                                          op->mode, look_path);
    if (ret < 0) {
        return ret;
    }
    if (!son_file_dentry->file_node) {
        return -EIO;
    }
    ret = may_open(look_path, 0, op->open_flag & ~O_TRUNC);
    if (ret < 0) {
        return ret;
    }
    /* 新建文件无需再截断；只改变本次 open 的选项，不污染调用方。 */
    created_op = *op;
    created_op.open_flag &= ~O_TRUNC;
    /* 缓存目录项由父目录持有；这里未取得额外引用，不调用 dput。 */
    return do_filp_open(look_path, &created_op);
}

#if 0
int create_open_file( const char *pathname,lookup_path_t  *look_path,struct open

         look_path->flags  需要做进一步判断
     */
    look_path->flags &= ~LOOKUP_PARENT;
    son_file_dentry = lookup_dentry_in_pdentry(&look_path->last_path, look_path->look_dentry, NULL);
    if(!son_file_dentry){
        ret = -ENOMEM;
        goto lookup_fail;
    look_path->look_dentry = son_file_dentry;
    if (!son_file_dentry->file_node)
    {
        printk(PT_DEBUG,"%s:%d,parent_node->inode_ops_addr=%lx\n\r",__FUNCTION__,__LINE__,(unsigned long)parent_node->inode_ops);
        if(!parent_node->inode_ops->create){
            printk(PT_DEBUG,"%s:%d,SSSSSSSSSSSSSSSSS parent_name=%s\n\r",__FUNCTION__,__LINE__,look_path->look_dentry->file_name.path_name);
        }
        if(parent_node->inode_ops->create){

            printk(PT_DEBUG,"%s:%d,parent_name=%s\n\r",__FUNCTION__,__LINE__,look_path->look_dentry->file_name.path_name);
            printk(PT_DEBUG,"%s:%d,parent_node->inode_ops=%lx\n\r",__FUNCTION__,__LINE__,(unsigned long)parent_node->inode_ops);
            ret = parent_node->inode_ops->create(parent_node, son_file_dentry, mode, look_path);
            if(ret){
                goto  create_fail;
            }

            op->open_flag &= ~O_TRUNC;
            ret = may_open(look_path, op->acc_mode,op->open_flag);
            if(!ret){

                do_filp_open(look_path,op);

            }else{
                 goto  may_open_fail;
            }
        }

    }else{
        /*
            file already exist
        */
        printk(PT_DEBUG,"%s:%d,node->name=%s,file inode alread exist\n\r",__FUNCTION__,__LINE__,look_path->look_dentry->file_name.path_name);
        fd = do_filp_open(look_path,op);
        if(fd < 0){
            goto do_filp_open_fail;
        }
    printk(PT_DEBUG,"%s:%d\n\r",__FUNCTION__,__LINE__);
    dput(son_file_dentry);

do_filp_open_fail:

may_open_fail:
    printk(PT_DEBUG,"%s:%d\n\r",__FUNCTION__,__LINE__);

create_fail:

lookup_fail:
reslove_path_fail:
    return fd;
}
#endif
/*
    2024.12.26 21:37
    后续注释全部使用英文
*/
/*
    2024.12.27 21:48
    int fd = build_open_flags(flags, mode, &op);
    tmp = getname(filename);
    fd = get_unused_fd_flags(flags);
    struct file *f = vfs_open(dfd, tmp, &op);
    fd_install(fd, f);

    1.如果没有定义O_CREAT标志.只要查找文件系统中结点是否存在就可以了
    
    2.如果定义了O_CREAT标志.则先查找父结点,判断查找是否成功
      到父目录中查找是否有该结点.如果没有该结点就会创建相应的dentry但dentry->d_inode为空
      dentry->d_inode为空.说明这个结点是新建的,创建新节点，增加节点引用计数


    3.结点原本就存在的情况，则返回节点已存在错误

    4.如果是挂载目录.则跳转到挂载文件系统的根目录
    if (d_mountpoint(dentry)) {
        error = -ELOOP;

        if (flag & O_NOFOLLOW)

        goto exit_dput;

        while (__follow_down(&nd->mnt,&dentry) && d_mountpoint(dentry));

        }
   5.
        如果结点是一个符号链接

        if (dentry->d_inode->i_op && dentry->d_inode->i_op->follow_link)

        goto do_link;

        dput(nd->dentry);

        nd->dentry = dentry;

        error = -EISDIR;

   6.如果结点是一个目录，出错退出
    if (dentry->d_inode && S_ISDIR(dentry->d_inode->i_mode))

    goto exit;


    Negative dentry, just create the file 
*/

int vfs_open(int dfd, const char *pathname, struct open_flags *op)
{
    lookup_path_t look_path = {0};

    if(!(op->open_flag & O_CREAT)){
        /*
            walk path only
        */
        return check_open_file(pathname, &look_path, op);

    }else{
        return create_open_file(pathname, &look_path, op);
    }
}

/*
    ELF 加载通过 FMODE_EXEC 检查执行权限，不把执行访问等同于普通读访问。
    路径解析和打开引用建立期间持全局锁，避免与删除、重命名交错。
*/
int xos_open_exec(char *path)
{
    struct open_flags options = {0};
    int result;
    options.lookup_flags = LOOKUP_FOLLOW;
    options.acc_mode = FMODE_EXEC;
    fs_namespace_lock();
    result = vfs_open(0, path, &options);
    fs_namespace_unlock();
    return result;
}


/*
    将用户的打开标志转换为 VFS 选项，再串行执行路径查找和创建/打开。
    mode 是新文件权限，与 acc_mode 表示的本次读写能力不同。
*/
int  xos_vfs_open(char *path_name,int flags, int mode)
{
    int fd = 0;
    int dfd = 0;;
    int acc_mode = 0;
    int lookup_flags = 0;
    struct open_flags op;
    /*
        O_RDONLY/O_WRONLY/O_RDWR 的低两位分别为 0/1/2，
        ACC_MODE 转换后为 FMODE_READ/FMODE_WRITE/二者组合，即 1/2/3。
    */
    acc_mode = ACC_MODE(flags);
    printk(PT_RUN,"%s:%d,acc_mode=%x,\n\r",__FUNCTION__,__LINE__,acc_mode);
    if (flags & O_DIRECTORY){
        lookup_flags |= LOOKUP_DIRECTORY;
    }
    if (!(flags & O_NOFOLLOW)){
        lookup_flags |= LOOKUP_FOLLOW;
    }
    
    op.lookup_flags = lookup_flags;
    op.open_flag = flags;
    op.mode = mode & S_IALLUGO;
    op.acc_mode = acc_mode;
    fs_namespace_lock();
	fd = vfs_open(dfd, path_name, &op);
    fs_namespace_unlock();
    return fd;

}
/*
    确定一下行为动作：
    1.文件存在时，创建文件如何操作，截断文件。
    2.文件不存在只打开文件，则打开失败。

    最关键的一部先walk path

    2024.12:27  21:36
    写着写着就偏离自己规划的实现和格式，开发过程中遇到问题,后续需要反复思考
    后续慢慢完善，慢慢解决问题，先简单实现open 操作
    
*/

int do_sys_open(char *path_name,int flags, int mode)
{
    int fd;
    printk(PT_RUN,"%s:%d,path_name=%s,flags=%d\n",__FUNCTION__,__LINE__,path_name,flags);

    fd = xos_vfs_open(path_name, flags,mode);
    if(fd < 0){
        return fd;
    }

    printk(PT_RUN,"%s:%d,path_name=%s,flags=%d\n",__FUNCTION__,__LINE__,path_name,flags);
    return fd;
}


int sys_fchmodat(int dfd, const char  *filename, unsigned short mode)
{

    return 0;
}

/*
    int can_read_file(struct inode *inode) {
    return (inode->i_mode & S_IRUGO) || capable(CAP_DAC_READ_SEARCH);
}
 
// 检查当前进程是否可以写入文件
int can_write_file(struct inode *inode) {
    return (inode->i_mode & S_IWUGO) || capable(CAP_DAC_OVERRIDE);
}
 
// 检查当前进程是否可以执行文件
int can_execute_file(struct inode *inode) {
    return (inode->i_mode & S_IXUGO) || capable(CAP_DAC_READ_SEARCH);
}
*/


int check_perm(xinode * inode, struct file * file, int type){

    int error = 0;
    if (file->f_mode & FMODE_WRITE){
        if (!(inode->node_mode & S_IWUGO)){
            goto Eaccess;
        }
    }

    if (file->f_mode & FMODE_READ){
        if (!(inode->node_mode & S_IRUGO)){
            goto Eaccess;
        }
    }
    goto done;
Eaccess:
    
    error = -EINVAL;
    goto done;
done:

    return error;

}

void get_pg_index_page(struct address_space *file_space, unsigned long pg_index)
{
    

}


void pagecache_file_size_extended(xinode *inode, loff_t from, loff_t to){

    unsigned long pg_index;
    struct address_space *file_space = &inode->cache_space;
    pg_index = from >> PAGE_SHIFT;
    get_pg_index_page(file_space,pg_index);

}

void pagecache_truncate(xinode *inode, loff_t newsize){

        
}


int simple_setattr(xdentry *new_dentry, struct iattr *attr_block)
{
    xinode *cur_node = new_dentry->file_node;
    if (attr_block->ia_valid & ATTR_SIZE){

        if(attr_block->ia_size > cur_node->file_size){
            pagecache_file_size_extended(cur_node, cur_node->file_size, attr_block->ia_size);
        }
        pagecache_truncate(cur_node, cur_node->file_size);
    }
    if (attr_block->ia_valid & ATTR_MODE){
        cur_node->node_mode = attr_block->ia_mode;
    }

    return 0;
}
/*
    在全局锁内完成路径解析、属主检查和权限更新，失败路径统一解锁。
    非 root 且不属于文件组的调用者不能通过 chmod 保留或设置 setgid。
*/
int do_sys_chmod(const char *path_name,int mode)
{
    extern xfile_ops_t tmpfs_file_ops;
    char path[XOS_USER_PATH_SIZE];
    lookup_path_t lookup = {0};
    struct iattr attributes = {0};
    xinode *node;
    int result = copy_user_path(path, path_name, sizeof(path));
    if(result < 0){
        return result;
    }
    fs_namespace_lock();
    result = resolve_path(path, LOOKUP_FOLLOW, &lookup);
    if(result < 0){
        goto out;
    }
    node = lookup.look_dentry->file_node;
    if(IS_RDONLY(node) || (lookup.look_mnt->mnt_flags & MNT_READONLY)){
        result = -EROFS;
        goto out;
    }
    if(IS_IMMUTABLE(node) || IS_APPEND(node)){
        result = -EPERM;
        goto out;
    }
    if(current_task->credentials.euid != 0 &&
       current_task->credentials.euid != node->uid){
        result = -EPERM;
        goto out;
    }
    if(current_task->credentials.euid != 0 &&
       current_task->credentials.egid != node->gid){
        mode &= ~S_ISGID;
    }
    attributes.ia_mode = (node->node_mode & ~S_IALLUGO) | (mode & S_IALLUGO);
    attributes.ia_valid = ATTR_MODE;
    if(node->inode_ops && node->inode_ops->setattr){
        result = node->inode_ops->setattr(lookup.look_dentry, &attributes);
    }else if((S_ISREG(node->node_mode) && node->file_ops == &tmpfs_file_ops) ||
             (S_ISDIR(node->node_mode) && node->inode_ops &&
              node->inode_ops->rename == ramfs_rename)){
        result = simple_setattr(lookup.look_dentry, &attributes);
    }else{
        result = -EOPNOTSUPP;
    }
out:
    fs_namespace_unlock();
    return result;
}
