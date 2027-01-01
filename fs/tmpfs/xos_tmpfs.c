/********************************************************
    
    development started: 2025
    All rights reserved
    author :wangchongyang
    email:rockywang599@gmail.com
    
    Copyright (c) 2025 - 2028 wangchongyang

    This program is free software; you can redistribute it and/or modify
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
#include "error.h"
#include "string.h"
#include "printk.h"
#include "bit_map.h"
#include "spinlock.h"
#include "xos_mutex.h"
#include "xos_kern_def.h"
#include "bit_map.h"
#include "xos_cache.h"
#include "xos_vfs.h"
#include "fs.h"
#include "namei.h"
#include "xos_char_dev.h"
#include "stat.h"
#include "path.h"
#include "xos_page.h"
#include "xos_zone.h"
#include "tick_timer.h"
#include "task.h"
#include "uio.h"
#include "xos_file.h"
#include "xnode.h"
#include "xos_fcntl.h"

enum{
    IO_READ,
    IO_WRITE,

};
/*
    2024.12.29 简单实现tmpfs,由于是内存文件系统
    不用考虑 磁盘数据同步，休眠，IO commit提交，从简单开始实现
*/
 xfile_ops_t tmpfs_file_ops;
 xinode_ops_t tmpfs_dir_fnode_ops;
typedef struct uio_msg
{
    void  *buf_base;
    int len;
    int left_size; /*剩余字节数*/
    int read_size; /*读取成功的函数*/
}uio_msg_t;

typedef struct kio {
    struct file		*kfilp;
    long			ki_pos;
    void			*private;
    int			ki_flags;
    u16			ki_hint;
    u16			ki_ioprio; /* See linux/ioprio.h */
    int         nr_segs;
    uio_msg_t   uio_seg;

}kio_t;


#define MAX_PAGE_NR  246
#define BLOCK_SIZE   4096
xos_page_t tmpfs_block[5][BLOCK_SIZE];
static  char zero_page[PAGE_SIZE];

/*
    xos  定义了 dentry_cache   ,xnode_cache,等，
    新加入page_cache 

*/


xinode* alloc_tmpfs_node_init(xsuperblock * super,int mode,devno_t dev)
{
    xinode *inode = NULL;
    inode = alloc_cache_xinode();
    if(!inode){
         return NULL;
    }
    printk(PT_DEBUG,"%s:%d,inode=%lx\n\r",__FUNCTION__,__LINE__,(unsigned long)inode);
    inode->devno = dev;
    inode->node_mode = mode;
    inode->block_count = 0;
    inode->p_super = super;
//  inode->ref_count++;
    list_init(&inode->bind_xsuper_list);
     /*
        mode 用来区分是那种文件类型
     */
     switch(mode & S_IFMT){
        case S_IFREG:

 //         inode->inode_ops = &tmpfs_file_fnode_ops;
            inode->file_ops = &tmpfs_file_ops;
            printk(PT_DEBUG,"%s:%d\n\r",__FUNCTION__,__LINE__);
            break;

        case S_IFDIR:
            
            inode->inode_ops = &tmpfs_dir_fnode_ops;
            if(inode->inode_ops->create){
                printk(PT_DEBUG,"%s:%d,inode->inode_ops_addr=%lx  XXXXXXXXXXXcreate exist\n\r",__FUNCTION__,__LINE__,(unsigned long)inode->inode_ops);
            }
//          inode->file_ops = &simple_dir_ops;
            printk(PT_DEBUG,"%s:%d\n\r",__FUNCTION__,__LINE__);
            break;
        
        case S_IFLNK:
            break;
        default:
            special_xnode_init(inode,mode,dev);
            break;
     }
     return inode;
     
}

int tmpfs_new_fnode(xinode *parent_node, xdentry *dentry_cache,
    int mode, devno_t dev)
{
    xinode *fnode;
    struct task_struct *task;
    int error = -ENOSPC;
    /*
        防并发操作
    */
    printk(PT_DEBUG,"%s:%d,dentry_cache->file_name.path_name=%s\n\r",__FUNCTION__,__LINE__,dentry_cache->file_name.path_name);
    fnode = alloc_tmpfs_node_init(parent_node->p_super, mode, dev);
    if (fnode) {
        task = current_task;
        fnode->uid = task ? task->credentials.euid : 0;
        fnode->gid = task ? task->credentials.egid : 0;
        if (parent_node->node_mode & S_ISGID) {
                fnode->gid = parent_node->gid;
                if (S_ISDIR(mode)){
                fnode->node_mode |= S_ISGID;
                }
        }
        dentry_cache->file_node = fnode;
        printk(PT_DEBUG,"%s:%d,fnode_addr=%lx,inode_dentry=%s,parent_node_ops_add=%lx\n\r",__FUNCTION__,__LINE__,(unsigned long)fnode,dentry_cache->file_name.path_name,(unsigned long)dentry_cache->file_node->inode_ops);
        
        printk(PT_DEBUG,"%s:%d,parent_node=%s,parent_node_addr=%lx\n\r",__FUNCTION__,__LINE__,dentry_cache->file_name.path_name,(unsigned long)parent_node);
        error = 0;
    }

    return error;
}


void xos_clear_cached_pages(xinode *node)
{
    xos_page_t *page;
    dlist_t *head = &node->cache_space.page_list_head;
    for(;;){
        xos_spinlock(&node->cache_space.pg_lock);
        if(list_is_empty(head)){
            xos_unspinlock(&node->cache_space.pg_lock);
            break;
        }
        page = list_entry(head->next, xos_page_t, attach_cache_list);
        list_del(&page->attach_cache_list);
        node->cache_space.nr_pages--;
        xos_unspinlock(&node->cache_space.pg_lock);
        xos_free_page((void *)PHY_TO_VIRT(XOS_PAGE_TO_PHY(page)));
    }
}

int tmpfs_open(struct xos_inode *fs_node, struct file * filp)
{
    printk(PT_DEBUG,"%s:%d\n\r",__FUNCTION__,__LINE__);
    filp->private_data = fs_node;
    if((filp->f_flags & O_TRUNC) && (filp->f_mode & FMODE_WRITE)){
        xos_clear_cached_pages(fs_node);
        fs_node->file_size = 0;
    }
    return 0;
}
int tmpfs_create(struct xos_inode *parent_node,struct xos_dentry *inode_dentry,int mode, struct fs_path_lookup *lookup)
{
    printk(PT_DEBUG,"%s:%d\n\r",__FUNCTION__,__LINE__);
    tmpfs_new_fnode(parent_node, inode_dentry, mode | S_IFREG, 0);
    return 0;
}

int tmpfs_mkdir(struct xos_inode *parent_node,struct xos_dentry *inode_dentry,int mode)
{
    int retval = tmpfs_new_fnode(parent_node, inode_dentry, mode | S_IFDIR, 0);

    printk(PT_DEBUG,"%s:%d,parent_node_addr=%lx,inode_dentry->name=%s\n\r",__FUNCTION__,__LINE__,(unsigned long)parent_node,inode_dentry->file_name.path_name);
    if (!retval){
        parent_node->link_cnt++;
    }

    return retval;
}


static struct xos_dentry * tmpfs_lookup (struct xos_inode *parent_node,struct xos_dentry *parent_dentry, struct fs_path_lookup *lookup_path)
{


    return NULL;
}

/*
    linux kernel:
    index = *ppos >> PAGE_SHIFT;
    prev_index = ra->prev_pos >> PAGE_SHIFT;
    prev_offset = ra->prev_pos & (PAGE_SIZE-1);
    last_index = (*ppos + iter->count + PAGE_SIZE-1) >> PAGE_SHIFT;
    offset = *ppos & ~PAGE_MASK;
    for (;;){
        struct page *page;
        pgoff_t end_index;
        loff_t isize;
        unsigned long nr, ret;
        if (!page) {
            if (iocb->ki_flags & IOCB_NOWAIT)
				goto would_block;
			page_cache_sync_readahead(mapping,
					ra, filp,
					index, last_index - index);
			page = find_get_page(mapping, index);
			if (unlikely(page == NULL))
				goto no_cached_page;
		}

        ret = copy_page_to_iter(page, offset, nr, iter);
		offset += ret;
		index += offset >> PAGE_SHIFT;
		offset &= ~PAGE_MASK;
		prev_offset = offset;

		isize = i_size_read(inode);
		end_index = (isize - 1) >> PAGE_SHIFT;
		if (unlikely(!isize || index > end_index)) {
			put_page(page);
			goto out;
		}
		
    }
*/
struct page_desc *get_cache_page(xinode *x_node,unsigned long index, void *data,int mode)
{
    dlist_t *head = &x_node->cache_space.page_list_head;
    xos_spinlock_t *lock = &x_node->cache_space.pg_lock;
    dlist_t *cursor;
    xos_page_t *page;
    xos_page_t *allocated = NULL;
    void *address;

    for(;;){
        xos_spinlock(lock);
        list_for_each(cursor, head){
            page = list_entry(cursor, xos_page_t, attach_cache_list);
            if(page->page_num == index){
                xos_unspinlock(lock);
                if(allocated){
                    xos_free_page((void *)PHY_TO_VIRT(XOS_PAGE_TO_PHY(allocated)));
                }
                return page;
            }
        }
        if(allocated){
            list_add_back(&allocated->attach_cache_list, head);
            x_node->cache_space.nr_pages++;
            xos_unspinlock(lock);
            return allocated;
        }
        xos_unspinlock(lock);
        if(mode != IO_WRITE){
            return NULL;
        }
        address = xos_get_free_page(0, 0);
        if(!address){
            return NULL;
        }
        allocated = XOS_PFN_TO_PAGE((V2P(address) >> PAGE_SHIFT));
        allocated->page_num = index;
        memset(address, 0, PAGE_SIZE);
    }
}


struct page_desc *add_cache_page(unsigned long index, void *data)
{


    return NULL;
}


struct page_desc *del_cache_page(unsigned long index, void *data)
{


    return NULL;
}

static void *get_virt_addr_by_page(struct page_desc *page)
{
    void *kaddr;
    kaddr =  PHY_TO_VIRT((XOS_PAGE_TO_PHY(page)));
    return kaddr;
}



long tmpfs_read(struct file *filp, char *buf, size_t count, long *position)
{
    xinode *node = filp->f_dentry->file_node;
    struct page_desc *page;
    char *source;
    uint64 uncopied_bytes;
    size_t done = 0;
    uint64 offset;
    size_t chunk;

    if(*position < 0){
        return -EINVAL;
    }
    if((uint64)*position >= node->file_size){
        return 0;
    }
    if(count > node->file_size - (uint64)*position){
        count = node->file_size - (uint64)*position;
    }
    while(done < count){
        offset = (uint64)*position & (PAGE_SIZE - 1);
        chunk = PAGE_SIZE - offset;
        page = get_cache_page(node,(uint64)*position >> PAGE_SHIFT, filp, IO_READ);
        if(page == NULL){
            source = zero_page;
        }else{
            source = get_virt_addr_by_page(page);
        }
       
        if(chunk > count - done){
            chunk = count - done;
        }
        uncopied_bytes = copy_to_user(buf + done, source + offset, chunk);
        done += chunk - uncopied_bytes;
        *position += chunk - uncopied_bytes;
        if(uncopied_bytes){
            return done ? (long)done : -EFAULT;
        }
    }
    return done;
}

long tmpfs_write(struct file *filp, const char *buf, size_t count, long *position)
{
    xinode *node = filp->f_dentry->file_node;
    size_t done = 0;
    uint64 offset;
    size_t chunk;
    struct page_desc *page;
    uint64 uncopied_bytes;
    int error = -EFAULT;
    if(*position < 0){
        return -EINVAL;
    }
    if(!count){
        return 0;
    }
    if((uint64)*position >= 0xffffffffUL){
        return -EFBIG;
    }
    if(count > 0xffffffffUL - (uint64)*position){
        count = 0xffffffffUL - (uint64)*position;
    }
    while(done < count){
        offset = (uint64)*position & (PAGE_SIZE - 1);
        chunk = PAGE_SIZE - offset;
        page = get_cache_page(node,(uint64)*position >> PAGE_SHIFT, filp, IO_WRITE);

        if(!page){
            error = -ENOSPC;
            break;
        }
        if(chunk > count - done){
            chunk = count - done;
        }
        uncopied_bytes = copy_from_user(get_virt_addr_by_page(page) + offset,
                                  buf + done, chunk);
        done += chunk - uncopied_bytes;
        *position += chunk - uncopied_bytes;
        if(uncopied_bytes){
            break;
        }
    }
    if(done && (uint64)*position > node->file_size){
        node->file_size = *position;
    }
    return done ? (long)done : error;
}

/*
    面向内核缓冲区的读取入口，供 ELF 加载等路径使用，不做用户地址复制。
    按页读取，未分配页按零填充；position 由调用方传入并按实际读取量推进。
*/
static long tmpfs_read_kernel(struct file *filp, char *buffer, size_t count,
                              long *position)
{
    xinode *node = filp->f_dentry->file_node;
    size_t done = 0;
    uint64 offset;
    size_t chunk;
    struct page_desc *page;

    if(*position < 0){
        return -EINVAL;
    }
    if((uint64)*position >= node->file_size){
        return 0;
    }
    if(count > node->file_size - (uint64)*position){
        count = node->file_size - (uint64)*position;
    }
    while(done < count){
        offset = (uint64)*position & (PAGE_SIZE - 1);
        chunk = PAGE_SIZE - offset;
        page = get_cache_page(node, (uint64)*position >> PAGE_SHIFT,filp, IO_READ);
        if(chunk > count - done){
            chunk = count - done;
        }
        if(page){
            memcpy(buffer + done, get_virt_addr_by_page(page) + offset, chunk);
        }
        else{
            memset(buffer + done, 0, chunk);
        }
        done += chunk;
        *position += chunk;
    }
    return done;
}

xfile_ops_t tmpfs_file_ops = {
    .open       = tmpfs_open,
    .read       = tmpfs_read,
    .read_kernel = tmpfs_read_kernel,
    .write      = tmpfs_write,
    .llseek     = generic_ram_file_llseek,

};

xinode_ops_t tmpfs_dir_fnode_ops = {
    .create     = tmpfs_create,
    .mkdir		= tmpfs_mkdir,
    .lookup		= tmpfs_lookup,
    .unlink     = ramfs_unlink,
    .rename     = ramfs_rename,
    .rmdir      = ramfs_rmdir,

};


void tmpfs_super_init(xsuperblock * super,int flags,void *data)
{
    memset(super, 0, sizeof(*super));
    super->block_size = PAGE_SIZE;
    super->mount_behavior = flags;
    super->maigc = TMPFS_MAGIC;
    list_init(&super->inode_list);
//  super->super_ops = NULL;
    super->ref_count = 1; 
    xos_spinlock_init(&super->lock);
    
}



/*
    主要工作申请对应文件系统的superblock inode  ,dentry初始化
    path_name_t root_name; 这个存在问题
*/
xsuperblock *init_file_tmpfs(struct xos_vfs_file_type *fs_name,int flags,const char *dev_name,void *data)
{
    xsuperblock *tmpfs_super = NULL;
    xinode *root_inode;
    xdentry *root_dentry;
    path_name_t *root_name = NULL;;

    tmpfs_super =  xos_kmalloc(sizeof(xsuperblock));
    if(!tmpfs_super){
        
        goto alloc_super_fail;
    }
    /*init super*/
    tmpfs_super_init(tmpfs_super,flags,(void*)data);
    /*
        给文件系统的根创建文件节点root_inode,并初始化
    */
    root_name = xos_kmalloc(sizeof(path_name_t));
    if(!root_name){
        goto alloc_name_fail;
    }
    root_name->path_name = (unsigned char*)"/tmp";
    root_name->len = strlen("/tmp");
    root_inode = alloc_tmpfs_node_init(tmpfs_super,S_IFDIR | 0755,0);
    if(root_inode == NULL){
        goto alloc_node_fail;
    }

    printk(PT_DEBUG,"%s:%d\n\r",__FUNCTION__,__LINE__);
    root_dentry = xdentry_cache_alloc_init(NULL,root_name);
    if(!root_dentry){
        goto xdentry_alloc_fail;
    }
    root_dentry->file_node =  root_inode;
    tmpfs_super->root_dentry = root_dentry;
    tmpfs_super->mount_behavior |= MS_ACTIVE; /*MS_ACTIVE*/

    
    return tmpfs_super;
xdentry_alloc_fail:
    free_cache_xinode(root_inode);
alloc_node_fail:
    xos_kfree(root_name);
alloc_name_fail:
    xos_kfree(tmpfs_super);
alloc_super_fail:
    
    return NULL;

    
}

void tmpfs_free_fnode_cache(xdentry *dentry)
{
    /*
        to do
    */
}

void tmpfs_free_filesystem(xsuperblock *super)
{
    /*
        to do
    */
}


void release_tmpfs(xsuperblock *super)
{
    if (super->root_dentry){
        
        tmpfs_free_fnode_cache(super->root_dentry);
        tmpfs_free_filesystem(super);
    }
}


xvfs_file_t  tmpfs={
    .fs_type = "tmpfs",
    .fs_flags = XOS_FS_NODEV,
    .init_file_system = init_file_tmpfs,
    .release_file_system = release_tmpfs,

};

void init_tmpfs()
{
    xfs_type_register(&tmpfs);
}


