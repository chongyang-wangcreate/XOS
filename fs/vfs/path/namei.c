#include "types.h"
#include "list.h"
#include "bit_map.h"
#include "spinlock.h"
#include "xos_mutex.h"
#include "fs.h"
#include "tick_timer.h"
#include "task.h"
#include "schedule.h"
#include "cpu_desc.h"
#include "arch_irq.h"
#include "namei.h"
#include "error.h"

/*
    按有效 UID/GID 检查 inode 权限，mask 使用 MAY_READ/MAY_WRITE/MAY_EXEC。
    root 可绕过普通权限位，但执行普通文件仍要求至少设置一个执行位。
*/
int inode_permission(struct xos_inode *node, int mask)
{
    struct task_struct *task = current_task;
    unsigned int mode;
    int uid = task ? task->credentials.euid : 0;
    int gid = task ? task->credentials.egid : 0;

    if(!node){
        return -ENOENT;
    }
    mask &= MAY_READ | MAY_WRITE | MAY_EXEC;
    mode = node->node_mode;
    if(uid == 0){
        if((mask & MAY_EXEC) && !S_ISDIR(mode) && !(mode & 0111)){
            return -EACCES;
        }
        return 0;
    }
    if(uid == node->uid){
        mode >>= 6;
    } else if(gid == node->gid){
        mode >>= 3;
    }
    return (mode & mask) == (unsigned int)mask ? 0 : -EACCES;
}

/*
    删除目录项需要父目录的写权限和搜索权限。
    sticky 目录还限制为 root、父目录属主或目标属主才允许删除。
*/
int inode_may_remove(struct xos_inode *parent, struct xos_inode *node)
{
    struct task_struct *task = current_task;
    int uid = task ? task->credentials.euid : 0;
    int result = inode_permission(parent, MAY_WRITE | MAY_EXEC);
    if(result) {
        return result;
    }
    if(!node) {
        return -ENOENT;
    }
    if((parent->node_mode & S_ISVTX) && uid != 0 &&
       uid != parent->uid && uid != node->uid){
        return -EPERM;
    }
    return 0;
}

/*
    当前使用一把全局锁串行化受保护的 VFS 操作，不是进程隔离 namespace。
    guard 只保护 busy 和等待队列，实际文件系统操作期间不持有该自旋锁。
*/
static xos_spinlock_t namespace_guard = {0};
static dlist_t namespace_waiters = {&namespace_waiters, &namespace_waiters};
static int namespace_busy;

/*
    获取可睡眠的全局文件系统锁；不支持同一任务递归获取。
    锁被占用时加入等待队列并让出 CPU，被唤醒后重新检查 busy。
*/
void fs_namespace_lock(void)
{
    for(;;){
        unsigned long flags = xos_spin_lock_irqsave(&namespace_guard);
        if(!namespace_busy){
            namespace_busy = 1;
            xos_spin_unlock_irqrestore(&namespace_guard, flags);
            return;
        }
        /*
            在 guard 保护下设置等待状态并入队，避免解锁唤醒发生在入队之前。
            释放 guard 后保持中断关闭直到 schedule，返回后恢复原中断状态。
        */
        struct task_struct *task = current_task;
        task->state = TSTATE_PENDING;
        del_from_cpu_runqueue(task->cpuid, task);
        list_add_back(&task->wait_list, &namespace_waiters);
        xos_unspinlock(&namespace_guard);
        schedule();
        arch_local_irq_restore(flags);
    }
}

/*
    释放全局锁并唤醒一个等待任务。唤醒不直接转交锁的所有权，
    等待任务恢复运行后仍需通过 fs_namespace_lock 中的循环竞争。
*/
void fs_namespace_unlock(void)
{
    unsigned long flags = xos_spin_lock_irqsave(&namespace_guard);
    namespace_busy = 0;
    if(!list_is_empty(&namespace_waiters)){
        struct task_struct *task = list_entry(namespace_waiters.next, struct task_struct, wait_list);
        list_del(&task->wait_list);
        wake_up_proc(task);
    }
    xos_spin_unlock_irqrestore(&namespace_guard, flags);
}
