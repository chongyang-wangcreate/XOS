/********************************************************
    
    development start: 2024
    All rights reserved
    author :wangchongyang
    email:rockywang599@gmail.com

    Copyright (c) 2024 - 2030 wangchongyang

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
#include "list.h"
#include "string.h"
#include "printk.h"
#include "spinlock.h"
#include "xos_mutex.h"
#include "bit_map.h"
#include "xos_cache.h"
#include "fs.h"
#include "mount.h"
#include "tick_timer.h"
#include "task.h"
#include "path.h"
#include "mount.h"
#include "xnode.h"
#include "namei.h"
/*
    贴了两篇不错的文章
    https://blog.csdn.net/weixin_47763623/article/details/144204069
    https://blog.csdn.net/bullbat/article/details/7242566
*/
#define  CACHE_NODE_NR  256
xinode  *inode_cache_pool = NULL;

cache_node_desc node_pool;

/*
    Known but unresolved issues
    1. xnode->refcount
    2. dentry->refcount
*/

xinode *alloc_xinode()
{
    xinode *node;
    node = xos_kmalloc(sizeof(xinode));
    return node;
}


static inline int get_cache_node_free_cnt()
{
    return node_pool.cache_pool_free_cnt;
}

static inline int get_cache_node_using_cnt()
{
    return node_pool.cache_pool_using_cnt;
}

static void reset_cached_inode(xinode *node, int pooled)
{
    memset(node, 0, sizeof(*node));
    node->in_cache_pool = pooled;
    xos_spinlock_init(&node->lock);
    node->link_cnt = 1;
    init_node_cache_space(&node->cache_space, node);
}

xinode *alloc_cache_xinode()
{
    int i;
    xinode  *xcache_node;
    dlist_t *head_node;
    
    xos_spinlock(&g_file_lock);
    if(get_cache_node_free_cnt() > 0){
        for(i = 0; i < CACHE_NODE_NR; i++){
        if(node_pool.icache_pool[i].alloc_flags == 0){
                node_pool.icache_pool[i].alloc_flags = 1;
                node_pool.icache_pool[i].in_cache_pool = 1;
                node_pool.icache_pool[i].inode_cache.node_num ++;
                node_pool.cache_pool_using_cnt++;
                node_pool.cache_pool_free_cnt--;
                reset_cached_inode(&node_pool.icache_pool[i].inode_cache, 1);
                xos_unspinlock(&g_file_lock);
                return &node_pool.icache_pool[i].inode_cache;
            }
        }
    }
    if (!list_is_empty(&node_pool.cache_free_list)) {
        head_node = node_pool.cache_free_list.next;
        list_del(head_node);
        xcache_node = list_entry(head_node, xinode, cache_list);
        reset_cached_inode(xcache_node, 0);
        list_add_back(&xcache_node->cache_list, &node_pool.cache_using_list);
        xos_unspinlock(&g_file_lock);
        return xcache_node;
    }
    xos_unspinlock(&g_file_lock);
    xcache_node = xos_kmalloc(sizeof(xinode));
    if (!xcache_node) {
        return NULL;
    }
    reset_cached_inode(xcache_node, 0);
    xos_spinlock(&g_file_lock);
    list_add_back(&xcache_node->cache_list, &node_pool.cache_using_list);
    xos_unspinlock(&g_file_lock);
    return xcache_node;
}



void free_cache_xinode(xinode  * new_node){

    node_man_t *inode_man = (node_man_t*)new_node;
    xos_spinlock(&g_file_lock);
    if(new_node->in_cache_pool == 1){
        inode_man->alloc_flags = 0;
        node_pool.cache_pool_free_cnt++;
        node_pool.cache_pool_using_cnt--;
    }else{
        list_del(&new_node->cache_list);
        list_add_back(&new_node->cache_list, &node_pool.cache_free_list);
    }
    xos_unspinlock(&g_file_lock);
}


void add_xinode_ref(xinode *cur_node)
{
    xos_spinlock(&cur_node->lock);
    cur_node->ref_count++;
    xos_unspinlock(&cur_node->lock);
}

void dec_xinode_ref(xinode *cur_node)
{
    xos_spinlock(&cur_node->lock);
    if(cur_node->ref_count == 0){
        /*
            回收
        */
       cur_node->alloc_flags = 0;
       xos_unspinlock(&cur_node->lock);
       return;
    }
    cur_node->ref_count--;
    xos_unspinlock(&cur_node->lock);
}

int init_node_cache_space(struct address_space  *node_space,xinode *x_node)
{
    node_space->node_owner = x_node;
    node_space->alloc_flags = 0; /*occupied sign*/
    node_space->nr_pages = 0;
    list_init(&node_space->page_list_head); /*attach page*/
    xos_spinlock_init(&node_space->pg_lock);
    
    return 0;
}
void  init_inode_cache_old(void)
{
    int i;
    inode_cache_pool = xos_kmalloc(sizeof(xinode)*CACHE_NODE_NR);
    for(i = 0;i < CACHE_NODE_NR; i++)
    {
        xos_spinlock_init(&(inode_cache_pool[i].lock));
        init_node_cache_space(&inode_cache_pool[i].cache_space,&inode_cache_pool[i]);
    }
    printk(PT_DEBUG,"%s:%d\n\r",__FUNCTION__,__LINE__);
}


void  init_inode_cache(void)
{
    int i;
    node_pool.icache_pool = xos_kmalloc(sizeof(node_man_t)*CACHE_NODE_NR);
    memset(node_pool.icache_pool, 0, sizeof(node_man_t)*CACHE_NODE_NR);
    node_pool.cache_pool_max_cnt = CACHE_NODE_NR;
    node_pool.cache_pool_free_cnt = CACHE_NODE_NR;
    node_pool.cache_pool_using_cnt = 0;
    for(i = 0;i < CACHE_NODE_NR; i++)
    {
        xos_spinlock_init(&(node_pool.icache_pool[i].inode_cache.lock));
        init_node_cache_space(&node_pool.icache_pool[i].inode_cache.cache_space,&node_pool.icache_pool[i].inode_cache);
    }
    list_init(&node_pool.cache_free_list);
    list_init(&node_pool.cache_using_list);
    printk(PT_DEBUG,"%s:%d\n\r",__FUNCTION__,__LINE__);
}

/*
    路径遍历只切换当前挂载和目录项，不释放仍挂在树上的挂载对象。
    alloc_count 是缓存槽位占用标记，不是路径引用计数；递减它会使后续挂载
    覆盖仍存活的根挂载。循环计数按实际跨越次数递增，防止异常拓扑无限遍历。
*/
void follow_mount(xmount_t **mnt,xdentry **dentry_cache)
{
    int follow_cnt = 0;
    /*
        检查当前目录下是否挂载子文件系统
    */
    printk(PT_RUN,"%s:%d,mount_count=%d,dentry_cache->path_name=%s\n\r",__FUNCTION__,__LINE__,(*dentry_cache)->cur_mnt_count,(*dentry_cache)->file_name.path_name);
    xos_spinlock(&g_file_lock);
    while ((*dentry_cache)->is_mount &EXIST_MOUNT) {
        if(follow_cnt >= 256){
            printk(PT_ERROR,"%s:%d,mount follow loop,dentry_path_name=%s\n\r",__FUNCTION__,__LINE__,(*dentry_cache)->file_name.path_name);
            break;
        }
        /*
            查找当前路径是否有挂载点
        */
        printk(PT_RUN,"%s:%d\n\r",__FUNCTION__,__LINE__);
        
        xmount_t *child = lookup_mnt(*mnt, *dentry_cache); /*遍历节点Hash_list*/
        if (!child) /*没有挂载子文件系统*/
        {
            break;
        }
        if(child == *mnt && child->root_dentry == *dentry_cache){
            printk(PT_ERROR,"%s:%d,self mount loop,dentry_path_name=%s\n\r",__FUNCTION__,__LINE__,(*dentry_cache)->file_name.path_name);
            break;
        }
        follow_cnt++;
        *mnt = child;
        *dentry_cache = child->root_dentry;
        
        printk(PT_RUN,"%s:%d,while while *dentry_cache->path_name=%s\n\r",__FUNCTION__,__LINE__,(*dentry_cache)->file_name.path_name);
        
    }
    xos_unspinlock(&g_file_lock);
    printk(PT_RUN,"%s:%d\n\r",__FUNCTION__,__LINE__);
}






/*
    1. ../ 是否已经到达进程的根目录 ../ 是否等于 '/'
    2. 是否是所在文件系统的根，
       2.1. 不是：跳出循环
       2.2  是，切换到上级文件系统 需要更改mnt 和挂载点
    3. 找到具体目录，确认当前目录下是否挂载子文件系统
    4. 存在bug 需要处理
*/

void check_sw_parent_dentry(lookup_path_t *look_path)
{
        xmount_t **mnt = &look_path->look_mnt;
        xdentry **dentry_cache = &look_path->look_dentry;
        xmount_t *parent_mnt;
        for(;;){
        /*
             arrive cur process root break
        */
        if(*dentry_cache == current_task->fs_context.root_dentry && *mnt == current_task->fs_context.root_dentry_mount){
            break;
        }
        /*
            Not the root directory of the file system, 
            return to the parent directory
        */
        if((*mnt)->root_dentry != *dentry_cache){
            *dentry_cache = (*dentry_cache)->parent_dentry ; /*返回上一级目录*/
             break;
        }

        parent_mnt = (*mnt)->mount_parent;
        if((*mnt) == parent_mnt){
            break;
        }
        /*
            到达挂载点的根目录，(关键字挂载点)
        */
        {
            xmount_t *child_mnt = *mnt;
            parent_mnt = child_mnt->mount_parent;
            *mnt = parent_mnt;
            *dentry_cache = child_mnt->mount_parent ?
                child_mnt->mount_point_parent : child_mnt->mount_point;
        }
    }
}

#if 0
void follow_mount_new(lookup_path_t *look_path)
{
    /*
        检查当前目录下是否挂载子文件系统
    */
    
    xmount_t **mnt = &look_path->look_mnt;
    xdentry **dentry_cache = &look_path->look_dentry;
    printk(PT_RUN,"%s:%d,mount_count=%d,dentry_cache->path_name=%s\n\r",__FUNCTION__,__LINE__,(*dentry_cache)->cur_mnt_count,(*dentry_cache)->file_name.path_name);
    xos_spinlock(&g_file_lock);
    while ((*dentry_cache)->is_mount &EXIST_MOUNT) {
        /*
            查找当前路径是否有挂载点
        */
        printk(PT_RUN,"%s:%d\n\r",__FUNCTION__,__LINE__);
        
        xmount_t *child = lookup_mnt(*mnt, *dentry_cache); /*遍历节点Hash_list*/
        if (!child) /*没有挂载子文件系统*/
        {
            break;
        }
        (*mnt)->alloc_count--;/*回收mnt_cache*/
        
        *mnt = child;
        *dentry_cache = child->root_dentry;
        
        printk(PT_RUN,"%s:%d,while while *dentry_cache->path_name=%s\n\r",__FUNCTION__,__LINE__,(*dentry_cache)->file_name.path_name);
        
    }
    xos_unspinlock(&g_file_lock);
    printk(PT_RUN,"%s:%d\n\r",__FUNCTION__,__LINE__);
}
#endif

/*
    需加锁防并发操作
    1. ../ 是否已经到达进程的根目录 ../ 是否等于 '/'
    2. 是否是所在文件系统的根，
       2.1. 不是：跳出循环
       2.2  是，切换到上级文件系统 需要更改mnt 和挂载点
    3. 找到具体目录，确认当前目录下是否挂载子文件系统
    4. 存在bug 需要处理
*/

void switch_to_parent_dir(lookup_path_t *look_path)
{
    xos_spinlock(&dentry_lock);
    check_sw_parent_dentry(look_path);
    xos_unspinlock(&dentry_lock);
    follow_mount(&look_path->look_mnt,&look_path->look_dentry);
}


/*
    考虑到mnt   ,dentry_cache 只作为中间变量，
    如果只能使用look结构中的变量做处理，局限性比较大，同时存储这些中间动态变量意义不大
    我调试因为这结构中的两个临时变量搞得焦头烂额
*/
void old_switch_to_parent_dir(lookup_path_t *look)
{
    xmount_t *parent_mnt;
    xmount_t **mnt = &look->look_mnt;
    xdentry **dentry_cache = &look->look_dentry;
    printk(PT_DEBUG,"333333%s:%d\n\r",__FUNCTION__,__LINE__);
//    xdentry *prev = *dentry_cache;
    while(1){
        /**
             已经到达当前进程的根目录，退出 
        **/
        if(*dentry_cache == current_task->fs_context.root_dentry && *mnt == current_task->fs_context.root_dentry_mount){
            printk(PT_DEBUG,"4444444444%s:%d\n\r",__FUNCTION__,__LINE__);
            break;
        }

        printk(PT_DEBUG,"555555555 %s,%d,(*dentry_cache)->file_name.path_name=%s\n\r",__FUNCTION__,__LINE__,(*dentry_cache)->file_name.path_name);
        
        printk(PT_DEBUG,"1212121212 %s,%d,(*mnt)->root_dentry->file_name.path_name=%s\n\r",__FUNCTION__,__LINE__,((*mnt)->root_dentry)->file_name.path_name);
        if(*dentry_cache != (*mnt)->root_dentry){
            *dentry_cache = (*dentry_cache)->parent_dentry ; /*返回上一级目录*/
             printk(PT_DEBUG,"666666 %s,%d,(*dentry_cache)->file_name.path_name=%s\n\r",__FUNCTION__,__LINE__,(*dentry_cache)->file_name.path_name);
            break;
        }

        parent_mnt = (*mnt)->mount_parent;
        if(parent_mnt == (*mnt)){
            printk(PT_DEBUG,"7777777%s:%d\n\r",__FUNCTION__,__LINE__);
            break;
        }

        printk(PT_DEBUG,"%s:%d,mount_count=%d,dentry_cache->path_name=%s\n\r",__FUNCTION__,__LINE__,(*dentry_cache)->cur_mnt_count,(*dentry_cache)->file_name.path_name);
        parent_mnt = (*mnt)->mount_parent;
        *dentry_cache =(*mnt)->mount_point;  /*mnt 文件系统挂载到那个目录mnt 挂载到mountpoint 之上*/
        *mnt = parent_mnt;
        printk(PT_DEBUG,"%s:%d,mount_count=%d,dentry_cache->path_name=%s\n\r",__FUNCTION__,__LINE__,(*dentry_cache)->cur_mnt_count,(*dentry_cache)->file_name.path_name);
    }
}


/**
 * 先在缓存中搜索，看看文件是否存在
 * 通过name 找到相应的inode 和 dentry,  如/home/wangchongyang

 *如想找到wangchongyang, 需要一级一级去找，先确定/的 mnt,和root_dentry
 * 通过获取的root_dentry 从root_dentry->children 找到当前目录下文件(目录也是文件)
 * 如home，匹配home 字段，找到之后，更改lpath->dentry 和lpath->mnt(同一个文件系统挂载mnt 不变)


  20250110: 如果我输入的路径本身就不存在，一定会找失败，那么当前创建查找失败后一定会创建
   这有时并不符合要求，所以需要flag 进行控制

     存在问题：
     if(!dentry_cache){
            dentry_cache = xdentry_cache_alloc_init(look->look_dentry, name);
         }
   20250125：更改lookup_file_in_pdentry 接口
    
    fetch_son_mnt  ,fetch_son_dentry 没有合并到looku_path_t 结构体这样展现的更清晰更易于处理,
    如果只能使用look结构中的变量做处理，局限性比较大，同时存储这些中间动态变量意义不大
    我调试因为这结构中的两个临时变量搞得焦头烂额
 */

static int lookup_file_in_pdentry(lookup_path_t *look, 
             xmount_t **fetch_son_mnt, xdentry **fetch_son_dentry)
{
    xmount_t *mnt = look->look_mnt;
    xinode *parent_node = look->look_dentry->file_node;
    printk(PT_RUN,"%s:%d,name->path_name=%s,look->look_dentry.path_name=%s\n\r",__FUNCTION__,__LINE__,look->cur_path.path_name,look->look_dentry->file_name.path_name);
    if (!parent_node || !S_ISDIR(parent_node->node_mode)) {
        return -ENOTDIR;
    }
    xdentry *dentry_cache = find_in_pdentry(look->look_dentry, &look->cur_path);
    if (!dentry_cache && parent_node->inode_ops != NULL &&
        parent_node->inode_ops->lookup != NULL) {
        printk(PT_RUN,"%s:%d,look->cur_path.path_name=%s\n\r",__FUNCTION__,__LINE__,look->cur_path.path_name);

        /*快速缓存查找如果失败，则通过lookup查找*/
        dentry_cache = parent_node->inode_ops->lookup(parent_node,
                                                       look->look_dentry, look);
    }
    /* Only the create path may allocate a negative dentry. */
    if (!dentry_cache || !dentry_cache->file_node) {
        return -ENOENT;
    }
    /*
           如 /home      home 对应的mnt 和dentry_cache
    */
    printk(PT_RUN,"%s:%d\n\r",__FUNCTION__,__LINE__);
    *fetch_son_mnt = mnt;
    *fetch_son_dentry = dentry_cache;
    return 0;
}




int no_parse_store_final_component(lookup_path_t *look_path)
{
    if (look_path->cur_path.len >= XOS_DENTRY_NAME_MAX) {
        return -ENAMETOOLONG;
    }
    /**
     * 用last_path 存储最后一个路径分量
     */
    memcpy(&look_path->last_path,&look_path->cur_path,sizeof(look_path->cur_path));
    /**
     * 默认路径分量类型PATH_NORMAL
     */
    printk(PT_RUN,"%s:%d,look_path->last_path=%s\n\r",__FUNCTION__,__LINE__,look_path->last_path.path_name);

    /*
        路径分量收字符不是.，当然也可以多判断
        if(look_path->last_path.path_name[0] ！= '.'|| look_path->last_path.path_name[1] ！= '.')
    */
    if (look_path->last_path.path_name[0] != '.'){
        look_path->path_type = PATH_NORMAL;
        return 0;
    }

    if ((look_path->last_path.len == 1)&&(look_path->last_path.path_name[0] == '.'))
    {
        look_path->path_type = PATH_DOT;
    }
    else if (look_path->last_path.len == 2 && look_path->last_path.path_name[0] == '.'&&
     look_path->last_path.path_name[1] == '.')
    {
        
        look_path->path_type = PATH_DOTDOT;
    }

    return 0;

}

#define XOS_SYMLINK_MAX_FOLLOWS 40U
#define XOS_SYMLINK_PATH_MAX 4096U

static int readlink_locked(const char *path, char *target, unsigned int capacity)
{
    lookup_path_t look = {0};
    xinode *node;
    int ret;

    if (!path || !target || !capacity) {
        return -EINVAL;
    }
    ret = resolve_path((char *)path, 0, &look);
    if (ret < 0) {
        return ret;
    }
    node = look.look_dentry ? look.look_dentry->file_node : NULL;
    if (!node) {
        return -ENOENT;
    }
    if (!S_ISLNK(node->node_mode)) {
        return -EINVAL;
    }
    if (!node->inode_ops || !node->inode_ops->readlink) {
        return -ENOTSUP;
    }
    return node->inode_ops->readlink(node, target, capacity);
}

int xos_vfs_readlink(const char *path, char *target, unsigned int capacity)
{
    int result;
    fs_namespace_lock();
    result = readlink_locked(path, target, capacity);
    fs_namespace_unlock();
    return result;
}

static int xos_follow_symlink(lookup_path_t *look, xdentry *link,
                              xmount_t *parent_mnt, xdentry *parent,
                              const char *remainder)
{
    xinode *node = link->file_node;
    char *target;
    unsigned int target_len;
    unsigned int tail_len = remainder ? strlen(remainder) : 0;
    path_name_t old_component = look->cur_path;
    int ret;

    if (node->inode_ops == NULL || node->inode_ops->readlink == NULL) {
        return -ELOOP;
    }
    if (look->symlink_depth >= XOS_SYMLINK_MAX_FOLLOWS) {
        return -ELOOP;
    }
    target = xos_kmalloc(XOS_SYMLINK_PATH_MAX + 1U);
    if (target == NULL) {
        return -ENOMEM;
    }
    memset(target, 0, XOS_SYMLINK_PATH_MAX + 1U);
    ret = node->inode_ops->readlink(node, target, XOS_SYMLINK_PATH_MAX + 1U);
    if (ret <= 0) {
        if (ret == 0){
            ret = -EINVAL;
        }
        goto out;
    }
    target_len = (unsigned int)ret;
    if (target_len > XOS_SYMLINK_PATH_MAX ||
        (tail_len != 0 && (target_len == XOS_SYMLINK_PATH_MAX ||
         tail_len > XOS_SYMLINK_PATH_MAX - target_len - 1U))) {
        ret = -ENAMETOOLONG;
        goto out;
    }
    if (strlen(target) != target_len) {
        ret = -EINVAL;
        goto out;
    }
    if (tail_len != 0) {
        target[target_len++] = '/';
        memcpy(target + target_len, remainder, tail_len + 1);
    } else {
        target[target_len] = '\0';
    }
    if (target[0] == '/') {
        look->look_mnt = current_task->fs_context.root_dentry_mount;
        look->look_dentry = current_task->fs_context.root_dentry;
    } else {
        look->look_mnt = parent_mnt;
        look->look_dentry = parent;
    }
    look->symlink_depth++;
    look->path_type = PATH_NORMAL;
    ret = real_lookup_path(target, look);
    look->symlink_depth--;
    if (ret == 0 && (look->flags & LOOKUP_PARENT)) {
        if (look->last_path.len >= sizeof(look->last_name_buf)) {
            ret = -ENAMETOOLONG;
        } else {
            memcpy(look->last_name_buf, look->last_path.path_name,
                   look->last_path.len);
            look->last_name_buf[look->last_path.len] = '\0';
            look->last_path.path_name = look->last_name_buf;
        }
    }
    look->cur_path = old_component;
out:
    xos_kfree(target);
    return ret;
}

int parse_final_component(lookup_path_t *look_path,int flags){

    int ret;
    xinode *file_node;
    xmount_t *son_file_mnt;
    xmount_t *parent_mnt = look_path->look_mnt;
    xdentry *parent = look_path->look_dentry;
    xdentry  *son_file_dentry_node;
    
    printk(PT_RUN,"%s:%d,look_path->flags=%x\n\r",__FUNCTION__,__LINE__,look_path->flags);
    if ((look_path->cur_path.path_name[0] == '.') && (look_path->cur_path.len == 1)){
        return 0; /*解析完毕退出*/
    }else if(look_path->cur_path.len == 2){
        if((look_path->cur_path.path_name[0] == '.')&&(look_path->cur_path.path_name[1] == '.')){
                switch_to_parent_dir(look_path); /*切换目录后退出*/
                file_node = look_path->look_dentry->file_node;
                return 0;  /*解析完毕退出*/
        }
    }

    ret = lookup_file_in_pdentry(look_path, &son_file_mnt, &son_file_dentry_node);
    if(ret < 0){
         goto look_failed;
    }
    printk(PT_RUN,"%s:%d\n\r",__FUNCTION__,__LINE__);

    follow_mount(&son_file_mnt, &son_file_dentry_node);
    look_path->look_dentry = son_file_dentry_node;
    look_path->look_mnt = son_file_mnt;
    
    /*
        不要删除
        follow_mount_new(look_path);
        file_node = look_path->look_dentry->file_node;
    */
    /*
        调试不同目录切换时，不同文件系统切换出现问题
        look_path->mnt = son_file_mnt;  没有设置look_path->mnt ，造成文件系统混乱，文件系统的根混乱
    */
   
    printk(PT_RUN,"%s:%d,son_file_dentry_node.path=%s\n\r",__FUNCTION__,__LINE__,look_path->look_dentry->file_name.path_name);
     /**
     * 检查文件是否真的存在,不存在退出
     */
    file_node = look_path->look_dentry->file_node;
    if (!file_node){
        ret = -ENOENT;
        goto look_failed;
    }
    if ((look_path->flags & LOOKUP_FOLLOW) &&
        S_ISLNK(file_node->node_mode)) {
        return xos_follow_symlink(look_path, son_file_dentry_node,
                                  parent_mnt, parent, NULL);
    }
    /**
     if (S_ISDIR(inode->i_mode)) {
         add_flags = DCACHE_DIRECTORY_TYPE;
         if (unlikely(!(inode->i_opflags & IOP_LOOKUP))) {
             if (unlikely(!inode->i_op->lookup))
                 add_flags = DCACHE_AUTODIR_TYPE;
             else
                 inode->i_opflags |= IOP_LOOKUP;
         }
         goto type_determined;
     }

     **/
    if (look_path->flags & LOOKUP_DIRECTORY) {
        ret = -ENOTDIR; 
        printk(PT_RUN,"%s:%d\n\r",__FUNCTION__,__LINE__);
        /**
         * 没有lookup说明这不是一个目录，返回ENOTDIR错误。
         */
        if (!S_ISDIR(file_node->node_mode)) {
            goto look_failed;
        }
    }
    printk(PT_RUN,"%s:%d\n\r",__FUNCTION__,__LINE__);
    return 0;

look_failed:
        /*
            to do free resource
        */
        printk(PT_DEBUG,"%s:%d,ret=%d\n\r",__FUNCTION__,__LINE__,ret);
        return ret;

}



int last_component_handle( lookup_path_t *look_path)
{
    int ret;
    int flags = 0;
    /*
        if (lookup_flags & LOOKUP_PARENT)
        only record the last path  example   "/home/wcy"

        only store  wcy  name and len  in last path

        Only stores name information, does not parse current directory information
    */
    printk(PT_RUN,"%s:%d,look_path->flags=%x\n\r",__FUNCTION__,__LINE__,look_path->flags);
    
    if (look_path->flags & LOOKUP_PARENT){
        ret = no_parse_store_final_component(look_path);
        return ret;
    }
    ret = parse_final_component(look_path,flags);
    return ret;
    
}







/*
    20240719 后续创建xpath.c 文件将相关函数加入到文件中
    参考了linux     namei.c  
    func:  path_parentat; path_lookupat; path_mountpoint;path_openat
    func:  path_init;link_path_walk;do_last;lookup_open;vfs_open
    func:  do_file_open_root;do_filp_open;path_openat


    目录解析过程 例子 mount_path = "/home/wcy"
    第一次解析路径分量 cur_path.name = "/" cur_path.name_len = 1;
    查找当前"/" 对应的dentry :lookup_file_in_pdentry, 如果找到确定当前dentry 是否挂载子文件系统

    第二次解析路径分量："home"           cur_path.name = "home" cur_path.name = 4;  如果找到确定当前dentry 是否挂载子文件系统

    第三次解析路径分量："wcy" cur_path.name = "wcy" cur_path.name = 3; 解析之后跳到 goto last_component;

    有可能存在内存泄漏
*/
#if 0

int loop_split_path_component(char *path_name, lookup_path_t *look_path)
{
    int ret;
    xinode *file_node;
    char *p = path_name;
    char *end = p + strlen(p);
    xmount_t *son_file_mnt;
    xdentry  *son_file_dentry_node;

    while (p < end && *p == '/') {
        p++;
    }
    if (p == end) {
        look_path->path_type = PATH_ROOT;  /*表明当前是根目录*/
        return 0;
    }
    file_node = look_path->look_dentry->file_node;
    while (1) {
        char *component_start;

        if (!file_node || !S_ISDIR(file_node->node_mode)) {
            return -ENOTDIR;
        }

        ret = inode_permission(file_node, MAY_EXEC);
        if(ret < 0){
            return ret;
        }

        look_path->cur_path.path_name = (unsigned char *)p;
        component_start = p;
        while (p < end && *p != '/') {
            p++;
        }
        look_path->cur_path.len = p - component_start;
        if (p == end) {
            return RET_NORMAL_COMPONET;
        }

        /* /home///test 中跳过连续分隔符，同时保留末尾斜杠信息。 */
        while (p < end && *p == '/') {
            p++;
        }
        if (p == end) {
            return RET_LASTER_SLASH;
        }
        /* ../home: 中间的 . 和 .. 只更新遍历位置。 */
        if (look_path->cur_path.len == 1 && look_path->cur_path.path_name[0] == '.') {
            continue;
        }
        if (look_path->cur_path.len == 2 && look_path->cur_path.path_name[0] == '.' &&
            look_path->cur_path.path_name[1] == '.') {
            switch_to_parent_dir(look_path);
            file_node = look_path->look_dentry->file_node;
            continue;
        }

       printk(PT_RUN,"%s:%d,cur_path.path_name=%s\n\r",__FUNCTION__,__LINE__,look_path->cur_path.path_name);
        
        /**
        * 在当前目录中搜索文件获取文件对应的mnt 和dentry 。
        * 并没有搜索完所以要继续搜索
        * 在这之前一直在处理 /dev  搜索根下的dev, loook_path.cur_path 父描述信息
        *  loook_path.look_dentry  
       */
        ret = lookup_file_in_pdentry(look_path,  &son_file_mnt, &son_file_dentry_node);
        if(ret < 0){
            return ret;
        }
         /**
            查看当前目录是否安装多个文件系统，如果是则取最后一个文件系统
            如果是挂载目录.则跳转到挂载文件系统的根目录
         **/
        
        follow_mount(&son_file_mnt, &son_file_dentry_node);
        printk(PT_RUN,"%s:%d,son_file_dentry_node->file_name.path_name=%s\n\r",__FUNCTION__,__LINE__,son_file_dentry_node->file_name.path_name);
        file_node = son_file_dentry_node->file_node;
        /**
        *  还需要判断目录 dentry 是否和具体的inode 关联
        */
        if (!file_node){
            printk(PT_ERROR,"no file file no file%s:%d\n\r",__FUNCTION__,__LINE__);
            return -ENOENT;
        }
        if (S_ISLNK(file_node->node_mode)) {
            ret = xos_follow_symlink(look_path, son_file_dentry_node,
                                      look_path->look_mnt,
                                      look_path->look_dentry, p);
            return ret < 0 ? ret : RET_SYMLINK_RESOLVED;
        }
        /*
            开始描述"/"对应的mnt 和dentry
            然后切换到下一个目录分量对应的dentry 和mnt, 描述"home"对应的mnt 和dentry
            继续切换到wangchongyang 目录分量，描述"wangchongyang"对应的mnt 和dentry
        */
        look_path->look_mnt = son_file_mnt;            // 执行 home
        look_path->file_dentry = son_file_dentry_node;  // /home/wangchongyang file_dentry 指向home，下一次指向wangchongyang
        look_path->look_dentry = son_file_dentry_node;
        printk(PT_RUN,"%s:%d,file_node_addr=%lx,YYYYYYYYYYlook_path->look_dentry.path_name=%s\n\r",__FUNCTION__,__LINE__,(unsigned long)file_node,look_path->look_dentry->file_name.path_name);
    }
}


int real_lookup_path(char *mount_path, lookup_path_t *look_path)
{
    int ret = -1;
    ret = loop_split_path_component(mount_path,look_path);
    if (ret < 0) {
        printk(PT_DEBUG,"%s:%d\n\r",__FUNCTION__,__LINE__);
        return ret;
    } else if (ret == RET_SYMLINK_RESOLVED) {
        return 0;
    }else if(look_path->path_type == PATH_ROOT){
        printk(PT_DEBUG,"%s:%d\n\r",__FUNCTION__,__LINE__);
        return ret; /*root  no need for parser*/
    }else if(ret == RET_LASTER_SLASH && !(look_path->flags & LOOKUP_PARENT)){
        /* 以'/'符号结束：必须是目录，最后一个链接也必须跟随。
         * 不修改 flags，避免递归解析链接时污染调用方的查找选项。 */
        int saved_flags = look_path->flags;
        look_path->flags |= LOOKUP_FOLLOW | LOOKUP_DIRECTORY;
        ret = last_component_handle(look_path);
        look_path->flags = saved_flags;
        return ret;
    }
    printk(PT_RUN,"%s:%d,ret=%d\n\r",__FUNCTION__,__LINE__,ret);
    ret = last_component_handle(look_path); /*通过look_path 传递并获取有用的信息*/

    if(ret == -ENOENT){
        printk(PT_DEBUG,"%s:%d, invalid path\n\r",__FUNCTION__,__LINE__);
       
    }else if(ret == -EPERM){
        printk(PT_DEBUG,"%s:%d, cat not access\n\r",__FUNCTION__,__LINE__);
    }

    return ret;

}
#endif

/* LOOKUP_PARENT 只保存末分量，允许目标尚不存在。 */
static int store_final_component(lookup_path_t *look)
{
    if (look->cur_path.len >= XOS_DENTRY_NAME_MAX) {
        return -ENAMETOOLONG;
    }

    look->last_path = look->cur_path;
    look->path_type = PATH_NORMAL;
    if (look->last_path.len == 1 && look->last_path.path_name[0] == '.') {
        look->path_type = PATH_DOT;
    } else if (look->last_path.len == 2 &&
               look->last_path.path_name[0] == '.' &&
               look->last_path.path_name[1] == '.') {
        look->path_type = PATH_DOTDOT;
    }
    return 0;
}

/*
 * 解析 cur_path，并成对更新 look_mnt/look_dentry。
 * flags 决定本分量是否跟随链接、是否必须为目录；look->flags 保留整条路径的选项。
 * remainder 非空时，符号链接递归还需解析后续路径；返回 RET_SYMLINK_RESOLVED
 * 表示递归已完成剩余查找，调用方不得再次处理末分量。
 */
static int walk_path_component(lookup_path_t *look, const char *remainder,
                               int flags)
{
    xmount_t *parent_mnt = look->look_mnt;
    xdentry *parent = look->look_dentry;
    xmount_t *mnt;
    xdentry *dentry;
    xinode *node;
    int ret;

    if (look->cur_path.len == 1 && look->cur_path.path_name[0] == '.') {
        return 0;
    }
    if (look->cur_path.len == 2 && look->cur_path.path_name[0] == '.' &&
        look->cur_path.path_name[1] == '.') {
        switch_to_parent_dir(look);
        return 0;
    }

    ret = lookup_file_in_pdentry(look, &mnt, &dentry);
    if (ret < 0) {
        return ret;
    }
    follow_mount(&mnt, &dentry);
    node = dentry->file_node;
    if (node == NULL) {
        return -ENOENT;
    }

    if ((flags & LOOKUP_FOLLOW) && S_ISLNK(node->node_mode)) {
        ret = xos_follow_symlink(look, dentry, parent_mnt, parent, remainder);
        return ret < 0 ? ret : RET_SYMLINK_RESOLVED;
    }
    if ((flags & LOOKUP_DIRECTORY) && !S_ISDIR(node->node_mode)) {
        return -ENOTDIR;
    }

    look->look_mnt = mnt;
    look->look_dentry = dentry;
    return 0;
}

/* 遍历中间分量，停在最后一个分量的父目录；不修改输入字符串。 */
static int walk_parent_components(const char *path_name, lookup_path_t *look)
{
    const char *p = path_name;
    const char *component;
    xinode *node;
    int ret;

    while (*p == '/') {
        p++;
    }
    if (*p == '\0') {
        look->path_type = PATH_ROOT;
        return RET_ROOT;
    }

    for (;;) {
        node = look->look_dentry->file_node;
        if (node == NULL || !S_ISDIR(node->node_mode)) {
            return -ENOTDIR;
        }

        component = p;
        while (*p != '\0' && *p != '/') {
            p++;
        }
        look->cur_path.path_name = (unsigned char *)component;
        look->cur_path.len = p - component;
        if (*p == '\0') {
            return RET_NORMAL_COMPONET;
        }

        /* 保留末尾斜杠信息，/home///test 的连续分隔符只跳过一次。 */
        while (*p == '/') {
            p++;
        }
        if (*p == '\0') {
            return RET_LASTER_SLASH;
        }

        /* 中间分量必须可作为目录继续遍历；其中的符号链接总要跟随。 */
        ret = walk_path_component(look, p, LOOKUP_FOLLOW | LOOKUP_DIRECTORY);
        if (ret != 0) {
            return ret;
        }
        look->file_dentry = look->look_dentry;
    }
}



/*
 * 调用前，look_mnt/look_dentry 已指向查找起点（绝对路径为进程根目录）。
 * 先遍历中间分量，再按 flags 处理最后一个分量。例如 /home/wcy：
 *   遍历后：look_dentry 指向 home，cur_path 描述 wcy。
 *   普通查找：继续查找 wcy，look_dentry 指向最终目标（跟随挂载）。
 *   LOOKUP_PARENT：停在 home，仅将 wcy 的名字记录到 last_path。
 * 中间符号链接的递归查找可能已处理整条剩余路径，此时直接返回。
 */

int real_lookup_path(char *path_name, lookup_path_t *look_path)
{
    int walk_result;
    int saved_flags;
    int ret;

    walk_result = walk_parent_components(path_name, look_path);
    if (walk_result < 0) {
        return walk_result;
    }

    /* 已由符号链接递归完成查找，或路径只有 '/'，无需再处理末分量。 */
    if (walk_result == RET_SYMLINK_RESOLVED || walk_result == RET_ROOT) {
        return 0;
    }
    if (look_path->flags & LOOKUP_PARENT) {
        return store_final_component(look_path);
    }

    saved_flags = look_path->flags;
    if (walk_result == RET_LASTER_SLASH) {
        /* 尾部 '/' 要求目标是目录，并跟随最后一个符号链接。
         * 临时 flags 也供符号链接递归使用，处理完后恢复调用方选项。 */
        look_path->flags |= LOOKUP_FOLLOW | LOOKUP_DIRECTORY;
    }

    ret = walk_path_component(look_path, NULL, look_path->flags);
    look_path->flags = saved_flags;
    if (ret < 0) {
        printk(PT_DEBUG, "%s:%d,ret=%d\n\r", __FUNCTION__, __LINE__, ret);
    }
    return ret == RET_SYMLINK_RESOLVED ? 0 : ret;
}

int resolve_path(char *path_name, int flags,  lookup_path_t *look_path)
{
    int ret;
    if (!path_name || !*path_name || !look_path) {
        return -EINVAL;
    }
    look_path->cur_path.path_name = NULL;
    look_path->cur_path.len = 0;
    look_path->last_path.path_name = NULL;
    look_path->last_path.len = 0;
    look_path->ref = 0;
    look_path->symlink_depth = 0;
    look_path->flags = flags;
    ret = get_trav_start_path(path_name, look_path);
    if (ret < 0) {
        return ret;
    }
    if (!look_path->look_mnt || !look_path->look_dentry) {
        return -ENOENT;
    }
    look_path->path_type = PATH_NORMAL;
    ret = real_lookup_path(path_name,look_path);
    return ret;
}


